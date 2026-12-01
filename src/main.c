/* Astrographia — astrometry of CCD images. Main window (GTK 2.24 + Cairo).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Version 0.1: series of FITS images, viewer with levels, star detection and measurement,
 * header, blink, night vision. Plate reduction, catalogues and the MPC report come next. */
#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cli.h"
#include "frame.h"
#include "version.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/astrographia"
#endif

enum { PRESET_AUTO, PRESET_FAINT, PRESET_BRIGHT, PRESET_MINMAX, PRESET_MANUAL };
enum { XF_LINEAR, XF_SQRT, XF_LOG, XF_ASINH };

static const char *PRESET_NAMES[] = { "Automático", "Débil", "Brillante", "Mín/Máx", "Manual" };
static const char *XF_NAMES[] = { "Lineal", "Raíz", "Logarítmica", "Asinh" };

static struct {
    GtkWidget *win, *toolbar, *menubar, *status, *canvas, *left, *right, *hpaned_l, *hpaned_r;
    GtkWidget *series_view, *stars_view, *hdr_view, *info[3];
    GtkWidget *preset_combo, *xf_combo, *lo_spin, *hi_spin;
    GtkListStore *series_store, *stars_store, *hdr_store;
    GtkActionGroup *actions;
    GtkUIManager *ui;
    char **rc_default;
    char datadir[1024], confdir[1024], lastdir[1024];
    int night, theme, fullscreen;

    Frame **fr;
    int nfr, cur;
    unsigned long tick;

    /* view: image coordinates of the centre of the canvas, pixels of screen per image pixel */
    double cx, cy, zoom;
    int fitted, flipx, flipy, show_stars;
    int preset, xf;
    double man_lo, man_hi;

    cairo_surface_t *surf;     /* rendered image, without overlays */
    int surf_w, surf_h, dirty;

    /* mouse */
    int dragging, dragged;
    double drag_x, drag_y, drag_cx, drag_cy;
    double mx, my;             /* last cursor position, image coordinates */
    int mouse_in, measure_pending, sel;

    guint blink_id;
    int blink_ms, start_is_mid, mem_mb, busy, cancel;
    DetectParams dp;
    int updating;              /* guards widget callbacks while we set them */
} A;

/* ------------------------------------------------------------------ helpers */

static Frame *cur_frame(void) { return A.cur >= 0 && A.cur < A.nfr ? A.fr[A.cur] : NULL; }

static void say(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void say(const char *fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); g_vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    gtk_statusbar_pop(GTK_STATUSBAR(A.status), 1);
    gtk_statusbar_push(GTK_STATUSBAR(A.status), 1, buf);
}

static void error_box(const char *title, const char *text) {
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", title);
    if (text) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static void redraw(void) { if (A.canvas) gtk_widget_queue_draw(A.canvas); }
static void rerender(void) { A.dirty = 1; redraw(); }

/* Makes sure the pixels of a frame are in memory, evicting the least recently used ones over the budget. */
static int frame_ready(Frame *f) {
    f->last_use = ++A.tick;
    if (!f->im.data) {
        char err[512];
        if (frame_reload(f, err, sizeof err)) { say("No se pudo volver a leer %s: %s", f->name, err); return 0; }
    }
    size_t budget = (size_t)A.mem_mb << 20, total = 0;
    for (int i = 0; i < A.nfr; i++) total += frame_bytes(A.fr[i]);
    while (total > budget) {
        Frame *old = NULL;
        for (int i = 0; i < A.nfr; i++)
            if (A.fr[i] != f && A.fr[i]->im.data && (!old || A.fr[i]->last_use < old->last_use)) old = A.fr[i];
        if (!old) break;
        total -= frame_bytes(old);
        frame_evict(old);
    }
    return 1;
}

/* ------------------------------------------------------------------ settings and themes */

static void load_settings(void) {
    char path[1100]; snprintf(path, sizeof path, "%s/astrographia.ini", A.confdir);
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, path, 0, NULL)) {
        GError *e = NULL;
#define GETI(grp, key, dst, lo, hi) do { int v_ = g_key_file_get_integer(k, grp, key, &e); if (!e && v_ >= (lo) && v_ <= (hi)) dst = v_; g_clear_error(&e); } while (0)
#define GETD(grp, key, dst, lo, hi) do { double v_ = g_key_file_get_double(k, grp, key, &e); if (!e && v_ >= (lo) && v_ <= (hi)) dst = v_; g_clear_error(&e); } while (0)
        GETI("app", "theme", A.theme, 0, 1);
        GETI("app", "blink_ms", A.blink_ms, 50, 10000);
        GETI("app", "memory_mb", A.mem_mb, 64, 65536);
        GETI("app", "date_obs_is_mid", A.start_is_mid, 0, 1);
        GETI("view", "transfer", A.xf, 0, 3);
        GETI("view", "preset", A.preset, 0, 3);
        GETI("view", "flip_x", A.flipx, 0, 1);
        GETI("view", "flip_y", A.flipy, 0, 1);
        GETD("detect", "sigma", A.dp.kappa, 1, 100);
        GETI("detect", "minpix", A.dp.minpix, 1, 1000);
        GETI("detect", "mesh", A.dp.mesh, 8, 1024);
        GETI("detect", "edge", A.dp.edge, 0, 200);
        GETI("detect", "max_stars", A.dp.maxstars, 10, 100000);
        GETI("detect", "method", A.dp.method, 0, 1);
        GETD("detect", "gain", A.dp.gain, 0.01, 1000);
#undef GETI
#undef GETD
        char *s = g_key_file_get_string(k, "app", "last_dir", NULL);
        if (s) { g_strlcpy(A.lastdir, s, sizeof A.lastdir); g_free(s); }
    }
    g_key_file_free(k);
}

static void save_settings(void) {
    g_mkdir_with_parents(A.confdir, 0755);
    GKeyFile *k = g_key_file_new();
    g_key_file_set_integer(k, "app", "theme", A.theme);
    g_key_file_set_integer(k, "app", "blink_ms", A.blink_ms);
    g_key_file_set_integer(k, "app", "memory_mb", A.mem_mb);
    g_key_file_set_integer(k, "app", "date_obs_is_mid", A.start_is_mid);
    g_key_file_set_string(k, "app", "last_dir", A.lastdir);
    g_key_file_set_integer(k, "view", "transfer", A.xf);
    g_key_file_set_integer(k, "view", "preset", A.preset == PRESET_MANUAL ? PRESET_AUTO : A.preset);
    g_key_file_set_integer(k, "view", "flip_x", A.flipx);
    g_key_file_set_integer(k, "view", "flip_y", A.flipy);
    g_key_file_set_double(k, "detect", "sigma", A.dp.kappa);
    g_key_file_set_integer(k, "detect", "minpix", A.dp.minpix);
    g_key_file_set_integer(k, "detect", "mesh", A.dp.mesh);
    g_key_file_set_integer(k, "detect", "edge", A.dp.edge);
    g_key_file_set_integer(k, "detect", "max_stars", A.dp.maxstars);
    g_key_file_set_integer(k, "detect", "method", A.dp.method);
    g_key_file_set_double(k, "detect", "gain", A.dp.gain);
    char path[1100]; snprintf(path, sizeof path, "%s/astrographia.ini", A.confdir);
    gsize len; char *data = g_key_file_to_data(k, &len, NULL);
    g_file_set_contents(path, data, (gssize)len, NULL);
    g_free(data); g_key_file_free(k);
}

static void apply_theme(void) {
    if (A.toolbar) gtk_toolbar_set_style(GTK_TOOLBAR(A.toolbar), A.night ? GTK_TOOLBAR_TEXT : GTK_TOOLBAR_BOTH);
    int n = 0;
    while (A.rc_default && A.rc_default[n]) n++;
    char **files = g_new0(char *, n + 3);
    int k = 0;
    for (int i = 0; i < n; i++) files[k++] = g_strdup(A.rc_default[i]);
    if (A.theme == 1) files[k++] = g_build_filename(A.datadir, "themes", "classic.gtkrc", NULL);
    if (A.night) files[k++] = g_build_filename(A.datadir, "themes", "night.gtkrc", NULL);
    gtk_rc_set_default_files(files);
    gtk_rc_reparse_all_for_settings(gtk_settings_get_default(), TRUE);
    gtk_rc_reset_styles(gtk_settings_get_default());
    g_strfreev(files);
}

/* ------------------------------------------------------------------ display levels */

static void frame_levels(const Frame *f, double *lo, double *hi) {
    switch (A.preset) {
    case PRESET_FAINT:  *lo = f->bg - 1 * f->sigma; *hi = f->bg + 4 * f->sigma; break;
    case PRESET_BRIGHT: *lo = f->p005; *hi = f->p9995; break;
    case PRESET_MINMAX: *lo = f->min; *hi = f->max; break;
    case PRESET_MANUAL: *lo = A.man_lo; *hi = A.man_hi; break;
    default:            *lo = f->bg - 2 * f->sigma; *hi = f->bg + 12 * f->sigma; break;
    }
    if (!(*hi > *lo)) *hi = *lo + 1;
}

static void sync_level_widgets(void) {
    Frame *f = cur_frame();
    A.updating = 1;
    gtk_combo_box_set_active(GTK_COMBO_BOX(A.preset_combo), A.preset);
    gtk_combo_box_set_active(GTK_COMBO_BOX(A.xf_combo), A.xf);
    if (f) {
        double lo, hi; frame_levels(f, &lo, &hi);
        double r = fmax(fabs(f->min), fabs(f->max)) * 2 + 10;
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(A.lo_spin), -r, r);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(A.hi_spin), -r, r);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(A.lo_spin), lo);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(A.hi_spin), hi);
    }
    A.updating = 0;
}

/* ------------------------------------------------------------------ coordinates */

static void canvas_size(int *w, int *h) {
    *w = A.canvas->allocation.width; *h = A.canvas->allocation.height;
}

/* Image coordinates (0-based, pixel centres at integers) of a canvas point, and back.
 * Without flipping, row 0 is at the bottom, as in DS9 and the FITS convention. */
static void scr2img(double sx, double sy, double *ix, double *iy) {
    int w, h; canvas_size(&w, &h);
    *ix = A.cx + (sx - w / 2.0) / A.zoom * (A.flipx ? -1 : 1);
    *iy = A.cy + (sy - h / 2.0) / A.zoom * (A.flipy ? 1 : -1);
}

static void img2scr(double ix, double iy, double *sx, double *sy) {
    int w, h; canvas_size(&w, &h);
    *sx = w / 2.0 + (ix - A.cx) * A.zoom * (A.flipx ? -1 : 1);
    *sy = h / 2.0 + (iy - A.cy) * A.zoom * (A.flipy ? 1 : -1);
}

static void view_fit(void) {
    Frame *f = cur_frame();
    int w, h; canvas_size(&w, &h);
    if (!f || w < 2 || h < 2) return;
    A.zoom = fmin((double)w / f->w, (double)h / f->h) * 0.98;
    A.cx = (f->w - 1) / 2.0; A.cy = (f->h - 1) / 2.0;
    A.fitted = 1;
    rerender();
}

static void zoom_at(double factor, double sx, double sy) {
    if (!cur_frame()) return;
    double ix, iy; scr2img(sx, sy, &ix, &iy);
    double z = fmin(fmax(A.zoom * factor, 0.02), 64);
    A.zoom = z;
    /* keep the image point under the cursor */
    double nx, ny; img2scr(ix, iy, &nx, &ny);
    A.cx += (nx - sx) / A.zoom * (A.flipx ? -1 : 1);
    A.cy += (ny - sy) / A.zoom * (A.flipy ? 1 : -1);
    A.fitted = 0;
    rerender();
}

/* ------------------------------------------------------------------ rendering */

static inline double transfer(double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    switch (A.xf) {
    case XF_SQRT:  return sqrt(t);
    case XF_LOG:   return log10(1 + 1000 * t) / 3.0004340774793;
    case XF_ASINH: return asinh(10 * t) / 2.99822295029797;
    default:       return t;
    }
}

static void render_image(int w, int h) {
    Frame *f = cur_frame();
    if (A.surf && (A.surf_w != w || A.surf_h != h)) { cairo_surface_destroy(A.surf); A.surf = NULL; }
    if (!A.surf) { A.surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h); A.surf_w = w; A.surf_h = h; }
    cairo_surface_flush(A.surf);
    unsigned char *buf = cairo_image_surface_get_data(A.surf);
    int stride = cairo_image_surface_get_stride(A.surf);
    guint32 tablebg = A.night ? 0x080000 : 0x404040;
    if (!f || !frame_ready(f)) {
        for (int y = 0; y < h; y++) { guint32 *row = (guint32 *)(buf + (size_t)y * stride); for (int x = 0; x < w; x++) row[x] = tablebg; }
        cairo_surface_mark_dirty(A.surf);
        return;
    }
    double lo, hi; frame_levels(f, &lo, &hi);
    double inv = 1.0 / (hi - lo);
    /* 4096-step lookup table of the transfer function */
    static unsigned char lut[4097]; static int lut_xf = -1;
    if (lut_xf != A.xf) { for (int i = 0; i <= 4096; i++) lut[i] = (unsigned char)lround(255 * transfer(i / 4096.0)); lut_xf = A.xf; }
    int block = A.zoom < 1 ? (int)floor(1 / A.zoom) : 1;
    if (block > 16) block = 16;
    const float *d = f->im.data;
    for (int sy = 0; sy < h; sy++) {
        guint32 *row = (guint32 *)(buf + (size_t)sy * stride);
        double ix0, iy; scr2img(0, sy, &ix0, &iy);
        double stepx = (A.flipx ? -1 : 1) / A.zoom;
        int py = (int)floor(iy + 0.5);
        for (int sx = 0; sx < w; sx++) {
            int px = (int)floor(ix0 + sx * stepx + 0.5);
            if (px < 0 || py < 0 || px >= f->w || py >= f->h) { row[sx] = tablebg; continue; }
            double v;
            if (block == 1) v = d[(size_t)py * f->w + px];
            else {
                /* zoomed out: average the block, so faint stars do not vanish between samples */
                double s = 0; int n = 0;
                int x0 = px - block / 2, y0 = py - block / 2;
                for (int yy = y0; yy < y0 + block; yy++) {
                    if (yy < 0 || yy >= f->h) continue;
                    const float *r = d + (size_t)yy * f->w;
                    for (int xx = x0; xx < x0 + block; xx++) if (xx >= 0 && xx < f->w && isfinite(r[xx])) { s += r[xx]; n++; }
                }
                v = n ? s / n : NAN;
            }
            if (!isfinite(v)) { row[sx] = A.night ? 0x200000 : 0x203040; continue; }
            double t = (v - lo) * inv;
            int k = t <= 0 ? 0 : t >= 1 ? 4096 : (int)(t * 4096);
            guint32 g = lut[k];
            row[sx] = A.night ? (g << 16) : (g << 16) | (g << 8) | g;
        }
    }
    cairo_surface_mark_dirty(A.surf);
}

static void draw_north_east(cairo_t *cr, const Frame *f, int w, int h) {
    if (!f->wcs.valid) return;
    /* screen directions of north and east at the centre of the view */
    double ra, dec, x1, y1, x2, y2, sx0, sy0, sx1, sy1, sx2, sy2;
    wcs_pix2sky(&f->wcs, A.cx, A.cy, &ra, &dec);
    double step = 30.0 / 3600;
    if (!wcs_sky2pix(&f->wcs, ra, dec + (dec < 89 ? step : -step), &x1, &y1)) return;
    if (!wcs_sky2pix(&f->wcs, ra + step / fmax(cos(dec * M_PI / 180), 0.01), dec, &x2, &y2)) return;
    img2scr(A.cx, A.cy, &sx0, &sy0); img2scr(x1, y1, &sx1, &sy1); img2scr(x2, y2, &sx2, &sy2);
    double nx = sx1 - sx0, ny = sy1 - sy0, ex = sx2 - sx0, ey = sy2 - sy0;
    double ln = hypot(nx, ny), le = hypot(ex, ey);
    if (ln < 1e-9 || le < 1e-9) return;
    if (dec >= 89) { nx = -nx; ny = -ny; }
    double ox = w - 50, oy = h - 50, L = 32;
    cairo_set_line_width(cr, 1.5);
    if (A.night) cairo_set_source_rgb(cr, 0.75, 0, 0); else cairo_set_source_rgb(cr, 0.95, 0.85, 0.3);
    cairo_move_to(cr, ox, oy); cairo_line_to(cr, ox + nx / ln * L, oy + ny / ln * L);
    cairo_move_to(cr, ox, oy); cairo_line_to(cr, ox + ex / le * L * 0.7, oy + ey / le * L * 0.7);
    cairo_stroke(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11);
    cairo_move_to(cr, ox + nx / ln * (L + 9) - 4, oy + ny / ln * (L + 9) + 4); cairo_show_text(cr, "N");
    cairo_move_to(cr, ox + ex / le * (L * 0.7 + 9) - 4, oy + ey / le * (L * 0.7 + 9) + 4); cairo_show_text(cr, "E");
}

static void draw_all(cairo_t *cr, int w, int h) {
    if (A.dirty || !A.surf || A.surf_w != w || A.surf_h != h) { render_image(w, h); A.dirty = 0; }
    cairo_set_source_surface(cr, A.surf, 0, 0);
    cairo_paint(cr);
    Frame *f = cur_frame();
    if (!f) {
        cairo_set_source_rgb(cr, A.night ? 0.5 : 0.8, A.night ? 0 : 0.8, A.night ? 0 : 0.8);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 14);
        const char *msg = "Archivo → Abrir imágenes… (Ctrl+O)";
        cairo_text_extents_t te; cairo_text_extents(cr, msg, &te);
        cairo_move_to(cr, (w - te.width) / 2, h / 2.0); cairo_show_text(cr, msg);
        return;
    }
    /* detected stars */
    if (A.show_stars && f->detected) {
        cairo_set_line_width(cr, 1.0);
        for (int i = 0; i < f->nstars; i++) {
            const Star *s = &f->stars[i];
            double sx, sy; img2scr(s->x, s->y, &sx, &sy);
            double r = fmax(s->rap * A.zoom, 4);
            if (sx < -r || sy < -r || sx > w + r || sy > h + r) continue;
            if (A.night) cairo_set_source_rgb(cr, s->flags & STAR_SATURATED ? 1.0 : 0.6, 0, 0);
            else if (s->flags & STAR_SATURATED) cairo_set_source_rgb(cr, 1.0, 0.55, 0.1);
            else if (s->flags & (STAR_ELONGATED | STAR_NOFIT)) cairo_set_source_rgb(cr, 0.95, 0.9, 0.2);
            else cairo_set_source_rgb(cr, 0.25, 0.9, 0.35);
            cairo_new_path(cr);
            cairo_arc(cr, sx, sy, r, 0, 2 * M_PI);
            cairo_stroke(cr);
        }
    }
    /* selected star */
    if (f->detected && A.sel >= 0 && A.sel < f->nstars) {
        const Star *s = &f->stars[A.sel];
        double sx, sy; img2scr(s->x, s->y, &sx, &sy);
        double r = fmax(s->rap * A.zoom, 6) + 4;
        if (A.night) cairo_set_source_rgb(cr, 1, 0.1, 0.1); else cairo_set_source_rgb(cr, 0.3, 0.75, 1.0);
        cairo_set_line_width(cr, 1.5);
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, r, 0, 2 * M_PI);
        cairo_move_to(cr, sx - r - 8, sy); cairo_line_to(cr, sx - r + 3, sy);
        cairo_move_to(cr, sx + r - 3, sy); cairo_line_to(cr, sx + r + 8, sy);
        cairo_move_to(cr, sx, sy - r - 8); cairo_line_to(cr, sx, sy - r + 3);
        cairo_move_to(cr, sx, sy + r - 3); cairo_line_to(cr, sx, sy + r + 8);
        cairo_stroke(cr);
    }
    draw_north_east(cr, f, w, h);
    /* frame number while blinking or stepping */
    if (A.nfr > 1) {
        char t[64]; g_snprintf(t, sizeof t, "%d/%d", A.cur + 1, A.nfr);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 13);
        if (A.night) cairo_set_source_rgb(cr, 0.7, 0, 0); else cairo_set_source_rgb(cr, 0.95, 0.85, 0.3);
        cairo_move_to(cr, 10, 20); cairo_show_text(cr, t);
    }
}

static gboolean on_expose(GtkWidget *w, GdkEventExpose *e, gpointer d) {
    (void)e; (void)d;
    if (!A.fitted && cur_frame() && A.zoom <= 0) view_fit();
    cairo_t *cr = gdk_cairo_create(w->window);
    draw_all(cr, w->allocation.width, w->allocation.height);
    cairo_destroy(cr);
    return TRUE;
}

static void on_canvas_size(GtkWidget *w, GtkAllocation *a, gpointer d) {
    (void)w; (void)a; (void)d;
    if (A.fitted) view_fit(); else rerender();
}

/* ------------------------------------------------------------------ information lines */

static void set_info(int line, const char *text) {
    gtk_label_set_text(GTK_LABEL(A.info[line]), text);
}

static void update_frame_info(void) {
    Frame *f = cur_frame();
    if (!f) { set_info(2, ""); return; }
    char t[600], tm[48] = "sin fecha", wcs[96] = "";
    if (f->have_time) { fmt_iso(f->et.jd_mid, tm, sizeof tm, 1); g_strlcat(tm, " UTC (mitad)", sizeof tm); }
    if (f->wcs.valid) g_snprintf(wcs, sizeof wcs, "  %.2f\"/px", wcs_scale(&f->wcs));
    char det[96] = "";
    if (f->detected) g_snprintf(det, sizeof det, "  %d estrellas, FWHM %.2f px", f->nstars, f->fwhm);
    g_snprintf(t, sizeof t, "%s  %d×%d  %.2f s  %s  %s%s%s", f->name, f->w, f->h, f->et.exptime,
               f->filter[0] ? f->filter : "—", tm, wcs, det);
    set_info(2, t);
}

static gboolean measure_idle(gpointer d) {
    (void)d;
    A.measure_pending = 0;
    Frame *f = cur_frame();
    if (!f || !A.mouse_in || !f->im.data) { set_info(0, ""); set_info(1, ""); return FALSE; }
    int px = (int)floor(A.mx + 0.5), py = (int)floor(A.my + 0.5);
    char l0[300], radec[96] = "";
    if (f->wcs.valid) {
        double ra, dec; char a[32], b[32];
        wcs_pix2sky(&f->wcs, A.mx, A.my, &ra, &dec);
        fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, b, sizeof b, 1);
        g_snprintf(radec, sizeof radec, "   AR %s  Dec %s", a, b);
    }
    if (px >= 0 && py >= 0 && px < f->w && py < f->h)
        g_snprintf(l0, sizeof l0, "x %7.1f  y %7.1f   valor %.1f%s", A.mx + 1, A.my + 1, f->im.data[(size_t)py * f->w + px], radec);
    else g_snprintf(l0, sizeof l0, "x %7.1f  y %7.1f%s", A.mx + 1, A.my + 1, radec);
    set_info(0, l0);
    Star s;
    DetectParams p = A.dp; detect_params_from_header(&p, &f->im);
    if (px >= 0 && py >= 0 && px < f->w && py < f->h &&
        star_measure(&f->im, f->detected ? &f->mesh : NULL, A.mx, A.my, &p, &s) == 0 && s.snr >= 3 &&
        hypot(s.x - A.mx, s.y - A.my) < fmax(3 * s.fwhm, 8)) {
        char l1[300], arc[48] = "";
        if (f->wcs.valid) g_snprintf(arc, sizeof arc, " (%.1f\")", s.fwhm * wcs_scale(&f->wcs));
        g_snprintf(l1, sizeof l1, "centro %.2f, %.2f   FWHM %.2f px%s   fondo %.1f ± %.1f   flujo %.0f   pico %.0f   SNR %.1f%s",
                   s.x + 1, s.y + 1, s.fwhm, arc, s.bg, s.bgsig, s.flux, s.peak, s.snr,
                   s.flags & STAR_SATURATED ? "   SATURADA" : "");
        set_info(1, l1);
    } else set_info(1, "—");
    return FALSE;
}

static void schedule_measure(void) {
    if (!A.measure_pending) { A.measure_pending = 1; g_idle_add(measure_idle, NULL); }
}

/* ------------------------------------------------------------------ lists */

static void fill_header(void) {
    gtk_list_store_clear(A.hdr_store);
    Frame *f = cur_frame();
    if (!f) return;
    for (int i = 0; i < f->im.hdr.n; i++) {
        GtkTreeIter it;
        gtk_list_store_append(A.hdr_store, &it);
        gtk_list_store_set(A.hdr_store, &it, 0, f->im.hdr.card[i], -1);
    }
}

enum { SC_N, SC_X, SC_Y, SC_FLUX, SC_FWHM, SC_SNR, SC_FLAGS, SC_RA, SC_DEC, SC_NCOL };

static void fill_stars(void) {
    GtkTreeModel *m = GTK_TREE_MODEL(A.stars_store);
    g_object_ref(m);
    gtk_tree_view_set_model(GTK_TREE_VIEW(A.stars_view), NULL);
    gtk_list_store_clear(A.stars_store);
    Frame *f = cur_frame();
    if (f && f->detected) {
        for (int i = 0; i < f->nstars; i++) {
            const Star *s = &f->stars[i];
            char fl[8] = ""; int k = 0, wcs = f->wcs.valid;
            if (s->flags & STAR_SATURATED) fl[k++] = 'S';
            if (s->flags & STAR_EDGE) fl[k++] = 'B';
            if (s->flags & STAR_ELONGATED) fl[k++] = 'E';
            if (s->flags & STAR_NOFIT) fl[k++] = 'G';
            char ra[32] = "", dec[32] = "";
            if (wcs) { double a, d; wcs_pix2sky(&f->wcs, s->x, s->y, &a, &d); fmt_ra(a, ra, sizeof ra, 2); fmt_dec(d, dec, sizeof dec, 1); }
            GtkTreeIter it;
            gtk_list_store_append(A.stars_store, &it);
            gtk_list_store_set(A.stars_store, &it, SC_N, i + 1, SC_X, s->x + 1, SC_Y, s->y + 1, SC_FLUX, s->flux,
                               SC_FWHM, s->fwhm, SC_SNR, s->snr, SC_FLAGS, fl, SC_RA, ra, SC_DEC, dec, -1);
        }
    }
    gtk_tree_view_set_model(GTK_TREE_VIEW(A.stars_view), m);
    g_object_unref(m);
    gtk_tree_view_column_set_visible(gtk_tree_view_get_column(GTK_TREE_VIEW(A.stars_view), SC_RA), f && f->wcs.valid);
    gtk_tree_view_column_set_visible(gtk_tree_view_get_column(GTK_TREE_VIEW(A.stars_view), SC_DEC), f && f->wcs.valid);
}

enum { FC_N, FC_NAME, FC_TIME, FC_EXP, FC_FILTER, FC_STARS, FC_FWHM, FC_NCOL };

static void series_row(int i, GtkTreeIter *it) {
    Frame *f = A.fr[i];
    char tm[32] = "—", ex[24], ns[24] = "—", fw[24] = "—";
    if (f->have_time) { char iso[48]; fmt_iso(f->et.jd_mid, iso, sizeof iso, 1); g_strlcpy(tm, iso + 11, sizeof tm); }
    g_snprintf(ex, sizeof ex, "%g", f->et.exptime);
    if (f->detected) { g_snprintf(ns, sizeof ns, "%d", f->nstars); g_snprintf(fw, sizeof fw, "%.2f", f->fwhm); }
    gtk_list_store_set(A.series_store, it, FC_N, i + 1, FC_NAME, f->name, FC_TIME, tm, FC_EXP, ex,
                       FC_FILTER, f->filter[0] ? f->filter : "—", FC_STARS, ns, FC_FWHM, fw, -1);
}

static void fill_series(void) {
    A.updating = 1;
    gtk_list_store_clear(A.series_store);
    for (int i = 0; i < A.nfr; i++) { GtkTreeIter it; gtk_list_store_append(A.series_store, &it); series_row(i, &it); }
    A.updating = 0;
}

static void update_series_row(int i) {
    GtkTreeIter it;
    if (gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(A.series_store), &it, NULL, i)) series_row(i, &it);
}

static void select_series_row(int i) {
    A.updating = 1;
    GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.series_view)), p);
    gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(A.series_view), p, NULL, FALSE, 0, 0);
    gtk_tree_path_free(p);
    A.updating = 0;
}

static void update_sensitivity(void) {
    Frame *f = cur_frame();
    const char *needs_frame[] = { "Close", "CloseAll", "Detect", "DetectAll", "ExportCsv", "ExportPng", "Prev", "Next",
                                  "Blink", "ZoomIn", "ZoomOut", "Fit", "Zoom1", "Auto", NULL };
    for (int i = 0; needs_frame[i]; i++)
        gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, needs_frame[i]), f != NULL);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "ExportCsv"), f && f->detected);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Blink"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Prev"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Next"), A.nfr > 1);
}

/* Shows frame i. The view (centre and zoom) is kept, so the series can be compared. */
static void show_frame(int i) {
    if (i < 0 || i >= A.nfr) return;
    int first = A.cur < 0 || !cur_frame();
    Frame *old = cur_frame();
    A.cur = i;
    Frame *f = cur_frame();
    if (!frame_ready(f)) return;
    if (first || !old || old->w != f->w || old->h != f->h) { A.zoom = 0; A.fitted = 1; view_fit(); }
    A.sel = -1;
    if (A.preset == PRESET_MANUAL && first) A.preset = PRESET_AUTO;
    sync_level_widgets();
    fill_header();
    fill_stars();
    update_frame_info();
    select_series_row(i);
    update_sensitivity();
    gtk_window_set_title(GTK_WINDOW(A.win), f->name);
    rerender();
    if (A.mouse_in) schedule_measure();
}

/* ------------------------------------------------------------------ opening files */

static int cmp_frames(const void *a, const void *b) {
    const Frame *x = *(Frame *const *)a, *y = *(Frame *const *)b;
    if (x->have_time && y->have_time && x->et.jd_mid != y->et.jd_mid) return x->et.jd_mid < y->et.jd_mid ? -1 : 1;
    if (x->have_time != y->have_time) return x->have_time ? -1 : 1;
    return strcmp(x->name, y->name);
}

static void open_files(char **paths, int n) {
    GString *errs = g_string_new(NULL);
    Frame *keep = cur_frame();
    int added = 0;
    for (int i = 0; i < n; i++) {
        int dup = 0;
        for (int k = 0; k < A.nfr; k++) if (!strcmp(A.fr[k]->path, paths[i])) dup = 1;
        if (dup) continue;
        char err[512], warn[512];
        say("Leyendo %s…", paths[i]);
        while (gtk_events_pending()) gtk_main_iteration();
        Frame *f = frame_open(paths[i], A.start_is_mid, err, sizeof err, warn, sizeof warn);
        if (!f) { g_string_append_printf(errs, "%s: %s\n", paths[i], err); continue; }
        if (warn[0]) g_string_append_printf(errs, "%s: aviso: %s\n", paths[i], warn);
        A.fr = g_renew(Frame *, A.fr, A.nfr + 1);
        A.fr[A.nfr++] = f;
        f->last_use = ++A.tick;
        added++;
        frame_ready(f);       /* applies the memory budget */
    }
    if (added) {
        qsort(A.fr, (size_t)A.nfr, sizeof(Frame *), cmp_frames);
        fill_series();
        int idx = 0;
        for (int k = 0; k < A.nfr; k++) if (A.fr[k] == keep) idx = k;
        A.cur = -1;
        show_frame(keep ? idx : 0);
        say("%d imagen%s en la serie", A.nfr, A.nfr == 1 ? "" : "es");
    } else say(" ");
    if (errs->len) error_box(added ? "Algunas imágenes tienen problemas" : "No se pudo abrir", errs->str);
    g_string_free(errs, TRUE);
    update_sensitivity();
}

static void act_open(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    GtkWidget *dlg = gtk_file_chooser_dialog_new("Abrir imágenes FITS", GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dlg), TRUE);
    if (A.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), A.lastdir);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "Imágenes FITS");
    const char *pats[] = { "*.fits", "*.fit", "*.fts", "*.FITS", "*.FIT", "*.FTS", "*.fits.gz", NULL };
    for (int i = 0; pats[i]; i++) gtk_file_filter_add_pattern(ff, pats[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), ff);
    GtkFileFilter *all = gtk_file_filter_new(); gtk_file_filter_set_name(all, "Todos los archivos"); gtk_file_filter_add_pattern(all, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), all);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dlg));
        int n = (int)g_slist_length(l), k = 0;
        char **v = g_new0(char *, n + 1);
        for (GSList *p = l; p; p = p->next) v[k++] = p->data;
        char *dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(dlg));
        if (dir) { g_strlcpy(A.lastdir, dir, sizeof A.lastdir); g_free(dir); }
        gtk_widget_destroy(dlg);
        open_files(v, n);
        g_strfreev(v);
        g_slist_free(l);
        save_settings();
        return;
    }
    gtk_widget_destroy(dlg);
}

static void close_frame(int i) {
    if (i < 0 || i >= A.nfr) return;
    frame_free(A.fr[i]);
    memmove(A.fr + i, A.fr + i + 1, (size_t)(A.nfr - i - 1) * sizeof(Frame *));
    A.nfr--;
    fill_series();
    if (A.nfr == 0) {
        A.cur = -1; A.sel = -1;
        fill_header(); fill_stars(); update_frame_info();
        set_info(0, ""); set_info(1, "");
        gtk_window_set_title(GTK_WINDOW(A.win), "Astrographia");
        update_sensitivity();
        rerender();
        return;
    }
    A.cur = -1;
    show_frame(i < A.nfr ? i : A.nfr - 1);
}

static void act_close(GtkAction *a, gpointer d) { (void)a; (void)d; close_frame(A.cur); }
static void act_close_all(GtkAction *a, gpointer d) { (void)a; (void)d; while (A.nfr) close_frame(A.nfr - 1); }

/* ------------------------------------------------------------------ detection */

static void detect_one(int i) {
    Frame *f = A.fr[i];
    if (!frame_ready(f)) return;
    if (frame_detect(f, &A.dp)) { say("Sin memoria para detectar en %s", f->name); return; }
    update_series_row(i);
}

static void act_detect(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || A.busy) return;
    say("Detectando estrellas en %s…", f->name);
    GdkCursor *wc = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(A.win->window, wc);
    while (gtk_events_pending()) gtk_main_iteration();
    gint64 t0 = g_get_monotonic_time();
    detect_one(A.cur);
    gdk_window_set_cursor(A.win->window, NULL);
    gdk_cursor_unref(wc);
    A.show_stars = 1;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Stars")), TRUE);
    A.sel = -1;
    fill_stars(); update_frame_info(); update_sensitivity(); redraw();
    say("%s: %d estrellas, FWHM mediana %.2f px (%.1f s)", f->name, f->nstars, f->fwhm, (g_get_monotonic_time() - t0) / 1e6);
}

static void act_detect_all(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.nfr || A.busy) return;
    A.busy = 1; A.cancel = 0;
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        say("Detectando %d de %d: %s…   (Esc para cancelar)", i + 1, A.nfr, A.fr[i]->name);
        while (gtk_events_pending()) gtk_main_iteration();
        detect_one(i);
        if (i == A.cur) { fill_stars(); update_frame_info(); redraw(); }
    }
    A.busy = 0;
    A.show_stars = 1;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Stars")), TRUE);
    frame_ready(cur_frame());
    fill_stars(); update_frame_info(); update_sensitivity(); rerender();
    say(A.cancel ? "Detección cancelada" : "Detección terminada en las %d imágenes", A.nfr);
}

static void act_export_csv(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || !f->detected) return;
    GtkWidget *dlg = gtk_file_chooser_dialog_new("Exportar estrellas (CSV)", GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
    char *base = g_strdup(f->name); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
    char *name = g_strdup_printf("%s-estrellas.csv", base);
    char *dir = g_path_get_dirname(f->path);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), dir);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), name);
    g_free(base); g_free(name); g_free(dir);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (frame_write_csv(f, p)) error_box("No se pudo guardar", p); else say("Guardado %s", p);
        g_free(p);
    }
    gtk_widget_destroy(dlg);
}

static void act_export_png(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f) return;
    GtkWidget *dlg = gtk_file_chooser_dialog_new("Exportar la vista (PNG)", GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
    char *base = g_strdup(f->name); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
    char *name = g_strdup_printf("%s.png", base);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), name);
    g_free(base); g_free(name);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        int w, h; canvas_size(&w, &h);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
        cairo_t *cr = cairo_create(s);
        draw_all(cr, w, h);
        cairo_destroy(cr);
        if (cairo_surface_write_to_png(s, p) != CAIRO_STATUS_SUCCESS) error_box("No se pudo guardar", p); else say("Guardado %s", p);
        cairo_surface_destroy(s);
        g_free(p);
    }
    gtk_widget_destroy(dlg);
}

/* ------------------------------------------------------------------ series navigation and blink */

static void step_frame(int dir) {
    if (A.nfr < 2) return;
    show_frame((A.cur + dir + A.nfr) % A.nfr);
}

static gboolean blink_tick(gpointer d) { (void)d; step_frame(1); return TRUE; }

static void blink_stop(void) {
    if (A.blink_id) { g_source_remove(A.blink_id); A.blink_id = 0; }
}

static void on_blink(GtkToggleAction *t, gpointer d) {
    (void)d;
    blink_stop();
    if (gtk_toggle_action_get_active(t) && A.nfr > 1) {
        A.blink_id = g_timeout_add((guint)A.blink_ms, blink_tick, NULL);
        say("Blink: %d imágenes cada %.2f s (B o Esc para parar)", A.nfr, A.blink_ms / 1000.0);
    }
}

static void stop_blink_action(void) {
    GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Blink"));
    if (gtk_toggle_action_get_active(t)) gtk_toggle_action_set_active(t, FALSE);
}

static void act_prev(GtkAction *a, gpointer d) { (void)a; (void)d; step_frame(-1); }
static void act_next(GtkAction *a, gpointer d) { (void)a; (void)d; step_frame(1); }

/* ------------------------------------------------------------------ view actions */

static void act_zoom_in(GtkAction *a, gpointer d) { (void)a; (void)d; int w, h; canvas_size(&w, &h); zoom_at(1.5, w / 2.0, h / 2.0); }
static void act_zoom_out(GtkAction *a, gpointer d) { (void)a; (void)d; int w, h; canvas_size(&w, &h); zoom_at(1 / 1.5, w / 2.0, h / 2.0); }
static void act_fit(GtkAction *a, gpointer d) { (void)a; (void)d; view_fit(); }
static void act_zoom1(GtkAction *a, gpointer d) { (void)a; (void)d; int w, h; canvas_size(&w, &h); zoom_at(1 / A.zoom, w / 2.0, h / 2.0); }
static void act_auto(GtkAction *a, gpointer d) { (void)a; (void)d; A.preset = PRESET_AUTO; sync_level_widgets(); rerender(); }

static void on_stars_toggle(GtkToggleAction *t, gpointer d) { (void)d; A.show_stars = gtk_toggle_action_get_active(t); redraw(); }
static void on_flipx(GtkToggleAction *t, gpointer d) { (void)d; A.flipx = gtk_toggle_action_get_active(t); rerender(); save_settings(); }
static void on_flipy(GtkToggleAction *t, gpointer d) { (void)d; A.flipy = gtk_toggle_action_get_active(t); rerender(); save_settings(); }

static void on_night(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.night = gtk_toggle_action_get_active(t);
    apply_theme();
    rerender();
}

static void on_full(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.fullscreen = gtk_toggle_action_get_active(t);
    if (A.fullscreen) {
        gtk_widget_hide(A.menubar); gtk_widget_hide(A.toolbar); gtk_widget_hide(A.left); gtk_widget_hide(A.right);
        gtk_window_fullscreen(GTK_WINDOW(A.win));
    } else {
        gtk_widget_show(A.menubar); gtk_widget_show(A.toolbar); gtk_widget_show(A.left); gtk_widget_show(A.right);
        gtk_window_unfullscreen(GTK_WINDOW(A.win));
    }
}

static void on_theme_radio(GtkRadioAction *a, GtkRadioAction *cur, gpointer d) {
    (void)a; (void)d;
    A.theme = gtk_radio_action_get_current_value(cur);
    apply_theme();
    save_settings();
}

/* ------------------------------------------------------------------ levels widgets */

static void on_preset(GtkComboBox *c, gpointer d) {
    (void)d;
    if (A.updating) return;
    int p = gtk_combo_box_get_active(c);
    if (p == PRESET_MANUAL) {
        A.man_lo = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.lo_spin));
        A.man_hi = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.hi_spin));
    }
    A.preset = p;
    sync_level_widgets();
    rerender();
    save_settings();
}

static void on_xf(GtkComboBox *c, gpointer d) {
    (void)d;
    if (A.updating) return;
    A.xf = gtk_combo_box_get_active(c);
    rerender();
    save_settings();
}

static void on_levels_spin(GtkSpinButton *s, gpointer d) {
    (void)s; (void)d;
    if (A.updating) return;
    A.man_lo = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.lo_spin));
    A.man_hi = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.hi_spin));
    A.preset = PRESET_MANUAL;
    A.updating = 1;
    gtk_combo_box_set_active(GTK_COMBO_BOX(A.preset_combo), PRESET_MANUAL);
    A.updating = 0;
    rerender();
}

/* ------------------------------------------------------------------ mouse */

static int nearest_star(const Frame *f, double ix, double iy, double maxd) {
    int best = -1;
    double bd = maxd;
    for (int i = 0; i < f->nstars; i++) {
        double d = hypot(f->stars[i].x - ix, f->stars[i].y - iy);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void select_star(int i, int scroll_list) {
    A.sel = i;
    redraw();
    if (!scroll_list || i < 0) return;
    /* the list may be sorted by another column: find the row by its number */
    GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(A.stars_view));
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(m, &it);
    while (ok) {
        int n; gtk_tree_model_get(m, &it, SC_N, &n, -1);
        if (n == i + 1) {
            GtkTreePath *p = gtk_tree_model_get_path(m, &it);
            A.updating = 1;
            gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.stars_view)), p);
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(A.stars_view), p, NULL, TRUE, 0.5, 0);
            A.updating = 0;
            gtk_tree_path_free(p);
            break;
        }
        ok = gtk_tree_model_iter_next(m, &it);
    }
}

static gboolean on_button_press(GtkWidget *w, GdkEventButton *e, gpointer d) {
    (void)w; (void)d;
    gtk_widget_grab_focus(A.canvas);
    if (e->type != GDK_BUTTON_PRESS) return FALSE;
    if (e->button == 1 || e->button == 2) {
        A.dragging = 1; A.dragged = 0;
        A.drag_x = e->x; A.drag_y = e->y; A.drag_cx = A.cx; A.drag_cy = A.cy;
        return TRUE;
    }
    return FALSE;
}

static gboolean on_button_release(GtkWidget *w, GdkEventButton *e, gpointer d) {
    (void)w; (void)d;
    if (!A.dragging) return FALSE;
    A.dragging = 0;
    if (A.dragged) { rerender(); return TRUE; }
    Frame *f = cur_frame();
    if (e->button == 1 && f && f->detected) {
        double ix, iy; scr2img(e->x, e->y, &ix, &iy);
        int i = nearest_star(f, ix, iy, fmax(12 / A.zoom, 4));
        select_star(i, 1);
    }
    return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer d) {
    (void)w; (void)d;
    A.mouse_in = 1;
    if (A.dragging) {
        double dx = e->x - A.drag_x, dy = e->y - A.drag_y;
        if (fabs(dx) + fabs(dy) > 3) A.dragged = 1;
        if (A.dragged) {
            A.cx = A.drag_cx - dx / A.zoom * (A.flipx ? -1 : 1);
            A.cy = A.drag_cy - dy / A.zoom * (A.flipy ? 1 : -1);
            A.fitted = 0;
            rerender();
        }
    }
    scr2img(e->x, e->y, &A.mx, &A.my);
    schedule_measure();
    return TRUE;
}

static gboolean on_leave(GtkWidget *w, GdkEventCrossing *e, gpointer d) {
    (void)w; (void)e; (void)d;
    A.mouse_in = 0;
    schedule_measure();
    return FALSE;
}

static gboolean on_scroll(GtkWidget *w, GdkEventScroll *e, gpointer d) {
    (void)w; (void)d;
    if (e->direction == GDK_SCROLL_UP) zoom_at(1.25, e->x, e->y);
    else if (e->direction == GDK_SCROLL_DOWN) zoom_at(1 / 1.25, e->x, e->y);
    return TRUE;
}

/* ------------------------------------------------------------------ list callbacks */

static void on_series_sel(GtkTreeSelection *s, gpointer d) {
    (void)d;
    if (A.updating) return;
    GtkTreeModel *m; GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(s, &m, &it)) return;
    int n; gtk_tree_model_get(m, &it, FC_N, &n, -1);
    if (n - 1 != A.cur) show_frame(n - 1);
}

static void on_star_sel(GtkTreeSelection *s, gpointer d) {
    (void)d;
    if (A.updating) return;
    GtkTreeModel *m; GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(s, &m, &it)) return;
    int n; gtk_tree_model_get(m, &it, SC_N, &n, -1);
    Frame *f = cur_frame();
    if (!f || n < 1 || n > f->nstars) return;
    A.sel = n - 1;
    /* bring the star into view if it is outside */
    double sx, sy; img2scr(f->stars[A.sel].x, f->stars[A.sel].y, &sx, &sy);
    int w, h; canvas_size(&w, &h);
    if (sx < 20 || sy < 20 || sx > w - 20 || sy > h - 20) { A.cx = f->stars[A.sel].x; A.cy = f->stars[A.sel].y; A.fitted = 0; rerender(); }
    else redraw();
}

/* ------------------------------------------------------------------ keys */

static gboolean typing(void) {
    GtkWidget *fw = gtk_window_get_focus(GTK_WINDOW(A.win));
    return fw && (GTK_IS_ENTRY(fw) || GTK_IS_TEXT_VIEW(fw));
}

static void activate(const char *name) { gtk_action_activate(gtk_action_group_get_action(A.actions, name)); }

static void toggle(const char *name) {
    GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, name));
    gtk_toggle_action_set_active(t, !gtk_toggle_action_get_active(t));
}

static void pan(double dx, double dy) {
    int w, h; canvas_size(&w, &h);
    double step = fmin(w, h) * 0.15 / A.zoom;
    A.cx += dx * step * (A.flipx ? -1 : 1);
    A.cy += dy * step * (A.flipy ? -1 : 1);
    A.fitted = 0;
    rerender();
}

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer d) {
    (void)w; (void)d;
    if (e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) return FALSE;   /* accelerators */
    if (e->keyval == GDK_Escape) {
        if (A.busy) { A.cancel = 1; return TRUE; }
        if (A.blink_id) { stop_blink_action(); return TRUE; }
        if (A.fullscreen) { toggle("Full"); return TRUE; }
        return FALSE;
    }
    if (typing()) return FALSE;
    GtkWidget *fw = gtk_window_get_focus(GTK_WINDOW(A.win));
    int in_list = fw && GTK_IS_TREE_VIEW(fw);
    switch (e->keyval) {
    case GDK_plus: case GDK_KP_Add: case GDK_equal: activate("ZoomIn"); return TRUE;
    case GDK_minus: case GDK_KP_Subtract: activate("ZoomOut"); return TRUE;
    case GDK_0: case GDK_KP_0: activate("Fit"); return TRUE;
    case GDK_1: case GDK_KP_1: activate("Zoom1"); return TRUE;
    case GDK_d: case GDK_D: activate("Detect"); return TRUE;
    case GDK_s: case GDK_S: toggle("Stars"); return TRUE;
    case GDK_h: case GDK_H: activate("Auto"); return TRUE;
    case GDK_b: case GDK_B: toggle("Blink"); return TRUE;
    case GDK_x: case GDK_X: toggle("FlipX"); return TRUE;
    case GDK_y: case GDK_Y: toggle("FlipY"); return TRUE;
    case GDK_v: case GDK_V: toggle("Night"); return TRUE;
    case GDK_p: case GDK_P: toggle("Full"); return TRUE;
    case GDK_space: case GDK_Page_Down: if (in_list && e->keyval == GDK_space) return FALSE; step_frame(1); return TRUE;
    case GDK_BackSpace: case GDK_Page_Up: step_frame(-1); return TRUE;
    }
    if (in_list) return FALSE;    /* arrows move in the lists */
    switch (e->keyval) {
    case GDK_Left: pan(-1, 0); return TRUE;
    case GDK_Right: pan(1, 0); return TRUE;
    case GDK_Up: pan(0, 1); return TRUE;
    case GDK_Down: pan(0, -1); return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ dialogs */

static void act_keys(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    static const char *K[][2] = {
        { "Ctrl+O", "Abrir imágenes FITS" }, { "Ctrl+W", "Cerrar la imagen" },
        { "Espacio, AvPág", "Imagen siguiente de la serie" }, { "Retroceso, RePág", "Imagen anterior" },
        { "B", "Blink: recorrer la serie (B o Esc para parar)" },
        { "D", "Detectar y medir las estrellas" }, { "Ctrl+D", "Detectar en toda la serie (Esc cancela)" },
        { "S", "Mostrar u ocultar las estrellas detectadas" }, { "Clic", "Elegir la estrella más cercana" },
        { "+ / −, rueda", "Acercar / alejar" }, { "0", "Imagen completa" }, { "1", "Escala 1:1" },
        { "Flechas, arrastrar", "Mover la imagen" },
        { "H", "Niveles automáticos" }, { "X", "Espejo este-oeste" }, { "Y", "Invertir arriba-abajo (fila 1 arriba)" },
        { "V, F12", "Visión nocturna" }, { "P, F11", "Pantalla completa (Esc para salir)" },
        { "Ctrl+E", "Exportar las estrellas a CSV" }, { "F1", "Esta lista" },
    };
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Teclas", GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    int n = (int)(sizeof K / sizeof K[0]);
    GtkWidget *t = gtk_table_new((guint)n, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 16); gtk_table_set_row_spacings(GTK_TABLE(t), 3);
    gtk_container_set_border_width(GTK_CONTAINER(t), 12);
    for (int i = 0; i < n; i++) {
        GtkWidget *k = gtk_label_new(NULL);
        char *mk = g_markup_printf_escaped("<b>%s</b>", K[i][0]);
        gtk_label_set_markup(GTK_LABEL(k), mk); g_free(mk);
        gtk_misc_set_alignment(GTK_MISC(k), 1, 0.5);
        GtkWidget *v = gtk_label_new(K[i][1]); gtk_misc_set_alignment(GTK_MISC(v), 0, 0.5);
        gtk_table_attach(GTK_TABLE(t), k, 0, 1, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
        gtk_table_attach(GTK_TABLE(t), v, 1, 2, (guint)i, (guint)i + 1, GTK_FILL, 0, 0, 0);
    }
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

static void act_about(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    const char *authors[] = { "Sculptor Astro Soft", NULL };
    gtk_show_about_dialog(GTK_WINDOW(A.win), "program-name", "Astrographia", "version", AG_VERSION,
        "comments", "Astrometría de imágenes CCD y órbitas de asteroides y cometas.\n"
                    "Parte de la familia de escritorio de Sculptor Astro Soft,\njunto con Uranographia y Photometria.",
        "copyright", "© 2026 Sculptor Astro Soft",
        "license", "Astrographia es software libre: se puede redistribuir y modificar bajo los términos de la "
                   "Licencia Pública General de GNU, versión 3 o (a su elección) cualquier versión posterior.\n\n"
                   "Se distribuye con la esperanza de que sea útil, pero SIN NINGUNA GARANTÍA.",
        "wrap-license", TRUE, "authors", authors,
        "website", "https://github.com/sculptor-astro-soft/astrographia", NULL);
}

static GtkWidget *spin(double lo, double hi, double step, int digits, double val) {
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), (guint)digits);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    return s;
}

static void table_row(GtkWidget *t, int r, const char *label, GtkWidget *w, const char *unit) {
    GtkWidget *l = gtk_label_new(label); gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), w, 1, 2, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0);
    if (unit) { GtkWidget *u = gtk_label_new(unit); gtk_misc_set_alignment(GTK_MISC(u), 0, 0.5);
        gtk_table_attach(GTK_TABLE(t), u, 2, 3, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0); }
}

static void act_prefs(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Preferencias", GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    GtkWidget *nb = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), nb, TRUE, TRUE, 0);

    GtkWidget *t = gtk_table_new(8, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8); gtk_table_set_row_spacings(GTK_TABLE(t), 4);
    GtkWidget *kappa = spin(1, 50, 0.5, 1, A.dp.kappa), *minpix = spin(1, 200, 1, 0, A.dp.minpix);
    GtkWidget *mesh = spin(16, 512, 8, 0, A.dp.mesh), *edge = spin(0, 100, 1, 0, A.dp.edge);
    GtkWidget *maxs = spin(10, 100000, 100, 0, A.dp.maxstars), *gain = spin(0.01, 100, 0.05, 2, A.dp.gain);
    GtkWidget *method = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(method), "Momentos (rápido)");
    gtk_combo_box_append_text(GTK_COMBO_BOX(method), "Ajuste gaussiano (preciso)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(method), A.dp.method);
    table_row(t, 0, "Umbral de detección", kappa, "σ del fondo (imagen suavizada)");
    table_row(t, 1, "Píxeles mínimos", minpix, NULL);
    table_row(t, 2, "Celda del fondo", mesh, "px");
    table_row(t, 3, "Ignorar el borde", edge, "px");
    table_row(t, 4, "Máximo de estrellas", maxs, NULL);
    table_row(t, 5, "Centroide", method, NULL);
    table_row(t, 6, "Ganancia", gain, "e⁻/ADU, si la cabecera no trae EGAIN o GAIN");
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), t, gtk_label_new("Detección"));

    GtkWidget *t2 = gtk_table_new(4, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t2), 10);
    gtk_table_set_col_spacings(GTK_TABLE(t2), 8); gtk_table_set_row_spacings(GTK_TABLE(t2), 4);
    GtkWidget *datemode = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(datemode), "el comienzo de la exposición");
    gtk_combo_box_append_text(GTK_COMBO_BOX(datemode), "la mitad de la exposición");
    gtk_combo_box_set_active(GTK_COMBO_BOX(datemode), A.start_is_mid);
    GtkWidget *blink = spin(50, 10000, 50, 0, A.blink_ms), *mem = spin(64, 65536, 64, 0, A.mem_mb);
    table_row(t2, 0, "DATE-OBS indica", datemode, NULL);
    table_row(t2, 1, "Intervalo del blink", blink, "ms");
    table_row(t2, 2, "Memoria para imágenes", mem, "MB (las demás se releen del disco)");
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), t2, gtk_label_new("Serie"));

    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        A.dp.kappa = gtk_spin_button_get_value(GTK_SPIN_BUTTON(kappa));
        A.dp.minpix = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(minpix));
        A.dp.mesh = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(mesh));
        A.dp.edge = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(edge));
        A.dp.maxstars = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(maxs));
        A.dp.gain = gtk_spin_button_get_value(GTK_SPIN_BUTTON(gain));
        A.dp.method = gtk_combo_box_get_active(GTK_COMBO_BOX(method));
        A.blink_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(blink));
        A.mem_mb = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(mem));
        int mid = gtk_combo_box_get_active(GTK_COMBO_BOX(datemode));
        if (mid != A.start_is_mid) {
            A.start_is_mid = mid;
            for (int i = 0; i < A.nfr; i++) frame_retime(A.fr[i], mid);
            fill_series(); select_series_row(A.cur); update_frame_info();
        }
        if (A.blink_id) { stop_blink_action(); }
        save_settings();
    }
    gtk_widget_destroy(dlg);
}

static void act_quit(GtkAction *a, gpointer d) { (void)a; (void)d; save_settings(); gtk_main_quit(); }

/* ------------------------------------------------------------------ icons drawn with Cairo */

static void icon_detect(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15);
    cairo_arc(cr, 12, 12, 2.6, 0, 2 * M_PI); cairo_fill(cr);
    cairo_arc(cr, 5.5, 6, 1.3, 0, 2 * M_PI); cairo_fill(cr);
    cairo_arc(cr, 18.5, 18, 1.5, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.1, 0.55, 0.2); cairo_set_line_width(cr, 1.4);
    cairo_new_path(cr); cairo_arc(cr, 12, 12, 6.5, 0, 2 * M_PI); cairo_stroke(cr);
    cairo_new_path(cr); cairo_arc(cr, 5.5, 6, 3.6, 0, 2 * M_PI); cairo_stroke(cr);
    cairo_new_path(cr); cairo_arc(cr, 18.5, 18, 3.8, 0, 2 * M_PI); cairo_stroke(cr);
}
static void icon_stars(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.1, 0.55, 0.2); cairo_set_line_width(cr, 1.4);
    double p[][2] = { { 7, 7 }, { 17, 9 }, { 10, 17 } };
    for (int i = 0; i < 3; i++) { cairo_new_path(cr); cairo_arc(cr, p[i][0], p[i][1], 3.8, 0, 2 * M_PI); cairo_stroke(cr); }
}
static void icon_blink(cairo_t *cr) {
    cairo_set_line_width(cr, 1.2);
    cairo_set_source_rgb(cr, 0.55, 0.55, 0.6); cairo_rectangle(cr, 2.5, 6.5, 13, 11); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15); cairo_rectangle(cr, 8.5, 2.5, 13, 11); cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.6, 0.6, 0.65); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_arc(cr, 12, 6, 1, 0, 2 * M_PI); cairo_fill(cr);
    cairo_arc(cr, 17, 10, 1.3, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.95, 0.5, 0.1); cairo_arc(cr, 14.5, 8, 1.1, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15);
    cairo_move_to(cr, 3, 20); cairo_line_to(cr, 21, 20); cairo_stroke(cr);
    cairo_move_to(cr, 21, 20); cairo_line_to(cr, 17.5, 17.8); cairo_line_to(cr, 17.5, 22.2); cairo_close_path(cr); cairo_fill(cr);
}
static void icon_night(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.75, 0.05, 0.05);
    cairo_arc(cr, 12, 12, 8.5, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.1, 0, 0);
    cairo_arc(cr, 15.5, 9.5, 7, 0, 2 * M_PI); cairo_fill(cr);
}
static void icon_flipx(cairo_t *cr) {
    cairo_set_line_width(cr, 1.2);
    cairo_set_source_rgb(cr, 0.15, 0.15, 0.2);
    cairo_move_to(cr, 10.5, 4); cairo_line_to(cr, 3, 18); cairo_line_to(cr, 10.5, 18); cairo_close_path(cr); cairo_fill(cr);
    cairo_move_to(cr, 13.5, 4); cairo_line_to(cr, 21, 18); cairo_line_to(cr, 13.5, 18); cairo_close_path(cr); cairo_stroke(cr);
    double dsh[2] = { 2, 1.5 }; cairo_set_dash(cr, dsh, 2, 0);
    cairo_move_to(cr, 12, 1); cairo_line_to(cr, 12, 22); cairo_stroke(cr);
}

static void make_icons(void) {
    GtkIconFactory *fac = gtk_icon_factory_new();
    struct { const char *id; void (*draw)(cairo_t *); } I[] = {
        { "ag-detect", icon_detect }, { "ag-stars", icon_stars }, { "ag-blink", icon_blink },
        { "ag-night", icon_night }, { "ag-flipx", icon_flipx } };
    for (size_t i = 0; i < sizeof I / sizeof I[0]; i++) {
        GtkIconSet *set = gtk_icon_set_new();
        int sizes[] = { 16, 24, 32 };
        for (int k = 0; k < 3; k++) {
            int sz = sizes[k];
            cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sz, sz);
            cairo_t *cr = cairo_create(s);
            cairo_scale(cr, sz / 24.0, sz / 24.0);
            I[i].draw(cr);
            cairo_destroy(cr);
            cairo_surface_flush(s);
            /* ARGB32 premultiplied → GdkPixbuf RGBA */
            GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, sz, sz);
            unsigned char *src = cairo_image_surface_get_data(s), *dst = gdk_pixbuf_get_pixels(pb);
            int ss = cairo_image_surface_get_stride(s), ds = gdk_pixbuf_get_rowstride(pb);
            for (int y = 0; y < sz; y++)
                for (int x = 0; x < sz; x++) {
                    guint32 v = *(guint32 *)(src + y * ss + x * 4);
                    unsigned a = v >> 24, r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255;
                    unsigned char *o = dst + y * ds + x * 4;
                    o[0] = (unsigned char)(a ? r * 255 / a : 0); o[1] = (unsigned char)(a ? g * 255 / a : 0);
                    o[2] = (unsigned char)(a ? b * 255 / a : 0); o[3] = (unsigned char)a;
                }
            cairo_surface_destroy(s);
            GtkIconSource *src_ = gtk_icon_source_new();
            gtk_icon_source_set_pixbuf(src_, pb);
            gtk_icon_source_set_size(src_, sz <= 16 ? GTK_ICON_SIZE_MENU : GTK_ICON_SIZE_LARGE_TOOLBAR);
            gtk_icon_source_set_size_wildcarded(src_, sz == 24);
            gtk_icon_set_add_source(set, src_);
            gtk_icon_source_free(src_);
            g_object_unref(pb);
        }
        gtk_icon_factory_add(fac, I[i].id, set);
        gtk_icon_set_unref(set);
    }
    gtk_icon_factory_add_default(fac);
    g_object_unref(fac);
}

/* ------------------------------------------------------------------ menus and toolbar */

static const GtkActionEntry ACTIONS[] = {
    { "FileMenu", NULL, "_Archivo", NULL, NULL, NULL },
    { "Open", GTK_STOCK_OPEN, "_Abrir imágenes…", "<control>O", "Abrir imágenes FITS (Ctrl+O)", G_CALLBACK(act_open) },
    { "Close", GTK_STOCK_CLOSE, "_Cerrar la imagen", "<control>W", NULL, G_CALLBACK(act_close) },
    { "CloseAll", NULL, "Cerrar _todas", "<control><shift>W", NULL, G_CALLBACK(act_close_all) },
    { "ExportCsv", GTK_STOCK_SAVE_AS, "_Exportar estrellas (CSV)…", "<control>E", NULL, G_CALLBACK(act_export_csv) },
    { "ExportPng", NULL, "Exportar la _vista (PNG)…", NULL, NULL, G_CALLBACK(act_export_png) },
    { "Quit", GTK_STOCK_QUIT, "_Salir", "<control>Q", NULL, G_CALLBACK(act_quit) },
    { "ImageMenu", NULL, "_Imagen", NULL, NULL, NULL },
    { "Detect", "ag-detect", "_Detectar estrellas", NULL, "Detectar y medir las estrellas de esta imagen (D)", G_CALLBACK(act_detect) },
    { "DetectAll", NULL, "Detectar en toda la _serie", "<control>D", "Detectar en todas las imágenes (Ctrl+D)", G_CALLBACK(act_detect_all) },
    { "Prev", GTK_STOCK_GO_BACK, "Imagen _anterior", NULL, "Imagen anterior (Retroceso)", G_CALLBACK(act_prev) },
    { "Next", GTK_STOCK_GO_FORWARD, "Imagen _siguiente", NULL, "Imagen siguiente (Espacio)", G_CALLBACK(act_next) },
    { "ViewMenu", NULL, "_Ver", NULL, NULL, NULL },
    { "ZoomIn", GTK_STOCK_ZOOM_IN, "_Acercar", "<control>plus", "Acercar (+)", G_CALLBACK(act_zoom_in) },
    { "ZoomOut", GTK_STOCK_ZOOM_OUT, "A_lejar", "<control>minus", "Alejar (−)", G_CALLBACK(act_zoom_out) },
    { "Fit", GTK_STOCK_ZOOM_FIT, "Imagen _completa", "<control>0", "Ver la imagen entera (0)", G_CALLBACK(act_fit) },
    { "Zoom1", GTK_STOCK_ZOOM_100, "Escala _1:1", "<control>1", "Un píxel de la imagen por píxel de pantalla (1)", G_CALLBACK(act_zoom1) },
    { "Auto", NULL, "_Niveles automáticos", NULL, "Niveles automáticos (H)", G_CALLBACK(act_auto) },
    { "ThemeMenu", NULL, "_Aspecto de la ventana", NULL, NULL, NULL },
    { "Prefs", GTK_STOCK_PREFERENCES, "Pre_ferencias…", NULL, NULL, G_CALLBACK(act_prefs) },
    { "HelpMenu", NULL, "Ay_uda", NULL, NULL, NULL },
    { "Keys", GTK_STOCK_HELP, "_Teclas…", "F1", "Todas las teclas", G_CALLBACK(act_keys) },
    { "About", GTK_STOCK_ABOUT, "_Acerca de…", NULL, NULL, G_CALLBACK(act_about) },
};

static const GtkToggleActionEntry TOGGLES[] = {
    { "Stars", "ag-stars", "_Mostrar las estrellas", NULL, "Mostrar u ocultar las estrellas detectadas (S)", NULL, TRUE },
    { "Blink", "ag-blink", "_Blink", NULL, "Recorrer la serie (B)", NULL, FALSE },
    { "FlipX", "ag-flipx", "_Espejo este-oeste", NULL, "Espejar la imagen (X)", NULL, FALSE },
    { "FlipY", NULL, "_Invertir arriba-abajo", NULL, "Fila 1 arriba en lugar de abajo (Y)", NULL, FALSE },
    { "Night", "ag-night", "Visión _nocturna", "F12", "Rojo sobre negro en toda la aplicación (V o F12)", NULL, FALSE },
    { "Full", GTK_STOCK_FULLSCREEN, "_Pantalla completa", "F11", "Solo la imagen (P o F11; Esc para salir)", NULL, FALSE },
};

static const GtkRadioActionEntry THEMES[] = {
    { "ThemeSystem", NULL, "Tema del _sistema", NULL, NULL, 0 },
    { "ThemeClassic", NULL, "_Clásico Unix (Motif / NeXT)", NULL, NULL, 1 },
};

static const char *UI =
    "<ui>"
    " <menubar name='Menu'>"
    "  <menu action='FileMenu'><menuitem action='Open'/><menuitem action='Close'/><menuitem action='CloseAll'/><separator/>"
    "   <menuitem action='ExportCsv'/><menuitem action='ExportPng'/><separator/><menuitem action='Quit'/></menu>"
    "  <menu action='ImageMenu'><menuitem action='Detect'/><menuitem action='DetectAll'/><menuitem action='Stars'/><separator/>"
    "   <menuitem action='Prev'/><menuitem action='Next'/><menuitem action='Blink'/></menu>"
    "  <menu action='ViewMenu'><menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='Fit'/><menuitem action='Zoom1'/><separator/>"
    "   <menuitem action='FlipX'/><menuitem action='FlipY'/><separator/><menuitem action='Auto'/><separator/>"
    "   <menuitem action='Night'/><menuitem action='Full'/>"
    "   <menu action='ThemeMenu'><menuitem action='ThemeSystem'/><menuitem action='ThemeClassic'/></menu><separator/>"
    "   <menuitem action='Prefs'/></menu>"
    "  <menu action='HelpMenu'><menuitem action='Keys'/><menuitem action='About'/></menu>"
    " </menubar>"
    " <toolbar name='Tools'>"
    "  <toolitem action='Open'/><separator/>"
    "  <toolitem action='Prev'/><toolitem action='Next'/><toolitem action='Blink'/><separator/>"
    "  <toolitem action='Detect'/><toolitem action='Stars'/><separator/>"
    "  <toolitem action='ZoomIn'/><toolitem action='ZoomOut'/><toolitem action='Fit'/><toolitem action='Zoom1'/><separator/>"
    "  <toolitem action='FlipX'/><toolitem action='Night'/><toolitem action='Full'/>"
    " </toolbar>"
    "</ui>";

/* ------------------------------------------------------------------ building the window */

static void num_cell(GtkTreeViewColumn *col, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer data) {
    (void)col;
    int c = GPOINTER_TO_INT(data);
    double v; gtk_tree_model_get(m, it, c, &v, -1);
    char b[48];
    switch (c) {
    case SC_X: case SC_Y: g_snprintf(b, sizeof b, "%.2f", v); break;
    case SC_FWHM: g_snprintf(b, sizeof b, "%.2f", v); break;
    case SC_SNR: g_snprintf(b, sizeof b, "%.1f", v); break;
    default: g_snprintf(b, sizeof b, "%.0f", v); break;
    }
    g_object_set(r, "text", b, NULL);
}

static GtkWidget *scrolled(GtkWidget *child) {
    GtkWidget *s = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(s), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(s), child);
    return s;
}

static GtkTreeViewColumn *text_col(GtkWidget *view, const char *title, int col, float xalign) {
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "xalign", xalign, "ypad", 0, NULL);
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title, r, "text", col, NULL);
    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    return c;
}

static GtkWidget *build_series(void) {
    A.series_store = gtk_list_store_new(FC_NCOL, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    A.series_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.series_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.series_view), TRUE);
    text_col(A.series_view, "#", FC_N, 1);
    GtkTreeViewColumn *c = text_col(A.series_view, "Imagen", FC_NAME, 0);
    GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
    g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
    g_list_free(cells);
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(c, 120);
    text_col(A.series_view, "UT (mitad)", FC_TIME, 0);
    text_col(A.series_view, "Exp", FC_EXP, 1);
    text_col(A.series_view, "Filtro", FC_FILTER, 0);
    text_col(A.series_view, "Estrellas", FC_STARS, 1);
    text_col(A.series_view, "FWHM", FC_FWHM, 1);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.series_view)), "changed", G_CALLBACK(on_series_sel), NULL);
    GtkWidget *frame = gtk_frame_new("Serie");
    gtk_container_add(GTK_CONTAINER(frame), scrolled(A.series_view));
    return frame;
}

static GtkWidget *build_right(void) {
    GtkWidget *box = gtk_vbox_new(FALSE, 4);

    /* levels */
    GtkWidget *lf = gtk_frame_new("Niveles");
    GtkWidget *t = gtk_table_new(3, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 4);
    gtk_table_set_col_spacings(GTK_TABLE(t), 4); gtk_table_set_row_spacings(GTK_TABLE(t), 2);
    A.preset_combo = gtk_combo_box_new_text();
    for (int i = 0; i < 5; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(A.preset_combo), PRESET_NAMES[i]);
    A.xf_combo = gtk_combo_box_new_text();
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(A.xf_combo), XF_NAMES[i]);
    A.lo_spin = spin(-1e9, 1e9, 1, 1, 0);
    A.hi_spin = spin(-1e9, 1e9, 1, 1, 1);
    gtk_table_attach(GTK_TABLE(t), A.preset_combo, 0, 1, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), A.xf_combo, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    GtkWidget *l1 = gtk_label_new("Negro"), *l2 = gtk_label_new("Blanco");
    gtk_misc_set_alignment(GTK_MISC(l1), 0, 0.5); gtk_misc_set_alignment(GTK_MISC(l2), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l1, 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), A.lo_spin, 1, 2, 1, 2, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), l2, 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), A.hi_spin, 1, 2, 2, 3, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(lf), t);
    gtk_box_pack_start(GTK_BOX(box), lf, FALSE, FALSE, 0);
    g_signal_connect(A.preset_combo, "changed", G_CALLBACK(on_preset), NULL);
    g_signal_connect(A.xf_combo, "changed", G_CALLBACK(on_xf), NULL);
    g_signal_connect(A.lo_spin, "value-changed", G_CALLBACK(on_levels_spin), NULL);
    g_signal_connect(A.hi_spin, "value-changed", G_CALLBACK(on_levels_spin), NULL);

    /* tabs: stars and header */
    GtkWidget *nb = gtk_notebook_new();
    A.stars_store = gtk_list_store_new(SC_NCOL, G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE,
                                       G_TYPE_DOUBLE, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    A.stars_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.stars_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.stars_view), TRUE);
    struct { const char *t; int c; } cols[] = { { "#", SC_N }, { "x", SC_X }, { "y", SC_Y }, { "Flujo", SC_FLUX },
                                                { "FWHM", SC_FWHM }, { "SNR", SC_SNR }, { "Marcas", SC_FLAGS }, { "AR", SC_RA }, { "Dec", SC_DEC } };
    for (int i = 0; i < SC_NCOL; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        int numeric = cols[i].c >= SC_X && cols[i].c <= SC_SNR;
        g_object_set(r, "xalign", cols[i].c == SC_FLAGS || cols[i].c >= SC_RA ? 0.0 : 1.0, "ypad", 0, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new();
        gtk_tree_view_column_set_title(c, cols[i].t);
        gtk_tree_view_column_pack_start(c, r, TRUE);
        if (numeric) gtk_tree_view_column_set_cell_data_func(c, r, num_cell, GINT_TO_POINTER(cols[i].c), NULL);
        else gtk_tree_view_column_add_attribute(c, r, "text", cols[i].c);
        gtk_tree_view_column_set_sort_column_id(c, cols[i].c);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.stars_view), c);
    }
    gtk_widget_set_tooltip_text(A.stars_view, "Marcas: S saturada, B cerca del borde, E alargada, G sin ajuste gaussiano.\n"
                                              "x e y en convención FITS (centro del primer píxel = 1, 1).");
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.stars_view)), "changed", G_CALLBACK(on_star_sel), NULL);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.stars_view), gtk_label_new("Estrellas"));

    A.hdr_store = gtk_list_store_new(1, G_TYPE_STRING);
    A.hdr_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.hdr_store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(A.hdr_view), FALSE);
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "family", "Monospace", "ypad", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(A.hdr_view), gtk_tree_view_column_new_with_attributes("Tarjeta", r, "text", 0, NULL));
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(A.hdr_view), TRUE);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.hdr_view), gtk_label_new("Cabecera"));
    gtk_box_pack_start(GTK_BOX(box), nb, TRUE, TRUE, 0);
    return box;
}

static void on_drop(GtkWidget *w, GdkDragContext *ctx, gint x, gint y, GtkSelectionData *sd, guint info, guint t, gpointer d) {
    (void)w; (void)x; (void)y; (void)info; (void)d;
    char **uris = gtk_selection_data_get_uris(sd);
    if (uris) {
        int n = (int)g_strv_length(uris), k = 0;
        char **paths = g_new0(char *, n + 1);
        for (int i = 0; i < n; i++) { char *p = g_filename_from_uri(uris[i], NULL, NULL); if (p) paths[k++] = p; }
        open_files(paths, k);
        g_strfreev(paths);
        g_strfreev(uris);
    }
    gtk_drag_finish(ctx, TRUE, FALSE, t);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d) { (void)w; (void)e; (void)d; act_quit(NULL, NULL); return TRUE; }

static void build_window(void) {
    A.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(A.win), "Astrographia");
    gtk_window_set_default_size(GTK_WINDOW(A.win), 1280, 820);
    g_signal_connect(A.win, "delete-event", G_CALLBACK(on_delete), NULL);
    g_signal_connect(A.win, "key-press-event", G_CALLBACK(on_key), NULL);

    A.actions = gtk_action_group_new("main");
    gtk_action_group_add_actions(A.actions, ACTIONS, G_N_ELEMENTS(ACTIONS), NULL);
    gtk_action_group_add_toggle_actions(A.actions, TOGGLES, G_N_ELEMENTS(TOGGLES), NULL);
    gtk_action_group_add_radio_actions(A.actions, THEMES, G_N_ELEMENTS(THEMES), A.theme, G_CALLBACK(on_theme_radio), NULL);
    A.ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(A.ui, A.actions, 0);
    gtk_ui_manager_add_ui_from_string(A.ui, UI, -1, NULL);
    gtk_window_add_accel_group(GTK_WINDOW(A.win), gtk_ui_manager_get_accel_group(A.ui));
    gtk_action_set_is_important(gtk_action_group_get_action(A.actions, "Open"), TRUE);
    gtk_action_set_is_important(gtk_action_group_get_action(A.actions, "Detect"), TRUE);
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Open"), "Abrir");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Detect"), "Detectar");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Stars"), "Estrellas");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Prev"), "Anterior");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Next"), "Siguiente");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Fit"), "Completa");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Zoom1"), "1:1");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "FlipX"), "Espejo");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Night"), "Noche");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Full"), "Pantalla");
    g_signal_connect(gtk_action_group_get_action(A.actions, "Stars"), "toggled", G_CALLBACK(on_stars_toggle), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Blink"), "toggled", G_CALLBACK(on_blink), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "FlipX"), "toggled", G_CALLBACK(on_flipx), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "FlipY"), "toggled", G_CALLBACK(on_flipy), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Night"), "toggled", G_CALLBACK(on_night), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Full"), "toggled", G_CALLBACK(on_full), NULL);

    GtkWidget *vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(A.win), vbox);
    A.menubar = gtk_ui_manager_get_widget(A.ui, "/Menu");
    A.toolbar = gtk_ui_manager_get_widget(A.ui, "/Tools");
    gtk_toolbar_set_icon_size(GTK_TOOLBAR(A.toolbar), GTK_ICON_SIZE_LARGE_TOOLBAR);
    gtk_box_pack_start(GTK_BOX(vbox), A.menubar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), A.toolbar, FALSE, FALSE, 0);

    A.hpaned_l = gtk_hpaned_new();
    A.hpaned_r = gtk_hpaned_new();
    gtk_box_pack_start(GTK_BOX(vbox), A.hpaned_l, TRUE, TRUE, 0);
    A.left = build_series();
    gtk_widget_set_size_request(A.left, 200, -1);
    gtk_paned_pack1(GTK_PANED(A.hpaned_l), A.left, FALSE, TRUE);
    gtk_paned_pack2(GTK_PANED(A.hpaned_l), A.hpaned_r, TRUE, TRUE);

    A.canvas = gtk_drawing_area_new();
    GTK_WIDGET_SET_FLAGS(A.canvas, GTK_CAN_FOCUS);
    gtk_widget_set_double_buffered(A.canvas, TRUE);
    gtk_widget_add_events(A.canvas, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                    GDK_SCROLL_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_KEY_PRESS_MASK);
    g_signal_connect(A.canvas, "expose-event", G_CALLBACK(on_expose), NULL);
    g_signal_connect(A.canvas, "size-allocate", G_CALLBACK(on_canvas_size), NULL);
    g_signal_connect(A.canvas, "button-press-event", G_CALLBACK(on_button_press), NULL);
    g_signal_connect(A.canvas, "button-release-event", G_CALLBACK(on_button_release), NULL);
    g_signal_connect(A.canvas, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(A.canvas, "leave-notify-event", G_CALLBACK(on_leave), NULL);
    g_signal_connect(A.canvas, "scroll-event", G_CALLBACK(on_scroll), NULL);
    gtk_drag_dest_set(A.canvas, GTK_DEST_DEFAULT_ALL, NULL, 0, GDK_ACTION_COPY);
    gtk_drag_dest_add_uri_targets(A.canvas);
    g_signal_connect(A.canvas, "drag-data-received", G_CALLBACK(on_drop), NULL);
    GtkWidget *cf = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(cf), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(cf), A.canvas);
    gtk_paned_pack1(GTK_PANED(A.hpaned_r), cf, TRUE, TRUE);
    A.right = build_right();
    gtk_widget_set_size_request(A.right, 330, -1);
    gtk_paned_pack2(GTK_PANED(A.hpaned_r), A.right, FALSE, TRUE);
    gtk_paned_set_position(GTK_PANED(A.hpaned_l), 400);

    /* three information lines */
    GtkWidget *ib = gtk_vbox_new(FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(ib), 2);
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 9");
    for (int i = 0; i < 3; i++) {
        A.info[i] = gtk_label_new("");
        gtk_misc_set_alignment(GTK_MISC(A.info[i]), 0, 0.5);
        gtk_label_set_selectable(GTK_LABEL(A.info[i]), FALSE);
        gtk_label_set_ellipsize(GTK_LABEL(A.info[i]), PANGO_ELLIPSIZE_END);
        gtk_widget_modify_font(A.info[i], mono);
        gtk_box_pack_start(GTK_BOX(ib), A.info[i], FALSE, FALSE, 0);
    }
    pango_font_description_free(mono);
    GtkWidget *ifr = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(ifr), GTK_SHADOW_ETCHED_IN);
    gtk_container_add(GTK_CONTAINER(ifr), ib);
    gtk_box_pack_start(GTK_BOX(vbox), ifr, FALSE, FALSE, 0);
    A.status = gtk_statusbar_new();
    gtk_box_pack_start(GTK_BOX(vbox), A.status, FALSE, FALSE, 0);

    A.updating = 1;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "FlipX")), A.flipx);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "FlipY")), A.flipy);
    A.updating = 0;
    sync_level_widgets();
    update_sensitivity();
}

static void find_datadir(const char *argv0) {
    /* run from the source tree: ./data next to the program */
    char *dir = g_path_get_dirname(argv0);
    char *cand = g_build_filename(dir, "data", "themes", "night.gtkrc", NULL);
    if (g_file_test(cand, G_FILE_TEST_EXISTS)) { char *d = g_build_filename(dir, "data", NULL); g_strlcpy(A.datadir, d, sizeof A.datadir); g_free(d); }
    else g_strlcpy(A.datadir, DATADIR, sizeof A.datadir);
    g_free(cand); g_free(dir);
}

int main(int argc, char **argv) {
    int r = cli_main(argc, argv);
    if (r >= 0) return r;

    memset(&A, 0, sizeof A);
    A.cur = -1; A.sel = -1; A.show_stars = 1; A.blink_ms = 500; A.mem_mb = 1024;
    detect_defaults(&A.dp);
    g_snprintf(A.confdir, sizeof A.confdir, "%s/astrographia", g_get_user_config_dir());
    find_datadir(argv[0]);
    load_settings();

    gtk_init(&argc, &argv);
    g_set_application_name("Astrographia");
    A.rc_default = g_strdupv(gtk_rc_get_default_files());
    make_icons();
    apply_theme();
    build_window();
    char *icon = g_build_filename(A.datadir, "icons", "astrographia.png", NULL);
    gtk_window_set_default_icon_from_file(icon, NULL);
    g_free(icon);
    gtk_widget_show_all(A.win);
    say("Astrographia %s — abrí una serie de imágenes FITS con Ctrl+O", AG_VERSION);
    if (argc > 1) open_files(argv + 1, argc - 1);
    gtk_widget_grab_focus(A.canvas);
    gtk_main();
    return 0;
}
