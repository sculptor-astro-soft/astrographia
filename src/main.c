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
#include "config.h"
#include "frame.h"
#include "reduce.h"
#include "report.h"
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
    int blink_ms, mem_mb, busy, cancel;
    Config cfg;
    CatCache cc;
    int updating;              /* guards widget callbacks while we set them */

    /* alignment, measurement of the moving object, catalogue overlay */
    int aligned, ref_frame_set, measuring, show_cat, auto_advance;
    const Frame *ref_frame;
    Meas *meas;
    int nmeas;
    double hint[2];
    int have_hint;
    GtkWidget *ref_view, *meas_view, *desig_entry, *advance_check, *notebook;
    GtkListStore *ref_store, *meas_store;
} A;

static void detect_params(DetectParams *dp) { config_detect_params(&A.cfg, dp); }

static void fill_refs(void);
static void fill_meas(void);
static void remove_meas_of(const Frame *f);
static void measure_object(Frame *f, double x, double y);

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

static void settings_path(char *path, size_t len) { g_snprintf(path, len, "%s/astrographia.ini", A.confdir); }

static void load_settings(void) {
    char path[1100]; settings_path(path, sizeof path);
    config_load(&A.cfg, path);
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, path, 0, NULL)) {
        GError *e = NULL;
#define GETI(grp, key, dst, lo, hi) do { int v_ = g_key_file_get_integer(k, grp, key, &e); if (!e && v_ >= (lo) && v_ <= (hi)) dst = v_; g_clear_error(&e); } while (0)
        GETI("app", "theme", A.theme, 0, 1);
        GETI("app", "blink_ms", A.blink_ms, 50, 10000);
        GETI("app", "memory_mb", A.mem_mb, 64, 65536);
        GETI("app", "auto_advance", A.auto_advance, 0, 1);
        GETI("view", "transfer", A.xf, 0, 3);
        GETI("view", "preset", A.preset, 0, 3);
        GETI("view", "flip_x", A.flipx, 0, 1);
        GETI("view", "flip_y", A.flipy, 0, 1);
#undef GETI
        char *s = g_key_file_get_string(k, "app", "last_dir", NULL);
        if (s) { g_strlcpy(A.lastdir, s, sizeof A.lastdir); g_free(s); }
    }
    g_key_file_free(k);
}

static void save_settings(void) {
    char path[1100]; settings_path(path, sizeof path);
    config_save(&A.cfg, path);           /* site, instrument, catalogue, detection, reduction */
    GKeyFile *k = g_key_file_new();
    g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_integer(k, "app", "theme", A.theme);
    g_key_file_set_integer(k, "app", "blink_ms", A.blink_ms);
    g_key_file_set_integer(k, "app", "memory_mb", A.mem_mb);
    g_key_file_set_integer(k, "app", "auto_advance", A.auto_advance);
    g_key_file_set_string(k, "app", "last_dir", A.lastdir);
    g_key_file_set_integer(k, "view", "transfer", A.xf);
    g_key_file_set_integer(k, "view", "preset", A.preset == PRESET_MANUAL ? PRESET_AUTO : A.preset);
    g_key_file_set_integer(k, "view", "flip_x", A.flipx);
    g_key_file_set_integer(k, "view", "flip_y", A.flipy);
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

/* With the series aligned, the view is in the coordinates of the reference image. */
static int use_align(const Frame *f) { return A.aligned && f && f->aligned; }
static void v2f(const Frame *f, double X, double Y, double *x, double *y) {
    if (use_align(f)) affine_apply(&f->from_ref, X, Y, x, y); else { *x = X; *y = Y; }
}
static void f2v(const Frame *f, double x, double y, double *X, double *Y) {
    if (use_align(f)) affine_apply(&f->to_ref, x, y, X, Y); else { *X = x; *Y = y; }
}
static void f2s(const Frame *f, double x, double y, double *sx, double *sy) { double X, Y; f2v(f, x, y, &X, &Y); img2scr(X, Y, sx, sy); }
static void s2f(const Frame *f, double sx, double sy, double *x, double *y) { double X, Y; scr2img(sx, sy, &X, &Y); v2f(f, X, Y, x, y); }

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
    Affine T; affine_identity(&T);
    if (use_align(f)) T = f->from_ref;
    for (int sy = 0; sy < h; sy++) {
        guint32 *row = (guint32 *)(buf + (size_t)sy * stride);
        double ix0, iy; scr2img(0, sy, &ix0, &iy);
        double stepx = (A.flipx ? -1 : 1) / A.zoom;
        /* frame coordinates along the row: affine in the screen x */
        double fx0 = T.a + T.b * ix0 + T.c * iy, fy0 = T.d + T.e * ix0 + T.f * iy;
        double dfx = T.b * stepx, dfy = T.e * stepx;
        for (int sx = 0; sx < w; sx++) {
            int px = (int)floor(fx0 + sx * dfx + 0.5), py = (int)floor(fy0 + sx * dfy + 0.5);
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

static int sky2pix_any(const Frame *f, double ra, double dec, double *x, double *y) {
    if (f->solved) return plate_sky2pix(&f->plate, ra, dec, x, y);
    return wcs_sky2pix(&f->wcs, ra, dec, x, y);
}

static void draw_north_east(cairo_t *cr, const Frame *f, int w, int h) {
    if (!f->solved && !f->wcs.valid) return;
    /* screen directions of north and east at the centre of the view */
    double ra, dec, x0, y0, x1, y1, x2, y2, sx0, sy0, sx1, sy1, sx2, sy2;
    v2f(f, A.cx, A.cy, &x0, &y0);
    frame_pix2sky(f, x0, y0, &ra, &dec);
    double step = 30.0 / 3600;
    if (!sky2pix_any(f, ra, dec + (dec < 89 ? step : -step), &x1, &y1)) return;
    if (!sky2pix_any(f, ra + step / fmax(cos(dec * M_PI / 180), 0.01), dec, &x2, &y2)) return;
    f2s(f, x0, y0, &sx0, &sy0); f2s(f, x1, y1, &sx1, &sy1); f2s(f, x2, y2, &sx2, &sy2);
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
            double sx, sy; f2s(f, s->x, s->y, &sx, &sy);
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
        double sx, sy; f2s(f, s->x, s->y, &sx, &sy);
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
    /* catalogue stars: blue crosses; reference stars rejected by the fit: red X */
    if (A.show_cat && f->solved && A.cc.loaded) {
        cairo_set_line_width(cr, 1.0);
        if (A.night) cairo_set_source_rgb(cr, 0.5, 0, 0); else cairo_set_source_rgb(cr, 0.35, 0.6, 1.0);
        for (int i = 0; i < A.cc.cat.n; i++) {
            double x, y, sx, sy;
            if (!plate_sky2pix(&f->plate, A.cc.cat.s[i].ra, A.cc.cat.s[i].dec, &x, &y)) continue;
            if (x < -5 || y < -5 || x > f->w + 5 || y > f->h + 5) continue;
            f2s(f, x, y, &sx, &sy);
            double r = 3 + fmax(0, 16 - A.cc.cat.s[i].mag) * 0.8;
            cairo_move_to(cr, sx - r, sy); cairo_line_to(cr, sx + r, sy);
            cairo_move_to(cr, sx, sy - r); cairo_line_to(cr, sx, sy + r);
        }
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, A.night ? 1 : 1, A.night ? 0.2 : 0.25, A.night ? 0.2 : 0.25);
        for (int i = 0; i < f->nrefs; i++) {
            if (f->refs[i].used) continue;
            double sx, sy; f2s(f, f->refs[i].x, f->refs[i].y, &sx, &sy);
            cairo_move_to(cr, sx - 6, sy - 6); cairo_line_to(cr, sx + 6, sy + 6);
            cairo_move_to(cr, sx - 6, sy + 6); cairo_line_to(cr, sx + 6, sy - 6);
        }
        cairo_stroke(cr);
    }
    /* measurements of the moving object: the track over the whole series, and a box on this image */
    if (A.nmeas) {
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 11);
        for (int i = 0; i < A.nmeas; i++) {
            const Meas *m = &A.meas[i];
            const Frame *mf = m->frame;
            double sx, sy;
            if (mf == f) f2s(f, m->x - 1, m->y - 1, &sx, &sy);
            else if (use_align(mf) && use_align(f)) { double X, Y; affine_apply(&mf->to_ref, m->x - 1, m->y - 1, &X, &Y); img2scr(X, Y, &sx, &sy); }
            else continue;
            if (A.night) cairo_set_source_rgb(cr, mf == f ? 1 : 0.6, mf == f ? 0.3 : 0, 0);
            else cairo_set_source_rgb(cr, 1, mf == f ? 0.6 : 0.4, mf == f ? 0.1 : 0.1);
            if (mf == f) {
                double r = 10;
                cairo_set_line_width(cr, 1.6);
                cairo_rectangle(cr, sx - r, sy - r, 2 * r, 2 * r);
                cairo_stroke(cr);
                cairo_move_to(cr, sx + r + 4, sy - r); cairo_show_text(cr, m->desig);
            } else {
                cairo_new_path(cr);
                cairo_arc(cr, sx, sy, 2.2, 0, 2 * M_PI);
                cairo_fill(cr);
            }
        }
    }
    draw_north_east(cr, f, w, h);
    /* frame number while blinking or stepping */
    if (A.nfr > 1) {
        char t[96]; g_snprintf(t, sizeof t, "%d/%d%s%s", A.cur + 1, A.nfr, A.aligned ? "  alineada" : "",
                               A.measuring ? "  · medir: clic sobre el objeto" : "");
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

static double frame_scale(const Frame *f) {
    if (f->solved) return f->plate.scale;
    if (f->wcs.valid) return wcs_scale(&f->wcs);
    return config_scale(&A.cfg, &f->im.hdr);
}

static void update_frame_info(void) {
    Frame *f = cur_frame();
    if (!f) { set_info(2, ""); return; }
    char t[700], tm[48] = "sin fecha", sc[64] = "", det[96] = "", pl[200] = "";
    if (f->have_time) { fmt_iso(f->et.jd_mid, tm, sizeof tm, 1); g_strlcat(tm, " UTC", sizeof tm); }
    double scale = frame_scale(f);
    if (scale > 0) g_snprintf(sc, sizeof sc, "  %.3f\"/px", scale);
    if (f->detected) g_snprintf(det, sizeof det, "  %d estrellas, FWHM %.2f px", f->nstars, f->fwhm);
    if (f->solved) g_snprintf(pl, sizeof pl, "  │ placa: orden %d, %d/%d ref., rms %.2f\" %.2f\"", f->plate.order, f->plate.nused,
                              f->plate.nref, f->plate.rms_ra, f->plate.rms_dec);
    g_snprintf(t, sizeof t, "%s  %.0f s  %s  %s%s%s%s", f->name, f->et.exptime, f->filter[0] ? f->filter : "—", tm, sc, det, pl);
    set_info(2, t);
}

static gboolean measure_idle(gpointer d) {
    (void)d;
    A.measure_pending = 0;
    Frame *f = cur_frame();
    if (!f || !A.mouse_in || !f->im.data) { set_info(0, ""); set_info(1, ""); return FALSE; }
    double fx, fy; v2f(f, A.mx, A.my, &fx, &fy);       /* cursor in the coordinates of this image */
    int px = (int)floor(fx + 0.5), py = (int)floor(fy + 0.5);
    char l0[300], radec[96] = "";
    double ra, dec;
    if (frame_pix2sky(f, fx, fy, &ra, &dec)) {
        char a[32], b[32];
        fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, b, sizeof b, 1);
        g_snprintf(radec, sizeof radec, "   AR %s  Dec %s%s", a, b, f->solved ? "" : " (cabecera)");
    }
    if (px >= 0 && py >= 0 && px < f->w && py < f->h)
        g_snprintf(l0, sizeof l0, "x %7.1f  y %7.1f   valor %.1f%s", fx + 1, fy + 1, f->im.data[(size_t)py * f->w + px], radec);
    else g_snprintf(l0, sizeof l0, "x %7.1f  y %7.1f%s", fx + 1, fy + 1, radec);
    set_info(0, l0);
    Star s;
    DetectParams p; detect_params(&p); detect_params_from_header(&p, &f->im);
    if (A.cfg.saturation > 0) p.satlevel = A.cfg.saturation;
    if (px >= 0 && py >= 0 && px < f->w && py < f->h &&
        star_measure(&f->im, f->detected ? &f->mesh : NULL, fx, fy, &p, &s) == 0 && s.snr >= 3 &&
        hypot(s.x - fx, s.y - fy) < fmax(3 * s.fwhm, 8)) {
        char l1[400], arc[48] = "", mag[48] = "";
        double scale = frame_scale(f);
        if (scale > 0) g_snprintf(arc, sizeof arc, " (%.1f\")", s.fwhm * scale);
        if (f->solved && f->plate.nzp) g_snprintf(mag, sizeof mag, "   mag %.2f", plate_mag(&f->plate, s.flux));
        g_snprintf(l1, sizeof l1, "centro %.2f, %.2f   FWHM %.2f px%s   fondo %.1f ± %.1f   flujo %.0f   SNR %.1f%s%s",
                   s.x + 1, s.y + 1, s.fwhm, arc, s.bg, s.bgsig, s.flux, s.snr, mag,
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

enum { FC_N, FC_NAME, FC_TIME, FC_EXP, FC_FILTER, FC_STARS, FC_FWHM, FC_PLATE, FC_NCOL };

static void series_row(int i, GtkTreeIter *it) {
    Frame *f = A.fr[i];
    char tm[32] = "—", ex[24], ns[24] = "—", fw[24] = "—", pl[32] = "—";
    if (f->solved) g_snprintf(pl, sizeof pl, "%.2f\"", hypot(f->plate.rms_ra, f->plate.rms_dec));
    if (f->have_time) { char iso[48]; fmt_iso(f->et.jd_mid, iso, sizeof iso, 1); g_strlcpy(tm, iso + 11, sizeof tm); }
    g_snprintf(ex, sizeof ex, "%g", f->et.exptime);
    if (f->detected) { g_snprintf(ns, sizeof ns, "%d", f->nstars); g_snprintf(fw, sizeof fw, "%.2f", f->fwhm); }
    gtk_list_store_set(A.series_store, it, FC_N, i + 1, FC_NAME, f->name, FC_TIME, tm, FC_EXP, ex,
                       FC_FILTER, f->filter[0] ? f->filter : "—", FC_STARS, ns, FC_FWHM, fw, FC_PLATE, pl, -1);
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
                                  "Blink", "ZoomIn", "ZoomOut", "Fit", "Zoom1", "Auto", "Reduce", "ReduceAll", "Measure", "Align", NULL };
    for (int i = 0; needs_frame[i]; i++)
        gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, needs_frame[i]), f != NULL);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "ExportCsv"), f && f->detected);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Blink"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Prev"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Next"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Align"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Catalog"), f && f->solved);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Report"), A.nmeas > 0);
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
    fill_refs();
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
        Frame *f = frame_open(paths[i], A.cfg.date_is_mid, err, sizeof err, warn, sizeof warn);
        if (!f) { g_string_append_printf(errs, "%s: %s\n", paths[i], err); continue; }
        frame_retime(f, A.cfg.date_is_mid, A.cfg.time_offset);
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
    remove_meas_of(A.fr[i]);
    if (A.ref_frame == A.fr[i]) { A.aligned = 0; A.ref_frame = NULL; }
    frame_free(A.fr[i]);
    memmove(A.fr + i, A.fr + i + 1, (size_t)(A.nfr - i - 1) * sizeof(Frame *));
    A.nfr--;
    fill_series();
    fill_meas();
    if (A.nfr == 0) {
        A.cur = -1; A.sel = -1;
        A.aligned = 0;
        { GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Align"));
          A.updating = 1; gtk_toggle_action_set_active(t, FALSE); A.updating = 0; }
        fill_header(); fill_stars(); fill_refs(); update_frame_info();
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
    DetectParams dp; detect_params(&dp);
    if (frame_detect(f, &dp)) { say("Sin memoria para detectar en %s", f->name); return; }
    f->solved = 0;          /* the stars changed: the plate and the alignment have to be done again */
    f->aligned = 0;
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

static GtkWidget *scrolled(GtkWidget *child);

/* ------------------------------------------------------------------ reference stars and measurements */

enum { RC_N, RC_X, RC_Y, RC_MAG, RC_DRA, RC_DDEC, RC_USED, RC_NCOL };

static void fill_refs(void) {
    if (!A.ref_store) return;
    gtk_list_store_clear(A.ref_store);
    Frame *f = cur_frame();
    if (!f || !f->solved) return;
    for (int i = 0; i < f->nrefs; i++) {
        const RefStar *r = &f->refs[i];
        GtkTreeIter it;
        gtk_list_store_append(A.ref_store, &it);
        gtk_list_store_set(A.ref_store, &it, RC_N, i + 1, RC_X, r->x + 1, RC_Y, r->y + 1, RC_MAG, r->mag, RC_DRA, r->dra,
                           RC_DDEC, r->ddec, RC_USED, r->used ? (r->saturated ? "sí (sat.)" : "sí") : "no", -1);
    }
}

enum { MC_I, MC_DESIG, MC_IMAGE, MC_TIME, MC_RA, MC_DEC, MC_MAG, MC_SNR, MC_NCOL };

static int frame_index(const void *f) { for (int i = 0; i < A.nfr; i++) if (A.fr[i] == f) return i; return -1; }

static int cmp_meas(const void *a, const void *b) {
    const Meas *x = a, *y = b;
    int c = strcmp(x->desig, y->desig);
    if (c) return c;
    return (x->jd > y->jd) - (x->jd < y->jd);
}

static void fill_meas(void) {
    gtk_list_store_clear(A.meas_store);
    qsort(A.meas, (size_t)A.nmeas, sizeof(Meas), cmp_meas);
    for (int i = 0; i < A.nmeas; i++) {
        const Meas *m = &A.meas[i];
        char t[48], ra[32], dec[32], mag[16] = "—", snr[16];
        fmt_iso(m->jd, t, sizeof t, 1);
        fmt_ra(m->ra, ra, sizeof ra, 2); fmt_dec(m->dec, dec, sizeof dec, 1);
        if (isfinite(m->mag)) g_snprintf(mag, sizeof mag, "%.2f", m->mag);
        g_snprintf(snr, sizeof snr, "%.0f", m->snr);
        int fi = frame_index(m->frame);
        char img[16]; g_snprintf(img, sizeof img, "%d", fi + 1);
        GtkTreeIter it;
        gtk_list_store_append(A.meas_store, &it);
        gtk_list_store_set(A.meas_store, &it, MC_I, i, MC_DESIG, m->desig, MC_IMAGE, img, MC_TIME, t + 11, MC_RA, ra,
                           MC_DEC, dec, MC_MAG, mag, MC_SNR, snr, -1);
    }
}

static void remove_meas_of(const Frame *f) {
    int k = 0;
    for (int i = 0; i < A.nmeas; i++) if (A.meas[i].frame != f) A.meas[k++] = A.meas[i];
    A.nmeas = k;
}

/* ------------------------------------------------------------------ plate reduction */

static void after_solve_refresh(void) {
    Frame *f = cur_frame();
    for (int i = 0; i < A.nfr; i++) update_series_row(i);
    fill_stars(); fill_refs(); update_frame_info(); update_sensitivity();
    if (f) select_series_row(A.cur);
    rerender();
}

static int ask_center(const char *why);

static int reduce_one(int i, const double *hint, char *msg, size_t len) {
    Frame *f = A.fr[i];
    if (!frame_ready(f)) { g_snprintf(msg, len, "no se pudo leer la imagen"); return -1; }
    const double *h = hint ? hint : (A.have_hint ? A.hint : NULL);
    int r = reduce_frame(f, &A.cfg, &A.cc, h, msg, len);
    update_series_row(i);
    return r;
}

static void busy_cursor(int on) {
    static GdkCursor *wc = NULL;
    if (!wc) wc = gdk_cursor_new(GDK_WATCH);
    gdk_window_set_cursor(A.win->window, on ? wc : NULL);
    while (gtk_events_pending()) gtk_main_iteration();
}

static void act_reduce(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || A.busy) return;
    char msg[400];
    say("Reduciendo %s (catálogo: %s)…", f->name, A.cfg.cat_kind == CAT_VIZIER_GAIA ? A.cfg.vizier :
        A.cfg.cat_kind == CAT_UAST ? "paquetes de Uranographia" : A.cfg.csv_path);
    busy_cursor(1);
    int r = reduce_one(A.cur, NULL, msg, sizeof msg);
    busy_cursor(0);
    if (r && strstr(msg, "OBJCTRA") && ask_center(msg)) {
        busy_cursor(1);
        r = reduce_one(A.cur, NULL, msg, sizeof msg);
        busy_cursor(0);
    }
    if (r) { say("%s: %s", f->name, msg); error_box("No se pudo reducir la placa", msg); }
    else {
        say("%s: %s", f->name, msg);
        A.show_cat = 1;
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Catalog")), TRUE);
    }
    after_solve_refresh();
}

static void act_reduce_all(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.nfr || A.busy) return;
    A.busy = 1; A.cancel = 0;
    int ok = 0, bad = 0;
    double hint[2]; int have = 0;
    GString *errs = g_string_new(NULL);
    busy_cursor(1);
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        say("Reduciendo %d de %d: %s…   (Esc para cancelar)", i + 1, A.nfr, A.fr[i]->name);
        while (gtk_events_pending()) gtk_main_iteration();
        char msg[400];
        if (reduce_one(i, have ? hint : NULL, msg, sizeof msg)) { bad++; g_string_append_printf(errs, "%s: %s\n", A.fr[i]->name, msg); continue; }
        ok++;
        /* the centre of a solved image helps the next one if its header has none */
        frame_guess_center(A.fr[i], &hint[0], &hint[1]);
        have = 1;
    }
    busy_cursor(0);
    A.busy = 0;
    frame_ready(cur_frame());
    A.show_cat = 1;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Catalog")), TRUE);
    after_solve_refresh();
    say("Placa reducida en %d de %d imágenes%s", ok, A.nfr, A.cancel ? " (cancelado)" : "");
    if (bad) error_box("Algunas imágenes no se pudieron reducir", errs->str);
    g_string_free(errs, TRUE);
}

/* centre of the field typed by hand, when the header has none */
static int ask_center(const char *why) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Centro del campo", GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    GtkWidget *t = gtk_table_new(3, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    gtk_table_set_row_spacings(GTK_TABLE(t), 4); gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    GtkWidget *l = gtk_label_new(why ? why : "Centro aproximado de las imágenes:");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_table_attach(GTK_TABLE(t), l, 0, 2, 0, 1, GTK_FILL, 0, 0, 4);
    GtkWidget *ra = gtk_entry_new(), *de = gtk_entry_new();
    if (A.have_hint) {
        char a[32], b[32]; fmt_ra(A.hint[0], a, sizeof a, 1); fmt_dec(A.hint[1], b, sizeof b, 0);
        gtk_entry_set_text(GTK_ENTRY(ra), a); gtk_entry_set_text(GTK_ENTRY(de), b);
    }
    GtkWidget *l1 = gtk_label_new("AR (h m s)"), *l2 = gtk_label_new("Dec (° ' \")");
    gtk_table_attach(GTK_TABLE(t), l1, 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), ra, 1, 2, 1, 2, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), l2, 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), de, 1, 2, 2, 3, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    int ok = 0;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        double a, b;
        if (parse_sexa(gtk_entry_get_text(GTK_ENTRY(ra)), &a) && parse_sexa(gtk_entry_get_text(GTK_ENTRY(de)), &b) &&
            a >= 0 && a < 24 && b >= -90 && b <= 90) {
            A.hint[0] = a * 15; A.hint[1] = b; A.have_hint = 1; ok = 1;
        } else error_box("No entiendo las coordenadas", "Ejemplo: AR 09 58 53, Dec +28 21 35");
    }
    gtk_widget_destroy(dlg);
    return ok;
}

static void act_center(GtkAction *a, gpointer d) { (void)a; (void)d; ask_center(NULL); }

static void on_catalog_toggle(GtkToggleAction *t, gpointer d) { (void)d; A.show_cat = gtk_toggle_action_get_active(t); redraw(); }

/* ------------------------------------------------------------------ alignment */

static void on_align(GtkToggleAction *t, gpointer d) {
    (void)d;
    if (A.updating) return;
    int want = gtk_toggle_action_get_active(t);
    if (!want) { A.aligned = 0; rerender(); say("Serie sin alinear"); return; }
    Frame *ref = cur_frame();
    if (!ref || A.nfr < 2) { A.updating = 1; gtk_toggle_action_set_active(t, FALSE); A.updating = 0; return; }
    A.busy = 1; A.cancel = 0;
    busy_cursor(1);
    GString *errs = g_string_new(NULL);
    int ok = 0;
    /* every image needs its stars; the reference first */
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        if (A.fr[i]->detected) continue;
        say("Detectando %d de %d para alinear…", i + 1, A.nfr);
        while (gtk_events_pending()) gtk_main_iteration();
        detect_one(i);
    }
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        char msg[300];
        if (align_frame(A.fr[i], ref, msg, sizeof msg)) g_string_append_printf(errs, "%s\n", msg);
        else ok++;
    }
    busy_cursor(0);
    A.busy = 0;
    A.ref_frame = ref;
    A.aligned = 1;
    frame_ready(cur_frame());
    rerender();
    say("Serie alineada con %s: %d de %d imágenes. Espacio / Retroceso para pasar, B para animar.", ref->name, ok, A.nfr);
    if (errs->len) error_box("Algunas imágenes no se pudieron alinear", errs->str);
    g_string_free(errs, TRUE);
}

/* ------------------------------------------------------------------ measuring the moving object */

static void step_frame(int dir);

static void measure_object(Frame *f, double x, double y) {
    if (!f->im.data && !frame_ready(f)) return;
    DetectParams p; detect_params(&p); detect_params_from_header(&p, &f->im);
    if (A.cfg.saturation > 0) p.satlevel = A.cfg.saturation;
    Star s;
    if (star_measure(&f->im, f->detected ? &f->mesh : NULL, x, y, &p, &s) || s.snr < 3 || hypot(s.x - x, s.y - y) > fmax(3 * s.fwhm, 8)) {
        say("No hay un objeto medible ahí");
        return;
    }
    if (!f->solved) {
        char msg[400];
        say("Reduciendo la placa de %s para medir…", f->name);
        busy_cursor(1);
        int r = reduce_one(A.cur, NULL, msg, sizeof msg);
        busy_cursor(0);
        if (r) { error_box("Para medir hace falta reducir la placa", msg); return; }
        after_solve_refresh();
    }
    if (!f->have_time) { error_box("La imagen no tiene fecha", "Falta DATE-OBS en la cabecera."); return; }
    const char *des = gtk_entry_get_text(GTK_ENTRY(A.desig_entry));
    char desig[24];
    g_strlcpy(desig, *des ? des : "OBJ1", sizeof desig);
    g_strstrip(desig);
    /* one measurement per object and image: a new click replaces it */
    int k;
    for (k = 0; k < A.nmeas; k++) if (A.meas[k].frame == f && !strcmp(A.meas[k].desig, desig)) break;
    if (k == A.nmeas) { A.meas = g_renew(Meas, A.meas, A.nmeas + 1); A.nmeas++; }
    Meas *m = &A.meas[k];
    memset(m, 0, sizeof *m);
    g_strlcpy(m->desig, desig, sizeof m->desig);
    g_strlcpy(m->image, f->name, sizeof m->image);
    m->frame = f;
    m->jd = f->et.jd_mid;
    m->x = s.x + 1; m->y = s.y + 1;
    plate_pix2sky(&f->plate, s.x, s.y, &m->ra, &m->dec);
    m->mag = plate_mag(&f->plate, s.flux);
    m->snr = s.snr; m->fwhm = s.fwhm;
    double sc = f->plate.scale;
    m->sig_ra = hypot(f->plate.rms_ra, s.ex * sc);
    m->sig_dec = hypot(f->plate.rms_dec, s.ey * sc);
    g_strlcpy(m->band, A.cfg.band[0] ? A.cfg.band : A.cc.cat.mag_band, sizeof m->band);
    g_strlcpy(m->catalog, A.cc.cat.name, sizeof m->catalog);
    char ra[32], dec[32];
    fmt_ra(m->ra, ra, sizeof ra, 2); fmt_dec(m->dec, dec, sizeof dec, 1);
    say("%s en %s: AR %s  Dec %s  mag %.2f  SNR %.0f  (±%.2f\" ±%.2f\")", desig, f->name, ra, dec, m->mag, m->snr, m->sig_ra, m->sig_dec);
    fill_meas();
    update_sensitivity();
    redraw();
    if (A.auto_advance && A.cur < A.nfr - 1) step_frame(1);
}

static void on_measure_toggle(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.measuring = gtk_toggle_action_get_active(t);
    if (A.canvas && A.canvas->window) {
        static GdkCursor *cross = NULL;
        if (!cross) cross = gdk_cursor_new(GDK_CROSSHAIR);
        gdk_window_set_cursor(A.canvas->window, A.measuring ? cross : NULL);
    }
    if (A.measuring) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(A.notebook), 2);
        say("Medir: clic sobre el objeto en cada imagen%s. M o Esc para terminar.", A.auto_advance ? " (pasa sola a la siguiente)" : "");
    }
    redraw();
}

static void on_advance(GtkToggleButton *b, gpointer d) { (void)d; A.auto_advance = gtk_toggle_button_get_active(b); save_settings(); }

static void act_meas_delete(GtkButton *b, gpointer d) {
    (void)b; (void)d;
    GtkTreeModel *m; GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.meas_view)), &m, &it)) return;
    int i; gtk_tree_model_get(m, &it, MC_I, &i, -1);
    if (i < 0 || i >= A.nmeas) return;
    memmove(A.meas + i, A.meas + i + 1, (size_t)(A.nmeas - i - 1) * sizeof(Meas));
    A.nmeas--;
    fill_meas(); update_sensitivity(); redraw();
}

static void on_meas_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, gpointer d) {
    (void)c; (void)d;
    GtkTreeModel *m = gtk_tree_view_get_model(v); GtkTreeIter it;
    if (!gtk_tree_model_get_iter(m, &it, p)) return;
    int i; gtk_tree_model_get(m, &it, MC_I, &i, -1);
    if (i < 0 || i >= A.nmeas) return;
    int fi = frame_index(A.meas[i].frame);
    if (fi >= 0) show_frame(fi);
}

/* ------------------------------------------------------------------ MPC report */

static void report_text(int ades, GString *out) {
    char *buf = NULL; size_t len = 0;
    FILE *o = open_memstream(&buf, &len);
    if (!o) return;
    const char *cat = A.cc.loaded ? A.cc.cat.name : "Gaia DR3";
    int gaia = strstr(cat, "Gaia") != NULL;
    if (ades) report_ades(o, &A.cfg, A.meas, A.nmeas, gaia ? "Gaia3" : "UNK");
    else report_mpc80(o, &A.cfg, A.meas, A.nmeas, gaia ? "Gaia-DR3" : cat);
    fclose(o);
    g_string_append_len(out, buf, (gssize)len);
    free(buf);
}

static void on_report_format(GtkComboBox *c, gpointer d) {
    GtkTextBuffer *tb = d;
    GString *s = g_string_new(NULL);
    report_text(gtk_combo_box_get_active(c), s);
    gtk_text_buffer_set_text(tb, s->str, -1);
    g_string_free(s, TRUE);
}

static void act_report(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.nmeas) { error_box("No hay mediciones", "Activá Medir (M) y hacé clic sobre el objeto en cada imagen."); return; }
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Reporte al MPC", GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_SAVE_AS, 1, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 760, 420);
    GtkWidget *fmt = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(fmt), "80 columnas (MPC1992)");
    gtk_combo_box_append_text(GTK_COMBO_BOX(fmt), "ADES PSV");
    GtkWidget *tv = gtk_text_view_new();
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 9");
    gtk_widget_modify_font(tv, mono);
    pango_font_description_free(mono);
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    g_signal_connect(fmt, "changed", G_CALLBACK(on_report_format), tb);
    gtk_combo_box_set_active(GTK_COMBO_BOX(fmt), 0);
    GtkWidget *note = gtk_label_new("Revisá el reporte antes de mandarlo: código del observatorio, contacto y banda de la magnitud "
                                    "salen de Preferencias. El texto se puede editar aquí.");
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    gtk_box_pack_start(GTK_BOX(box), fmt, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), scrolled(tv), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), box, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    while (gtk_dialog_run(GTK_DIALOG(dlg)) == 1) {
        GtkWidget *fc = gtk_file_chooser_dialog_new("Guardar el reporte", GTK_WINDOW(dlg), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), gtk_combo_box_get_active(GTK_COMBO_BOX(fmt)) ? "reporte-ades.psv" : "MPCReport.txt");
        if (A.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.lastdir);
        if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
            char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
            GtkTextIter s0, s1; gtk_text_buffer_get_bounds(tb, &s0, &s1);
            char *txt = gtk_text_buffer_get_text(tb, &s0, &s1, FALSE);
            if (!g_file_set_contents(path, txt, -1, NULL)) error_box("No se pudo guardar", path); else say("Guardado %s", path);
            g_free(txt); g_free(path);
        }
        gtk_widget_destroy(fc);
    }
    gtk_widget_destroy(dlg);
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
    if (e->button == 1 && f && (A.measuring || (e->state & GDK_SHIFT_MASK))) {
        double ix, iy; s2f(f, e->x, e->y, &ix, &iy);
        measure_object(f, ix, iy);
        return TRUE;
    }
    if (e->button == 1 && f && f->detected) {
        double ix, iy; s2f(f, e->x, e->y, &ix, &iy);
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
    double sx, sy; f2s(f, f->stars[A.sel].x, f->stars[A.sel].y, &sx, &sy);
    int w, h; canvas_size(&w, &h);
    if (sx < 20 || sy < 20 || sx > w - 20 || sy > h - 20) { f2v(f, f->stars[A.sel].x, f->stars[A.sel].y, &A.cx, &A.cy); A.fitted = 0; rerender(); }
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
        if (A.measuring) { toggle("Measure"); return TRUE; }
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
    case GDK_r: case GDK_R: activate("Reduce"); return TRUE;
    case GDK_a: case GDK_A: toggle("Align"); return TRUE;
    case GDK_m: case GDK_M: toggle("Measure"); return TRUE;
    case GDK_c: case GDK_C: toggle("Catalog"); return TRUE;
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
        { "R", "Reducir la placa de esta imagen" }, { "Ctrl+R", "Reducir toda la serie" },
        { "C", "Mostrar u ocultar el catálogo" },
        { "A", "Alinear la serie con esta imagen (y quitar el alineado)" },
        { "M", "Medir: clic sobre el objeto en cada imagen" }, { "Mayús+clic", "Medir sin activar el modo" },
        { "Ctrl+M", "Reporte al MPC" },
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

/* --- preferences: one tab per subject, like the configuration of Astrometrica --- */

typedef struct {
    GtkWidget *code, *lon, *lat, *alt, *observer, *measurer, *contact1, *contact2, *email, *telescope;
    GtkWidget *focal, *pixw, *pixh, *sat, *fliph, *flipv, *pa, *varpa, *varfocal, *pointing;
    GtkWidget *catkind, *vizier, *uastdir, *csv, *magb, *magf, *timeout;
    GtkWidget *kappa, *minpix, *minfwhm, *mesh, *edge, *maxs, *method, *gain, *aperture;
    GtkWidget *order, *maxres, *matchr;
    GtkWidget *datemode, *offset, *band, *magdec;
    GtkWidget *blink, *mem;
} Prefs;

static GtkWidget *entry_with(const char *text, int width) {
    GtkWidget *e = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e), text ? text : "");
    if (width) gtk_entry_set_width_chars(GTK_ENTRY(e), width);
    return e;
}

static GtkWidget *page(GtkWidget *nb, const char *title, int rows) {
    GtkWidget *t = gtk_table_new((guint)rows, 3, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8); gtk_table_set_row_spacings(GTK_TABLE(t), 4);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), t, gtk_label_new(title));
    return t;
}

static GtkWidget *combo(const char *const *items, int active) {
    GtkWidget *c = gtk_combo_box_new_text();
    for (int i = 0; items[i]; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(c), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), active);
    return c;
}

static void prefs_fill(Prefs *P, const Config *c) {
    char b[64];
    gtk_entry_set_text(GTK_ENTRY(P->code), c->mpc_code);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->lon), c->lon);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->lat), c->lat);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->alt), c->alt);
    gtk_entry_set_text(GTK_ENTRY(P->observer), c->observer); gtk_entry_set_text(GTK_ENTRY(P->measurer), c->measurer);
    gtk_entry_set_text(GTK_ENTRY(P->contact1), c->contact1); gtk_entry_set_text(GTK_ENTRY(P->contact2), c->contact2);
    gtk_entry_set_text(GTK_ENTRY(P->email), c->email); gtk_entry_set_text(GTK_ENTRY(P->telescope), c->telescope);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->focal), c->focal_mm);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->pixw), c->pix_w_um); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->pixh), c->pix_h_um);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->sat), c->saturation);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P->fliph), c->flip_h); gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P->flipv), c->flip_v);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->pa), c->pa); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->varpa), c->var_pa);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->varfocal), c->var_focal); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->pointing), c->pointing);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->catkind), c->cat_kind);
    gtk_entry_set_text(GTK_ENTRY(P->vizier), c->vizier);
    gtk_entry_set_text(GTK_ENTRY(P->uastdir), c->uast_dir); gtk_entry_set_text(GTK_ENTRY(P->csv), c->csv_path);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->magb), c->mag_bright); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->magf), c->mag_faint);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->timeout), c->timeout);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->kappa), c->dp.kappa); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->minpix), c->dp.minpix);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->minfwhm), c->dp.min_fwhm); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->mesh), c->dp.mesh);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->edge), c->dp.edge); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->maxs), c->dp.maxstars);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->method), c->dp.method);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->gain), c->dp.gain); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->aperture), c->aperture);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->order), c->order - 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->maxres), c->max_resid); gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->matchr), c->match_radius);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->datemode), c->date_is_mid);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->offset), c->time_offset);
    g_snprintf(b, sizeof b, "%s", c->band); gtk_entry_set_text(GTK_ENTRY(P->band), b);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->magdec), c->mag_decimals == 2 ? 1 : 0);
}

static void prefs_read(Prefs *P, Config *c) {
#define ETXT(w, dst) g_strlcpy(dst, gtk_entry_get_text(GTK_ENTRY(w)), sizeof dst)
#define SV(w) gtk_spin_button_get_value(GTK_SPIN_BUTTON(w))
    ETXT(P->code, c->mpc_code);
    c->lon = SV(P->lon); c->lat = SV(P->lat); c->alt = SV(P->alt);
    ETXT(P->observer, c->observer); ETXT(P->measurer, c->measurer); ETXT(P->contact1, c->contact1);
    ETXT(P->contact2, c->contact2); ETXT(P->email, c->email); ETXT(P->telescope, c->telescope);
    c->focal_mm = SV(P->focal); c->pix_w_um = SV(P->pixw); c->pix_h_um = SV(P->pixh); c->saturation = SV(P->sat);
    c->flip_h = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P->fliph));
    c->flip_v = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P->flipv));
    c->pa = SV(P->pa); c->var_pa = SV(P->varpa); c->var_focal = SV(P->varfocal); c->pointing = SV(P->pointing);
    c->cat_kind = gtk_combo_box_get_active(GTK_COMBO_BOX(P->catkind));
    ETXT(P->vizier, c->vizier); ETXT(P->uastdir, c->uast_dir); ETXT(P->csv, c->csv_path);
    c->mag_bright = SV(P->magb); c->mag_faint = SV(P->magf); c->timeout = (int)SV(P->timeout);
    c->dp.kappa = SV(P->kappa); c->dp.minpix = (int)SV(P->minpix); c->dp.min_fwhm = SV(P->minfwhm);
    c->dp.mesh = (int)SV(P->mesh); c->dp.edge = (int)SV(P->edge); c->dp.maxstars = (int)SV(P->maxs);
    c->dp.method = gtk_combo_box_get_active(GTK_COMBO_BOX(P->method));
    c->dp.gain = SV(P->gain); c->aperture = SV(P->aperture);
    c->order = gtk_combo_box_get_active(GTK_COMBO_BOX(P->order)) + 1;
    c->max_resid = SV(P->maxres); c->match_radius = SV(P->matchr);
    c->date_is_mid = gtk_combo_box_get_active(GTK_COMBO_BOX(P->datemode));
    c->time_offset = SV(P->offset);
    ETXT(P->band, c->band);
    c->mag_decimals = gtk_combo_box_get_active(GTK_COMBO_BOX(P->magdec)) == 1 ? 2 : 1;
#undef ETXT
#undef SV
}

static void on_import_cfg(GtkButton *b, gpointer d) {
    Prefs *P = d;
    GtkWidget *top = gtk_widget_get_toplevel(GTK_WIDGET(b));
    GtkWidget *fc = gtk_file_chooser_dialog_new("Importar la configuración de Astrometrica", GTK_WINDOW(top), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new(); gtk_file_filter_set_name(ff, "Configuración de Astrometrica (*.cfg)");
    gtk_file_filter_add_pattern(ff, "*.cfg"); gtk_file_filter_add_pattern(ff, "*.CFG");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        Config c; prefs_read(P, &c);
        char notes[1024];
        int n = config_import_astrometrica(&c, path, notes, sizeof notes);
        if (n < 0) error_box("No se pudo leer el archivo", path);
        else {
            prefs_fill(P, &c);
            char *msg = g_strdup_printf("Se tomaron %d valores de %s.\n\n%s\nRevisalos y apretá Aceptar para guardarlos.", n, path, notes);
            GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(top), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", msg);
            gtk_dialog_run(GTK_DIALOG(m)); gtk_widget_destroy(m);
            g_free(msg);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void act_prefs(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Prefs P;
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Preferencias", GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    GtkWidget *nb = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), nb, TRUE, TRUE, 0);

    GtkWidget *t = page(nb, "Sitio", 10);
    P.code = entry_with("", 4); P.lon = spin(-180, 180, 0.0001, 4, 0); P.lat = spin(-90, 90, 0.0001, 4, 0); P.alt = spin(-500, 9000, 1, 0, 0);
    P.observer = entry_with("", 30); P.measurer = entry_with("", 30); P.contact1 = entry_with("", 30);
    P.contact2 = entry_with("", 30); P.email = entry_with("", 30); P.telescope = entry_with("", 30);
    table_row(t, 0, "Código MPC", P.code, "del observatorio (500 = geocéntrico)");
    table_row(t, 1, "Longitud", P.lon, "° (este positiva; Uruguay es negativa)");
    table_row(t, 2, "Latitud", P.lat, "°");
    table_row(t, 3, "Altura", P.alt, "m");
    table_row(t, 4, "Observador", P.observer, "OBS");
    table_row(t, 5, "Medidor", P.measurer, "MEA");
    table_row(t, 6, "Contacto", P.contact1, "CON");
    table_row(t, 7, "Institución", P.contact2, NULL);
    table_row(t, 8, "Correo", P.email, NULL);
    table_row(t, 9, "Telescopio", P.telescope, "TEL, p. ej. 0.35-m Reflector + CCD");

    t = page(nb, "Instrumento", 9);
    P.focal = spin(0, 100000, 1, 1, 0); P.pixw = spin(0, 100, 0.01, 2, 0); P.pixh = spin(0, 100, 0.01, 2, 0);
    P.sat = spin(0, 1e7, 100, 0, 0);
    P.fliph = gtk_check_button_new_with_label("horizontal"); P.flipv = gtk_check_button_new_with_label("vertical");
    GtkWidget *flips = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(flips), P.fliph, FALSE, FALSE, 0); gtk_box_pack_start(GTK_BOX(flips), P.flipv, FALSE, FALSE, 0);
    P.pa = spin(0, 360, 0.5, 1, 0); P.varpa = spin(0, 180, 1, 0, 180); P.varfocal = spin(0, 50, 0.5, 1, 5); P.pointing = spin(0, 120, 0.5, 1, 5);
    table_row(t, 0, "Distancia focal", P.focal, "mm (FOCALLEN de la cabecera tiene prioridad)");
    table_row(t, 1, "Píxel, ancho", P.pixw, "µm con el binning (XPIXSZ tiene prioridad)");
    table_row(t, 2, "Píxel, alto", P.pixh, "µm");
    table_row(t, 3, "Saturación", P.sat, "ADU (0 = la del tipo de dato)");
    table_row(t, 4, "Espejado", flips, "orientación habitual de las imágenes");
    table_row(t, 5, "Ángulo de posición", P.pa, "° (informativo: el emparejado acepta cualquier rotación)");
    table_row(t, 6, "Tolerancia del ángulo", P.varpa, "°");
    table_row(t, 7, "Tolerancia de la focal", P.varfocal, "%");
    table_row(t, 8, "Error de apuntado", P.pointing, "' (cuánto puede estar corrido el centro)");

    t = page(nb, "Catálogo", 7);
    static const char *const KINDS[] = { "Gaia DR3 por VizieR (en línea)", "Paquetes Gaia de Uranographia (local)", "Tabla CSV propia", NULL };
    P.catkind = combo(KINDS, 0);
    P.vizier = entry_with("", 26); P.uastdir = entry_with("", 34); P.csv = entry_with("", 34);
    P.magb = spin(-2, 25, 0.5, 1, 10); P.magf = spin(0, 25, 0.5, 1, 18); P.timeout = spin(5, 600, 5, 0, 60);
    table_row(t, 0, "Catálogo", P.catkind, NULL);
    table_row(t, 1, "Servidor VizieR", P.vizier, "vizier.cds.unistra.fr (se guarda una copia local)");
    table_row(t, 2, "Carpeta de paquetes", P.uastdir, "*.uast de Uranographia");
    table_row(t, 3, "Tabla CSV", P.csv, "AR y Dec en grados y magnitud");
    table_row(t, 4, "Magnitud más brillante", P.magb, NULL);
    table_row(t, 5, "Magnitud más débil", P.magf, NULL);
    table_row(t, 6, "Espera de la descarga", P.timeout, "s");

    t = page(nb, "Detección", 9);
    P.kappa = spin(1, 50, 0.5, 1, 5); P.minpix = spin(1, 200, 1, 0, 5); P.minfwhm = spin(0, 20, 0.05, 2, 0.8);
    P.mesh = spin(16, 512, 8, 0, 64); P.edge = spin(0, 100, 1, 0, 5); P.maxs = spin(10, 100000, 100, 0, 5000);
    static const char *const METHODS[] = { "Momentos (rápido)", "Ajuste gaussiano (preciso)", NULL };
    P.method = combo(METHODS, 1);
    P.gain = spin(0.01, 100, 0.05, 2, 1); P.aperture = spin(0, 100, 0.5, 1, 0);
    table_row(t, 0, "Umbral de detección", P.kappa, "σ del fondo, sobre la imagen suavizada");
    table_row(t, 1, "Píxeles mínimos", P.minpix, NULL);
    table_row(t, 2, "FWHM mínima", P.minfwhm, "px (más finos: píxeles calientes, rayos cósmicos)");
    table_row(t, 3, "Celda del fondo", P.mesh, "px");
    table_row(t, 4, "Ignorar el borde", P.edge, "px");
    table_row(t, 5, "Máximo de estrellas", P.maxs, NULL);
    table_row(t, 6, "Centroide", P.method, NULL);
    table_row(t, 7, "Ganancia", P.gain, "e⁻/ADU, si la cabecera no trae EGAIN o GAIN");
    table_row(t, 8, "Radio de apertura", P.aperture, "px (0 = 1,5 FWHM de cada estrella)");

    t = page(nb, "Reducción", 3);
    static const char *const ORDERS[] = { "1 — lineal (6 constantes)", "2 — cuadrático", "3 — cúbico", NULL };
    P.order = combo(ORDERS, 1);
    P.maxres = spin(0, 10, 0.05, 2, 0.5); P.matchr = spin(0.5, 20, 0.25, 2, 2);
    table_row(t, 0, "Orden del ajuste", P.order, "con pocas estrellas baja solo");
    table_row(t, 1, "Residuo máximo", P.maxres, "\" (estrellas peores quedan fuera; 0 = 3σ)");
    table_row(t, 2, "Radio de emparejado", P.matchr, "px");

    t = page(nb, "Tiempo e informe", 6);
    static const char *const DATES[] = { "el comienzo de la exposición", "la mitad de la exposición", NULL };
    P.datemode = combo(DATES, 0);
    P.offset = spin(-3600, 3600, 0.1, 2, 0);
    P.band = entry_with("", 2);
    static const char *const DECS[] = { "una (14.2)", "dos (14.23)", NULL };
    P.magdec = combo(DECS, 0);
    P.blink = spin(50, 10000, 50, 0, A.blink_ms); P.mem = spin(64, 65536, 64, 0, A.mem_mb);
    table_row(t, 0, "DATE-OBS indica", P.datemode, NULL);
    table_row(t, 1, "Corrección del reloj", P.offset, "s, se suma a la hora de la cabecera");
    table_row(t, 2, "Banda de la magnitud", P.band, "vacío = la del catálogo (G con Gaia DR3)");
    table_row(t, 3, "Decimales de la magnitud", P.magdec, NULL);
    table_row(t, 4, "Intervalo del blink", P.blink, "ms");
    table_row(t, 5, "Memoria para imágenes", P.mem, "MB (las demás se releen del disco)");

    prefs_fill(&P, &A.cfg);
    GtkWidget *imp = gtk_button_new_with_mnemonic("_Importar de Astrometrica…");
    gtk_widget_set_tooltip_text(imp, "Leer sitio, instrumento y parámetros de un archivo .cfg de Astrometrica");
    g_signal_connect(imp, "clicked", G_CALLBACK(on_import_cfg), &P);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->action_area), imp, FALSE, FALSE, 0);
    gtk_button_box_set_child_secondary(GTK_BUTTON_BOX(GTK_DIALOG(dlg)->action_area), imp, TRUE);

    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        Config old = A.cfg;
        prefs_read(&P, &A.cfg);
        A.blink_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(P.blink));
        A.mem_mb = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(P.mem));
        if (old.date_is_mid != A.cfg.date_is_mid || old.time_offset != A.cfg.time_offset) {
            for (int i = 0; i < A.nfr; i++) frame_retime(A.fr[i], A.cfg.date_is_mid, A.cfg.time_offset);
            fill_series(); select_series_row(A.cur); update_frame_info();
        }
        if (old.cat_kind != A.cfg.cat_kind || old.mag_bright != A.cfg.mag_bright || old.mag_faint != A.cfg.mag_faint ||
            strcmp(old.uast_dir, A.cfg.uast_dir) || strcmp(old.csv_path, A.cfg.csv_path) || strcmp(old.vizier, A.cfg.vizier))
            catcache_free(&A.cc);
        if (A.blink_id) stop_blink_action();
        save_settings();
        say("Preferencias guardadas");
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

static void icon_plate(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.55, 0.6, 0.75); cairo_set_line_width(cr, 1);
    for (int i = 0; i < 4; i++) { double v = 3.5 + i * 5.7; cairo_move_to(cr, v, 2); cairo_line_to(cr, v, 22); cairo_move_to(cr, 2, v); cairo_line_to(cr, 22, v); }
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15);
    double p[][3] = { { 7, 6, 1.8 }, { 16, 9, 1.4 }, { 10, 16, 2.2 }, { 19, 19, 1.2 } };
    for (int i = 0; i < 4; i++) { cairo_new_path(cr); cairo_arc(cr, p[i][0], p[i][1], p[i][2], 0, 2 * M_PI); cairo_fill(cr); }
    cairo_set_source_rgb(cr, 0.2, 0.4, 0.9); cairo_set_line_width(cr, 1.4);
    for (int i = 0; i < 4; i++) { cairo_move_to(cr, p[i][0] - 4, p[i][1]); cairo_line_to(cr, p[i][0] + 4, p[i][1]); cairo_move_to(cr, p[i][0], p[i][1] - 4); cairo_line_to(cr, p[i][0], p[i][1] + 4); }
    cairo_stroke(cr);
}
static void icon_catalog(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.2, 0.4, 0.9); cairo_set_line_width(cr, 1.6);
    double p[][2] = { { 6, 7 }, { 17, 6 }, { 11, 15 }, { 19, 18 } };
    for (int i = 0; i < 4; i++) { cairo_move_to(cr, p[i][0] - 4, p[i][1]); cairo_line_to(cr, p[i][0] + 4, p[i][1]); cairo_move_to(cr, p[i][0], p[i][1] - 4); cairo_line_to(cr, p[i][0], p[i][1] + 4); }
    cairo_stroke(cr);
}
static void icon_align(cairo_t *cr) {
    cairo_set_line_width(cr, 1.3);
    cairo_set_source_rgb(cr, 0.45, 0.45, 0.5); cairo_rectangle(cr, 2.5, 2.5, 14, 12); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15); cairo_rectangle(cr, 7.5, 8.5, 14, 12); cairo_stroke(cr);
    cairo_move_to(cr, 4, 4); cairo_line_to(cr, 9, 10); cairo_stroke(cr);
    cairo_move_to(cr, 9, 10); cairo_line_to(cr, 5.5, 9.2); cairo_line_to(cr, 8.2, 6.5); cairo_close_path(cr); cairo_fill(cr);
    cairo_arc(cr, 14.5, 14.5, 1.6, 0, 2 * M_PI); cairo_fill(cr);
}
static void icon_measure(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.95, 0.5, 0.1);
    cairo_arc(cr, 12, 12, 2.4, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_line_width(cr, 1.5);
    cairo_rectangle(cr, 6.5, 6.5, 11, 11); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.1, 0.1, 0.15); cairo_set_line_width(cr, 1.2);
    cairo_move_to(cr, 12, 1); cairo_line_to(cr, 12, 5); cairo_move_to(cr, 12, 19); cairo_line_to(cr, 12, 23);
    cairo_move_to(cr, 1, 12); cairo_line_to(cr, 5, 12); cairo_move_to(cr, 19, 12); cairo_line_to(cr, 23, 12);
    cairo_stroke(cr);
}
static void icon_report(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.97, 0.97, 0.95); cairo_rectangle(cr, 4.5, 2.5, 15, 19); cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.3, 0.3, 0.35); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.2, 0.2, 0.25);
    for (int i = 0; i < 6; i++) { cairo_move_to(cr, 7, 6 + i * 2.6); cairo_line_to(cr, i == 0 ? 12 : 17, 6 + i * 2.6); }
    cairo_stroke(cr);
}

static void make_icons(void) {
    GtkIconFactory *fac = gtk_icon_factory_new();
    struct { const char *id; void (*draw)(cairo_t *); } I[] = {
        { "ag-detect", icon_detect }, { "ag-stars", icon_stars }, { "ag-blink", icon_blink },
        { "ag-night", icon_night }, { "ag-flipx", icon_flipx }, { "ag-plate", icon_plate }, { "ag-catalog", icon_catalog },
        { "ag-align", icon_align }, { "ag-measure", icon_measure }, { "ag-report", icon_report } };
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
    { "Reduce", "ag-plate", "_Reducir la placa", NULL, "Identificar las estrellas del catálogo y reducir la placa (R)", G_CALLBACK(act_reduce) },
    { "ReduceAll", NULL, "Reducir toda la s_erie", "<control>R", "Reducir la placa de todas las imágenes (Ctrl+R)", G_CALLBACK(act_reduce_all) },
    { "Center", NULL, "Centro _aproximado…", NULL, "Centro del campo cuando la cabecera no lo trae", G_CALLBACK(act_center) },
    { "Report", "ag-report", "Re_porte al MPC…", "<control>M", "Reporte de las mediciones (80 columnas o ADES)", G_CALLBACK(act_report) },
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
    { "Align", "ag-align", "A_linear la serie", NULL, "Alinear todas las imágenes con esta, para animarlas (A)", NULL, FALSE },
    { "Measure", "ag-measure", "_Medir el objeto", NULL, "Clic sobre el objeto en cada imagen (M)", NULL, FALSE },
    { "Catalog", "ag-catalog", "Mostrar el _catálogo", NULL, "Estrellas del catálogo sobre la imagen (C)", NULL, FALSE },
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
    "   <menuitem action='Reduce'/><menuitem action='ReduceAll'/><menuitem action='Catalog'/><menuitem action='Center'/><separator/>"
    "   <menuitem action='Prev'/><menuitem action='Next'/><menuitem action='Align'/><menuitem action='Blink'/><separator/>"
    "   <menuitem action='Measure'/><menuitem action='Report'/></menu>"
    "  <menu action='ViewMenu'><menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='Fit'/><menuitem action='Zoom1'/><separator/>"
    "   <menuitem action='FlipX'/><menuitem action='FlipY'/><separator/><menuitem action='Auto'/><separator/>"
    "   <menuitem action='Night'/><menuitem action='Full'/>"
    "   <menu action='ThemeMenu'><menuitem action='ThemeSystem'/><menuitem action='ThemeClassic'/></menu><separator/>"
    "   <menuitem action='Prefs'/></menu>"
    "  <menu action='HelpMenu'><menuitem action='Keys'/><menuitem action='About'/></menu>"
    " </menubar>"
    " <toolbar name='Tools'>"
    "  <toolitem action='Open'/><separator/>"
    "  <toolitem action='Detect'/><toolitem action='Reduce'/><toolitem action='Catalog'/><separator/>"
    "  <toolitem action='Align'/><toolitem action='Prev'/><toolitem action='Next'/><toolitem action='Blink'/><separator/>"
    "  <toolitem action='Measure'/><toolitem action='Report'/><separator/>"
    "  <toolitem action='ZoomIn'/><toolitem action='ZoomOut'/><toolitem action='Fit'/><toolitem action='Zoom1'/><separator/>"
    "  <toolitem action='Night'/><toolitem action='Full'/>"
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

static void fmt_cell(GtkTreeViewColumn *col, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer data) {
    int c = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(col), "col"));
    double v; gtk_tree_model_get(m, it, c, &v, -1);
    char b[48]; g_snprintf(b, sizeof b, (const char *)data, v);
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
    A.series_store = gtk_list_store_new(FC_NCOL, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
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
    text_col(A.series_view, "Placa", FC_PLATE, 1);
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

    /* reference stars of the plate */
    A.ref_store = gtk_list_store_new(RC_NCOL, G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_STRING);
    A.ref_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.ref_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.ref_view), TRUE);
    struct { const char *t; int c; const char *fmt; } rc[] = { { "#", RC_N, NULL }, { "x", RC_X, "%.2f" }, { "y", RC_Y, "%.2f" },
        { "Mag", RC_MAG, "%.2f" }, { "dAR\"", RC_DRA, "%+.2f" }, { "dDec\"", RC_DDEC, "%+.2f" }, { "Usada", RC_USED, NULL } };
    for (int i = 0; i < RC_NCOL; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        g_object_set(r, "xalign", rc[i].c == RC_USED ? 0.0 : 1.0, "ypad", 0, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new();
        gtk_tree_view_column_set_title(c, rc[i].t);
        gtk_tree_view_column_pack_start(c, r, TRUE);
        if (rc[i].fmt) gtk_tree_view_column_set_cell_data_func(c, r, fmt_cell, (gpointer)rc[i].fmt, NULL);
        else gtk_tree_view_column_add_attribute(c, r, "text", rc[i].c);
        g_object_set_data(G_OBJECT(c), "col", GINT_TO_POINTER(rc[i].c));
        gtk_tree_view_column_set_sort_column_id(c, rc[i].c);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(A.ref_view), c);
    }
    gtk_widget_set_tooltip_text(A.ref_view, "Estrellas del catálogo identificadas en la imagen, con su residuo (ajuste − catálogo).\n"
                                            "Las que superan el residuo máximo quedan fuera del ajuste (X roja en la imagen).");
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.ref_view), gtk_label_new("Referencia"));

    /* measurements of the moving object */
    GtkWidget *mb = gtk_vbox_new(FALSE, 3);
    GtkWidget *row = gtk_hbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(row), 2);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Objeto"), FALSE, FALSE, 0);
    A.desig_entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(A.desig_entry), 12);
    gtk_widget_set_tooltip_text(A.desig_entry, "Número (596), designación provisoria (2010 AB12) o un nombre provisorio propio");
    gtk_box_pack_start(GTK_BOX(row), A.desig_entry, TRUE, TRUE, 0);
    A.advance_check = gtk_check_button_new_with_label("Pasar a la siguiente");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.advance_check), A.auto_advance);
    gtk_widget_set_tooltip_text(A.advance_check, "Después de medir, mostrar la imagen siguiente de la serie");
    g_signal_connect(A.advance_check, "toggled", G_CALLBACK(on_advance), NULL);
    gtk_box_pack_start(GTK_BOX(row), A.advance_check, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mb), row, FALSE, FALSE, 0);
    A.meas_store = gtk_list_store_new(MC_NCOL, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                      G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    A.meas_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.meas_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.meas_view), TRUE);
    text_col(A.meas_view, "Objeto", MC_DESIG, 0);
    text_col(A.meas_view, "Im.", MC_IMAGE, 1);
    text_col(A.meas_view, "UT", MC_TIME, 0);
    text_col(A.meas_view, "AR", MC_RA, 0);
    text_col(A.meas_view, "Dec", MC_DEC, 0);
    text_col(A.meas_view, "Mag", MC_MAG, 1);
    text_col(A.meas_view, "SNR", MC_SNR, 1);
    g_signal_connect(A.meas_view, "row-activated", G_CALLBACK(on_meas_activated), NULL);
    gtk_box_pack_start(GTK_BOX(mb), scrolled(A.meas_view), TRUE, TRUE, 0);
    GtkWidget *bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 4);
    GtkWidget *del = gtk_button_new_with_mnemonic("_Borrar");
    gtk_button_set_image(GTK_BUTTON(del), gtk_image_new_from_stock(GTK_STOCK_DELETE, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(del, "clicked", G_CALLBACK(act_meas_delete), NULL);
    GtkWidget *rep_b = gtk_button_new_with_mnemonic("Re_porte…");
    gtk_activatable_set_related_action(GTK_ACTIVATABLE(rep_b), gtk_action_group_get_action(A.actions, "Report"));
    gtk_button_set_label(GTK_BUTTON(rep_b), "Reporte…");
    gtk_container_add(GTK_CONTAINER(bb), del);
    gtk_container_add(GTK_CONTAINER(bb), rep_b);
    gtk_box_pack_start(GTK_BOX(mb), bb, FALSE, FALSE, 2);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), mb, gtk_label_new("Mediciones"));
    A.notebook = nb;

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
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Reduce"), "Reducir");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Catalog"), "Catálogo");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Align"), "Alinear");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Measure"), "Medir");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Report"), "Reporte");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Prev"), "Anterior");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Next"), "Siguiente");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Fit"), "Completa");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Zoom1"), "1:1");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "FlipX"), "Espejo");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Night"), "Noche");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Full"), "Pantalla");
    g_signal_connect(gtk_action_group_get_action(A.actions, "Stars"), "toggled", G_CALLBACK(on_stars_toggle), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Blink"), "toggled", G_CALLBACK(on_blink), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Align"), "toggled", G_CALLBACK(on_align), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Measure"), "toggled", G_CALLBACK(on_measure_toggle), NULL);
    g_signal_connect(gtk_action_group_get_action(A.actions, "Catalog"), "toggled", G_CALLBACK(on_catalog_toggle), NULL);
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
    config_defaults(&A.cfg);
    catcache_init(&A.cc);
    A.auto_advance = 1;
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
