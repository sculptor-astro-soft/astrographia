/* Astrometria — astrometry of CCD images. Main window (GTK 2.24 + Cairo).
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
#include <time.h>
#include <unistd.h>

#include "about.h"
#include "cli.h"
#include "config.h"
#include "frame.h"
#include "reduce.h"
#include "report.h"
#include "platelog.h"
#include "orbreport.h"
#include "repcheck.h"
#include "hdrfixui.h"
#include "astfield.h"
#include "tasks.h"
#include "../core/timeconv.h"
#include "../core/photband.h"
#include "../core/track.h"
#include "../core/profile.h"
#include "version.h"
#include "splash.h"
#include "app_icon.h"
#include "sculptor_icons.h"
#include "splash_img.h"
#include "i18n.h"
#include "../core/sas_compat.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/astrometria"
#endif

enum { PRESET_AUTO, PRESET_FAINT, PRESET_BRIGHT, PRESET_MINMAX, PRESET_MANUAL };
enum { XF_LINEAR, XF_SQRT, XF_LOG, XF_ASINH };

static const char *PRESET_NAMES[] = { N_("Automático"), N_("Débil"), N_("Brillante"), N_("Mín/Máx"), N_("Manual") };
static const char *XF_NAMES[] = { N_("Lineal"), N_("Raíz"), N_("Logarítmica"), N_("Asinh") };

static struct {
    GtkWidget *win, *toolbar, *menubar, *status, *canvas, *left, *right, *hpaned_l, *hpaned_r;
    GtkWidget *series_view, *stars_view, *hdr_view, *info[3];
    GtkWidget *preset_combo, *xf_combo, *lo_spin, *hi_spin, *gamma_spin, *logy_check, *rel_check, *hstats, *histo_area;
    double hlo, hhi, hdrag_x, hdrag_lo, hdrag_hi;     /* histogram: range on view, dragging */
    unsigned hbins[1024];
    int hnb, hbins_ok, hdrag, huser;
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
    int fitted, flipx, flipy, rot, show_stars;   /* rot: quarter turns clockwise on the screen */
    int preset, xf;
    double man_lo, man_hi, rel_lo, rel_hi, gamma;
    int rel;

    cairo_surface_t *surf;     /* rendered image, without overlays */
    int surf_w, surf_h, dirty;

    /* mouse */
    int dragging, dragged;
    double drag_x, drag_y, drag_cx, drag_cy;
    double mx, my;             /* last cursor position, image coordinates */
    int mouse_in, measure_pending, sel;

    guint blink_id;
    int blink_ms, mem_mb, busy, cancel;
    int blink_speed;            /* index in BLINK_SPEEDS */
    int trailing, trail_k10;    /* trail mode; spacing of its points in tenths of FWHM */
    int tr_drag; double tr_sx0, tr_sy0, tr_sx1, tr_sy1;   /* the trail being drawn, screen coordinates */
    GtkWidget *cal_bar, *cal_lab;   /* notice: the series is not calibrated */
    GtkWidget *speed_combo;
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
    int uncal_ok;                 /* the observer chose to reduce uncalibrated images of this series anyway */
    GtkWidget *ref_view, *meas_view, *advance_check, *notebook;
    char last_desig[24];
    GtkListStore *ref_store, *meas_store;

    /* orbit: report files, the last orbit, and its predicted place on each image */
    GPtrArray *orb_files;
    int orb_use_meas, orb_ver;
    OrbitJob orb;
    int have_orb;
    struct { const Frame *f; int ver; double x, y, r; int ok; MpcEll ell; } pred[128];
    int npred;

    /* known asteroids (MPCORB / astorb) and own orbits on the images */
    MpcDb astdb;
    int astdb_ok;
    AstField af;
    int af_ok, af_stale, show_ast, ast_busy, ast_pending, ast_req_ver, ast_reopen_pending, ast_identify_after, ast_updating;
    int ast_sel, astc_ver;
    GQueue *jpl_q; int jpl_busy, unc_updating;
    GtkWidget *ell_cb[3];   /* covariances asked of JPL, one at a time; the other catalogue */
    struct { const Frame *f; int ver; double *xy; } astc[16];
    OrbitJob *own;
    int nown;
    GtkWidget *ast_scale, *ast_view, *ast_info;
    GtkListStore *ast_store;
} A;

static void detect_params(DetectParams *dp) { config_detect_params(&A.cfg, dp); }
static void ast_series_changed(void);

static void fill_refs(void);
static void fill_meas(void);
static void auto_align(void);
/* the band of the magnitudes measured on an image: that of its zero point */
static const char *frame_band(const Frame *f) {
    if (f->plate.band[0] && strcmp(f->plate.band, "?")) return f->plate.band;
    return strcmp(A.cc.cat.mag_band, "?") ? A.cc.cat.mag_band : "";
}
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
        if (frame_reload(f, err, sizeof err)) { say(_("No se pudo volver a leer %s: %s"), f->name, err); return 0; }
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

static void settings_path(char *path, size_t len) { g_snprintf(path, len, "%s/astrometria.ini", A.confdir); }

static void load_settings(void) {
    char path[1100]; settings_path(path, sizeof path);
    config_load(&A.cfg, path);
    GKeyFile *k = g_key_file_new();
    if (g_key_file_load_from_file(k, path, 0, NULL)) {
        GError *e = NULL;
#define GETI(grp, key, dst, lo, hi) do { int v_ = g_key_file_get_integer(k, grp, key, &e); if (!e && v_ >= (lo) && v_ <= (hi)) dst = v_; g_clear_error(&e); } while (0)
        GETI("app", "theme", A.theme, 0, 1);
        GETI("app", "blink_ms", A.blink_ms, 50, 10000);
        GETI("app", "blink_speed", A.blink_speed, 0, 3);
        GETI("app", "trail_spacing10", A.trail_k10, 10, 100);
        GETI("app", "memory_mb", A.mem_mb, 64, 65536);
        GETI("app", "auto_advance", A.auto_advance, 0, 1);
        GETI("view", "transfer", A.xf, 0, 3);
        GETI("view", "preset", A.preset, 0, 3);
        GETI("view", "flip_x", A.flipx, 0, 1);
        GETI("view", "flip_y", A.flipy, 0, 1);
        GETI("view", "rotation", A.rot, 0, 3);
        GETI("view", "relative", A.rel, 0, 1);
        { double g = g_key_file_get_double(k, "view", "gamma", &e); if (!e && g >= 0.1 && g <= 5) A.gamma = g; g_clear_error(&e); }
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
    g_key_file_set_integer(k, "app", "blink_speed", A.blink_speed);
    g_key_file_set_integer(k, "app", "trail_spacing10", A.trail_k10);
    g_key_file_set_integer(k, "app", "memory_mb", A.mem_mb);
    g_key_file_set_integer(k, "app", "auto_advance", A.auto_advance);
    g_key_file_set_string(k, "app", "last_dir", A.lastdir);
    g_key_file_set_integer(k, "view", "transfer", A.xf);
    g_key_file_set_integer(k, "view", "preset", A.preset == PRESET_MANUAL ? PRESET_AUTO : A.preset);
    g_key_file_set_integer(k, "view", "flip_x", A.flipx);
    g_key_file_set_integer(k, "view", "flip_y", A.flipy);
    g_key_file_set_integer(k, "view", "rotation", A.rot);
    g_key_file_set_integer(k, "view", "relative", A.rel);
    g_key_file_set_double(k, "view", "gamma", A.gamma);
    gsize len; char *data = g_key_file_to_data(k, &len, NULL);
    g_file_set_contents(path, data, (gssize)len, NULL);
    g_free(data); g_key_file_free(k);
}

static void apply_theme(void) {
    sculptor_toolbar_apply(A.toolbar, A.night);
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

/* same presets as Photometria */
static void frame_levels(const Frame *f, double *lo, double *hi) {
    switch (A.preset) {
    case PRESET_FAINT:  *lo = f->bg - 1 * f->sigma; *hi = f->bg + 3 * f->sigma; break;
    case PRESET_BRIGHT: *lo = f->p005; *hi = f->p9995; break;
    case PRESET_MINMAX: *lo = f->min; *hi = f->max; break;
    case PRESET_MANUAL:
        if (A.rel) { *lo = f->bg + A.rel_lo * f->sigma; *hi = f->bg + A.rel_hi * f->sigma; }
        else { *lo = A.man_lo; *hi = A.man_hi; }
        break;
    default:            *lo = f->bg - 2 * f->sigma; *hi = f->bg + 10 * f->sigma; break;
    }
    if (!(*hi > *lo)) *hi = *lo + 1;
}

static inline double transfer(double t);
/* transfer function and midtones: 0..1 -> 0..1 */
static double display_curve(double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    double v = transfer(t);
    return A.gamma > 0 && A.gamma != 1 ? pow(v, 1 / A.gamma) : v;
}

static void sync_level_widgets(void);
static void histo_new_frame(void);

/* ------------------------------------------------------------------ coordinates */

static void canvas_size(int *w, int *h) {
    *w = A.canvas->allocation.width; *h = A.canvas->allocation.height;
}

/* The orientation of the view: a screen offset (u, v) from an image offset (dx, dy) is
 * u = m[0] dx + m[1] dy, v = m[2] dx + m[3] dy, and back with the transpose (the entries are 0 and ±1).
 * The mirrors act on the image as it is, then the quarter turns clockwise. Only the view changes:
 * the pixels, the header, the WCS, the plate and every measurement stay in the coordinates of the file. */
static void view_m(double m[4]) {
    m[0] = A.flipx ? -1 : 1; m[1] = 0; m[2] = 0; m[3] = A.flipy ? 1 : -1;
    for (int k = 0; k < (A.rot & 3); k++) {      /* clockwise on the screen (y down): (u, v) -> (-v, u) */
        double n[4] = { -m[2], -m[3], m[0], m[1] };
        memcpy(m, n, sizeof n);
    }
}
/* screen offset -> image offset */
static void scr2d(double u, double v, double *dx, double *dy) {
    double m[4]; view_m(m);
    *dx = m[0] * u + m[2] * v; *dy = m[1] * u + m[3] * v;
}

/* Image coordinates (0-based, pixel centres at integers) of a canvas point, and back.
 * Without flipping or turning, row 0 is at the bottom, as in DS9 and the FITS convention. */
static void scr2img(double sx, double sy, double *ix, double *iy) {
    int w, h; canvas_size(&w, &h);
    double dx, dy; scr2d((sx - w / 2.0) / A.zoom, (sy - h / 2.0) / A.zoom, &dx, &dy);
    *ix = A.cx + dx; *iy = A.cy + dy;
}

static void img2scr(double ix, double iy, double *sx, double *sy) {
    int w, h; canvas_size(&w, &h);
    double m[4]; view_m(m);
    double dx = (ix - A.cx) * A.zoom, dy = (iy - A.cy) * A.zoom;
    *sx = w / 2.0 + m[0] * dx + m[1] * dy;
    *sy = h / 2.0 + m[2] * dx + m[3] * dy;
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
    double fw = A.rot & 1 ? f->h : f->w, fh = A.rot & 1 ? f->w : f->h;   /* turned a quarter, it lies the other way */
    A.zoom = fmin((double)w / fw, (double)h / fh) * 0.98;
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
    double ddx, ddy; scr2d((nx - sx) / A.zoom, (ny - sy) / A.zoom, &ddx, &ddy);
    A.cx += ddx; A.cy += ddy;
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
    static unsigned char lut[4097]; static int lut_xf = -1; static double lut_g = -1;
    if (lut_xf != A.xf || lut_g != A.gamma) {
        for (int i = 0; i <= 4096; i++) lut[i] = (unsigned char)lround(255 * display_curve(i / 4096.0));
        lut_xf = A.xf; lut_g = A.gamma;
    }
    int block = A.zoom < 1 ? (int)floor(1 / A.zoom) : 1;
    if (block > 16) block = 16;
    const float *d = f->im.data;
    Affine T; affine_identity(&T);
    if (use_align(f)) T = f->from_ref;
    for (int sy = 0; sy < h; sy++) {
        guint32 *row = (guint32 *)(buf + (size_t)sy * stride);
        double ix0, iy; scr2img(0, sy, &ix0, &iy);
        double dix, diy; scr2d(1 / A.zoom, 0, &dix, &diy);   /* one screen pixel to the right, in the image */
        /* frame coordinates along the row: affine in the screen x */
        double fx0 = T.a + T.b * ix0 + T.c * iy, fy0 = T.d + T.e * ix0 + T.f * iy;
        double dfx = T.b * dix + T.c * diy, dfy = T.e * dix + T.f * diy;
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

/* where the orbit puts the object on this image (cached per image and orbit) */
static int predicted_place(const Frame *f, double *x, double *y, double *r, MpcEll *ell) {
    if (!A.have_orb || !A.orb.ok || !f->solved || !f->have_time) return 0;
    for (int i = 0; i < A.npred; i++)
        if (A.pred[i].f == f && A.pred[i].ver == A.orb_ver) {
            *x = A.pred[i].x; *y = A.pred[i].y; *r = A.pred[i].r; if (ell) *ell = A.pred[i].ell; return A.pred[i].ok;
        }
    Site own; int own_ok = site_from_config(&A.cfg, &own);
    const Site *s = own_ok ? &own : &A.orb.eph_site;
    Ephem e; ephemeris(&A.orb.orb, s, f->et.jd_mid, &e);
    double rad, C[3] = { 0, 0, 0 };
    if (A.orb.orb.method == ORB_VAISALA) {
        rad = vaisala_spread(A.orb.o, A.orb.n, &A.orb.orb, s, f->et.jd_mid);
        vaisala_sky_cov(A.orb.o, A.orb.n, &A.orb.orb, s, f->et.jd_mid, C);   /* the same family, as an ellipse */
    } else {
        rad = 3 * fmax(e.sig_ra, e.sig_dec);
        C[0] = e.sig_ra * e.sig_ra; C[1] = e.sig_dec * e.sig_dec; C[2] = e.cov_ad;
    }
    MpcEll el; mpc_ell_from_cov(C, &el);
    int ok = isfinite(e.ra) && plate_sky2pix(&f->plate, e.ra, e.dec, x, y);
    *r = rad / fmax(f->plate.scale, 1e-3);           /* image pixels */
    if (ell) *ell = el;
    int k = A.npred < 128 ? A.npred++ : (int)(A.tick % 128);
    A.pred[k].f = f; A.pred[k].ver = A.orb_ver; A.pred[k].x = *x; A.pred[k].y = *y; A.pred[k].r = *r; A.pred[k].ok = ok; A.pred[k].ell = el;
    return ok;
}

static int draw_sky_ellipse(cairo_t *cr, const Frame *f, double x, double y, const MpcEll *e, double k, double de, double dn);
static void draw_prediction(cairo_t *cr, const Frame *f) {
    double x, y, r;
    MpcEll el;
    if (!predicted_place(f, &x, &y, &r, &el)) return;
    double sx, sy; f2s(f, x, y, &sx, &sy);
    double rs = r * A.zoom;
    if (A.night) cairo_set_source_rgb(cr, 0.8, 0, 0.3); else cairo_set_source_rgb(cr, 0.95, 0.35, 0.95);
    cairo_set_line_width(cr, 1.4);
    /* the uncertainty: the ellipse of the family of Väisälä or of the covariance of the fit; the circle if there is none */
    if (el.ok && draw_sky_ellipse(cr, f, x, y, &el, A.cfg.ell_sigma, 0, 0)) {
        double dash[] = { 5, 4 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    } else if (rs > 10 && rs < 20000) {
        double dash[] = { 5, 4 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_new_path(cr); cairo_arc(cr, sx, sy, rs, 0, 2 * M_PI); cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    }
    cairo_move_to(cr, sx - 12, sy); cairo_line_to(cr, sx - 4, sy); cairo_move_to(cr, sx + 4, sy); cairo_line_to(cr, sx + 12, sy);
    cairo_move_to(cr, sx, sy - 12); cairo_line_to(cr, sx, sy - 4); cairo_move_to(cr, sx, sy + 4); cairo_line_to(cr, sx, sy + 12);
    cairo_stroke(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    char t[64]; g_snprintf(t, sizeof t, _("%s (órbita)"), A.orb.o[0].desig);
    cairo_move_to(cr, sx + 14, sy + 14); cairo_show_text(cr, t);
}

static void draw_asteroids(cairo_t *cr, const Frame *f, int w, int h);
static void draw_all(cairo_t *cr, int w, int h) {
    if (A.dirty || !A.surf || A.surf_w != w || A.surf_h != h) { render_image(w, h); A.dirty = 0; }
    cairo_set_source_surface(cr, A.surf, 0, 0);
    cairo_paint(cr);
    Frame *f = cur_frame();
    if (!f) {
        cairo_set_source_rgb(cr, A.night ? 0.5 : 0.8, A.night ? 0 : 0.8, A.night ? 0 : 0.8);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 14);
        const char *msg = _("Archivo → Abrir imágenes… (Ctrl+O)");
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
                /* the points of a trail: small boxes, and the name once */
                int many = 0, first = 1;
                for (int j = 0; j < A.nmeas; j++)
                    if (j != i && A.meas[j].frame == f && !strcmp(A.meas[j].desig, m->desig)) { many = 1; if (j < i) first = 0; }
                double r = many ? 4 : 10;
                cairo_set_line_width(cr, many ? 1.2 : 1.6);
                cairo_rectangle(cr, sx - r, sy - r, 2 * r, 2 * r);
                cairo_stroke(cr);
                if (first) { cairo_move_to(cr, sx + r + 6, sy - r - 2); cairo_show_text(cr, m->desig); }
            } else {
                cairo_new_path(cr);
                cairo_arc(cr, sx, sy, 2.2, 0, 2 * M_PI);
                cairo_fill(cr);
            }
        }
    }
    draw_prediction(cr, f);
    draw_asteroids(cr, f, w, h);
    if (A.tr_drag) {   /* the trail being drawn */
        if (A.night) cairo_set_source_rgb(cr, 1, 0.2, 0.2); else cairo_set_source_rgb(cr, 0.3, 1, 0.4);
        cairo_set_line_width(cr, 1.5);
        double dash[] = { 4, 3 };
        cairo_set_dash(cr, dash, 2, 0);
        cairo_move_to(cr, A.tr_sx0, A.tr_sy0); cairo_line_to(cr, A.tr_sx1, A.tr_sy1); cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
        cairo_arc(cr, A.tr_sx0, A.tr_sy0, 3, 0, 2 * M_PI); cairo_fill(cr);
    }
    draw_north_east(cr, f, w, h);
    /* frame number while blinking or stepping */
    if (A.nfr > 1) {
        char al[48] = "";
        if (A.aligned && A.ref_frame) {
            int ri = 0; for (int i = 0; i < A.nfr; i++) if (A.fr[i] == A.ref_frame) ri = i;
            g_snprintf(al, sizeof al, _("  alineada con %d"), ri + 1);
        }
        char t[128]; g_snprintf(t, sizeof t, "%d/%d%s%s", A.cur + 1, A.nfr, al,
                               A.measuring ? _("  · medir: clic sobre el objeto") : "");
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
    char t[700], tm[48] = "", sc[64] = "", det[96] = "", pl[200] = "";
    if (f->have_time) { fmt_iso(f->et.jd_mid, tm, sizeof tm, 1); g_strlcat(tm, " UTC", sizeof tm); }
    else g_strlcpy(tm, _("sin fecha"), sizeof tm);
    double scale = frame_scale(f);
    if (scale > 0) g_snprintf(sc, sizeof sc, "  %.3f\"/px", scale);
    if (f->detected) g_snprintf(det, sizeof det, _("  %d estrellas, FWHM %.2f px"), f->nstars, f->fwhm);
    if (!f->solved && f->wcs.valid) g_snprintf(pl, sizeof pl, _("  │ placa: sin reducir (el WCS de la cabecera no trae constantes de placa: R)"));
    else if (!f->solved) g_snprintf(pl, sizeof pl, _("  │ placa: sin reducir (R)"));
    else if (f->solved && f->plate_from_header && f->plate.nref == 0)
        g_snprintf(pl, sizeof pl, _("  │ placa: de %s, orden %d (la cabecera no trae sus estrellas de referencia ni el rms)"), f->plate_by, f->plate.order);
    else if (f->solved) g_snprintf(pl, sizeof pl, _("  │ placa: orden %d, %d/%d ref., rms %.2f\" %.2f\"%s"), f->plate.order, f->plate.nused,
                              f->plate.nref, f->plate.rms_ra, f->plate.rms_dec, f->plate_from_header ? _(" (WCS guardado)") : "");
    char calt[48] = "";
    if (frame_uncalibrated(f->cal)) { calt[0] = ' '; calt[1] = ' '; frame_cal_text(f->cal, calt + 2, sizeof calt - 2); }
    g_snprintf(t, sizeof t, "%s  %.0f s  %s%s  %s%s%s%s", f->name, f->et.exptime, f->filter[0] ? f->filter : "—", calt, tm, sc, det, pl);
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
        g_snprintf(radec, sizeof radec, _("   AR %s  Dec %s%s"), a, b, f->solved ? "" : _(" (cabecera)"));
    }
    if (px >= 0 && py >= 0 && px < f->w && py < f->h)
        g_snprintf(l0, sizeof l0, _("x %7.1f  y %7.1f   valor %.1f%s"), fx + 1, fy + 1, f->im.data[(size_t)py * f->w + px], radec);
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
        g_snprintf(l1, sizeof l1, _("centro %.2f, %.2f   FWHM %.2f px%s   fondo %.1f ± %.1f   flujo %.0f   SNR %.1f%s%s"),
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
                                  "Blink", "ZoomIn", "ZoomOut", "Fit", "Zoom1", "Auto", "Reduce", "ReduceAll", "Measure", "Align", "HdrFix", NULL };
    for (int i = 0; needs_frame[i]; i++)
        gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, needs_frame[i]), f != NULL);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "ExportCsv"), f && f->detected);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Blink"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Prev"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Next"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Align"), A.nfr > 1);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Catalog"), f && f->solved);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Report"), A.nmeas > 0);
    gtk_action_set_sensitive(gtk_action_group_get_action(A.actions, "Identify"), A.nmeas > 0);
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
    histo_new_frame();
    fill_header();
    fill_stars();
    fill_refs();
    update_frame_info();
    select_series_row(i);
    update_sensitivity();
    { char *tt = g_strdup_printf("Sculptor Astrometria — %s", f->name); gtk_window_set_title(GTK_WINDOW(A.win), tt); g_free(tt); }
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

/* The filters of a series and the band each one is measured in. Returns how many bands there are; fills text
 * with "Clear (12) → G, R (3) → R" and maj with the band of most images. */
typedef struct { char label[40]; char band; int n; } FilterGroup;

static int filter_groups(Frame **fr, int n, FilterGroup *g, int maxg, int *ng) {
    *ng = 0;
    for (int i = 0; i < n; i++) {
        char lab[40];
        filter_label(fr[i]->filter, lab, sizeof lab);
        char b = config_photo_band(&A.cfg, fr[i]->filter);
        int k;
        for (k = 0; k < *ng; k++) if (!g_ascii_strcasecmp(g[k].label, lab) && g[k].band == b) break;
        if (k == *ng) { if (*ng == maxg) continue; snprintf(g[k].label, sizeof g[k].label, "%s", lab); g[k].band = b; g[k].n = 0; (*ng)++; }
        g[k].n++;
    }
    char seen[16] = ""; int nb = 0;
    for (int k = 0; k < *ng; k++) if (!strchr(seen, g[k].band) && nb < 15) { seen[nb++] = g[k].band; seen[nb] = 0; }
    return nb;
}

/* filters that give no broad-band photometry, for the message */
static void filter_doubts(FilterGroup *g, int ng, GString *out) {
    for (int k = 0; k < ng; k++) {
        FilterKind kd; filter_band(g[k].label, 'G', &kd);
        if (kd == FILT_NARROW) g_string_append_printf(out, _("El filtro %s es de banda angosta: la magnitud se calcula como si fuera sin filtro (%c) y no vale como fotometría.\n"), g[k].label, g[k].band);
        else if (kd == FILT_UNKNOWN) g_string_append_printf(out, _("No reconozco el filtro «%s»: se toma como sin filtro (%c).\n"), g[k].label, g[k].band);
        else if (kd == FILT_RGB) g_string_append_printf(out, _("El filtro %s es de un juego RGB: se reduce en %c, aproximadamente.\n"), g[k].label, g[k].band);
    }
}

/* What the headers of the series say about bias, dark and flat; a notice above the image when something is missing. */
static void check_calibration(void) {
    int none = 0, noflat = 0, nodark = 0;
    for (int i = 0; i < A.nfr; i++) {
        int c = A.fr[i]->cal;
        if (!(c & (CAL_BIAS | CAL_DARK | CAL_FLAT))) none++;
        else if (!(c & CAL_FLAT)) noflat++;
        else if (!(c & (CAL_BIAS | CAL_DARK))) nodark++;
    }
    int bad = none + noflat + nodark;
    if (!bad) { gtk_widget_hide(A.cal_bar); return; }
    GString *t = g_string_new(NULL);
    if (none == A.nfr) g_string_append_printf(t, _("<b>%s no están calibradas</b> (la cabecera no indica dark, bias ni flat)."),
                                              A.nfr == 1 ? _("La imagen") : _("Las imágenes"));
    else {
        g_string_append_printf(t, _("<b>Calibración incompleta</b> según la cabecera:"));
        if (none) g_string_append_printf(t, _(" %d sin calibrar;"), none);
        if (noflat) g_string_append_printf(t, _(" %d sin flat;"), noflat);
        if (nodark) g_string_append_printf(t, _(" %d sin dark ni bias;"), nodark);
        g_string_truncate(t, t->len - 1);
        g_string_append(t, ".");
    }
    g_string_append(t, _("\nConviene calibrarlas con Photometria antes de reducir la placa: hay detecciones falsas en píxeles calientes y la astrometría y la fotometría pierden precisión. Se puede reducir igual, después de un aviso."));
    gtk_label_set_markup(GTK_LABEL(A.cal_lab), t->str);
    g_string_free(t, TRUE);
    gtk_widget_show(A.cal_lab);
    gtk_widget_show(A.cal_bar);
}

static int hdrfix_count(void);
static void open_files(char **paths, int n) {
    GString *errs = g_string_new(NULL);
    Frame *keep = cur_frame();
    Frame **nw = g_new0(Frame *, n > 0 ? n : 1);
    int nn = 0;
    for (int i = 0; i < n; i++) {
        int dup = 0;
        for (int k = 0; k < A.nfr; k++) if (!strcmp(A.fr[k]->path, paths[i])) dup = 1;
        for (int k = 0; k < nn; k++) if (!strcmp(nw[k]->path, paths[i])) dup = 1;
        if (dup) continue;
        char err[512], warn[512];
        say(_("Leyendo %s…"), paths[i]);
        while (gtk_events_pending()) gtk_main_iteration();
        Frame *f = frame_open(paths[i], A.cfg.date_is_mid, err, sizeof err, warn, sizeof warn);
        if (!f) { g_string_append_printf(errs, "%s: %s\n", paths[i], err); continue; }
        frame_retime(f, A.cfg.date_is_mid, A.cfg.time_offset);
        frame_plate_from_header(f);       /* already solved (by us or another program): no catalogue needed */
        if (warn[0]) g_string_append_printf(errs, _("%s: aviso: %s\n"), paths[i], warn);
        nw[nn++] = f;
    }
    /* the filters: one band for the whole series is what one wants; a mixed series is accepted on purpose */
    char bandmsg[200] = "";
    if (nn) {
        int nall = A.nfr + nn;
        Frame **all = g_new(Frame *, nall);
        memcpy(all, A.fr, (size_t)A.nfr * sizeof(Frame *)); memcpy(all + A.nfr, nw, (size_t)nn * sizeof(Frame *));
        FilterGroup g[16]; int ng;
        int nb = filter_groups(all, nall, g, 16, &ng);
        g_free(all);
        int maj = 0;
        for (int k = 1; k < ng; k++) if (g[k].n > g[maj].n) maj = k;
        GString *doubt = g_string_new(NULL);
        filter_doubts(g, ng, doubt);
        if (nb > 1) {
            GString *t = g_string_new(NULL);
            for (int k = 0; k < ng; k++) g_string_append_printf(t, ngettext("%s   %s: %d imagen → banda %c\n", "%s   %s: %d imágenes → banda %c\n", g[k].n), k == maj ? "•" : " ", g[k].label, g[k].n, g[k].band);
            GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                                  _("La serie mezcla filtros"));
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
                _("%s\nCada imagen se mide en la banda de su filtro y el reporte lleva la banda de cada medición. "
                "Mezclar bandas en un mismo objeto no es lo ideal, pero a veces no queda otra antes que perder la observación.\n%s"),
                t->str, doubt->str);
            char only[96]; g_snprintf(only, sizeof only, _("Abrir solo las de %s"), g[maj].label);
            gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, only, 1, _("Abrir todas igual"), 2, NULL);
            gtk_dialog_set_default_response(GTK_DIALOG(d), 2);
            int resp = gtk_dialog_run(GTK_DIALOG(d));
            gtk_widget_destroy(d);
            if (resp == 1 || resp == GTK_RESPONSE_CANCEL || resp == GTK_RESPONSE_DELETE_EVENT) {
                int k2 = 0, dropped = 0;
                for (int i = 0; i < nn; i++) {
                    char lab[40]; filter_label(nw[i]->filter, lab, sizeof lab);
                    int same = config_photo_band(&A.cfg, nw[i]->filter) == g[maj].band && !g_ascii_strcasecmp(lab, g[maj].label);
                    if (resp == 1 && same) nw[k2++] = nw[i]; else { frame_free(nw[i]); dropped++; }
                }
                nn = k2;
                if (resp == 1) g_snprintf(bandmsg, sizeof bandmsg, ngettext(" · fotometría en banda %c (filtro %s); %d imagen con otro filtro no se abrió",
                                                   " · fotometría en banda %c (filtro %s); %d imágenes con otros filtros no se abrieron", dropped),
                                          g[maj].band, g[maj].label, dropped);
            } else g_snprintf(bandmsg, sizeof bandmsg, _(" · fotometría en bandas mezcladas"));
            g_string_free(t, TRUE);
        } else if (ng) {
            g_snprintf(bandmsg, sizeof bandmsg, _(" · fotometría en banda %c (filtro %s)"), g[0].band, g[0].label);
            if (doubt->len) {
                GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
                                                      _("Fotometría en banda %c"), g[0].band);
                gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", doubt->str);
                gtk_dialog_run(GTK_DIALOG(d));
                gtk_widget_destroy(d);
            }
        }
        g_string_free(doubt, TRUE);
    }
    int added = 0;
    for (int i = 0; i < nn; i++) {
        Frame *f = nw[i];
        A.fr = g_renew(Frame *, A.fr, A.nfr + 1);
        A.fr[A.nfr++] = f;
        f->last_use = ++A.tick;
        added++;
        frame_ready(f);       /* applies the memory budget */
    }
    g_free(nw);
    if (added) {
        qsort(A.fr, (size_t)A.nfr, sizeof(Frame *), cmp_frames);
        fill_series();
        int idx = 0;
        for (int k = 0; k < A.nfr; k++) if (A.fr[k] == keep) idx = k;
        A.cur = -1;
        show_frame(keep ? idx : 0);
        char fixmsg[160] = "";
        int nfix = hdrfix_count();
        if (nfix) g_snprintf(fixmsg, sizeof fixmsg, ngettext(" · a las cabeceras les falta %d dato que se puede deducir (Imagen → Sanear las cabeceras)",
                                                             " · a las cabeceras les faltan %d datos que se pueden deducir (Imagen → Sanear las cabeceras)", nfix), nfix);
        say(ngettext("%d imagen en la serie%s%s", "%d imágenes en la serie%s%s", A.nfr), A.nfr, bandmsg, fixmsg);
        ast_series_changed();
        check_calibration();
        auto_align();
    } else say(" ");
    if (errs->len) error_box(added ? _("Algunas imágenes tienen problemas") : _("No se pudo abrir"), errs->str);
    g_string_free(errs, TRUE);
    update_sensitivity();
}

/* After opening: how many things the header sanitization would add or fix (for the status line). */
static int hdrfix_count(void) {
    HfConfig hc;
    config_hfconfig(&A.cfg, &hc);
    int n = 0;
    for (int i = 0; i < A.nfr; i++) {
        HfList l = {0};
        hf_analyze(&A.fr[i]->im.hdr, A.fr[i]->w, A.fr[i]->h, &hc, &l);
        for (int j = 0; j < l.n; j++) if (l.it[j].kind != HF_NOTE) n++;
        hf_list_free(&l);
    }
    return n;
}

static void act_open(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Abrir imágenes FITS"), GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dlg), TRUE);
    if (A.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), A.lastdir);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Imágenes FITS"));
    const char *pats[] = { "*.fits", "*.fit", "*.fts", "*.FITS", "*.FIT", "*.FTS", "*.fits.gz", NULL };
    for (int i = 0; pats[i]; i++) gtk_file_filter_add_pattern(ff, pats[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), ff);
    GtkFileFilter *all = gtk_file_filter_new(); gtk_file_filter_set_name(all, _("Todos los archivos")); gtk_file_filter_add_pattern(all, "*");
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

static void check_calibration(void);
static void close_frame(int i) {
    if (i < 0 || i >= A.nfr) return;
    remove_meas_of(A.fr[i]);
    if (A.ref_frame == A.fr[i]) { A.aligned = 0; A.ref_frame = NULL; }
    for (int k = 0; k < 16; k++) if (A.astc[k].f == A.fr[i]) A.astc[k].f = NULL;
    frame_free(A.fr[i]);
    memmove(A.fr + i, A.fr + i + 1, (size_t)(A.nfr - i - 1) * sizeof(Frame *));
    A.nfr--;
    check_calibration();
    fill_series();
    fill_meas();
    if (A.nfr == 0) {
        A.cur = -1; A.sel = -1;
        A.aligned = 0;
        { GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Align"));
          A.updating = 1; gtk_toggle_action_set_active(t, FALSE); A.updating = 0; }
        fill_header(); fill_stars(); fill_refs(); update_frame_info();
        set_info(0, ""); set_info(1, "");
        gtk_window_set_title(GTK_WINDOW(A.win), "Sculptor Astrometria");
        update_sensitivity();
        rerender();
        return;
    }
    A.cur = -1;
    show_frame(i < A.nfr ? i : A.nfr - 1);
}

static void act_close(GtkAction *a, gpointer d) { (void)a; (void)d; close_frame(A.cur); }
static void act_close_all(GtkAction *a, gpointer d) { (void)a; (void)d; while (A.nfr) close_frame(A.nfr - 1); A.uncal_ok = 0; }

/* ------------------------------------------------------------------ detection */

static void detect_one(int i) {
    Frame *f = A.fr[i];
    if (!frame_ready(f)) return;
    DetectParams dp; detect_params(&dp);
    if (frame_detect(f, &dp)) { say(_("Sin memoria para detectar en %s"), f->name); return; }
    /* the plate still holds; only its link to the old star list is lost */
    for (int k = 0; k < f->nrefs; k++) f->refs[k].star = -1;
    if (!f->solved) f->aligned = 0;
    update_series_row(i);
}

static void act_detect(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || A.busy) return;
    say(_("Detectando estrellas en %s…"), f->name);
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
    say(_("%s: %d estrellas, FWHM mediana %.2f px (%.1f s)"), f->name, f->nstars, f->fwhm, (g_get_monotonic_time() - t0) / 1e6);
}

static void act_detect_all(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.nfr || A.busy) return;
    A.busy = 1; A.cancel = 0;
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        say(_("Detectando %d de %d: %s…   (Esc para cancelar)"), i + 1, A.nfr, A.fr[i]->name);
        while (gtk_events_pending()) gtk_main_iteration();
        detect_one(i);
        if (i == A.cur) { fill_stars(); update_frame_info(); redraw(); }
    }
    A.busy = 0;
    A.show_stars = 1;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Stars")), TRUE);
    frame_ready(cur_frame());
    fill_stars(); update_frame_info(); update_sensitivity(); rerender();
    say(A.cancel ? _("Detección cancelada") : _("Detección terminada en las %d imágenes"), A.nfr);
}

static void act_export_csv(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || !f->detected) return;
    GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Exportar estrellas (CSV)"), GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_SAVE,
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
        if (frame_write_csv(f, p)) error_box(_("No se pudo guardar"), p); else say(_("Guardado %s"), p);
        g_free(p);
    }
    gtk_widget_destroy(dlg);
}

static void act_export_png(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f) return;
    GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Exportar la vista (PNG)"), GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_SAVE,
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
        if (cairo_surface_write_to_png(s, p) != CAIRO_STATUS_SUCCESS) error_box(_("No se pudo guardar"), p); else say(_("Guardado %s"), p);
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

static const int BLINK_SPEEDS[4] = { 1, 2, 5, 10 };

static int blink_interval(void) {
    int ms = A.blink_ms / BLINK_SPEEDS[A.blink_speed < 0 || A.blink_speed > 3 ? 0 : A.blink_speed];
    return ms < 20 ? 20 : ms;
}

static void on_blink(GtkToggleAction *t, gpointer d) {
    (void)d;
    blink_stop();
    if (gtk_toggle_action_get_active(t) && A.nfr > 1) {
        A.blink_id = g_timeout_add((guint)blink_interval(), blink_tick, NULL);
        say(_("Blink %d×: %d imágenes cada %.2f s (B o Esc para parar)"), BLINK_SPEEDS[A.blink_speed], A.nfr, blink_interval() / 1000.0);
    }
}

/* the speed changed (from the menu, the toolbar or a key): a running blink follows at once */
static void set_blink_speed(int i) {
    if (i < 0 || i > 3) return;
    A.blink_speed = i;
    if (!A.updating) {
        A.updating = 1;
        if (A.speed_combo && gtk_combo_box_get_active(GTK_COMBO_BOX(A.speed_combo)) != i) gtk_combo_box_set_active(GTK_COMBO_BOX(A.speed_combo), i);
        char nm[16]; g_snprintf(nm, sizeof nm, "Speed%d", BLINK_SPEEDS[i]);
        GtkAction *ra = gtk_action_group_get_action(A.actions, nm);
        if (ra && !gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(ra))) gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(ra), TRUE);
        A.updating = 0;
    }
    GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Blink"));
    if (A.blink_id) on_blink(t, NULL);
    else say(_("Velocidad del blink: %d× (una imagen cada %.2f s)"), BLINK_SPEEDS[i], blink_interval() / 1000.0);
}

static void on_speed_radio(GtkRadioAction *a, GtkRadioAction *cur, gpointer d) {
    (void)a; (void)d;
    if (A.updating) return;
    set_blink_speed(gtk_radio_action_get_current_value(cur));
}

static void on_speed_combo(GtkComboBox *c, gpointer d) {
    (void)d;
    if (A.updating) return;
    set_blink_speed(gtk_combo_box_get_active(c));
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
static void act_auto(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    A.preset = PRESET_AUTO; A.huser = 0;
    histo_new_frame();
    rerender();
}

static void on_stars_toggle(GtkToggleAction *t, gpointer d) { (void)d; A.show_stars = gtk_toggle_action_get_active(t); redraw(); }
static void on_flipx(GtkToggleAction *t, gpointer d) { (void)d; A.flipx = gtk_toggle_action_get_active(t); rerender(); save_settings(); }
static void on_flipy(GtkToggleAction *t, gpointer d) { (void)d; A.flipy = gtk_toggle_action_get_active(t); rerender(); save_settings(); }

/* the orientation of the view, for every image of the series alike (only the view: see view_m) */
static void orient_say(void) {
    if (!A.rot && !A.flipx && !A.flipy) { say(_("Vista en la orientación del archivo (fila 1 abajo)")); return; }
    const char *m = A.flipx && A.flipy ? _(", espejada en los dos ejes") : A.flipx ? _(", espejo este-oeste") : A.flipy ? _(", invertida arriba-abajo") : "";
    if (A.rot == 3) say(_("Vista girada 90° en sentido antihorario%s. La imagen, la cabecera y el WCS no cambian."), m);
    else if (A.rot) say(_("Vista girada %d° en sentido horario%s. La imagen, la cabecera y el WCS no cambian."), 90 * (A.rot & 3), m);
    else say(_("Vista sin girar%s. La imagen, la cabecera y el WCS no cambian."), m);
}
static void set_orientation(int flipx, int flipy, int rot) {
    A.rot = rot & 3;
    /* the toggles run their own handlers; set the fields first so only one redraw counts */
    A.flipx = flipx; A.flipy = flipy;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "FlipX")), flipx);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "FlipY")), flipy);
    if (A.fitted) view_fit(); else rerender();
    save_settings();
}
static void act_rot_cw(GtkAction *a, gpointer d) { (void)a; (void)d; set_orientation(A.flipx, A.flipy, A.rot + 1); orient_say(); }
static void act_rot_ccw(GtkAction *a, gpointer d) { (void)a; (void)d; set_orientation(A.flipx, A.flipy, A.rot + 3); orient_say(); }
static void act_orient_reset(GtkAction *a, gpointer d) { (void)a; (void)d; set_orientation(0, 0, 0); orient_say(); }

static int sky2pix_any(const Frame *f, double ra, double dec, double *x, double *y);
/* north up and east to the left, as on the sky, from the plate or the WCS of the image shown */
static void act_north_up(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    Frame *f = cur_frame();
    if (!f || (!f->solved && !f->wcs.valid)) { say(_("Para poner el norte arriba hace falta la placa (R) o un WCS en la cabecera")); return; }
    double x0, y0, ra, dec, x1, y1, x2, y2;
    v2f(f, A.cx, A.cy, &x0, &y0);
    if (!frame_pix2sky(f, x0, y0, &ra, &dec)) return;
    double st = 30.0 / 3600;
    if (dec > 89) dec = 89;
    if (!sky2pix_any(f, ra, dec + st, &x1, &y1) || !sky2pix_any(f, ra + st / cos(dec * M_PI / 180), dec, &x2, &y2)) return;
    /* the directions in the coordinates of the view (the reference image when aligned) */
    double X0, Y0, X1, Y1, X2, Y2;
    f2v(f, x0, y0, &X0, &Y0); f2v(f, x1, y1, &X1, &Y1); f2v(f, x2, y2, &X2, &Y2);
    double nx = X1 - X0, ny = Y1 - Y0, ex = X2 - X0, ey = Y2 - Y0;
    double ln = hypot(nx, ny), le = hypot(ex, ey);
    if (ln <= 0 || le <= 0) return;
    nx /= ln; ny /= ln; ex /= le; ey /= le;
    /* of the eight orientations, the one with north closest to up and east closest to the left */
    int bfx = 0, brot = 0; double best = -1e9;
    int sfx = A.flipx, sfy = A.flipy, srot = A.rot;
    for (int fx = 0; fx < 2; fx++)
        for (int r = 0; r < 4; r++) {
            A.flipx = fx; A.flipy = 0; A.rot = r;
            double m[4]; view_m(m);
            double nv = m[2] * nx + m[3] * ny, eu = m[0] * ex + m[1] * ey;   /* up is v < 0, left is u < 0 */
            double sc = -nv - eu;
            if (sc > best + 1e-9) { best = sc; bfx = fx; brot = r; }
        }
    A.flipx = sfx; A.flipy = sfy; A.rot = srot;
    set_orientation(bfx, 0, brot);
    if (!brot && !bfx) say(_("Norte arriba y este a la izquierda: es la orientación del archivo"));
    else if (brot == 3) say(_("Norte arriba y este a la izquierda: vista girada 90° en sentido antihorario%s. La imagen, la cabecera y el WCS no cambian."),
                            bfx ? _(", espejo este-oeste") : "");
    else say(_("Norte arriba y este a la izquierda: vista girada %d° en sentido horario%s. La imagen, la cabecera y el WCS no cambian."),
             90 * brot, bfx ? _(", espejo este-oeste") : "");
}

static void on_night(GtkToggleAction *t, gpointer d) {
    tasks_set_night(gtk_toggle_action_get_active(t));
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

/* levels widgets: see build_histo() */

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
                           RC_DDEC, r->ddec, RC_USED, r->used ? (r->saturated ? _("sí (sat.)") : _("sí")) : "no", -1);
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

/* a new plate moves what was measured on that image: position, errors and magnitude again */
static void meas_refresh(void) {
    int changed = 0;
    for (int i = 0; i < A.nmeas; i++) {
        Meas *m = &A.meas[i];
        const Frame *f = m->frame;
        if (!f || !f->solved) continue;
        plate_pix2sky(&f->plate, m->x - 1, m->y - 1, &m->ra, &m->dec);
        if (m->flux > 0) m->mag = plate_mag(&f->plate, m->flux);
        m->sig_ra = hypot(f->plate.rms_ra, m->ex * f->plate.scale);
        m->sig_dec = hypot(f->plate.rms_dec, m->ey * f->plate.scale);
        g_strlcpy(m->band, frame_band(f), sizeof m->band);
        changed = 1;
    }
    if (changed) fill_meas();
}

static void after_solve_refresh(void) {
    Frame *f = cur_frame();
    meas_refresh();
    for (int i = 0; i < A.nfr; i++) update_series_row(i);
    fill_stars(); fill_refs(); update_frame_info(); update_sensitivity();
    if (f) select_series_row(A.cur);
    rerender();
}

static int ask_center(const char *why);

/* Uncalibrated images: Photometria calibrates them (dark, bias or overscan, flat); reducing them anyway needs a yes.
 * Asked once per series. 1 = go on. */
static int confirm_uncalibrated(void) {
    if (A.uncal_ok) return 1;
    int n = 0;
    for (int k = 0; k < A.nfr; k++) if (frame_uncalibrated(A.fr[k]->cal)) n++;
    if (!n) return 1;
    char *ph = g_find_program_in_path("photometria");
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s",
                                          _("Las imágenes no están calibradas"));
    char t[700];
    g_snprintf(t, sizeof t, ngettext("%d imagen de la serie no indica en la cabecera que se le haya restado el dark y el bias (o el overscan) "
                                     "ni dividido por el flat. Los píxeles calientes, el viñeteo y el polvo dan detecciones falsas, empeoran "
                                     "los centroides de las estrellas de referencia y sesgan la fotometría.\n\nLo correcto es calibrarla "
                                     "primero con Photometria (Calibración → Calibrar imágenes) y reducir la imagen calibrada.%s",
                                     "%d imágenes de la serie no indican en la cabecera que se les haya restado el dark y el bias (o el overscan) "
                                     "ni dividido por el flat. Los píxeles calientes, el viñeteo y el polvo dan detecciones falsas, empeoran "
                                     "los centroides de las estrellas de referencia y sesgan la fotometría.\n\nLo correcto es calibrarlas "
                                     "primero con Photometria (Calibración → Calibrar imágenes) y reducir las imágenes calibradas.%s", n),
               n, ph ? "" : _("\n\n(Photometria no está instalada en este equipo.)"));
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", t);
    gtk_dialog_add_button(GTK_DIALOG(q), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL);
    if (ph) gtk_dialog_add_button(GTK_DIALOG(q), _("Abrir en _Photometria"), 1);
    gtk_dialog_add_button(GTK_DIALOG(q), _("_Reducir igual"), 2);
    gtk_dialog_set_default_response(GTK_DIALOG(q), ph ? 1 : GTK_RESPONSE_CANCEL);
    int r = gtk_dialog_run(GTK_DIALOG(q));
    gtk_widget_destroy(q);
    if (r == 1 && ph) {
        gchar **argv = g_new0(gchar *, A.nfr + 2);
        argv[0] = ph;
        for (int k = 0; k < A.nfr; k++) argv[k + 1] = A.fr[k]->path;
        GError *e = NULL;
        if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e)) {
            error_box(_("No se pudo abrir Photometria"), e ? e->message : "");
            if (e) g_error_free(e);
        } else say(_("Imágenes abiertas en Photometria: al calibrarlas, abrí las calibradas aquí y reducí"));
        g_free(argv);
    }
    g_free(ph);
    if (r == 2) { A.uncal_ok = 1; return 1; }
    return 0;
}

static int reduce_one(int i, const double *hint, char *msg, size_t len) {
    A.orb_ver++;                  /* the plate changes: the predicted places of the orbit too */
    ast_series_changed();
    Frame *f = A.fr[i];
    if (!frame_ready(f)) { g_snprintf(msg, len, _("no se pudo leer la imagen")); return -1; }
    if (frame_uncalibrated(f->cal) && !confirm_uncalibrated()) { g_snprintf(msg, len, _("cancelado: imágenes sin calibrar")); return -2; }
    int had_wcs = f->wcs.valid && !wcs_solver(&f->im.hdr);   /* a bare WCS, without plate constants: replaced by the reduced plate */
    const double *h = hint ? hint : (A.have_hint ? A.hint : NULL);
    int r = reduce_frame(f, &A.cfg, &A.cc, h, msg, len);
    if (r == 0) {
        f->plate_from_header = 0;
        char extra[400] = "";
        if (A.cfg.write_log) {
            char lp[1200]; platelog_path_for(f, lp, sizeof lp);
            if (platelog_append(lp, f, &A.cc.cat, &A.cfg)) g_strlcat(extra, _("; no se pudo escribir el registro"), sizeof extra);
        }
        if (A.cfg.save_wcs || had_wcs) {
            char err[300];
            if (frame_save_wcs(f, A.cc.cat.name, A.cc.cat.mag_band, err, sizeof err)) {
                g_strlcat(extra, _("; WCS no guardado: "), sizeof extra); g_strlcat(extra, err, sizeof extra);
            } else g_strlcat(extra, _("; WCS guardado en la imagen"), sizeof extra);
        }
        g_strlcat(msg, extra, len);
        if (f == cur_frame()) fill_header();
    }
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
    say(_("Reduciendo %s (catálogo: %s)…"), f->name, A.cfg.cat_kind == CAT_VIZIER_GAIA ? A.cfg.vizier :
        A.cfg.cat_kind == CAT_UAST ? _("paquetes de Uranographia") : A.cfg.csv_path);
    busy_cursor(1);
    int r = reduce_one(A.cur, NULL, msg, sizeof msg);
    busy_cursor(0);
    if (r == -2) { say("%s", msg); return; }
    if (r && strstr(msg, "OBJCTRA") && ask_center(msg)) {
        busy_cursor(1);
        r = reduce_one(A.cur, NULL, msg, sizeof msg);
        busy_cursor(0);
    }
    if (r) { say("%s: %s", f->name, msg); error_box(_("No se pudo reducir la placa"), msg); }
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
        say(_("Reduciendo %d de %d: %s…   (Esc para cancelar)"), i + 1, A.nfr, A.fr[i]->name);
        while (gtk_events_pending()) gtk_main_iteration();
        char msg[400];
        int r = reduce_one(i, have ? hint : NULL, msg, sizeof msg);
        if (r == -2) { A.cancel = 1; break; }
        /* nothing says where the images point: ask once, then go on */
        if (r && !have && !A.have_hint && strstr(msg, "OBJCTRA")) {
            busy_cursor(0);
            if (ask_center(msg)) { busy_cursor(1); r = reduce_one(i, NULL, msg, sizeof msg); }
            else { A.cancel = 1; break; }
        }
        if (r) { bad++; g_string_append_printf(errs, "%s: %s\n", A.fr[i]->name, msg); continue; }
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
    say(_("Placa reducida en %d de %d imágenes%s"), ok, A.nfr, A.cancel ? _(" (cancelado)") : "");
    auto_align();
    if (bad) error_box(_("Algunas imágenes no se pudieron reducir"), errs->str);
    g_string_free(errs, TRUE);
}

/* centre of the field typed by hand, when the header has none */
static int ask_center(const char *why) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Centro del campo"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    GtkWidget *t = gtk_table_new(3, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    gtk_table_set_row_spacings(GTK_TABLE(t), 4); gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    GtkWidget *l = gtk_label_new(why ? why : _("Centro aproximado de las imágenes:"));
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
        } else error_box(_("No entiendo las coordenadas"), _("Ejemplo: AR 09 58 53, Dec +28 21 35"));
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
    if (!want) { A.aligned = 0; rerender(); say(_("Serie sin alinear")); return; }
    /* the reference is the image in the middle of the series (by time): the others move the least around it */
    Frame *ref = NULL;
    if (A.nfr >= 2) {
        double t0 = A.fr[0]->have_time ? A.fr[0]->et.jd_mid : 0, t1 = A.fr[A.nfr - 1]->have_time ? A.fr[A.nfr - 1]->et.jd_mid : 0;
        double mid = 0.5 * (t0 + t1), best = 1e30;
        for (int i = 0; i < A.nfr; i++) {
            double d = A.fr[i]->have_time && t0 > 0 && t1 > 0 ? fabs(A.fr[i]->et.jd_mid - mid) : fabs(i - (A.nfr - 1) / 2.0);
            if (d < best) { best = d; ref = A.fr[i]; }
        }
    }
    if (!ref || A.nfr < 2) { A.updating = 1; gtk_toggle_action_set_active(t, FALSE); A.updating = 0; return; }
    A.busy = 1; A.cancel = 0;
    busy_cursor(1);
    GString *errs = g_string_new(NULL);
    int ok = 0;
    /* images with a plate (reduced, or with a WCS in the header) are aligned through the sky;
     * the others by their stars, so they need detection */
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        if (A.fr[i]->detected || (A.fr[i]->solved && ref->solved)) continue;
        say(_("Detectando %d de %d para alinear…"), i + 1, A.nfr);
        while (gtk_events_pending()) gtk_main_iteration();
        detect_one(i);
    }
    for (int i = 0; i < A.nfr && !A.cancel; i++) {
        char msg[300];
        if (A.fr[i]->solved && ref->solved && align_frame_by_plate(A.fr[i], ref) == 0) { ok++; continue; }
        if (!A.fr[i]->detected) detect_one(i);
        if (!ref->detected) for (int k = 0; k < A.nfr; k++) if (A.fr[k] == ref) detect_one(k);
        if (align_frame(A.fr[i], ref, msg, sizeof msg)) g_string_append_printf(errs, "%s\n", msg);
        else ok++;
    }
    busy_cursor(0);
    A.busy = 0;
    A.ref_frame = ref;
    /* the view is centred on the reference image */
    A.zoom = 0; A.fitted = 1;
    view_fit();
    A.aligned = 1;
    frame_ready(cur_frame());
    rerender();
    say(_("Serie alineada con la imagen del medio (%s): %d de %d. Espacio / Retroceso para pasar, B para animar, S oculta los círculos."),
        ref->name, ok, A.nfr);
    if (errs->len) error_box(_("Algunas imágenes no se pudieron alinear"), errs->str);
    g_string_free(errs, TRUE);
}

/* With a plate (or WCS) on every image the series is aligned through the sky at once. */
static void auto_align(void) {
    if (A.nfr < 2 || A.aligned) return;
    for (int i = 0; i < A.nfr; i++) if (!A.fr[i]->solved) return;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Align")), TRUE);
}

/* ------------------------------------------------------------------ measuring the moving object */

static void auto_align(void);
static void step_frame(int dir);
static int nearest_star(const Frame *f, double ix, double iy, double maxd);

/* ------------------------------------------------------------------ confirming a mark
 *
 * Before an object is marked, a window shows it up close with its radial profile and its numbers, and warns
 * when it looks like the wrong thing: a catalogue star, something that does not move across the series, or a
 * point far from where the other measurements of the same object say it should be. */

#define PROF_MAX 6000

typedef struct {
    Frame *f;
    Star s;
    double click_x, click_y;
    double ra, dec, mag, scale;
    double r[PROF_MAX], v[PROF_MAX];
    int n;
    PsfFit mof;
    GtkWidget *combo, *pred, *cut, *prof;
} Confirm;

static double sky_dist_arcsec(double ra1, double dec1, double ra2, double dec2) { return ang_sep_deg(ra1, dec1, ra2, dec2) * 3600; }

/* names already used, most recent first */
static int known_names(char names[][24], int max) {
    int n = 0;
    for (int i = A.nmeas - 1; i >= 0 && n < max; i--) {
        int dup = 0;
        for (int k = 0; k < n; k++) if (!strcmp(names[k], A.meas[i].desig)) dup = 1;
        if (!dup) g_strlcpy(names[n++], A.meas[i].desig, 24);
    }
    return n;
}

static void next_free_name(char *out, size_t len) {
    for (int k = 1;; k++) {
        g_snprintf(out, len, "objeto#%d", k);
        int used = 0;
        for (int i = 0; i < A.nmeas; i++) if (!strcmp(A.meas[i].desig, out)) used = 1;
        if (!used) return;
    }
}

/* where the other measurements of this name put the object at this time (linear motion) */
static void update_prediction(Confirm *c) {
    const char *name = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(c->combo))));
    double t[64], x[64], y[64];
    int n = 0;
    for (int i = 0; i < A.nmeas && n < 64; i++) {
        const Meas *m = &A.meas[i];
        if (strcmp(m->desig, name) || m->frame == c->f) continue;
        double dra = m->ra - c->ra;
        if (dra > 180) dra -= 360;
        if (dra < -180) dra += 360;
        t[n] = (m->jd - c->f->et.jd_mid) * 1440.0;                       /* minutes from this image */
        x[n] = dra * cos(c->dec * M_PI / 180) * 3600; y[n] = (m->dec - c->dec) * 3600;   /* arcsec from this point */
        n++;
    }
    char buf[400];
    double tol = fmax(2.0, 1.5 * c->s.fwhm * c->scale);
    if (n == 0) g_snprintf(buf, sizeof buf, _("Primera medición de «%s»."), name);
    else if (n == 1) {
        double d = hypot(x[0], y[0]);
        g_snprintf(buf, sizeof buf, _("Hay otra medición de «%s», a %.1f\" de esta (%.1f min antes o después): con dos se verá el movimiento."),
                   name, d, fabs(t[0]));
    } else {
        double st = 0, sx = 0, sy = 0, stt = 0, stx = 0, sty = 0;
        for (int i = 0; i < n; i++) { st += t[i]; sx += x[i]; sy += y[i]; stt += t[i] * t[i]; stx += t[i] * x[i]; sty += t[i] * y[i]; }
        double den = n * stt - st * st;
        double vx = 0, vy = 0, x0 = sx / n, y0 = sy / n;
        if (fabs(den) > 1e-12) { vx = (n * stx - st * sx) / den; vy = (n * sty - st * sy) / den; x0 = (sx - vx * st) / n; y0 = (sy - vy * st) / n; }
        double d = hypot(x0, y0), rate = hypot(vx, vy), pa = fmod(atan2(vx, vy) * 180 / M_PI + 360, 360);
        if (d <= tol)
            g_snprintf(buf, sizeof buf, _("<span foreground='#2a8a2a'>✓ A %.1f\" de donde lo ponen las otras %d mediciones de «%s» "
                       "(se mueve %.2f\"/min hacia %.0f°).</span>"), d, n, name, rate, pa);
        else
            g_snprintf(buf, sizeof buf, _("<span foreground='#c03020' weight='bold'>⚠ Está a %.1f\" de donde lo ponen las otras %d mediciones de «%s» "
                       "(%.2f\"/min hacia %.0f°). ¿Es el mismo objeto?</span>"), d, n, name, rate, pa);
        gtk_label_set_markup(GTK_LABEL(c->pred), buf);
        return;
    }
    gtk_label_set_text(GTK_LABEL(c->pred), buf);
}

static void on_name_changed(GtkComboBox *cb, gpointer d) { (void)cb; update_prediction(d); }

static void on_new_name(GtkButton *b, gpointer d) {
    (void)b;
    Confirm *c = d;
    char name[24]; next_free_name(name, sizeof name);
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(c->combo))), name);
}

/* the object up close, with the current levels, the aperture, the sky annulus and the click */
static gboolean on_cut_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d) {
    (void)ev;
    Confirm *c = d;
    const Frame *f = c->f;
    int W = wd->allocation.width, H = wd->allocation.height;
    double half = fmax(12, 3.5 * c->s.fwhm);
    double z = fmin(W, H) / (2 * half);
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    unsigned char *buf = cairo_image_surface_get_data(sf);
    int stride = cairo_image_surface_get_stride(sf);
    double lo, hi; frame_levels(f, &lo, &hi);
    for (int sy = 0; sy < H; sy++) {
        guint32 *row = (guint32 *)(buf + (size_t)sy * stride);
        for (int sx = 0; sx < W; sx++) {
            double ddx, ddy; scr2d((sx - W / 2.0) / z, (sy - H / 2.0) / z, &ddx, &ddy);
            double ix = c->s.x + ddx, iy = c->s.y + ddy;
            int px = (int)floor(ix + 0.5), py = (int)floor(iy + 0.5);
            guint32 g = 0x20;
            if (px >= 0 && py >= 0 && px < f->w && py < f->h) {
                float v = f->im.data[(size_t)py * f->w + px];
                g = isfinite(v) ? (guint32)lround(255 * display_curve((v - lo) / (hi - lo))) : 0;
            }
            row[sx] = A.night ? g << 16 : (g << 16) | (g << 8) | g;
        }
    }
    cairo_surface_mark_dirty(sf);
    cairo_t *cr = gdk_cairo_create(wd->window);
    cairo_set_source_surface(cr, sf, 0, 0);
    cairo_paint(cr);
    double cx = W / 2.0, cy = H / 2.0;
    double rin = fmax(c->s.rap + 3, 2.5 * c->s.fwhm), rout = rin + fmax(6, 2 * c->s.fwhm);
    cairo_set_line_width(cr, 1.2);
    if (A.night) cairo_set_source_rgb(cr, 0.8, 0, 0); else cairo_set_source_rgb(cr, 0.3, 0.9, 0.4);
    cairo_arc(cr, cx, cy, c->s.rap * z, 0, 2 * M_PI); cairo_stroke(cr);
    double dash[2] = { 3, 3 };
    cairo_set_dash(cr, dash, 2, 0);
    if (!A.night) cairo_set_source_rgb(cr, 0.4, 0.6, 1);
    cairo_arc(cr, cx, cy, rin * z, 0, 2 * M_PI); cairo_stroke(cr);
    cairo_arc(cr, cx, cy, rout * z, 0, 2 * M_PI); cairo_stroke(cr);
    cairo_set_dash(cr, NULL, 0, 0);
    /* centroid */
    if (A.night) cairo_set_source_rgb(cr, 1, 0.2, 0.2); else cairo_set_source_rgb(cr, 1, 0.6, 0.1);
    cairo_move_to(cr, cx - 14, cy); cairo_line_to(cr, cx - 4, cy); cairo_move_to(cr, cx + 4, cy); cairo_line_to(cr, cx + 14, cy);
    cairo_move_to(cr, cx, cy - 14); cairo_line_to(cr, cx, cy - 4); cairo_move_to(cr, cx, cy + 4); cairo_line_to(cr, cx, cy + 14);
    cairo_stroke(cr);
    /* where the click was */
    double vm[4]; view_m(vm);
    double kdx = (c->click_x - c->s.x) * z, kdy = (c->click_y - c->s.y) * z;
    double kx = cx + vm[0] * kdx + vm[1] * kdy, ky = cy + vm[2] * kdx + vm[3] * kdy;
    cairo_set_source_rgb(cr, 0.6, 0.6, 0.6);
    cairo_move_to(cr, kx - 4, ky - 4); cairo_line_to(cr, kx + 4, ky + 4); cairo_move_to(cr, kx - 4, ky + 4); cairo_line_to(cr, kx + 4, ky - 4);
    cairo_stroke(cr);
    char t[64]; g_snprintf(t, sizeof t, _("%.0f×%.0f px"), 2 * half, 2 * half);
    cairo_set_font_size(cr, 10);
    cairo_set_source_rgb(cr, A.night ? 0.7 : 0.9, A.night ? 0 : 0.9, A.night ? 0 : 0.9);
    cairo_move_to(cr, 6, H - 6); cairo_show_text(cr, t);
    cairo_destroy(cr);
    cairo_surface_destroy(sf);
    return TRUE;
}

/* radial profile: the pixels, the Moffat fit and the half maximum */
static gboolean on_prof_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d) {
    (void)ev;
    Confirm *c = d;
    int W = wd->allocation.width, H = wd->allocation.height;
    cairo_t *cr = gdk_cairo_create(wd->window);
    GtkStyle *st = gtk_widget_get_style(wd);
    gdk_cairo_set_source_color(cr, &st->base[GTK_STATE_NORMAL]);
    cairo_paint(cr);
    double rmax = 0, vmin = INFINITY, vmax = -INFINITY;
    for (int i = 0; i < c->n; i++) { rmax = fmax(rmax, c->r[i]); vmin = fmin(vmin, c->v[i] - c->s.bg); vmax = fmax(vmax, c->v[i] - c->s.bg); }
    if (c->n == 0 || !(vmax > vmin)) { cairo_destroy(cr); return TRUE; }
    vmin = fmin(vmin, -0.05 * vmax);
    double L = 46, R = 8, T = 10, B = 26, pw = W - L - R, ph = H - T - B;
    #define PX(r) (L + (r) / rmax * pw)
    #define PY(v) (T + ph - ((v) - vmin) / (vmax * 1.05 - vmin) * ph)
    gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_INSENSITIVE]);
    cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, L + 0.5, T + 0.5, pw, ph); cairo_stroke(cr);
    cairo_move_to(cr, L, PY(0)); cairo_line_to(cr, L + pw, PY(0)); cairo_stroke(cr);
    /* aperture radius */
    double dash[2] = { 3, 3 };
    cairo_set_dash(cr, dash, 2, 0);
    cairo_set_source_rgb(cr, 0.3, 0.7, 0.4);
    if (c->s.rap < rmax) { cairo_move_to(cr, PX(c->s.rap), T); cairo_line_to(cr, PX(c->s.rap), T + ph); cairo_stroke(cr); }
    cairo_set_dash(cr, NULL, 0, 0);
    /* pixels */
    if (A.night) cairo_set_source_rgba(cr, 0.8, 0, 0, 0.7); else cairo_set_source_rgba(cr, 0.15, 0.25, 0.6, 0.6);
    for (int i = 0; i < c->n; i++) { cairo_arc(cr, PX(c->r[i]), PY(c->v[i] - c->s.bg), 1.4, 0, 2 * M_PI); cairo_fill(cr); }
    /* Moffat */
    if (c->mof.ok) {
        if (A.night) cairo_set_source_rgb(cr, 1, 0.3, 0.3); else cairo_set_source_rgb(cr, 0.95, 0.45, 0.05);
        cairo_set_line_width(cr, 1.8);
        for (int k = 0; k <= 200; k++) {
            double r = rmax * k / 200.0, v = psf_moffat_eval(&c->mof, r) - c->s.bg;
            if (k == 0) cairo_move_to(cr, PX(r), PY(v)); else cairo_line_to(cr, PX(r), PY(v));
        }
        cairo_stroke(cr);
        double hm = 0.5 * c->mof.amp + c->mof.sky - c->s.bg;
        cairo_set_line_width(cr, 1);
        cairo_set_dash(cr, dash, 2, 0);
        cairo_move_to(cr, L, PY(hm)); cairo_line_to(cr, PX(c->mof.fwhm / 2), PY(hm)); cairo_line_to(cr, PX(c->mof.fwhm / 2), PY(0));
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    }
    gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_NORMAL]);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9);
    char t[64];
    for (int k = 0; k <= 4; k++) {
        double r = rmax * k / 4;
        g_snprintf(t, sizeof t, "%.0f", r);
        cairo_move_to(cr, PX(r) - 4, T + ph + 12); cairo_show_text(cr, t);
    }
    g_snprintf(t, sizeof t, "%.0f", vmax); cairo_move_to(cr, 2, PY(vmax) + 4); cairo_show_text(cr, t);
    cairo_move_to(cr, 2, PY(0) + 4); cairo_show_text(cr, "0");
    cairo_move_to(cr, L + pw / 2 - 40, H - 3); cairo_show_text(cr, _("radio (px) — ADU sobre el fondo"));
    #undef PX
    #undef PY
    cairo_destroy(cr);
    return TRUE;
}

static void info_row(GtkWidget *t, int r, const char *k, const char *v) {
    GtkWidget *a = gtk_label_new(NULL), *b = gtk_label_new(v);
    char *mk = g_markup_printf_escaped("<b>%s</b>", k);
    gtk_label_set_markup(GTK_LABEL(a), mk); g_free(mk);
    gtk_misc_set_alignment(GTK_MISC(a), 1, 0.5); gtk_misc_set_alignment(GTK_MISC(b), 0, 0.5);
    gtk_label_set_selectable(GTK_LABEL(b), TRUE);
    gtk_table_attach(GTK_TABLE(t), a, 0, 1, (guint)r, (guint)r + 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), b, 1, 2, (guint)r, (guint)r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
}

/* Shows the measurement. Returns 1 and the chosen name if the user marks it. */
static int confirm_measure(Frame *f, const Star *s, double click_x, double click_y, char *desig, size_t dlen) {
    Confirm *c = g_new0(Confirm, 1);
    c->f = f; c->s = *s; c->click_x = click_x; c->click_y = click_y;
    plate_pix2sky(&f->plate, s->x, s->y, &c->ra, &c->dec);
    c->mag = plate_mag(&f->plate, s->flux);
    c->scale = f->plate.scale;
    c->n = radial_profile(&f->im, s->x, s->y, fmax(3 * s->fwhm, 8), c->r, c->v, PROF_MAX);
    psf_fit_moffat(c->r, c->v, c->n, s->bg, s->fwhm, &c->mof);

    int fi = 0; for (int i = 0; i < A.nfr; i++) if (A.fr[i] == f) fi = i;
    char title[300]; g_snprintf(title, sizeof title, _("Marcar el objeto — imagen %d de %d"), fi + 1, A.nfr);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    GtkWidget *mark = gtk_dialog_add_button(GTK_DIALOG(dlg), _("_Marcar"), GTK_RESPONSE_OK);
    gtk_button_set_image(GTK_BUTTON(mark), gtk_image_new_from_stock(GTK_STOCK_APPLY, GTK_ICON_SIZE_BUTTON));
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), vb, TRUE, TRUE, 0);

    /* name */
    GtkWidget *nb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(nb), gtk_label_new(_("Nombre provisorio")), FALSE, FALSE, 0);
    c->combo = gtk_combo_box_entry_new_text();
    char names[32][24]; int nn = known_names(names, 32);
    for (int i = 0; i < nn; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(c->combo), names[i]);
    GtkWidget *entry = gtk_bin_get_child(GTK_BIN(c->combo));
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    if (A.last_desig[0]) gtk_entry_set_text(GTK_ENTRY(entry), A.last_desig);
    else { char n0[24]; next_free_name(n0, sizeof n0); gtk_entry_set_text(GTK_ENTRY(entry), n0); }
    gtk_widget_set_tooltip_text(c->combo, _("Número (596), designación provisoria (2010 AB12) o un nombre propio; "
                                          "el mismo nombre en cada imagen para el mismo objeto"));
    gtk_box_pack_start(GTK_BOX(nb), c->combo, TRUE, TRUE, 0);
    GtkWidget *newb = gtk_button_new_with_mnemonic(_("_Otro objeto"));
    gtk_widget_set_tooltip_text(newb, _("Nombre nuevo: objeto#N"));
    g_signal_connect(newb, "clicked", G_CALLBACK(on_new_name), c);
    gtk_box_pack_start(GTK_BOX(nb), newb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), nb, FALSE, FALSE, 0);

    /* pictures */
    GtkWidget *pics = gtk_hbox_new(FALSE, 6);
    c->cut = gtk_drawing_area_new(); gtk_widget_set_size_request(c->cut, 230, 230);
    c->prof = gtk_drawing_area_new(); gtk_widget_set_size_request(c->prof, 330, 230);
    g_signal_connect(c->cut, "expose-event", G_CALLBACK(on_cut_expose), c);
    g_signal_connect(c->prof, "expose-event", G_CALLBACK(on_prof_expose), c);
    GtkWidget *f1 = gtk_frame_new(NULL), *f2 = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(f1), GTK_SHADOW_IN); gtk_frame_set_shadow_type(GTK_FRAME(f2), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(f1), c->cut); gtk_container_add(GTK_CONTAINER(f2), c->prof);
    gtk_box_pack_start(GTK_BOX(pics), f1, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pics), f2, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), pics, TRUE, TRUE, 0);

    /* numbers */
    GtkWidget *t = gtk_table_new(10, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 10); gtk_table_set_row_spacings(GTK_TABLE(t), 2);
    char v[256], a1[32], a2[32], tm[48];
    int r = 0;
    fmt_iso(f->et.jd_mid, tm, sizeof tm, 1);
    g_snprintf(v, sizeof v, _("%s   ·   %s UTC (mitad de %.0f s)"), f->name, tm, f->et.exptime);
    info_row(t, r++, _("Imagen"), v);
    g_snprintf(v, sizeof v, _("x %.2f ± %.2f   y %.2f ± %.2f px   (a %.1f px del clic)"), s->x + 1, s->ex, s->y + 1, s->ey, hypot(s->x - click_x, s->y - click_y));
    info_row(t, r++, _("Centroide"), v);
    fmt_ra(c->ra, a1, sizeof a1, 2); fmt_dec(c->dec, a2, sizeof a2, 1);
    g_snprintf(v, sizeof v, "%s   %s   (± %.2f\" ± %.2f\")", a1, a2, hypot(f->plate.rms_ra, s->ex * c->scale), hypot(f->plate.rms_dec, s->ey * c->scale));
    info_row(t, r++, _("AR, Dec"), v);
    if (isfinite(c->mag)) g_snprintf(v, sizeof v, _("%.2f ± %.2f %s   (punto cero %.2f ± %.2f, %d estrellas)"), c->mag, 1.0857 / fmax(s->snr, 1),
                                     frame_band(f), f->plate.zp, f->plate.zp_sig, f->plate.nzp);
    else g_snprintf(v, sizeof v, _("— (sin punto cero)"));
    info_row(t, r++, _("Magnitud"), v);
    g_snprintf(v, sizeof v, _("%.0f ADU en %.1f px de radio   ·   SNR %.1f   ·   pico %.0f ADU"), s->flux, s->rap, s->snr, s->peak);
    info_row(t, r++, _("Flujo"), v);
    g_snprintf(v, sizeof v, _("fondo %.1f ± %.1f ADU"), s->bg, s->bgsig);
    info_row(t, r++, _("Cielo"), v);
    if (c->mof.ok)
        g_snprintf(v, sizeof v, _("%.2f px (%.1f\")   ·   Moffat %.2f px, β %.1f   ·   estrellas de la imagen %.2f px"),
                   s->fwhm, s->fwhm * c->scale, c->mof.fwhm, c->mof.beta, f->fwhm);
    else g_snprintf(v, sizeof v, _("%.2f px (%.1f\")   ·   estrellas de la imagen %.2f px"), s->fwhm, s->fwhm * c->scale, f->fwhm);
    info_row(t, r++, "FWHM", v);
    g_snprintf(v, sizeof v, "%s%s%s%s", s->flags & STAR_ELONGATED ? _("alargada  ") : _("redonda  "),
               s->flags & STAR_SATURATED ? "· SATURADA  " : "", s->flags & STAR_EDGE ? _("· cerca del borde  ") : "",
               s->flags & STAR_NOFIT ? _("· sin ajuste gaussiano") : "");
    info_row(t, r++, _("Forma"), v);
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);

    /* checks */
    GString *warn = g_string_new(NULL);
    if (A.cc.loaded) {
        double best = 1e9, bm = 0;
        for (int i = 0; i < A.cc.cat.n; i++) {
            double dd = sky_dist_arcsec(c->ra, c->dec, A.cc.cat.s[i].ra, A.cc.cat.s[i].dec);
            if (dd < best) { best = dd; bm = A.cc.cat.s[i].mag; }
        }
        if (best < fmax(2.0, 0.5 * s->fwhm * c->scale))
            g_string_append_printf(warn, _("⚠ Coincide con una estrella del catálogo (mag %.1f, a %.1f\").\n"), bm, best);
    }
    if (f->phot_note[0]) g_string_append_printf(warn, _("⚠ Fotometría: %s.\n"), f->phot_note);
    for (int i = 0; i < A.nmeas; i++)
        if (!strcmp(A.meas[i].desig, desig) && A.meas[i].band[0] && strcmp(A.meas[i].band, frame_band(f))) {
            g_string_append_printf(warn, _("⚠ Las mediciones anteriores de %s están en banda %s y esta en %s.\n"), desig, A.meas[i].band, frame_band(f));
            break;
        }
    int checked = 0, found = 0;
    for (int i = 0; i < A.nfr; i++) {
        Frame *g = A.fr[i];
        if (g == f || !g->detected) continue;
        double gx, gy;
        if (g->solved && f->solved) { if (!plate_sky2pix(&g->plate, c->ra, c->dec, &gx, &gy)) continue; }
        else if (use_align(g) && use_align(f)) { double X, Y; affine_apply(&f->to_ref, s->x, s->y, &X, &Y); affine_apply(&g->from_ref, X, Y, &gx, &gy); }
        else continue;
        if (gx < 0 || gy < 0 || gx >= g->w || gy >= g->h) continue;
        checked++;
        for (int k = 0; k < g->nstars; k++)
            if (hypot(g->stars[k].x - gx, g->stars[k].y - gy) < fmax(1.5, 0.5 * s->fwhm)) { found++; break; }
    }
    if (checked >= 2 && found * 2 >= checked)
        g_string_append_printf(warn, _("⚠ Hay algo en el mismo lugar en %d de %d imágenes: parece fijo, no un objeto que se mueve.\n"), found, checked);
    else if (checked >= 2)
        g_string_append_printf(warn, _("✓ No está en ese lugar en %d de las otras %d imágenes: se mueve.\n"), checked - found, checked);
    if (s->flags & STAR_SATURATED) g_string_append(warn, _("⚠ Está saturado: la posición es menos precisa.\n"));
    if (s->snr < 10) g_string_append_printf(warn, _("⚠ Señal débil (SNR %.1f).\n"), s->snr);
    if (s->fwhm < 0.6 * f->fwhm) g_string_append(warn, _("⚠ Mucho más fino que las estrellas: ¿píxel caliente o rayo cósmico?\n"));
    if (warn->len) {
        if (warn->str[warn->len - 1] == '\n') g_string_truncate(warn, warn->len - 1);
        GtkWidget *wl = gtk_label_new(warn->str);
        gtk_misc_set_alignment(GTK_MISC(wl), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), wl, FALSE, FALSE, 0);
    }
    g_string_free(warn, TRUE);
    c->pred = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(c->pred), TRUE);
    gtk_misc_set_alignment(GTK_MISC(c->pred), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), c->pred, FALSE, FALSE, 0);
    update_prediction(c);
    g_signal_connect(c->combo, "changed", G_CALLBACK(on_name_changed), c);

    gtk_widget_show_all(dlg);
    gtk_widget_grab_focus(entry);
    int ok = 0;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        char name[64];
        g_strlcpy(name, gtk_entry_get_text(GTK_ENTRY(entry)), sizeof name);
        g_strstrip(name);
        if (!name[0]) next_free_name(name, sizeof name);
        g_strlcpy(desig, name, dlen);
        ok = 1;
    }
    gtk_widget_destroy(dlg);
    g_free(c);
    return ok;
}

/* measurements of an object on an image: added and removed in one place */
static void meas_remove(const Frame *f, const char *desig) {
    int k = 0;
    for (int i = 0; i < A.nmeas; i++) if (!(A.meas[i].frame == f && !strcmp(A.meas[i].desig, desig))) A.meas[k++] = A.meas[i];
    A.nmeas = k;
}

/* x, y from 0; jd UTC; ex, ey: 1-sigma error of the position in px */
static Meas *meas_add(Frame *f, const char *desig, double x, double y, double jd, double flux, double snr, double fwhm, double ex, double ey) {
    A.meas = g_renew(Meas, A.meas, A.nmeas + 1);
    Meas *m = &A.meas[A.nmeas++];
    memset(m, 0, sizeof *m);
    g_strlcpy(m->desig, desig, sizeof m->desig);
    g_strlcpy(m->image, f->name, sizeof m->image);
    m->frame = f;
    m->jd = jd;
    m->x = x + 1; m->y = y + 1;
    plate_pix2sky(&f->plate, x, y, &m->ra, &m->dec);
    m->mag = flux > 0 ? plate_mag(&f->plate, flux) : NAN;
    m->flux = flux; m->ex = ex; m->ey = ey;
    m->snr = snr; m->fwhm = fwhm;
    double sc = f->plate.scale;
    m->sig_ra = hypot(f->plate.rms_ra, ex * sc);
    m->sig_dec = hypot(f->plate.rms_dec, ey * sc);
    g_strlcpy(m->band, frame_band(f), sizeof m->band);
    g_strlcpy(m->catalog, A.cc.cat.name, sizeof m->catalog);
    return m;
}

static void measure_object(Frame *f, double x, double y) {
    if (!f->im.data && !frame_ready(f)) return;
    DetectParams p; detect_params(&p); detect_params_from_header(&p, &f->im);
    if (A.cfg.saturation > 0) p.satlevel = A.cfg.saturation;
    /* a click a few screen pixels off must still find the object: start from the nearest detection, or from the
     * brightest pixel around the click (the radius grows when the image is shown small) */
    double reach = fmax(fmax(8, 2 * (f->detected ? f->fwhm : 3)), 7 / A.zoom);
    double sx0 = x, sy0 = y;
    if (f->detected) {
        int k = nearest_star(f, x, y, reach);
        if (k >= 0) { sx0 = f->stars[k].x; sy0 = f->stars[k].y; }
    }
    if (sx0 == x && sy0 == y) {
        double best = -INFINITY;
        int r = (int)ceil(reach);
        for (int yy = (int)y - r; yy <= (int)y + r; yy++)
            for (int xx = (int)x - r; xx <= (int)x + r; xx++) {
                if (xx < 1 || yy < 1 || xx >= f->w - 1 || yy >= f->h - 1 || hypot(xx - x, yy - y) > reach) continue;
                /* 3x3 sum: a hot pixel does not win over a star */
                double sum = 0;
                for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) sum += f->im.data[(size_t)(yy + j) * f->w + xx + i];
                if (sum > best) { best = sum; sx0 = xx; sy0 = yy; }
            }
    }
    Star s;
    if (star_measure(&f->im, f->detected ? &f->mesh : NULL, sx0, sy0, &p, &s) || s.snr < 3 || hypot(s.x - x, s.y - y) > reach + 2 * s.fwhm) {
        say(_("No hay un objeto medible ahí"));
        return;
    }
    if (!f->solved) {
        char msg[400];
        say(_("Reduciendo la placa de %s para medir…"), f->name);
        busy_cursor(1);
        int r = reduce_one(A.cur, NULL, msg, sizeof msg);
        busy_cursor(0);
        if (r) { error_box(_("Para medir hace falta reducir la placa"), msg); return; }
        after_solve_refresh();
    }
    if (!f->have_time) { error_box(_("La imagen no tiene fecha"), _("Falta DATE-OBS en la cabecera.")); return; }
    char desig[24];
    if (!confirm_measure(f, &s, x, y, desig, sizeof desig)) { say(_("No se marcó nada")); return; }
    g_strlcpy(A.last_desig, desig, sizeof A.last_desig);
    /* one measurement per object and image: a new click replaces it (also the points of a trail) */
    meas_remove(f, desig);
    Meas *m = meas_add(f, desig, s.x, s.y, f->et.jd_mid, s.flux, s.snr, s.fwhm, s.ex, s.ey);
    char ra[32], dec[32];
    fmt_ra(m->ra, ra, sizeof ra, 2); fmt_dec(m->dec, dec, sizeof dec, 1);
    say(_("%s en %s: AR %s  Dec %s  mag %.2f  SNR %.0f  (±%.2f\" ±%.2f\")"), desig, f->name, ra, dec, m->mag, m->snr, m->sig_ra, m->sig_dec);
    fill_meas();
    update_sensitivity();
    redraw();
    if (A.auto_advance && A.cur < A.nfr - 1) step_frame(1);
}

/* ------------------------------------------------------------------ following the object, and trails */

static void toggle(const char *name);
static void act_reduce_all(GtkAction *a, gpointer d);

static void on_track_toggle(GtkCellRendererToggle *r, gchar *path, gpointer d) {
    (void)r;
    GtkListStore *st = d;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(st), &it, path)) return;
    gboolean on; gtk_tree_model_get(GTK_TREE_MODEL(st), &it, 0, &on, -1);
    gtk_list_store_set(st, &it, 0, !on, -1);
}

/* One frame of coordinates for the whole series where a uniform motion is a straight line: the plane tangent
 * to the sky at the object (arcsec) when the images have a plate, else the pixels of the reference image. */
typedef struct { int sky; double ra0, dec0; } Common;

static double frame_unit(const Common *c, const Frame *f) { return c->sky ? fmax(f->plate.scale, 1e-6) : 1.0; }   /* common units per px */

static int to_common(const Common *c, const Frame *f, double x, double y, double *X, double *Y) {
    if (c->sky) {
        double ra, dec;
        plate_pix2sky(&f->plate, x, y, &ra, &dec);
        double a = (ra - c->ra0) * M_PI / 180, d = dec * M_PI / 180, d0 = c->dec0 * M_PI / 180;
        double den = sin(d) * sin(d0) + cos(d) * cos(d0) * cos(a);
        if (den <= 0) return 0;
        *X = cos(d) * sin(a) / den * 206264.806;
        *Y = (sin(d) * cos(d0) - cos(d) * sin(d0) * cos(a)) / den * 206264.806;
        return 1;
    }
    if (!f->aligned) return 0;
    affine_apply(&f->to_ref, x, y, X, Y);
    return 1;
}

static int from_common(const Common *c, const Frame *f, double X, double Y, double *x, double *y) {
    if (c->sky) {
        double xi = X / 206264.806, eta = Y / 206264.806, d0 = c->dec0 * M_PI / 180;
        double den = cos(d0) - eta * sin(d0);
        double ra = c->ra0 + atan2(xi, den) * 180 / M_PI;
        double dec = atan2(sin(d0) + eta * cos(d0), hypot(xi, den)) * 180 / M_PI;
        return plate_sky2pix(&f->plate, ra, dec, x, y);
    }
    if (!f->aligned) return 0;
    affine_apply(&f->from_ref, X, Y, x, y);
    return 1;
}

/* the frame the series can be followed in, or 0 with the reason */
static int choose_common(Common *c, const Meas *m0, char *why, size_t len) {
    int solved = 0;
    for (int i = 0; i < A.nfr; i++) if (A.fr[i]->solved) solved++;
    memset(c, 0, sizeof *c);
    if (solved == A.nfr) { c->sky = 1; c->ra0 = m0->ra; c->dec0 = m0->dec; return 1; }
    if (A.aligned) {
        int al = 0;
        for (int i = 0; i < A.nfr; i++) if (A.fr[i]->aligned) al++;
        if (al == A.nfr) return 1;
    }
    g_snprintf(why, len, _("Para seguir el objeto hacen falta las placas de toda la serie (Ctrl+R) o la serie alineada (A)."));
    return 0;
}

typedef struct {
    Frame *f;
    int ok, trailed;
    double x, y;              /* measured (px from 0) or predicted */
    double off;               /* from the prediction, arcsec (or px) */
    Star s;
    Trail tr;
    int npts;
    double px[64], py[64], pf[64];
    char note[96];
} TrackRow;

static double trail_spacing_px(const Frame *f, const Trail *tr) {
    double fw = tr && tr->sigma > 0 ? 2.3548 * tr->sigma : (f->fwhm > 0 ? f->fwhm : 3);
    return A.trail_k10 / 10.0 * fw;
}

/* Adds the measurements of a trail: one per point, at the time the object was there. */
static int add_trail_meas(Frame *f, const char *desig, const Trail *tr, int npts, const double *px, const double *py, const double *pf) {
    meas_remove(f, desig);
    double t0 = f->et.jd_start, dur = f->et.exptime / 86400.0;
    for (int i = 0; i < npts; i++) {
        double ex, ey; trail_point_error(tr, pf[i], &ex, &ey);
        meas_add(f, desig, px[i], py[i], t0 + pf[i] * dur, tr->flux, tr->snr, 2.3548 * tr->sigma, ex, ey);
    }
    return npts;
}

static void act_track(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (A.nfr < 2 || A.busy) return;
    const char *desig = A.last_desig[0] ? A.last_desig : "objeto#1";
    /* what is known of the object */
    int nm = 0, mi = -1;
    for (int i = 0; i < A.nmeas; i++) if (!strcmp(A.meas[i].desig, desig)) { nm++; if (mi < 0 || A.meas[i].frame == cur_frame()) mi = i; }
    if (!nm) {
        error_box(_("Primero marcá el objeto"), _("Medí el objeto en una imagen (M y clic sobre él); después F lo sigue en el resto de la serie."));
        return;
    }
    Common c; char why[300];
    if (!choose_common(&c, &A.meas[mi], why, sizeof why)) {
        GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                              _("Para seguir el objeto hace falta reducir toda la serie"));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", _("Con la placa de cada imagen se sabe dónde está el "
                                                 "objeto en todas. ¿Reducir las que faltan ahora?"));
        gtk_dialog_add_buttons(GTK_DIALOG(q), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("_Reducir y seguir"), GTK_RESPONSE_OK, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(q), GTK_RESPONSE_OK);
        int resp = gtk_dialog_run(GTK_DIALOG(q));
        gtk_widget_destroy(q);
        if (resp != GTK_RESPONSE_OK) return;
        act_reduce_all(NULL, NULL);
        for (mi = -1, nm = 0; nm < A.nmeas; nm++) if (!strcmp(A.meas[nm].desig, desig)) { if (mi < 0 || A.meas[nm].frame == cur_frame()) mi = nm; }
        if (mi < 0) return;
        if (!choose_common(&c, &A.meas[mi], why, sizeof why)) { error_box(_("No se puede seguir el objeto"), why); return; }
    }
    busy_cursor(1);
    /* detections on every image (they tell stars from the moving object) */
    for (int i = 0; i < A.nfr; i++)
        if (!A.fr[i]->detected) { say(_("Detectando en %s…"), A.fr[i]->name); while (gtk_events_pending()) gtk_main_iteration(); detect_one(i); }
    /* the motion: a straight line through the measurements, or searched from the only one */
    double *mt = g_new(double, A.nmeas + A.nfr + 1), *mx = g_new(double, A.nmeas + A.nfr + 1), *my = g_new(double, A.nmeas + A.nfr + 1);
    int n = 0;
    double tref = A.meas[mi].jd;
    for (int i = 0; i < A.nmeas; i++) {
        const Meas *m = &A.meas[i];
        if (strcmp(m->desig, desig)) continue;
        if (to_common(&c, m->frame, m->x - 1, m->y - 1, &mx[n], &my[n])) { mt[n] = m->jd; n++; }
    }
    double x0, y0, vx = 0, vy = 0;
    int nfr_meas = 0;
    { const void *seen[512]; int ns = 0;
      for (int i = 0; i < A.nmeas; i++) if (!strcmp(A.meas[i].desig, desig)) {
          int k; for (k = 0; k < ns; k++) if (seen[k] == A.meas[i].frame) break;
          if (k == ns && ns < 512) seen[ns++] = A.meas[i].frame; }
      nfr_meas = ns; }
    double fwref = A.meas[mi].fwhm > 0 ? A.meas[mi].fwhm : 3;
    double tol = fmax(3.0, 2 * fwref) * frame_unit(&c, (Frame *)A.meas[mi].frame);
    const char *how;
    /* two times are enough: two images, or the points of one trail */
    double tmin = INFINITY, tmax = -INFINITY;
    for (int i = 0; i < n; i++) { tmin = fmin(tmin, mt[i]); tmax = fmax(tmax, mt[i]); }
    if (n >= 2 && tmax - tmin > 1.0 / 86400 && isfinite(track_fit(mt, mx, my, n, tref, &x0, &y0, &vx, &vy)))
        how = nfr_meas >= 2 ? _("recta por las mediciones") : _("el de la traza");
    else {
        x0 = mx[0]; y0 = my[0]; tref = mt[0];
        /* candidates: detections that do not stay put */
        TrackXY **cand = g_new0(TrackXY *, A.nfr);
        int *nc = g_new0(int, A.nfr);
        double *tf = g_new(double, A.nfr);
        double span = 0, diag = 0;
        for (int i = 0; i < A.nfr; i++) {
            Frame *f = A.fr[i];
            tf[i] = f->et.jd_mid;
            if (f == A.meas[mi].frame) tf[i] = tref;          /* the marked image itself is not a candidate */
            span = fmax(span, fabs(tf[i] - tref));
            diag = fmax(diag, hypot(f->w, f->h) * frame_unit(&c, f));
            cand[i] = g_new(TrackXY, f->nstars > 0 ? f->nstars : 1);
            for (int k = 0; k < f->nstars; k++) {
                double X, Y;
                if (!to_common(&c, f, f->stars[k].x, f->stars[k].y, &X, &Y)) continue;
                cand[i][nc[i]].x = X; cand[i][nc[i]].y = Y; nc[i]++;
            }
        }
        /* a detection found at the same place in half of the other images is a star */
        for (int i = 0; i < A.nfr; i++) {
            int k2 = 0;
            for (int k = 0; k < nc[i]; k++) {
                int same = 0, others = 0;
                for (int j = 0; j < A.nfr; j++) {
                    if (j == i || fabs(tf[j] - tf[i]) < 1e-9) continue;
                    others++;
                    for (int q = 0; q < nc[j]; q++) if (hypot(cand[j][q].x - cand[i][k].x, cand[j][q].y - cand[i][k].y) < tol) { same++; break; }
                }
                if (others == 0 || same * 2 < others) cand[i][k2++] = cand[i][k];
            }
            nc[i] = k2;
        }
        double mint = INFINITY;
        for (int i = 0; i < A.nfr; i++) if (fabs(tf[i] - tref) > 1e-9) mint = fmin(mint, fabs(tf[i] - tref));
        double vmax = isfinite(mint) ? diag / mint : 1e9;
        int *pick = g_new(int, A.nfr);
        int sup = track_search(tref, x0, y0, tf, cand, nc, A.nfr, vmax, tol, &vx, &vy, pick);
        for (int i = 0; i < A.nfr; i++) g_free(cand[i]);
        g_free(cand); g_free(nc); g_free(tf); g_free(pick);
        (void)span;
        if (sup < 1) {
            busy_cursor(0);
            g_free(mt); g_free(mx); g_free(my);
            error_box(_("No encontré cómo se mueve"),
                      _("Ninguna detección de las otras imágenes sigue al objeto. Marcalo en otra imagen más, lejos en el tiempo, "
                        "y volvé a apretar F: con dos marcas el movimiento queda definido."));
            return;
        }
        how = _("buscado desde una sola marca");
        mt[0] = tref; mx[0] = x0; my[0] = y0; n = 1;
    }
    /* nearest images in time first: each one found improves the motion for the next */
    int *order = g_new(int, A.nfr);
    for (int i = 0; i < A.nfr; i++) order[i] = i;
    for (int i = 1; i < A.nfr; i++)
        for (int j = i; j > 0 && fabs(A.fr[order[j]]->et.jd_mid - tref) < fabs(A.fr[order[j - 1]]->et.jd_mid - tref); j--) { int q = order[j]; order[j] = order[j - 1]; order[j - 1] = q; }

    /* measure it where it should be on every image that does not have it yet */
    TrackRow *rows = g_new0(TrackRow, A.nfr);
    int nr = 0;
    DetectParams p; detect_params(&p);
    for (int oi = 0; oi < A.nfr; oi++) {
        Frame *f = A.fr[order[oi]];
        int has = 0;
        for (int k = 0; k < A.nmeas; k++) if (A.meas[k].frame == f && !strcmp(A.meas[k].desig, desig)) has = 1;
        if (has || !f->have_time) continue;
        if (!f->im.data && !frame_ready(f)) continue;
        say(_("Buscando %s en %s…"), desig, f->name);
        while (gtk_events_pending()) gtk_main_iteration();
        TrackRow *r = &rows[nr++];
        r->f = f;
        double X = x0 + vx * (f->et.jd_mid - tref), Y = y0 + vy * (f->et.jd_mid - tref);
        if (!from_common(&c, f, X, Y, &r->x, &r->y) || r->x < 0 || r->y < 0 || r->x >= f->w || r->y >= f->h) {
            g_strlcpy(r->note, _("fuera de la imagen"), sizeof r->note);
            continue;
        }
        double unit = frame_unit(&c, f), fw = f->fwhm > 0 ? f->fwhm : fwref;
        /* how long the trail is on this image */
        double xs, ys, xe, ye, dur = f->et.exptime / 86400.0;
        int trailed = 0;
        if (dur > 0 && from_common(&c, f, X - vx * dur / 2, Y - vy * dur / 2, &xs, &ys) && from_common(&c, f, X + vx * dur / 2, Y + vy * dur / 2, &xe, &ye))
            trailed = hypot(xe - xs, ye - ys) > 2 * fw;
        if (trailed) {
            r->trailed = 1;
            if (trail_fit(&f->im, xs, ys, xe, ye, fw / 2.3548, &r->tr)) { g_strlcpy(r->note, _("la traza no se pudo ajustar"), sizeof r->note); continue; }
            r->x = r->tr.xc; r->y = r->tr.yc;
            r->off = hypot(r->tr.xc - 0.5 * (xs + xe), r->tr.yc - 0.5 * (ys + ye)) * unit;
            /* keep the direction of the motion: end 1 is where the exposure starts */
            if (cos(r->tr.ang - atan2(ye - ys, xe - xs)) < 0) r->tr.ang += M_PI;
            r->npts = trail_points(&r->tr, trail_spacing_px(f, &r->tr), 64, r->px, r->py, r->pf);
            r->ok = r->tr.snr >= 5 && r->off < tol + r->tr.len * unit * 0.25 && fabs(r->tr.len - hypot(xe - xs, ye - ys)) < 0.3 * hypot(xe - xs, ye - ys) + 2 * fw;
            g_snprintf(r->note, sizeof r->note, _("traza de %.0f px: %d puntos"), r->tr.len, r->npts);
            if (!r->ok) g_strlcat(r->note, _(" (dudosa)"), sizeof r->note);
        } else {
            if (star_measure(&f->im, f->detected ? &f->mesh : NULL, r->x, r->y, &p, &r->s)) { g_strlcpy(r->note, _("nada medible"), sizeof r->note); continue; }
            r->off = hypot(r->s.x - r->x, r->s.y - r->y) * unit;
            r->x = r->s.x; r->y = r->s.y;
            r->ok = r->s.snr >= 3 && r->off < tol;
            if (r->s.snr < 3) g_strlcpy(r->note, _("demasiado débil"), sizeof r->note);
            else if (r->off >= tol) g_strlcpy(r->note, _("lejos de donde debería estar"), sizeof r->note);
            else if (r->s.flags & STAR_SATURATED) g_strlcpy(r->note, _("saturado"), sizeof r->note);
            else if (r->s.flags & STAR_EDGE) g_strlcpy(r->note, _("en el borde"), sizeof r->note);
        }
        if (r->ok) {   /* the motion again, with this one */
            double Xm, Ym;
            if (to_common(&c, f, r->x, r->y, &Xm, &Ym)) {
                mt[n] = f->et.jd_mid; mx[n] = Xm; my[n] = Ym; n++;
                double a0, b0, u, v;
                if (isfinite(track_fit(mt, mx, my, n, tref, &a0, &b0, &u, &v))) { x0 = a0; y0 = b0; vx = u; vy = v; }
            }
        }
    }
    g_free(order);
    g_free(mt); g_free(mx); g_free(my);
    busy_cursor(0);
    if (!nr) { say(_("%s ya está medido en todas las imágenes"), desig); return; }

    /* the list, to check before adding */
    double speed = hypot(vx, vy) / 1440 * (c.sky ? 1 : 1);   /* per minute */
    char title[200]; g_snprintf(title, sizeof title, _("Seguir %s en la serie"), desig);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    GtkWidget *okb = gtk_dialog_add_button(GTK_DIALOG(dlg), _("_Agregar las tildadas"), GTK_RESPONSE_OK);
    gtk_button_set_image(GTK_BUTTON(okb), gtk_image_new_from_stock(GTK_STOCK_APPLY, GTK_ICON_SIZE_BUTTON));
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 640, 380);
    GtkWidget *vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    char head[300];
    double pa = fmod(atan2(c.sky ? vx : -vx, vy) * 180 / M_PI + 360, 360);
    if (c.sky) g_snprintf(head, sizeof head, _("Movimiento %s: %.2f\"/min hacia AP %.0f°. Revisá la lista antes de agregar."), how, speed, pa);
    else g_snprintf(head, sizeof head, _("Movimiento %s: %.2f px/min en la imagen de referencia. Revisá la lista antes de agregar."), how, speed);
    GtkWidget *hl = gtk_label_new(head);
    gtk_label_set_line_wrap(GTK_LABEL(hl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(hl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), hl, FALSE, FALSE, 0);
    GtkListStore *st = gtk_list_store_new(7, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    for (int i = 0; i < nr; i++) {
        TrackRow *r = &rows[i];
        char t[48] = "", off[24] = "—", snr[16] = "—", mag[16] = "—";
        fmt_iso(r->f->et.jd_mid, t, sizeof t, 0);
        int measured = r->trailed ? r->tr.amp > 0 : r->s.snr > 0;
        if (measured) {
            g_snprintf(off, sizeof off, c.sky ? "%.1f\"" : "%.1f px", r->off);
            double fl = r->trailed ? r->tr.flux : r->s.flux, sn = r->trailed ? r->tr.snr : r->s.snr;
            g_snprintf(snr, sizeof snr, "%.0f", sn);
            double mg = plate_mag(&r->f->plate, fl);
            if (isfinite(mg)) g_snprintf(mag, sizeof mag, "%.2f", mg);
        }
        int fi = frame_index(r->f);
        char img[300]; g_snprintf(img, sizeof img, "%d  %s", fi + 1, r->f->name);
        GtkTreeIter it;
        gtk_list_store_append(st, &it);
        gtk_list_store_set(st, &it, 0, (gboolean)r->ok, 1, img, 2, t + 11, 3, off, 4, snr, 5, mag, 6, i, -1);
        gtk_list_store_set(st, &it, 5, mag, -1);
        if (r->note[0]) { char lab[400]; g_snprintf(lab, sizeof lab, "%s — %s", img, r->note); gtk_list_store_set(st, &it, 1, lab, -1); }
    }
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    GtkCellRenderer *tog = gtk_cell_renderer_toggle_new();
    g_signal_connect(tog, "toggled", G_CALLBACK(on_track_toggle), st);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("", tog, "active", 0, NULL));
    const char *cols[] = { N_("Imagen"), N_("UT"), N_("Desvío"), N_("SNR"), N_("Mag.") };
    for (int k = 0; k < 5; k++) {
        GtkCellRenderer *rr = gtk_cell_renderer_text_new();
        if (k >= 2) g_object_set(rr, "xalign", 1.0, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(_(cols[k]), rr, "text", k + 1, NULL);
        if (k == 0) gtk_tree_view_column_set_expand(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    }
    gtk_box_pack_start(GTK_BOX(vb), scrolled(tv), TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Desvío: cuánto se aparta lo medido de donde el movimiento dice que debería estar. "
                                      "Las trazas largas se miden por puntos a lo largo de la traza (Preferencias de la traza: T)."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), vb, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    int added = 0, imgs = 0;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        GtkTreeIter it;
        gboolean more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(st), &it);
        while (more) {
            gboolean on; int i;
            gtk_tree_model_get(GTK_TREE_MODEL(st), &it, 0, &on, 6, &i, -1);
            TrackRow *r = &rows[i];
            int measured = r->trailed ? r->tr.amp > 0 : r->s.snr > 0;
            if (on && measured) {
                if (r->trailed) added += add_trail_meas(r->f, desig, &r->tr, r->npts, r->px, r->py, r->pf);
                else {
                    meas_remove(r->f, desig);
                    meas_add(r->f, desig, r->s.x, r->s.y, r->f->et.jd_mid, r->s.flux, r->s.snr, r->s.fwhm, r->s.ex, r->s.ey);
                    added++;
                }
                imgs++;
            }
            more = gtk_tree_model_iter_next(GTK_TREE_MODEL(st), &it);
        }
    }
    gtk_widget_destroy(dlg);
    g_object_unref(st);
    g_free(rows);
    if (added) {
        fill_meas();
        update_sensitivity();
        redraw();
        say(_("%s: %d posiciones nuevas en %d imágenes"), desig, added, imgs);
    }
}

/* ---- astrometry along a trail, on one image */

static void trail_fill(GtkListStore *st, Frame *f, const Trail *tr, int npts, const double *px, const double *py, const double *pf) {
    gtk_list_store_clear(st);
    double t0 = f->et.jd_start, dur = f->et.exptime / 86400.0;
    for (int i = 0; i < npts; i++) {
        double ra, dec, ex, ey;
        plate_pix2sky(&f->plate, px[i], py[i], &ra, &dec);
        trail_point_error(tr, pf[i], &ex, &ey);
        char t[48], a[32], dd[32], e[32];
        fmt_iso(t0 + pf[i] * dur, t, sizeof t, 2);
        fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, dd, sizeof dd, 1);
        g_snprintf(e, sizeof e, "%.2f\"", hypot(hypot(ex, ey) * f->plate.scale, hypot(f->plate.rms_ra, f->plate.rms_dec) / M_SQRT2));
        GtkTreeIter it;
        gtk_list_store_append(st, &it);
        gtk_list_store_set(st, &it, 0, i + 1, 1, t + 11, 2, a, 3, dd, 4, e, -1);
    }
}

typedef struct {
    Frame *f; Trail tr;
    GtkWidget *spin, *flip, *count;
    GtkListStore *st;
    int npts; double px[64], py[64], pf[64];
} TrailDlg;

static void trail_update(TrailDlg *t) {
    A.trail_k10 = (int)lround(gtk_spin_button_get_value(GTK_SPIN_BUTTON(t->spin)) * 10);
    t->npts = trail_points(&t->tr, trail_spacing_px(t->f, &t->tr), 64, t->px, t->py, t->pf);
    trail_fill(t->st, t->f, &t->tr, t->npts, t->px, t->py, t->pf);
    char s[160];
    g_snprintf(s, sizeof s, _("%d puntos, uno cada %.1f px (%.1f\")"), t->npts, t->tr.len / (t->npts - 1), t->tr.len / (t->npts - 1) * t->f->plate.scale);
    gtk_label_set_text(GTK_LABEL(t->count), s);
}

static void on_trail_spin(GtkSpinButton *b, gpointer d) { (void)b; trail_update(d); }
static void on_trail_flip(GtkToggleButton *b, gpointer d) { (void)b; TrailDlg *t = d; t->tr.ang += M_PI; trail_update(t); }

static void measure_trail(Frame *f, double x1, double y1, double x2, double y2) {
    if (!f->im.data && !frame_ready(f)) return;
    if (!f->have_time || !(f->et.exptime > 0)) {
        error_box(_("Falta la hora de la exposición"), _("Para medir sobre la traza hacen falta el comienzo y la duración de la exposición (DATE-OBS y EXPTIME)."));
        return;
    }
    if (!f->solved) {
        char msg[400];
        busy_cursor(1);
        int r = reduce_one(A.cur, NULL, msg, sizeof msg);
        busy_cursor(0);
        if (r) { error_box(_("Para medir hace falta reducir la placa"), msg); return; }
        after_solve_refresh();
    }
    TrailDlg t; memset(&t, 0, sizeof t);
    t.f = f;
    double sg = (f->fwhm > 0 ? f->fwhm : 3) / 2.3548;
    if (trail_fit(&f->im, x1, y1, x2, y2, sg, &t.tr)) { say(_("No se pudo ajustar una traza ahí")); return; }
    const char *desig = A.last_desig[0] ? A.last_desig : "objeto#1";
    /* which end is the start: the motion from other images if there is one, else the direction it was drawn */
    const char *dirnote = _("según cómo se dibujó (del comienzo al final)");
    {
        double sx = 0, sy = 0; int k = 0;
        for (int i = 0; i < A.nmeas; i++) {
            const Meas *m = &A.meas[i];
            if (strcmp(m->desig, desig) || m->frame == f || !m->frame) continue;
            Common c; char why[8];
            if (!choose_common(&c, m, why, sizeof why)) break;
            double X1, Y1, X2, Y2, mxp, myp;
            if (!to_common(&c, f, t.tr.xc, t.tr.yc, &X1, &Y1) || !to_common(&c, m->frame, m->x - 1, m->y - 1, &X2, &Y2)) continue;
            if (!from_common(&c, f, X2, Y2, &mxp, &myp)) continue;
            double dt = m->jd - f->et.jd_mid;
            if (fabs(dt) < 1e-6) continue;
            sx += (mxp - t.tr.xc) / dt; sy += (myp - t.tr.yc) / dt; k++;
        }
        if (k) {
            if (cos(t.tr.ang - atan2(sy, sx)) < 0) t.tr.ang += M_PI;
            dirnote = _("según el movimiento medido en otras imágenes");
        }
    }
    double fw = 2.3548 * t.tr.sigma;
    char title[200]; g_snprintf(title, sizeof title, _("Astrometría sobre la traza — %s"), f->name);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    GtkWidget *okb = gtk_dialog_add_button(GTK_DIALOG(dlg), _("_Medir los puntos"), GTK_RESPONSE_OK);
    gtk_button_set_image(GTK_BUTTON(okb), gtk_image_new_from_stock(GTK_STOCK_APPLY, GTK_ICON_SIZE_BUTTON));
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 600, 460);
    GtkWidget *vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    char info[600], tm[48];
    fmt_iso(f->et.jd_start, tm, sizeof tm, 1);
    double lsec = t.tr.len * f->plate.scale;
    g_snprintf(info, sizeof info,
               _("<b>%s</b>  traza de %.1f px (%.1f\"), FWHM %.1f px, SNR %.0f, mag %.2f\n"
                 "Exposición de %.1f s desde %s UT: %.2f\"/min.  Sentido: %s."),
               desig, t.tr.len, lsec, fw, t.tr.snr, plate_mag(&f->plate, t.tr.flux), f->et.exptime, tm, lsec / (f->et.exptime / 60), dirnote);
    GtkWidget *il = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(il), info);
    gtk_label_set_line_wrap(GTK_LABEL(il), TRUE);
    gtk_misc_set_alignment(GTK_MISC(il), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), il, FALSE, FALSE, 0);
    if (t.tr.len < 2 * fw) {
        GtkWidget *w = gtk_label_new(_("⚠ La traza es apenas más larga que una estrella: conviene medirlo como un punto (M)."));
        gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), w, FALSE, FALSE, 0);
    }
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Separación entre puntos")), FALSE, FALSE, 0);
    t.spin = gtk_spin_button_new_with_range(1.0, 10.0, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(t.spin), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(t.spin), A.trail_k10 / 10.0);
    gtk_box_pack_start(GTK_BOX(hb), t.spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("FWHM")), FALSE, FALSE, 0);
    t.count = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(hb), t.count, FALSE, FALSE, 12);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    t.flip = gtk_check_button_new_with_label(_("La traza empieza en el otro extremo"));
    gtk_box_pack_start(GTK_BOX(vb), t.flip, FALSE, FALSE, 0);
    t.st = gtk_list_store_new(5, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(t.st));
    const char *cols[] = { "#", N_("UT"), N_("AR"), N_("Dec"), N_("± (1σ)") };
    for (int k = 0; k < 5; k++)
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes(k ? _(cols[k]) : cols[k], gtk_cell_renderer_text_new(), "text", k, NULL));
    gtk_box_pack_start(GTK_BOX(vb), scrolled(tv), TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Se supone movimiento uniforme durante la exposición: los extremos de la traza son el comienzo y el "
                                      "final, y cada punto lleva su hora. La magnitud es la de la traza entera."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), vb, TRUE, TRUE, 0);
    trail_update(&t);
    g_signal_connect(t.spin, "value-changed", G_CALLBACK(on_trail_spin), &t);
    g_signal_connect(t.flip, "toggled", G_CALLBACK(on_trail_flip), &t);
    gtk_widget_show_all(dlg);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    g_object_unref(t.st);
    save_settings();
    if (resp != GTK_RESPONSE_OK) { say(_("No se midió nada")); return; }
    g_strlcpy(A.last_desig, desig, sizeof A.last_desig);
    int n = add_trail_meas(f, desig, &t.tr, t.npts, t.px, t.py, t.pf);
    fill_meas();
    update_sensitivity();
    redraw();
    say(_("%s en %s: %d posiciones a lo largo de la traza"), desig, f->name, n);
}

static void on_trail_toggle(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.trailing = gtk_toggle_action_get_active(t);
    if (A.trailing && A.measuring) toggle("Measure");
    if (A.canvas && A.canvas->window) {
        static GdkCursor *cross = NULL;
        if (!cross) cross = gdk_cursor_new(GDK_CROSSHAIR);
        gdk_window_set_cursor(A.canvas->window, A.trailing ? cross : NULL);
    }
    if (A.trailing) say(_("Traza: arrastrá del comienzo al final de la traza del objeto. T o Esc para terminar."));
    redraw();
}

static void on_measure_toggle(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.measuring = gtk_toggle_action_get_active(t);
    if (A.measuring && A.trailing) toggle("Trail");
    if (A.canvas && A.canvas->window) {
        static GdkCursor *cross = NULL;
        if (!cross) cross = gdk_cursor_new(GDK_CROSSHAIR);
        gdk_window_set_cursor(A.canvas->window, A.measuring ? cross : NULL);
    }
    if (A.measuring) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(A.notebook), 2);
        say(_("Medir: clic sobre el objeto en cada imagen%s. M o Esc para terminar."), A.auto_advance ? _(" (pasa sola a la siguiente)") : "");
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

static void report_text(int ades, GString *out, const int *use) {
    char *buf = NULL; size_t len = 0;
    FILE *o = open_memstream(&buf, &len);
    if (!o) return;
    const char *cat = A.cc.loaded ? A.cc.cat.name : "Gaia DR3";
    int gaia = strstr(cat, "Gaia") != NULL;
    Meas *sel = g_new(Meas, A.nmeas > 0 ? A.nmeas : 1);
    int n = 0;
    for (int i = 0; i < A.nmeas; i++) if (!use || use[i]) sel[n++] = A.meas[i];
    if (ades) report_ades(o, &A.cfg, sel, n, gaia ? "Gaia3" : "UNK");
    else report_mpc80(o, &A.cfg, sel, n, gaia ? "Gaia-DR3" : cat);
    g_free(sel);
    fclose(o);
    g_string_append_len(out, buf, (gssize)len);
    free(buf);
}

typedef struct {
    GtkWidget *fmt, *summary, *nb;
    GtkTextBuffer *tb;
    GtkListStore *obs, *iss;
    int *use;
    RcResult rc;
} RepDlg;

/* checks and text again, after a change of format or of what goes in */
static void report_refresh(RepDlg *r) {
    report_check_free(&r->rc);
    report_check(&A.cfg, A.meas, A.nmeas, r->use, &r->rc);
    GString *s = g_string_new(NULL);
    report_text(gtk_combo_box_get_active(GTK_COMBO_BOX(r->fmt)), s, r->use);
    gtk_text_buffer_set_text(r->tb, s->str, -1);
    g_string_free(s, TRUE);
    /* the positions */
    GtkTreeIter it;
    gboolean more = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(r->obs), &it);
    while (more) {
        int i; gtk_tree_model_get(GTK_TREE_MODEL(r->obs), &it, 7, &i, -1);
        const RcObs *o = &r->rc.obs[i];
        char oc[32] = "", sp[24] = "";
        if (r->use[i] && o->night >= 0) g_snprintf(oc, sizeof oc, "%.2f", hypot(o->res_ra, o->res_dec));
        if (r->use[i] && isfinite(o->speed)) g_snprintf(sp, sizeof sp, "%.2f", o->speed);
        const char *st = !r->use[i] ? _("fuera") : o->level == RC_ERROR ? "✗" : o->level == RC_WARN ? "⚠" : "✓";
        gtk_list_store_set(r->obs, &it, 0, (gboolean)r->use[i], 4, oc, 5, sp, 6, st, -1);
        more = gtk_tree_model_iter_next(GTK_TREE_MODEL(r->obs), &it);
    }
    /* the remarks */
    gtk_list_store_clear(r->iss);
    for (int lv = RC_ERROR; lv >= RC_INFO; lv--)
        for (int k = 0; k < r->rc.nissues; k++) {
            if ((int)r->rc.issues[k].level != lv) continue;
            gtk_list_store_append(r->iss, &it);
            gtk_list_store_set(r->iss, &it, 0, lv == RC_ERROR ? "✗" : lv == RC_WARN ? "⚠" : "ℹ", 1, r->rc.issues[k].text, -1);
        }
    char t[300];
    int nin = 0; for (int i = 0; i < A.nmeas; i++) if (r->use[i]) nin++;
    char ne[64], nw[64];
    g_snprintf(ne, sizeof ne, g_dngettext(GETTEXT_PACKAGE, "%d error", "%d errores", (unsigned long)r->rc.nerror), r->rc.nerror);
    g_snprintf(nw, sizeof nw, g_dngettext(GETTEXT_PACKAGE, "%d aviso", "%d avisos", (unsigned long)r->rc.nwarn), r->rc.nwarn);
    if (r->rc.nerror) g_snprintf(t, sizeof t, _("<b>✗ %s, %s</b> — así el MPC probablemente lo rechace (%d posiciones)."), ne, nw, nin);
    else if (r->rc.nwarn) g_snprintf(t, sizeof t, _("<b>⚠ %s</b> — revisalos antes de mandarlo (%d posiciones)."), nw, nin);
    else g_snprintf(t, sizeof t, _("<b>✓ Sin problemas</b> — %d posiciones con movimiento uniforme."), nin);
    gtk_label_set_markup(GTK_LABEL(r->summary), t);
}

static void on_report_format(GtkComboBox *c, gpointer d) { (void)c; report_refresh(d); }

static void on_report_use(GtkCellRendererToggle *cr, gchar *path, gpointer d) {
    (void)cr;
    RepDlg *r = d;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(r->obs), &it, path)) return;
    int i; gtk_tree_model_get(GTK_TREE_MODEL(r->obs), &it, 7, &i, -1);
    r->use[i] = !r->use[i];
    report_refresh(r);
}

static void act_report(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.nmeas) { error_box(_("No hay mediciones"), _("Activá Medir (M) y hacé clic sobre el objeto en cada imagen.")); return; }
    RepDlg R; memset(&R, 0, sizeof R);
    R.use = g_new(int, A.nmeas);
    for (int i = 0; i < A.nmeas; i++) R.use[i] = 1;
    /* a first look: the jumps and the repeated times start out of the report */
    report_check(&A.cfg, A.meas, A.nmeas, NULL, &R.rc);
    for (int k = 0; k < R.rc.nissues; k++) if (R.rc.issues[k].leave_out && R.rc.issues[k].obs >= 0) R.use[R.rc.issues[k].obs] = 0;

    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Reporte al MPC"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_SAVE_AS, 1, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 900, 620);
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    GtkWidget *top = gtk_hbox_new(FALSE, 8);
    R.fmt = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.fmt), _("80 columnas (MPC1992)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(R.fmt), "ADES PSV");
    gtk_box_pack_start(GTK_BOX(top), R.fmt, FALSE, FALSE, 0);
    R.summary = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(R.summary), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(top), R.summary, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);

    R.nb = gtk_notebook_new();
    /* page 1: the checks */
    GtkWidget *pg = gtk_vpaned_new();
    R.obs = gtk_list_store_new(8, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    for (int i = 0; i < A.nmeas; i++) {
        const Meas *m = &A.meas[i];
        char t[48], img[300];
        fmt_iso(m->jd, t, sizeof t, 1);
        int fi = frame_index(m->frame);
        if (fi >= 0) g_snprintf(img, sizeof img, "%d  %s", fi + 1, m->image); else g_snprintf(img, sizeof img, "%s", m->image);
        GtkTreeIter it;
        gtk_list_store_append(R.obs, &it);
        gtk_list_store_set(R.obs, &it, 0, TRUE, 1, m->desig, 2, img, 3, t, 7, i, -1);
    }
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(R.obs));
    GtkCellRenderer *tog = gtk_cell_renderer_toggle_new();
    g_signal_connect(tog, "toggled", G_CALLBACK(on_report_use), &R);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes(_("Incluir"), tog, "active", 0, NULL));
    const char *cols[] = { N_("Objeto"), N_("Imagen"), N_("UT"), N_("O−C \""), N_("\"/min"), "" };
    for (int k = 0; k < 6; k++) {
        GtkCellRenderer *rr = gtk_cell_renderer_text_new();
        if (k == 3 || k == 4) g_object_set(rr, "xalign", 1.0, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(cols[k][0] ? _(cols[k]) : "", rr, "text", k + 1, NULL);
        if (k == 1) gtk_tree_view_column_set_expand(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    }
    gtk_paned_pack1(GTK_PANED(pg), scrolled(tv), TRUE, FALSE);
    R.iss = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    GtkWidget *iv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(R.iss));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(iv), FALSE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(iv), gtk_tree_view_column_new_with_attributes("", gtk_cell_renderer_text_new(), "text", 0, NULL));
    GtkCellRenderer *wr = gtk_cell_renderer_text_new();
    g_object_set(wr, "wrap-mode", PANGO_WRAP_WORD, "wrap-width", 780, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(iv), gtk_tree_view_column_new_with_attributes("", wr, "text", 1, NULL));
    gtk_paned_pack2(GTK_PANED(pg), scrolled(iv), TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(pg), 260);
    gtk_notebook_append_page(GTK_NOTEBOOK(R.nb), pg, gtk_label_new(_("Verificación")));
    /* page 2: the report */
    GtkWidget *rv = gtk_text_view_new();
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 9");
    gtk_widget_modify_font(rv, mono);
    pango_font_description_free(mono);
    R.tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(rv));
    gtk_notebook_append_page(GTK_NOTEBOOK(R.nb), scrolled(rv), gtk_label_new(_("Reporte")));
    gtk_box_pack_start(GTK_BOX(box), R.nb, TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Cada noche de cada objeto se controla: al menos dos posiciones (mejor tres), sin horas repetidas, "
                                    "movimiento uniforme sin saltos, magnitud coherente y la cabecera completa (Preferencias → Reporte). "
                                    "Destildá lo que no quieras mandar; el texto del reporte se puede editar."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 860, -1);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), box, TRUE, TRUE, 0);
    g_signal_connect(R.fmt, "changed", G_CALLBACK(on_report_format), &R);
    gtk_combo_box_set_active(GTK_COMBO_BOX(R.fmt), 0);
    report_refresh(&R);
    gtk_widget_show_all(dlg);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(R.nb), R.rc.nerror || R.rc.nwarn ? 0 : 1);
    while (gtk_dialog_run(GTK_DIALOG(dlg)) == 1) {
        if (R.rc.nerror) {
            GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(dlg), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                                  g_dngettext(GETTEXT_PACKAGE, "El reporte tiene %d error", "El reporte tiene %d errores", (unsigned long)R.rc.nerror), R.rc.nerror);
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", _("El MPC puede rechazarlo. Revisá la pestaña Verificación."));
            gtk_dialog_add_buttons(GTK_DIALOG(q), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("_Guardar igual"), GTK_RESPONSE_OK, NULL);
            int resp = gtk_dialog_run(GTK_DIALOG(q));
            gtk_widget_destroy(q);
            if (resp != GTK_RESPONSE_OK) continue;
        }
        GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar el reporte"), GTK_WINDOW(dlg), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), gtk_combo_box_get_active(GTK_COMBO_BOX(R.fmt)) ? "reporte-ades.psv" : "MPCReport.txt");
        if (A.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.lastdir);
        if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
            char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
            GtkTextIter s0, s1; gtk_text_buffer_get_bounds(R.tb, &s0, &s1);
            char *txt = gtk_text_buffer_get_text(R.tb, &s0, &s1, FALSE);
            if (!g_file_set_contents(path, txt, -1, NULL)) error_box(_("No se pudo guardar"), path); else say(_("Guardado %s"), path);
            g_free(txt); g_free(path);
        }
        gtk_widget_destroy(fc);
    }
    gtk_widget_destroy(dlg);
    g_object_unref(R.obs); g_object_unref(R.iss);
    report_check_free(&R.rc);
    g_free(R.use);
}

/* ------------------------------------------------------------------ orbit */

typedef struct {
    GtkWidget *dlg, *use_meas, *files_view, *object, *count, *start, *step, *rows, *code, *tv;
    GtkListStore *files;
    Obs *o; int n, cap;
} OrbDlg;

static void orb_gather(OrbDlg *d, GString *warn) {
    free(d->o); d->o = NULL; d->n = d->cap = 0;
    int skipped = 0;
    for (guint i = 0; i < A.orb_files->len; i++) {
        char err[512] = "";
        if (obs_read_file(g_ptr_array_index(A.orb_files, i), &d->o, &d->n, &d->cap, &skipped, err, sizeof err) <= 0 && warn)
            g_string_append_printf(warn, "%s\n", err);
    }
    if (A.orb_use_meas && A.nmeas) obs_from_meas(A.meas, A.nmeas, A.cfg.mpc_code, &d->o, &d->n, &d->cap);
    if (skipped && warn) g_string_append_printf(warn, _("%d renglones de satélite, radar o estación móvil no se usan.\n"), skipped);
}

static void orb_fill_objects(OrbDlg *d) {
    char *keep = gtk_combo_box_get_active_text(GTK_COMBO_BOX(d->object));
    GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(d->object));
    gtk_list_store_clear(GTK_LIST_STORE(m));
    orb_gather(d, NULL);
    const char **names; int no = obs_objects(d->o, d->n, &names), act = -1, best = -1, bn = 0;
    for (int k = 0; k < no; k++) {
        int c = 0;
        for (int i = 0; i < d->n; i++) if (!strcmp(d->o[i].desig, names[k])) c++;
        char t[64]; g_snprintf(t, sizeof t, "%s", names[k]);
        gtk_combo_box_append_text(GTK_COMBO_BOX(d->object), t);
        if (keep && !strcmp(keep, names[k])) act = k;
        if (c > bn) { bn = c; best = k; }
    }
    free(names);
    g_free(keep);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->object), act >= 0 ? act : best);
    char t[96]; g_snprintf(t, sizeof t, _("%d posiciones en total"), d->n);
    gtk_label_set_text(GTK_LABEL(d->count), t);
}

static void orb_files_refresh(OrbDlg *d) {
    gtk_list_store_clear(d->files);
    for (guint i = 0; i < A.orb_files->len; i++) {
        GtkTreeIter it; gtk_list_store_append(d->files, &it);
        char *b = g_path_get_basename(g_ptr_array_index(A.orb_files, i));
        gtk_list_store_set(d->files, &it, 0, b, 1, (int)i, -1);
        g_free(b);
    }
    orb_fill_objects(d);
}

static void orb_add(GtkButton *b, gpointer p) {
    (void)b; OrbDlg *d = p;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Reportes al MPC (80 columnas o ADES PSV)"), GTK_WINDOW(d->dlg), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    if (A.lastdir[0]) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), A.lastdir);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        GString *warn = g_string_new(NULL);
        for (GSList *x = l; x; x = x->next) {
            int dup = 0;
            for (guint i = 0; i < A.orb_files->len; i++) if (!strcmp(g_ptr_array_index(A.orb_files, i), x->data)) dup = 1;
            Obs *t = NULL; int n = 0, cap = 0, sk = 0; char err[512] = "";
            if (obs_read_file(x->data, &t, &n, &cap, &sk, err, sizeof err) <= 0) { g_string_append_printf(warn, "%s\n", err); g_free(x->data); }
            else if (dup) g_free(x->data);
            else g_ptr_array_add(A.orb_files, x->data);
            free(t);
        }
        g_slist_free(l);
        if (warn->len) error_box(_("Algunos archivos no tienen observaciones"), warn->str);
        g_string_free(warn, TRUE);
        orb_files_refresh(d);
    }
    gtk_widget_destroy(fc);
}

static void orb_remove(GtkButton *b, gpointer p) {
    (void)b; OrbDlg *d = p;
    GtkTreeModel *m; GtkTreeIter it;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(d->files_view)), &m, &it)) return;
    int i; gtk_tree_model_get(m, &it, 1, &i, -1);
    if (i >= 0 && i < (int)A.orb_files->len) g_ptr_array_remove_index(A.orb_files, (guint)i);
    orb_files_refresh(d);
}

static void orb_use_meas(GtkToggleButton *t, gpointer p) { A.orb_use_meas = gtk_toggle_button_get_active(t); orb_fill_objects(p); }

static int parse_ut(const char *s, double *jd) {
    int y, mo, d, h = 0, mi = 0; double sec = 0;
    if (sscanf(s, "%d-%d-%d%*[ T]%d:%d:%lf", &y, &mo, &d, &h, &mi, &sec) < 3) return 0;
    *jd = jd_from_cal(y, mo, d, h, mi, sec);
    return 1;
}

static void orb_show(OrbDlg *d) {
    char *buf = NULL; size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    if (!f) return;
    double jd0 = orbit_job_default_start(&A.orb);
    const char *st = gtk_entry_get_text(GTK_ENTRY(d->start));
    if (st[0] && !parse_ut(st, &jd0)) fprintf(f, _("(No entiendo la fecha \"%s\": uso la noche siguiente.)\n\n"), st);
    orbit_job_report(f, &A.orb, jd0, gtk_spin_button_get_value(GTK_SPIN_BUTTON(d->step)) / 24.0,
                     gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->rows)));
    fclose(f);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->tv)), buf, (int)len);
    free(buf);
}

static void orb_compute(GtkButton *b, gpointer p) {
    (void)b; OrbDlg *d = p;
    GString *warn = g_string_new(NULL);
    orb_gather(d, warn);
    if (!d->n) {
        error_box(_("No hay observaciones"), _("Agregá reportes al MPC de una o varias noches, o medí el objeto en las imágenes."));
        g_string_free(warn, TRUE);
        return;
    }
    Site own; int own_ok = site_from_config(&A.cfg, &own);
    const char *code = gtk_entry_get_text(GTK_ENTRY(d->code));
    int need = 0;
    for (int i = 0; i < d->n; i++) if (strncmp(d->o[i].code, "500", 3) && !(own_ok && !strncmp(d->o[i].code, own.code, 3))) need = 1;
    if (code[0] && !(own_ok && !strncmp(code, own.code, 3))) need = 1;
    SiteList sites = { 0 };
    char err[256] = "";
    if (need && obscodes_load(&sites, 0, err, sizeof err) < 0) g_string_append_printf(warn, _("%s: los códigos desconocidos se toman como geocéntricos.\n"), err);
    char *obj = gtk_combo_box_get_active_text(GTK_COMBO_BOX(d->object));
    gdk_window_set_cursor(d->dlg->window, gdk_cursor_new(GDK_WATCH));
    while (gtk_events_pending()) gtk_main_iteration();
    if (A.have_orb) orbit_job_free(&A.orb);
    orbit_job_run(&A.orb, d->o, d->n, obj, &sites, &own, own_ok);
    A.have_orb = 1; A.orb_ver++;
    if (code[0]) {
        const Site *s = sites_find(&sites, code);
        if (s) A.orb.eph_site = *s;
        else if (own_ok && !strncmp(code, own.code, 3)) A.orb.eph_site = own;
        else g_string_append_printf(warn, _("No conozco el código %s; las efemérides son para %s.\n"), code, A.orb.eph_site.code);
    }
    gdk_window_set_cursor(d->dlg->window, NULL);
    sites_free(&sites);
    g_free(obj);
    orb_show(d);
    if (warn->len) {
        GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->tv));
        GtkTextIter it; gtk_text_buffer_get_start_iter(tb, &it);
        g_string_append(warn, "\n");
        gtk_text_buffer_insert(tb, &it, warn->str, -1);
    }
    g_string_free(warn, TRUE);
    say("%s", A.orb.msg);
    redraw();
}

static void orb_download(GtkButton *b, gpointer p) {
    (void)b; OrbDlg *d = p;
    SiteList l = { 0 }; char err[256] = "";
    gdk_window_set_cursor(d->dlg->window, gdk_cursor_new(GDK_WATCH));
    while (gtk_events_pending()) gtk_main_iteration();
    int n = obscodes_load(&l, 1, err, sizeof err);
    gdk_window_set_cursor(d->dlg->window, NULL);
    if (err[0]) error_box(_("Lista de observatorios"), err);
    else say(_("%d observatorios en %s"), n, obscodes_path());
    sites_free(&l);
}

/* ------------------------------------------------------------------ known asteroids and own orbits */

enum { AC_NAME, AC_MAG, AC_RATE, AC_PA, AC_FAM, AC_IDX, AC_N };

/* the colour of a family; at night only shades of red */
static void fam_color(cairo_t *cr, int fam, double a) {
    static const double C[FAM_N + 1][3] = {
        { 1.00, 0.30, 0.30 },   /* NEA */
        { 1.00, 0.60, 0.20 },   /* Mars-crosser */
        { 0.35, 0.85, 1.00 },   /* main belt */
        { 0.70, 1.00, 0.40 },   /* Hungaria */
        { 1.00, 0.90, 0.30 },   /* Hilda */
        { 0.75, 0.55, 1.00 },   /* Jupiter trojan */
        { 0.85, 0.85, 1.00 },   /* Centaur */
        { 0.85, 0.85, 1.00 },   /* TNO */
        { 0.80, 0.80, 0.80 },   /* other */
        { 0.95, 0.35, 0.95 },   /* own orbit */
    };
    int k = fam < 0 || fam > FAM_N ? FAM_OTHER : fam;
    if (A.night) { double v = k == FAM_NEA || k == FAM_OWN ? 1.0 : 0.7; cairo_set_source_rgba(cr, v, 0, 0, a); return; }
    cairo_set_source_rgba(cr, C[k][0], C[k][1], C[k][2], a);
}

static const char *fam_label(int fam) {
    switch (fam) {
    case FAM_NEA: return _("NEA");
    case FAM_MARS: return _("cruza Marte");
    case FAM_MBA: return _("cinturón");
    case FAM_HUNGARIA: return "Hungaria";
    case FAM_HILDA: return "Hilda";
    case FAM_TROJAN: return _("troyano");
    case FAM_CENTAUR: return _("centauro");
    case FAM_TNO: return "TNO";
    case FAM_OWN: return _("órbita propia");
    default: return "";
    }
}

/* the minutes the arrow shows: the setting, or the span of the series (half an hour for a single image) */
static double arrow_minutes(void) {
    if (A.cfg.ast_arrow_min > 0) return A.cfg.ast_arrow_min;
    double t0 = 1e18, t1 = -1e18;
    for (int i = 0; i < A.nfr; i++) if (A.fr[i]->have_time) { t0 = fmin(t0, A.fr[i]->et.jd_mid); t1 = fmax(t1, A.fr[i]->et.jd_mid); }
    double span = t1 > t0 ? (t1 - t0) * 1440 : 0;
    return span > 5 ? span : 30;
}

static int ast_visible(const AstObj *o) {
    if (o->fam == FAM_OWN) return 1;
    return isfinite(o->mag) && o->mag <= A.cfg.ast_mag;
}

/* places on one image, cached: x, y now and at the end of the arrow (image pixels from 0) */
static const double *ast_xy(const Frame *f) {
    if (!A.af_ok || !f->have_time || !f->solved) return NULL;    /* only on reduced images */
    for (int i = 0; i < 16; i++)
        if (A.astc[i].f == f && A.astc[i].ver == A.astc_ver && A.astc[i].xy) return A.astc[i].xy;
    int k = (int)(A.tick++ % 16);
    g_free(A.astc[k].xy);
    double *xy = g_new(double, 4 * (A.af.n ? A.af.n : 1));
    double am = arrow_minutes();
    for (int i = 0; i < A.af.n; i++) {
        const AstObj *o = &A.af.o[i];
        double ra, dec, x, y;
        xy[4 * i] = xy[4 * i + 1] = xy[4 * i + 2] = xy[4 * i + 3] = NAN;
        astfield_place(&A.af, o, A.own, f->et.jd_mid, &ra, &dec, NULL);
        if (isfinite(ra) && sky2pix_any(f, ra, dec, &x, &y)) { xy[4 * i] = x; xy[4 * i + 1] = y; }
        astfield_place(&A.af, o, A.own, f->et.jd_mid + am / 1440, &ra, &dec, NULL);
        if (isfinite(ra) && sky2pix_any(f, ra, dec, &x, &y)) { xy[4 * i + 2] = x; xy[4 * i + 3] = y; }
    }
    A.astc[k].f = f; A.astc[k].ver = A.astc_ver; A.astc[k].xy = xy;
    return xy;
}

/* An uncertainty ellipse around an image point: semi-axes (1 sigma, arcsec) times k, centred de, dn arcsec east
 * and north of it. Builds the path (returns 0 if it cannot or it is too big to mean anything); the caller strokes. */
static int draw_sky_ellipse(cairo_t *cr, const Frame *f, double x, double y, const MpcEll *e, double k, double de, double dn) {
    if (!e->ok || !(e->a > 0)) return 0;
    double ra, dec, xe, ye, xn, yn;
    if (!frame_pix2sky(f, x, y, &ra, &dec)) return 0;
    double st = 10.0 / 3600;
    if (!sky2pix_any(f, ra + st / fmax(cos(dec * M_PI / 180), 1e-3), dec, &xe, &ye) || !sky2pix_any(f, ra, dec + st, &xn, &yn)) return 0;
    /* image pixels per arcsec east and north */
    double ex = (xe - x) / 10, ey = (ye - y) / 10, nx = (xn - x) / 10, ny = (yn - y) / 10;
    double scale = hypot(ex, ey);
    if (!(scale > 0) || k * e->a * scale * A.zoom > 50000) return 0;
    double pa = e->pa * M_PI / 180;
    double ue = sin(pa), un = cos(pa), ve = cos(pa), vn = -sin(pa);   /* major and minor axes, east and north */
    cairo_new_path(cr);
    if (k * e->a * scale * A.zoom < 4) {
        /* smaller than a few screen pixels: a short stroke along its major axis, so it is seen and its direction too */
        double cx, cy, tx, ty; f2s(f, x + de * ex + dn * nx, y + de * ey + dn * ny, &cx, &cy);
        f2s(f, x + de * ex + dn * nx + ue * ex + un * nx, y + de * ey + dn * ny + ue * ey + un * ny, &tx, &ty);
        double dx = tx - cx, dy = ty - cy, l = hypot(dx, dy);
        if (!(l > 0)) return 0;
        dx /= l; dy /= l;
        cairo_move_to(cr, cx - 7 * dx, cy - 7 * dy); cairo_line_to(cr, cx + 7 * dx, cy + 7 * dy);
        return 2;
    }
    for (int i = 0; i <= 72; i++) {
        double t = i * 2 * M_PI / 72;
        double oe = de + k * (e->a * cos(t) * ue + e->b * sin(t) * ve), on = dn + k * (e->a * cos(t) * un + e->b * sin(t) * vn);
        double sx, sy; f2s(f, x + oe * ex + on * nx, y + oe * ey + on * ny, &sx, &sy);
        if (i) cairo_line_to(cr, sx, sy); else cairo_move_to(cr, sx, sy);
    }
    cairo_close_path(cr);
    return 1;
}

/* the look of each kind of ellipse, so they can be told apart when they overlap */
static void ell_style(cairo_t *cr, int m) {
    static const double C[ELL_N][3] = { { 1.0, 0.62, 0.15 }, { 0.30, 0.95, 0.65 }, { 0.70, 0.62, 1.0 } };
    static const double D1[] = { 7, 4 }, D2[] = { 2, 3 };
    if (A.night) cairo_set_source_rgba(cr, m == ELL_COV ? 1.0 : m == ELL_U ? 0.85 : 0.65, 0, 0, 0.95);
    else cairo_set_source_rgba(cr, C[m][0], C[m][1], C[m][2], 0.95);
    cairo_set_line_width(cr, m == ELL_COV ? 1.5 : 1.2);
    if (m == ELL_U) cairo_set_dash(cr, D1, 2, 0);
    else if (m == ELL_CEU) cairo_set_dash(cr, D2, 2, 0);
    else cairo_set_dash(cr, NULL, 0, 0);
}

static void draw_asteroids(cairo_t *cr, const Frame *f, int w, int h) {
    if (!A.show_ast) return;
    const double *xy = ast_xy(f);
    if (!xy) return;
    double scale = f->solved ? f->plate.scale : f->wcs.valid ? wcs_scale(&f->wcs) : 1;
    int nvis = 0;
    for (int i = 0; i < A.af.n; i++) if (ast_visible(&A.af.o[i])) nvis++;
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10);
    double lab[64][4]; int nlab = 0;      /* the names already written, so as not to write one over another */
    for (int i = 0; i < A.af.n; i++) {
        const AstObj *o = &A.af.o[i];
        if (!ast_visible(o) || !isfinite(xy[4 * i])) continue;
        double sx, sy; f2s(f, xy[4 * i], xy[4 * i + 1], &sx, &sy);
        if (sx < -60 || sy < -60 || sx > w + 60 || sy > h + 60) continue;
        int sel = i == A.ast_sel;
        fam_color(cr, o->fam, 1);
        cairo_set_line_width(cr, sel ? 2.2 : 1.3);
        double r = sel ? 10 : 7;
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, r, 0, 2 * M_PI);
        cairo_stroke(cr);
        /* the uncertainty ellipses chosen; they overlap, each with its look */
        for (int m = 0; m < ELL_N; m++) {
            int want = o->fam == FAM_OWN ? m == ELL_COV : (A.cfg.ell_show >> m) & 1;
            if (!want || !o->ell[m].ok) continue;
            double de = m == ELL_COV ? o->cov_de : 0, dn = m == ELL_COV ? o->cov_dn : 0;
            if (draw_sky_ellipse(cr, f, xy[4 * i], xy[4 * i + 1], &o->ell[m], A.cfg.ell_sigma, de, dn)) {
                ell_style(cr, m);
                if (o->fam == FAM_OWN) fam_color(cr, FAM_OWN, 1);     /* the own ones keep their colour */
                cairo_stroke(cr);
                /* JPL's orbit puts the object a little elsewhere: its centre */
                if (m == ELL_COV && hypot(de, dn) > 0.5) {
                    double cx, cy; MpcEll pt = { 1, 0.0001, 0.0001, 0 };
                    if (draw_sky_ellipse(cr, f, xy[4 * i], xy[4 * i + 1], &pt, 1, de, dn)) {
                        cairo_get_current_point(cr, &cx, &cy); cairo_new_path(cr);
                        cairo_move_to(cr, cx - 4, cy); cairo_line_to(cr, cx + 4, cy); cairo_move_to(cr, cx, cy - 4); cairo_line_to(cr, cx, cy + 4);
                        cairo_stroke(cr);
                    }
                }
                cairo_set_dash(cr, NULL, 0, 0);
            }
        }
        fam_color(cr, o->fam, 1);
        /* own orbits without an ellipse: how far it may be */
        if (o->fam == FAM_OWN && !o->ell[ELL_COV].ok && o->unc > 0 && scale > 0) {
            double ru = o->unc / scale * A.zoom;
            if (ru > r + 3 && ru < 20000) {
                double dash[] = { 5, 4 };
                cairo_set_dash(cr, dash, 2, 0);
                cairo_set_line_width(cr, 1.0);
                cairo_new_path(cr); cairo_arc(cr, sx, sy, ru, 0, 2 * M_PI); cairo_stroke(cr);
                cairo_set_dash(cr, NULL, 0, 0);
            }
        }
        /* the motion: an arrow to where it will be */
        if (isfinite(xy[4 * i + 2])) {
            double ex, ey; f2s(f, xy[4 * i + 2], xy[4 * i + 3], &ex, &ey);
            double dx = ex - sx, dy = ey - sy, L = hypot(dx, dy);
            if (L > 1e-6) {
                double ux = dx / L, uy = dy / L;
                if (L < r + 14) { ex = sx + ux * (r + 14); ey = sy + uy * (r + 14); L = r + 14; }
                cairo_set_line_width(cr, sel ? 1.8 : 1.1);
                cairo_move_to(cr, sx + ux * r, sy + uy * r);
                cairo_line_to(cr, ex, ey);
                cairo_stroke(cr);
                cairo_move_to(cr, ex, ey);
                cairo_line_to(cr, ex - 7 * ux + 3.5 * uy, ey - 7 * uy - 3.5 * ux);
                cairo_line_to(cr, ex - 7 * ux - 3.5 * uy, ey - 7 * uy + 3.5 * ux);
                cairo_close_path(cr);
                cairo_fill(cr);
            }
        }
        /* the name, unless there are too many and this one is faint */
        if (sel || nvis <= 60 || i < 60 || o->fam == FAM_OWN) {
            char t[80];
            if (isfinite(o->mag)) g_snprintf(t, sizeof t, "%s  %.1f", o->name, o->mag);
            else g_snprintf(t, sizeof t, "%s", o->name);
            cairo_text_extents_t te; cairo_text_extents(cr, t, &te);
            double lx = sx + r + 3, ly = sy - r - 1;
            for (int tries = 0; tries < 6; tries++) {
                int hit = 0;
                for (int k = 0; k < nlab && !hit; k++)
                    hit = lx < lab[k][2] && lx + te.x_advance > lab[k][0] && ly - 10 < lab[k][3] && ly > lab[k][1];
                if (!hit) break;
                ly += 12;
            }
            if (nlab < 64) { lab[nlab][0] = lx; lab[nlab][1] = ly - 10; lab[nlab][2] = lx + te.x_advance; lab[nlab][3] = ly; nlab++; }
            cairo_move_to(cr, lx, ly);
            cairo_show_text(cr, t);
        }
    }
}

static void ast_fill_list(void) {
    if (!A.ast_store) return;
    gtk_list_store_clear(A.ast_store);
    if (!A.af_ok) return;
    for (int i = 0; i < A.af.n; i++) {
        const AstObj *o = &A.af.o[i];
        if (!ast_visible(o)) continue;
        GtkTreeIter it;
        gtk_list_store_append(A.ast_store, &it);
        char m[16] = "", r[16], p[16];
        if (isfinite(o->mag)) g_snprintf(m, sizeof m, "%.1f", o->mag);
        g_snprintf(r, sizeof r, "%.2f", o->rate);
        g_snprintf(p, sizeof p, "%.0f°", o->pa);
        gtk_list_store_set(A.ast_store, &it, AC_NAME, o->name, AC_MAG, m, AC_RATE, r, AC_PA, p, AC_FAM, fam_label(o->fam), AC_IDX, i, -1);
    }
    char t[160];
    int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(A.ast_store), NULL);
    if (A.af.db_epoch > 0) {
        int y, mo, d, hh, mi; double s;
        cal_from_jd(A.af.db_epoch, &y, &mo, &d, &hh, &mi, &s);
        g_snprintf(t, sizeof t, _("%d en el campo hasta V %.1f · %s, época %04d-%02d-%02d"), n, A.cfg.ast_mag, A.af.source, y, mo, d);
    } else g_snprintf(t, sizeof t, _("%d en el campo (solo órbitas propias)"), n);
    if (A.ast_info) gtk_label_set_text(GTK_LABEL(A.ast_info), t);
}

/* the circle that holds every image of the series, and the middle of its times */
static int ast_geometry(double *ra0, double *dec0, double *rad, double *jd) {
    double ux = 0, uy = 0, uz = 0, t = 0;
    int n = 0;
    for (int i = 0; i < A.nfr; i++) {
        const Frame *f = A.fr[i];
        double ra, dec;
        if (!f->solved || !f->have_time || !frame_pix2sky(f, f->w / 2.0, f->h / 2.0, &ra, &dec)) continue;
        ux += cos(dec * M_PI / 180) * cos(ra * M_PI / 180); uy += cos(dec * M_PI / 180) * sin(ra * M_PI / 180); uz += sin(dec * M_PI / 180);
        t += f->et.jd_mid; n++;
    }
    if (!n) return 0;
    double L = sqrt(ux * ux + uy * uy + uz * uz);
    *ra0 = fmod(atan2(uy, ux) * 180 / M_PI + 360, 360); *dec0 = asin(uz / L) * 180 / M_PI;
    *jd = t / n;
    double rmax = 0;
    for (int i = 0; i < A.nfr; i++) {
        const Frame *f = A.fr[i];
        if (!f->solved) continue;
        double cx[4] = { 0, f->w, 0, f->w }, cy[4] = { 0, 0, f->h, f->h };
        for (int k = 0; k < 4; k++) {
            double ra, dec;
            if (!f->have_time || !frame_pix2sky(f, cx[k], cy[k], &ra, &dec)) continue;
            double c = sin(dec * M_PI / 180) * sin(*dec0 * M_PI / 180) + cos(dec * M_PI / 180) * cos(*dec0 * M_PI / 180) * cos((ra - *ra0) * M_PI / 180);
            rmax = fmax(rmax, acos(c > 1 ? 1 : c) * 180 / M_PI);
        }
    }
    *rad = rmax + 0.03;
    return 1;
}

typedef struct {
    AstField f;
    OrbitJob *own;
    int nown, ver;
    const MpcDb *db;
    Site site;
    int site_ok;
    double jd, ra0, dec0, rad, mag;
    char jpl_dir[1024];
} AstJob;

static int ast_job_progress(void *ud, double fr) { Task *t = ud; task_progress(t, fr, NULL); return task_cancelled(t); }

static int ast_job_run(Task *t, gpointer ud, char *err, size_t errlen) {
    AstJob *j = ud;
    int n = astfield_search(&j->f, j->db, j->own, j->nown, &j->site, j->site_ok, j->jd, j->ra0, j->dec0, j->rad, j->mag, ast_job_progress, t);
    if (n < 0) { g_snprintf(err, errlen, "%s", _("cancelado")); return -1; }
    astfield_apply_jpl_cache(&j->f, j->jpl_dir, 30);    /* the covariances already asked of JPL, for a month */
    return 0;
}

static void own_copy_free(OrbitJob *o, int n) { for (int i = 0; i < n; i++) free(o[i].o); g_free(o); }

static void ast_request(void);
static void ast_show_info(void);
static void act_identify(GtkAction *a, gpointer d);
static void ast_reopen_db(void);

static void ast_job_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t; (void)err;
    AstJob *j = ud;
    A.ast_busy = 0;
    if (ok && j->ver == A.ast_req_ver) {
        /* keep the selection on the same object */
        char selp[40] = "";
        if (A.af_ok && A.ast_sel >= 0 && A.ast_sel < A.af.n) g_snprintf(selp, sizeof selp, "%s", A.af.o[A.ast_sel].name);
        astfield_free(&A.af);
        A.af = j->f;
        A.af_ok = 1;
        A.astc_ver++;
        A.ast_sel = -1;
        for (int i = 0; selp[0] && i < A.af.n; i++) if (!strcmp(A.af.o[i].name, selp)) { A.ast_sel = i; break; }
        ast_fill_list();
        if (A.ast_sel >= 0) ast_show_info();
        redraw();
        int nv = 0;
        for (int i = 0; i < A.af.n; i++) if (ast_visible(&A.af.o[i])) nv++;
        if (!A.af.site_ok) say(_("%d asteroides en el campo (geocéntrico: falta el sitio en Preferencias)"), nv);
        else if (A.af.db_epoch > 0 && fabs(A.af.jd_ref - A.af.db_epoch) > 730)
            say(_("%d asteroides en el campo; las órbitas son de otra época (%.0f años): pueden faltar algunos"), nv, fabs(A.af.jd_ref - A.af.db_epoch) / 365.25);
        else say(_("%d asteroides en el campo hasta V %.1f"), nv, A.cfg.ast_mag);
    } else astfield_free(&j->f);
    own_copy_free(j->own, j->nown);
    g_free(j);
    if (A.ast_reopen_pending) { A.ast_reopen_pending = 0; ast_reopen_db(); return; }
    if (A.ast_pending) { A.ast_pending = 0; ast_request(); return; }
    if (A.ast_identify_after && A.af_ok) { A.ast_identify_after = 0; act_identify(NULL, NULL); }
}

static void ast_offer_download(void);
static void ast_show_info(void);

/* look for the asteroids of the series again (in the background) */
static void ast_request(void) {
    if (!A.show_ast && !A.ast_identify_after) return;
    if (A.ast_busy) { A.ast_pending = 1; return; }
    double ra0, dec0, rad, jd;
    if (!ast_geometry(&ra0, &dec0, &rad, &jd)) {
        if (A.nfr) say(_("Para comparar con los asteroides hace falta reducir la placa de las imágenes (R) y la hora de cada una"));
        return;
    }
    if (!A.astdb_ok) {   /* not opened yet (the button remembered on at start comes before the opening) */
        char err[256];
        A.astdb_ok = mpcorb_open(&A.astdb, config_ast_path(), err, sizeof err) == 0;
        if (A.astdb_ok) mpcorb_open_unc(&A.astdb, config_unc_path(), err, sizeof err);
    }
    if (!A.astdb_ok && !A.nown) { ast_offer_download(); return; }
    AstJob *j = g_new0(AstJob, 1);
    j->db = A.astdb_ok ? &A.astdb : NULL;
    j->nown = A.nown;
    j->own = g_new0(OrbitJob, A.nown ? A.nown : 1);
    for (int i = 0; i < A.nown; i++) {
        j->own[i] = A.own[i];
        j->own[i].o = malloc((size_t)(A.own[i].n ? A.own[i].n : 1) * sizeof(Obs));
        memcpy(j->own[i].o, A.own[i].o, (size_t)A.own[i].n * sizeof(Obs));
    }
    j->site_ok = site_from_config(&A.cfg, &j->site);
    g_snprintf(j->jpl_dir, sizeof j->jpl_dir, "%s", config_jpl_dir());
    j->jd = jd; j->ra0 = ra0; j->dec0 = dec0; j->rad = rad;
    j->mag = fmax(A.cfg.ast_mag, 18) + 1;
    j->ver = ++A.ast_req_ver;
    A.ast_busy = 1;
    task_thread(_("Asteroides del campo"), ast_job_run, ast_job_done, j);
}

/* The comparisons with the known asteroids are made on reduced images only: offer to reduce the series. 1 = ready. */
static int need_plate(const char *what) {
    if (!A.nfr) return 0;
    int n = 0;
    for (int k = 0; k < A.nfr; k++) if (!A.fr[k]->solved) n++;
    if (!n) return 1;
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s",
                                          _("Primero hay que reducir la placa"));
    char t[600];
    g_snprintf(t, sizeof t, ngettext("%s se hace sobre imágenes con solución de placa: constantes ajustadas contra el catálogo, con sus "
                                     "estrellas de referencia y residuos. %d imagen no la tiene (un WCS en la cabecera dice hacia dónde "
                                     "apunta, pero no alcanza: se usa para empezar la reducción).",
                                     "%s se hace sobre imágenes con solución de placa: constantes ajustadas contra el catálogo, con sus "
                                     "estrellas de referencia y residuos. %d imágenes no la tienen (un WCS en la cabecera dice hacia dónde "
                                     "apuntan, pero no alcanza: se usa para empezar la reducción).", n), what, n);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", t);
    gtk_dialog_add_buttons(GTK_DIALOG(q), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("_Reducir la serie"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(q), GTK_RESPONSE_OK);
    int r = gtk_dialog_run(GTK_DIALOG(q));
    gtk_widget_destroy(q);
    if (r != GTK_RESPONSE_OK) return 0;
    act_reduce_all(NULL, NULL);
    for (int k = 0; k < A.nfr; k++) if (A.fr[k]->solved) return 1;   /* what could be reduced is enough to go on */
    return 0;
}

static void on_ast_toggle(GtkToggleAction *t, gpointer d) {
    (void)d;
    A.show_ast = gtk_toggle_action_get_active(t);
    /* asked by the observer (not on start): the images must be reduced */
    if (A.show_ast && A.nfr && gtk_widget_get_realized(A.win) && gtk_widget_get_visible(A.win) && !need_plate(_("Comparar con los asteroides conocidos"))) {
        say(_("Asteroides: hace falta reducir la placa (R)"));
        A.af_stale = 1;
        redraw();
        return;
    }
    if (A.show_ast && (!A.af_ok || A.af_stale)) { A.af_stale = 0; ast_request(); }
    redraw();
}

static void on_ast_mag(GtkRange *r, gpointer d) {
    (void)d;
    A.cfg.ast_mag = gtk_range_get_value(r);
    if (A.af_ok && A.cfg.ast_mag > A.af.mag_lim && A.show_ast) ast_request();
    ast_fill_list();
    redraw();
}

/* the series changed (images opened or closed, plates reduced): the field has to be looked for again */
static void ast_series_changed(void) {
    A.astc_ver++;
    if (A.show_ast) ast_request(); else A.af_stale = 1;
}

static void on_ast_row(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *c, gpointer d) {
    (void)c; (void)d;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter(gtk_tree_view_get_model(tv), &it, path)) return;
    int k; gtk_tree_model_get(gtk_tree_view_get_model(tv), &it, AC_IDX, &k, -1);
    A.ast_sel = k;
    Frame *f = cur_frame();
    const double *xy = f ? ast_xy(f) : NULL;
    if (xy && isfinite(xy[4 * k])) { A.cx = xy[4 * k]; A.cy = xy[4 * k + 1]; A.dirty = 1; }
    redraw();
}

/* what is known of the uncertainty of the selected asteroid, under the list */
static void ast_show_info(void) {
    if (!A.ast_info || !A.af_ok) return;
    if (A.ast_sel < 0 || A.ast_sel >= A.af.n) { ast_fill_list(); return; }
    const AstObj *o = &A.af.o[A.ast_sel];
    GString *b = g_string_new(o->name);
    int k = A.cfg.ell_sigma;
    g_string_append_printf(b, _(" · elipses de %dσ:"), k);
    static const char *const LAB[ELL_N] = { "U", "CEU", N_("covarianza") };
    int any = 0;
    for (int m = 0; m < ELL_N; m++) {
        const MpcEll *e = &o->ell[m];
        if (!e->ok) continue;
        any = 1;
        const char *lab = m == ELL_COV ? (o->fam == FAM_OWN ? _("ajuste propio") : "JPL") : m == ELL_U ? LAB[0] : LAB[1];
        if (m == ELL_U) g_string_append_printf(b, "\n  U %d: ", o->u); else g_string_append_printf(b, "\n  %s: ", lab);
        if (k * e->a >= 3600) g_string_append_printf(b, "%.2f° × %.2f°", k * e->a / 3600, k * e->b / 3600);
        else if (k * e->a >= 60) g_string_append_printf(b, "%.1f′ × %.1f′", k * e->a / 60, k * e->b / 60);
        else g_string_append_printf(b, "%.1f″ × %.1f″", k * e->a, k * e->b);
        g_string_append_printf(b, _(", AP %.0f°"), e->pa);
        if (m == ELL_COV && hypot(o->cov_de, o->cov_dn) > 0.5) g_string_append_printf(b, _(", centro a %.1f″"), hypot(o->cov_de, o->cov_dn));
    }
    if (!any) g_string_append(b, _("\n  ninguna (la fuente de las órbitas no las trae: ver Órbitas de asteroides…, o pedir la covarianza a JPL)"));
    else g_string_append(b, _("\n  U a trazos, CEU punteada, JPL continua; las propias, en su color. Si es más chica que unos píxeles, una rayita en la dirección de su eje mayor."));
    gtk_label_set_text(GTK_LABEL(A.ast_info), b->str);
    g_string_free(b, TRUE);
}

static void on_ast_cursor(GtkTreeView *tv, gpointer d) {
    (void)d;
    GtkTreePath *p = NULL;
    gtk_tree_view_get_cursor(tv, &p, NULL);
    if (!p) return;
    GtkTreeIter it;
    if (gtk_tree_model_get_iter(gtk_tree_view_get_model(tv), &it, p)) { int k; gtk_tree_model_get(gtk_tree_view_get_model(tv), &it, AC_IDX, &k, -1); A.ast_sel = k; ast_show_info(); redraw(); }
    gtk_tree_path_free(p);
}

/* ---- the catalogue: open, update, import */

static void ast_reopen_db(void) {
    if (A.ast_busy) { A.ast_reopen_pending = 1; return; }
    if (A.astdb_ok) mpcorb_close(&A.astdb);
    char err[512] = "";
    A.astdb_ok = mpcorb_open(&A.astdb, config_ast_path(), err, sizeof err) == 0;
    if (A.astdb_ok) mpcorb_open_unc(&A.astdb, config_unc_path(), err, sizeof err);
    A.af_ok = 0; A.astc_ver++;
    if (A.show_ast) ast_request(); else A.af_stale = 1;
}

static int ast_db_age_days(void) {
    if (!A.astdb_ok) return -1;
    return (int)((time(NULL) - (time_t)A.astdb.created) / 86400);
}

typedef struct { char *src; int source; int del; } ConvJob;

static int conv_progress(void *ud, long lines) {
    Task *t = ud;
    double expected = 1.5e6;
    char d[64]; g_snprintf(d, sizeof d, _("%ld líneas"), lines);
    task_progress(t, fmin(0.99, lines / expected), d);
    return task_cancelled(t);
}

static int conv_run(Task *t, gpointer ud, char *err, size_t errlen) {
    ConvJob *c = ud;
    char *dir = g_path_get_dirname(config_ast_path());
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    long n = mpcorb_convert(c->src, config_ast_path(), conv_progress, t, err, errlen);
    return n > 0 ? 0 : -1;
}

static void conv_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t;
    ConvJob *c = ud;
    A.ast_updating = 0;
    if (c->del) unlink(c->src);
    if (ok) { ast_reopen_db(); say(_("Órbitas de asteroides al día: %zu"), A.astdb.n); }
    else say(_("No se pudieron preparar las órbitas: %s"), err);
    g_free(c->src); g_free(c);
}

static void ast_convert(const char *path, int del) {
    if (!path || !*path) return;
    ConvJob *c = g_new0(ConvJob, 1);
    c->src = g_strdup(path); c->del = del;
    char *base = g_path_get_basename(path);
    char lab[96]; g_snprintf(lab, sizeof lab, _("Preparando %s"), base);
    g_free(base);
    task_thread(lab, conv_run, conv_done, c);
}

static void dl_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t;
    char *dest = ud;
    if (ok) ast_convert(dest, 1);
    else { A.ast_updating = 0; say(_("No se pudo descargar el catálogo de órbitas: %s"), err); }
    g_free(dest);
}

/* ---- the uncertainties of the other catalogue (CEU of the astorb when the orbits are the MPC's, U of the MPCORB
 * when they are the astorb) */
static int unc_other_source(void) { return A.cfg.ast_source == 2 ? 0 : 2; }

static int unc_run(Task *t, gpointer ud, char *err, size_t errlen) {
    long n = mpcorb_convert_unc(ud, config_unc_path(), conv_progress, t, err, errlen);
    return n > 0 ? 0 : -1;
}

static void unc_conv_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t;
    A.unc_updating = 0;
    unlink(ud);
    g_free(ud);
    if (ok) { ast_reopen_db(); say(_("Incertidumbres de la otra fuente al día: %zu órbitas"), A.astdb.nunc); }
    else say(_("No se pudieron preparar las incertidumbres: %s"), err);
}

static void unc_dl_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t;
    if (ok) {
        char *base = g_path_get_basename(ud);
        char lab[96]; g_snprintf(lab, sizeof lab, _("Preparando %s"), base);
        g_free(base);
        task_thread(lab, unc_run, unc_conv_done, ud);
    } else { A.unc_updating = 0; say(_("No se pudo descargar el catálogo de órbitas: %s"), err); g_free(ud); }
}

static void unc_update(void) {
    if (A.unc_updating) { say(_("Las órbitas ya se están descargando")); return; }
    int src = unc_other_source();
    char *name = g_strdup_printf("unc-%s", config_ast_name(src));
    char *dest = g_build_filename(g_get_user_data_dir(), "astrometria", name, NULL);
    g_free(name);
    A.unc_updating = 1;
    task_download(src == 2 ? _("astorb (CEU)") : _("MPCORB (U)"), config_ast_url(src), dest, unc_dl_done, dest);
}

/* ---- the covariance of JPL, asked object by object (one request at a time, as JPL asks) */
static void jpl_next(void);

static void jpl_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t;
    char *q = ud;
    char file[96], path[1200];
    {   /* the file name of the query */
        size_t k = 0;
        for (const char *p = q; *p && k + 6 < sizeof file; p++) file[k++] = (*p == ' ' || *p == '/' || *p == '\\') ? '_' : *p;
        file[k] = 0; g_strlcat(file, ".json", sizeof file);
    }
    g_snprintf(path, sizeof path, "%s/%s", config_jpl_dir(), file);
    if (!ok) say(_("JPL: no se pudo descargar la covarianza de %s: %s"), q, err);
    else {
        char *js = NULL, msg[160] = "";
        SbdbOrbit so;
        if (!g_file_get_contents(path, &js, NULL, NULL) || sbdb_parse(js, &so, msg, sizeof msg)) {
            say(_("JPL no da una covarianza para %s (%s)"), q, msg[0] ? msg : "?");
            unlink(path);
        } else {
            int applied = 0;
            for (int i = 0; A.af_ok && i < A.af.n; i++) {
                char qi[64];
                astfield_jpl_query(&A.af.o[i], qi, sizeof qi, NULL, 0);
                if (!strcmp(qi, q) && !astfield_apply_jpl(&A.af, i, &so)) applied = 1;
            }
            if (applied) {
                if (!(A.cfg.ell_show & 4)) gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "EllCov")), TRUE);
                say(_("Covarianza de JPL para %s (%s)"), q, so.fullname);
                ast_show_info();
                redraw();
            }
        }
        g_free(js);
    }
    g_free(q);
    A.jpl_busy = 0;
    jpl_next();
}

static void jpl_next(void) {
    if (A.jpl_busy || !A.jpl_q || g_queue_is_empty(A.jpl_q)) return;
    char *q = g_queue_pop_head(A.jpl_q);
    g_mkdir_with_parents(config_jpl_dir(), 0755);
    char *esc = g_uri_escape_string(q, NULL, FALSE);
    char *url = g_strdup_printf("https://ssd-api.jpl.nasa.gov/sbdb.api?sstr=%s&cov=mat&full-prec=1", esc);
    char file[96];
    size_t k = 0;
    for (const char *p = q; *p && k + 6 < sizeof file; p++) file[k++] = (*p == ' ' || *p == '/' || *p == '\\') ? '_' : *p;
    file[k] = 0; g_strlcat(file, ".json", sizeof file);
    char *dest = g_build_filename(config_jpl_dir(), file, NULL);
    char lab[80]; g_snprintf(lab, sizeof lab, "JPL %s", q);
    A.jpl_busy = 1;
    task_download(lab, url, dest, jpl_done, q);
    g_free(esc); g_free(url); g_free(dest);
}

static void jpl_ask(const AstObj *o) {
    if (o->own >= 0) return;
    if (!A.jpl_q) A.jpl_q = g_queue_new();
    char q[64]; astfield_jpl_query(o, q, sizeof q, NULL, 0);
    for (GList *l = A.jpl_q->head; l; l = l->next) if (!strcmp(l->data, q)) return;
    g_queue_push_tail(A.jpl_q, g_strdup(q));
}

static void act_jpl_sel(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.af_ok || A.ast_sel < 0 || A.ast_sel >= A.af.n || A.af.o[A.ast_sel].own >= 0) {
        say(_("Elegí un asteroide conocido en la pestaña Asteroides para pedir su covarianza a JPL")); return;
    }
    jpl_ask(&A.af.o[A.ast_sel]);
    jpl_next();
}

static void act_jpl_all(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    if (!A.af_ok) { say(_("Primero: Mostrar asteroides en la región (K)")); return; }
    int n = 0;
    for (int i = 0; i < A.af.n && n < 100; i++) if (A.af.o[i].own < 0 && ast_visible(&A.af.o[i])) { jpl_ask(&A.af.o[i]); n++; }
    say(ngettext("Pidiendo la covarianza de %d asteroide a JPL, de a uno", "Pidiendo la covarianza de %d asteroides a JPL, de a uno", n), n);
    jpl_next();
}

static void on_ell_toggle(GtkToggleAction *t, gpointer d) {
    int bit = GPOINTER_TO_INT(d);
    (void)bit;
    const char *nm = gtk_action_get_name(GTK_ACTION(t));
    int m = !strcmp(nm, "EllU") ? 1 : !strcmp(nm, "EllCEU") ? 2 : 4;
    if (gtk_toggle_action_get_active(t)) A.cfg.ell_show |= m; else A.cfg.ell_show &= ~m;
    if (gtk_toggle_action_get_active(t) && !A.show_ast)
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "ShowAst")), TRUE);
    save_settings();
    redraw();
}

static void on_ell_sigma(GtkRadioAction *a, GtkRadioAction *cur, gpointer d) {
    (void)a; (void)d;
    A.cfg.ell_sigma = gtk_radio_action_get_current_value(cur) ? 3 : 1;
    save_settings();
    ast_show_info();
    redraw();
}

static void obscodes_done(Task *t, int ok, const char *err, gpointer ud) {
    (void)t; (void)ud;
    if (!ok) say(_("No se pudo descargar la lista de observatorios: %s"), err);
}

static int file_age_days(const char *path) {
    struct stat st;
    if (stat(path, &st)) return -1;
    return (int)((time(NULL) - st.st_mtime) / 86400);
}

/* downloads the orbits of the chosen source (and the list of observatories, if old) */
static void ast_update(void) {
    if (A.ast_updating) { say(_("Las órbitas ya se están descargando")); return; }
    int src = A.cfg.ast_source;
    char *dest = g_build_filename(g_get_user_data_dir(), "astrometria", config_ast_name(src), NULL);
    char lab[64]; g_snprintf(lab, sizeof lab, "%s", src == 1 ? "NEA.txt" : src == 2 ? "astorb" : "MPCORB");
    A.ast_updating = 1;
    task_download(lab, config_ast_url(src), dest, dl_done, dest);
    int oa = file_age_days(obscodes_path());
    if (oa < 0 || oa > 180) task_download(_("Observatorios"), "https://minorplanetcenter.net/iau/lists/ObsCodes.html", obscodes_path(), obscodes_done, NULL);
}

static void ast_offer_download(void) {
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s",
                                          _("No hay órbitas de asteroides"));
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s",
        _("Para mostrar los asteroides conocidos hace falta el catálogo de órbitas del MPC (MPCORB, unos 90 MB). "
          "Se descarga en segundo plano: el avance se ve arriba a la derecha. También se puede elegir otro en "
          "Imagen → Asteroides → Órbitas de asteroides…"));
    gtk_dialog_add_buttons(GTK_DIALOG(q), _("Más _tarde"), GTK_RESPONSE_CANCEL, _("_Descargar ahora"), GTK_RESPONSE_OK, NULL);
    int r = gtk_dialog_run(GTK_DIALOG(q));
    gtk_widget_destroy(q);
    if (r == GTK_RESPONSE_OK) ast_update();
}

/* at start: if the orbits are older than the setting, offer to update them */
static gboolean ast_startup_check(gpointer d) {
    (void)d;
    if (A.cfg.ast_ask_days <= 0) return FALSE;
    int age = ast_db_age_days();
    if (age >= 0 && age <= A.cfg.ast_ask_days) return FALSE;
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s",
                                          age < 0 ? _("¿Descargar las órbitas de los asteroides?") : _("¿Actualizar las órbitas de los asteroides?"));
    char t[400];
    if (age < 0) g_snprintf(t, sizeof t, "%s", _("Con el catálogo de órbitas del MPC Astrometria muestra los asteroides conocidos sobre las imágenes "
                                                  "e identifica los objetos medidos. Son unos 90 MB; se descargan en segundo plano."));
    else g_snprintf(t, sizeof t, _("Las órbitas (%s) tienen %d días. El MPC las actualiza todos los días; se descargan en segundo plano y "
                                   "el avance se ve arriba a la derecha."), A.astdb.source, age);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", t);
    GtkWidget *never = gtk_check_button_new_with_mnemonic(_("_No volver a preguntar (se cambia en Órbitas de asteroides…)"));
    gtk_box_pack_end(GTK_BOX(GTK_DIALOG(q)->vbox), never, FALSE, FALSE, 4);
    gtk_widget_show(never);
    gtk_dialog_add_buttons(GTK_DIALOG(q), _("Más _tarde"), GTK_RESPONSE_CANCEL, age < 0 ? _("_Descargar") : _("_Actualizar"), GTK_RESPONSE_OK, NULL);
    int r = gtk_dialog_run(GTK_DIALOG(q));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(never))) { A.cfg.ast_ask_days = 0; save_settings(); }
    gtk_widget_destroy(q);
    if (r == GTK_RESPONSE_OK) ast_update();
    return FALSE;
}

/* ---- own orbits */

static const char *orbits_dir(void) {
    static char d[1024];
    if (!d[0]) g_snprintf(d, sizeof d, "%s/astrometria/orbitas", g_get_user_data_dir());
    g_mkdir_with_parents(d, 0755);
    return d;
}

/* when the orbit is used: the time of the images if there are, else now */
static double eval_time(void) {
    double t = 0; int n = 0;
    for (int i = 0; i < A.nfr; i++) if (A.fr[i]->have_time) { t += A.fr[i]->et.jd_mid; n++; }
    return n ? t / n : 2440587.5 + (double)time(NULL) / 86400.0;
}

/* a preliminary orbit is good for a few days: say how many, and whether they are gone */
static void own_warn(const OrbitJob *j) {
    Site s; int ok = site_from_config(&A.cfg, &s);
    if (!ok) memset(&s, 0, sizeof s);
    double first, last;
    astfield_own_arc(j, &first, &last);
    double valid = astfield_own_validity(j, &s, 1800);
    double t = eval_time(), since = t - last;
    int y, mo, d, h, mi; double sec;
    cal_from_jd(last, &y, &mo, &d, &h, &mi, &sec);
    char arc[32];
    if (last - first < 1) g_snprintf(arc, sizeof arc, _("%.1f horas"), (last - first) * 24); else g_snprintf(arc, sizeof arc, _("%.1f días"), last - first);
    const char *meth = j->orb.method == ORB_VAISALA ? _("Väisälä, de una sola noche") : _("ajustada por mínimos cuadrados");
    char head[200], body[900];
    g_snprintf(head, sizeof head, _("Órbita preliminar de %s"), j->n ? j->o[0].desig : "?");
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, _("Es una órbita %s, con %d observaciones en un arco de %s (la última, el %04d-%02d-%02d). "), meth, j->n, arc, y, mo, d);
    if (valid < 1) g_string_append(b, _("Con tan pocos datos la posición prevista se aleja más de 30′ ya al día siguiente: sirve solo como orientación. "));
    else {
        int nv = (int)floor(valid + 0.5);
        g_string_append_printf(b, ngettext("La posición prevista se mantiene dentro de 30′ hasta %d día después de la última observación. ",
                                           "La posición prevista se mantiene dentro de 30′ unos %d días después de la última observación. ", nv), nv);
    }
    int bad = since > fmax(valid, 1);
    if (since >= 1) {
        int nd = (int)floor(since + 0.5);
        if (A.nfr) g_string_append_printf(b, ngettext("Las imágenes abiertas son de %d día después.", "Las imágenes abiertas son de %d días después.", nd), nd);
        else g_string_append_printf(b, ngettext("Pasó %d día.", "Pasaron %d días.", nd), nd);
        g_string_append(b, bad ? _(" Ya no es confiable: el objeto puede estar lejos de donde se marca; buscalo en un radio mucho mayor.")
                               : _(" Todavía sirve para buscarlo: se marca con su radio de búsqueda."));
    }
    g_snprintf(body, sizeof body, "%s", b->str);
    g_string_free(b, TRUE);
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(A.win), GTK_DIALOG_MODAL, bad || valid < 1 ? GTK_MESSAGE_WARNING : GTK_MESSAGE_INFO,
                                          GTK_BUTTONS_OK, "%s", head);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(q), "%s", body);
    gtk_dialog_run(GTK_DIALOG(q));
    gtk_widget_destroy(q);
}

static int own_add(const char *path, int remember, char *err, size_t errlen) {
    SiteList sites = { 0 };
    char e2[256];
    if (g_file_test(obscodes_path(), G_FILE_TEST_EXISTS)) obscodes_load(&sites, 0, e2, sizeof e2);
    Site own; int own_ok = site_from_config(&A.cfg, &own);
    OrbitJob j;
    int r = orbit_job_load(path, &j, &sites, &own, own_ok, err, errlen);
    sites_free(&sites);
    if (r) return -1;
    snprintf(j.msg, sizeof j.msg, "%s", path);
    /* the same file again replaces the old one */
    for (int i = 0; i < A.nown; i++) if (!strcmp(A.own[i].msg, path)) { orbit_job_free(&A.own[i]); A.own[i] = j; goto done; }
    A.own = g_renew(OrbitJob, A.own, A.nown + 1);
    A.own[A.nown++] = j;
    if (remember && !strstr(A.cfg.own_orbits, path)) {
        size_t l = strlen(A.cfg.own_orbits);
        g_snprintf(A.cfg.own_orbits + l, sizeof A.cfg.own_orbits - l, "%s%s", l ? "\n" : "", path);
        save_settings();
    }
done:
    if (A.ast_busy) A.ast_pending = 1; else ast_series_changed();
    if (remember == 1) for (int i = 0; i < A.nown; i++) if (!strcmp(A.own[i].msg, path)) own_warn(&A.own[i]);
    return 0;
}

static void own_remove(int i) {
    if (i < 0 || i >= A.nown) return;
    /* forget it in the settings */
    GString *s = g_string_new(NULL);
    char **v = g_strsplit(A.cfg.own_orbits, "\n", -1);
    for (int k = 0; v[k]; k++) if (v[k][0] && strcmp(v[k], A.own[i].msg)) g_string_append_printf(s, "%s%s", s->len ? "\n" : "", v[k]);
    g_strfreev(v);
    g_snprintf(A.cfg.own_orbits, sizeof A.cfg.own_orbits, "%s", s->str);
    g_string_free(s, TRUE);
    save_settings();
    orbit_job_free(&A.own[i]);
    memmove(A.own + i, A.own + i + 1, (size_t)(A.nown - i - 1) * sizeof(OrbitJob));
    A.nown--;
    A.af_ok = 0;
    ast_series_changed();
}

static void own_load_saved(void) {
    char **v = g_strsplit(A.cfg.own_orbits, "\n", -1);
    for (int k = 0; v[k]; k++) {
        if (!v[k][0]) continue;
        char err[512];
        if (own_add(v[k], 0, err, sizeof err)) say("%s", err);
    }
    g_strfreev(v);
}

static void act_load_orbit(GtkAction *a, gpointer d) {
    (void)a; (void)d;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Cargar una órbita guardada"), GTK_WINDOW(A.win), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), orbits_dir());
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Órbitas de Astrometria (*.agorb)"));
    gtk_file_filter_add_pattern(ff, "*.agorb");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Todos los archivos"));
    gtk_file_filter_add_pattern(ff, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        GSList *l = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(fc));
        gtk_widget_hide(fc);              /* the warning of each orbit, without the chooser behind */
        while (gtk_events_pending()) gtk_main_iteration();
        for (GSList *p = l; p; p = p->next) {
            char err[512];
            if (own_add(p->data, 1, err, sizeof err)) error_box(_("No se pudo cargar la órbita"), err);
            else say(_("Órbita propia: %s (se muestra con los asteroides)"), (char *)p->data);
            g_free(p->data);
        }
        g_slist_free(l);
        if (!A.show_ast) toggle("ShowAst");
    }
    gtk_widget_destroy(fc);
}

/* ---- the window of the catalogue */

typedef struct { GtkWidget *dlg, *status, *src, *days, *arrow, *unc_lab, *unc_btn; GtkListStore *own; } AstDlg;

static void astdlg_status(AstDlg *d) {
    char t[400];
    if (A.astdb_ok) {
        int y, mo, dd, h, mi; double s;
        cal_from_jd(A.astdb.epoch, &y, &mo, &dd, &h, &mi, &s);
        time_t c = (time_t)A.astdb.created;
        char made[32]; strftime(made, sizeof made, "%Y-%m-%d", localtime(&c));
        g_snprintf(t, sizeof t, _("<b>%s</b>: %zu órbitas, preparado el %s (hace %d días); época de los elementos %04d-%02d-%02d."),
                   A.astdb.source, A.astdb.n, made, ast_db_age_days(), y, mo, dd);
    } else g_snprintf(t, sizeof t, "%s", _("<b>No hay catálogo de órbitas.</b> Elegí la fuente y «Actualizar ahora»."));
    if (tasks_busy()) g_strlcat(t, _("\nSe está descargando o preparando algo: el avance está arriba a la derecha."), sizeof t);
    gtk_label_set_markup(GTK_LABEL(d->status), t);
    if (d->unc_lab) {   /* the other catalogue, for the ellipses */
        int other = unc_other_source();
        char u[300];
        if (A.astdb.unc) {
            time_t c = (time_t)A.astdb.unc_created;
            char made[32]; strftime(made, sizeof made, "%Y-%m-%d", localtime(&c));
            g_snprintf(u, sizeof u, _("Incertidumbres de %s: %zu órbitas, preparado el %s."), A.astdb.unc_source, A.astdb.nunc, made);
        } else g_snprintf(u, sizeof u, other == 2 ? _("Para las elipses del astorb (CEU) con las órbitas del MPC hace falta también el astorb.")
                                                  : _("Para las elipses del MPCORB (U) con las órbitas del astorb hace falta también el MPCORB."));
        gtk_label_set_text(GTK_LABEL(d->unc_lab), u);
        gtk_button_set_label(GTK_BUTTON(d->unc_btn), other == 2 ? _("Descargar el astorb (solo las CEU)") : _("Descargar el MPCORB (solo U)"));
    }
    gtk_list_store_clear(d->own);
    for (int i = 0; i < A.nown; i++) {
        GtkTreeIter it;
        gtk_list_store_append(d->own, &it);
        char m[160];
        Site s; if (!site_from_config(&A.cfg, &s)) memset(&s, 0, sizeof s);
        double first, last;
        astfield_own_arc(&A.own[i], &first, &last);
        double valid = astfield_own_validity(&A.own[i], &s, 1800), since = eval_time() - last;
        g_snprintf(m, sizeof m, _("%s, %d obs.; vale ~%.0f días, pasaron %.0f%s"), A.own[i].orb.method == ORB_VAISALA ? "Väisälä" : _("mínimos cuadrados"),
                   A.own[i].n, valid, since, since > fmax(valid, 1) ? _(" — vencida") : "");
        char *base = g_path_get_basename(A.own[i].msg);
        gtk_list_store_set(d->own, &it, 0, A.own[i].n ? A.own[i].o[0].desig : "?", 1, m, 2, base, 3, i, -1);
        g_free(base);
    }
}

static void astdlg_update(GtkButton *b, gpointer p) {
    (void)b; AstDlg *d = p;
    A.cfg.ast_source = gtk_combo_box_get_active(GTK_COMBO_BOX(d->src));
    save_settings();
    ast_update();
    astdlg_status(d);
}

static void astdlg_import(GtkButton *b, gpointer p) {
    (void)b; AstDlg *d = p;
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Archivo de órbitas (MPCORB.DAT, NEA.txt o astorb.dat, también .gz)"), GTK_WINDOW(d->dlg),
                                                GTK_FILE_CHOOSER_ACTION_OPEN, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        if (!path) {   /* a name typed in the location bar is sometimes only known as a URI */
            char *uri = gtk_file_chooser_get_uri(GTK_FILE_CHOOSER(fc));
            if (uri) path = g_filename_from_uri(uri, NULL, NULL);
            g_free(uri);
        }
        if (path) ast_convert(path, 0);
        g_free(path);
    }
    gtk_widget_destroy(fc);
    astdlg_status(d);
}

static void astdlg_unc(GtkButton *b, gpointer p) {
    (void)b; AstDlg *d = p;
    A.cfg.ast_source = gtk_combo_box_get_active(GTK_COMBO_BOX(d->src));
    unc_update();
    astdlg_status(d);
}

static void astdlg_own_add(GtkButton *b, gpointer p) { (void)b; act_load_orbit(NULL, NULL); astdlg_status(p); }

static void astdlg_own_remove(GtkButton *b, gpointer p) {
    AstDlg *d = p;
    GtkTreeView *tv = g_object_get_data(G_OBJECT(b), "view");
    GtkTreeIter it; GtkTreeModel *m;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tv), &m, &it)) {
        int i; gtk_tree_model_get(m, &it, 3, &i, -1);
        own_remove(i);
    }
    astdlg_status(d);
}

static void act_ast_catalog(GtkAction *a, gpointer p) {
    (void)a; (void)p;
    AstDlg d; memset(&d, 0, sizeof d);
    d.dlg = gtk_dialog_new_with_buttons(_("Órbitas de asteroides"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                        GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(d.dlg), 640, 520);
    GtkWidget *box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    d.status = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(d.status), TRUE);
    gtk_widget_set_size_request(d.status, 600, -1);
    gtk_misc_set_alignment(GTK_MISC(d.status), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), d.status, FALSE, FALSE, 0);

    GtkWidget *t = gtk_table_new(4, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6); gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    d.src = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(d.src), _("MPCORB del MPC: todos los asteroides (unos 90 MB)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(d.src), _("Solo los NEAs del MPC (NEA.txt, unos 8 MB)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(d.src), _("astorb de Lowell: todos los asteroides (unos 110 MB)"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(d.src), A.cfg.ast_source);
    GtkWidget *l = gtk_label_new(_("Fuente")); gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), d.src, 1, 2, 0, 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    GtkWidget *bb = gtk_hbox_new(FALSE, 6);
    GtkWidget *up = gtk_button_new_with_mnemonic(_("_Actualizar ahora"));
    gtk_button_set_image(GTK_BUTTON(up), gtk_image_new_from_stock(GTK_STOCK_REFRESH, GTK_ICON_SIZE_BUTTON));
    GtkWidget *im = gtk_button_new_with_mnemonic(_("_Importar un archivo…"));
    gtk_widget_set_tooltip_text(im, _("Un MPCORB.DAT, NEA.txt o astorb.dat ya descargado (también comprimido con gzip)"));
    gtk_box_pack_start(GTK_BOX(bb), up, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), im, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(t), bb, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);
    d.days = gtk_spin_button_new_with_range(0, 365, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.days), A.cfg.ast_ask_days);
    GtkWidget *dh = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(dh), d.days, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dh), gtk_label_new(_("días (0 = no preguntar)")), FALSE, FALSE, 0);
    l = gtk_label_new(_("Al iniciar, ofrecer actualizarlas si tienen más de")); gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), dh, 1, 2, 2, 3, GTK_FILL, 0, 0, 0);
    d.arrow = gtk_spin_button_new_with_range(0, 1440, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.arrow), A.cfg.ast_arrow_min);
    GtkWidget *ah = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(ah), d.arrow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ah), gtk_label_new(_("minutos (0 = lo que dura la serie)")), FALSE, FALSE, 0);
    l = gtk_label_new(_("La flecha muestra el movimiento en")); gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), ah, 1, 2, 3, 4, GTK_FILL, 0, 0, 0);
    gtk_box_pack_start(GTK_BOX(box), t, FALSE, FALSE, 0);

    /* the uncertainties of the other catalogue */
    {
        GtkWidget *uf = gtk_frame_new(_("Elipses de incertidumbre"));
        GtkWidget *ub = gtk_vbox_new(FALSE, 4);
        gtk_container_set_border_width(GTK_CONTAINER(ub), 6);
        GtkWidget *ut = gtk_label_new(_("El MPCORB trae el parámetro U de cada órbita y el astorb la incertidumbre de efemérides (CEU): para "
                                        "ver las dos elipses a la vez se descarga también la otra fuente, de la que se guardan solo las "
                                        "incertidumbres (unos 60 MB). La covarianza se pide a JPL objeto por objeto, desde la pestaña Asteroides."));
        gtk_label_set_line_wrap(GTK_LABEL(ut), TRUE);
        gtk_widget_set_size_request(ut, 590, -1);
        gtk_misc_set_alignment(GTK_MISC(ut), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(ub), ut, FALSE, FALSE, 0);
        GtkWidget *uh = gtk_hbox_new(FALSE, 8);
        d.unc_lab = gtk_label_new("");
        gtk_label_set_line_wrap(GTK_LABEL(d.unc_lab), TRUE);
        gtk_widget_set_size_request(d.unc_lab, 360, -1);
        gtk_misc_set_alignment(GTK_MISC(d.unc_lab), 0, 0.5);
        d.unc_btn = gtk_button_new_with_label("");
        gtk_button_set_image(GTK_BUTTON(d.unc_btn), gtk_image_new_from_stock(GTK_STOCK_REFRESH, GTK_ICON_SIZE_BUTTON));
        gtk_box_pack_start(GTK_BOX(uh), d.unc_lab, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(uh), d.unc_btn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ub), uh, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(uf), ub);
        gtk_box_pack_start(GTK_BOX(box), uf, FALSE, FALSE, 0);
        g_signal_connect(d.unc_btn, "clicked", G_CALLBACK(astdlg_unc), &d);
    }

    /* own orbits */
    GtkWidget *fr = gtk_frame_new(_("Órbitas propias que se muestran (guardadas desde la ventana Órbita)"));
    GtkWidget *ob = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(ob), 6);
    d.own = gtk_list_store_new(4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
    GtkWidget *ov = gtk_tree_view_new_with_model(GTK_TREE_MODEL(d.own));
    const char *oh[] = { N_("Objeto"), N_("Órbita"), N_("Archivo") };
    for (int k = 0; k < 3; k++) {
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(_(oh[k]), gtk_cell_renderer_text_new(), "text", k, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(ov), c);
    }
    GtkWidget *sw = scrolled(ov);
    gtk_widget_set_size_request(sw, -1, 120);
    gtk_box_pack_start(GTK_BOX(ob), sw, TRUE, TRUE, 0);
    GtkWidget *obb = gtk_hbox_new(FALSE, 6);
    GtkWidget *oadd = gtk_button_new_from_stock(GTK_STOCK_ADD), *orem = gtk_button_new_from_stock(GTK_STOCK_REMOVE);
    g_object_set_data(G_OBJECT(orem), "view", ov);
    gtk_box_pack_start(GTK_BOX(obb), oadd, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(obb), orem, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ob), obb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(fr), ob);
    gtk_box_pack_start(GTK_BOX(box), fr, TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Las órbitas se convierten una vez a un archivo propio que se recorre en menos de un segundo. Para "
                                      "imágenes de años antes de la época de los elementos, cada asteroide cercano se integra con los "
                                      "planetas, así que tarda más."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 600, -1);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d.dlg)->vbox), box, TRUE, TRUE, 0);
    g_signal_connect(up, "clicked", G_CALLBACK(astdlg_update), &d);
    g_signal_connect(im, "clicked", G_CALLBACK(astdlg_import), &d);
    g_signal_connect(oadd, "clicked", G_CALLBACK(astdlg_own_add), &d);
    g_signal_connect(orem, "clicked", G_CALLBACK(astdlg_own_remove), &d);
    astdlg_status(&d);
    gtk_widget_show_all(d.dlg);
    gtk_dialog_run(GTK_DIALOG(d.dlg));
    A.cfg.ast_source = gtk_combo_box_get_active(GTK_COMBO_BOX(d.src));
    A.cfg.ast_ask_days = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d.days));
    int arrow = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d.arrow));
    if (arrow != A.cfg.ast_arrow_min) { A.cfg.ast_arrow_min = arrow; A.astc_ver++; redraw(); }
    save_settings();
    gtk_widget_destroy(d.dlg);
    g_object_unref(d.own);
}

/* ---- identification of the measured objects */

enum { IC_OBJ, IC_VERDICT, IC_DPOS, IC_DRATE, IC_DPA, IC_DMAG, IC_V, IC_FAM, IC_DESIG, IC_MEAS, IC_N };

static void act_identify(GtkAction *a, gpointer p) {
    (void)a; (void)p;
    if (!A.nmeas) { error_box(_("No hay mediciones"), _("Medí el objeto (M) en las imágenes y después identificalo.")); return; }
    if (!need_plate(_("Identificar con los asteroides conocidos"))) return;
    if (!A.af_ok) {
        A.ast_identify_after = 1;
        if (!A.astdb_ok && !A.nown) { ast_offer_download(); A.ast_identify_after = 0; return; }
        say(_("Buscando los asteroides del campo; la identificación se abre cuando termine"));
        ast_request();
        return;
    }
    GtkTreeStore *st = gtk_tree_store_new(IC_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                          G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    /* every measured object */
    char done[64][24]; int nd = 0;
    for (int i = 0; i < A.nmeas && nd < 64; i++) {
        const char *des = A.meas[i].desig;
        int seen = 0;
        for (int k = 0; k < nd; k++) if (!strcmp(done[k], des)) seen = 1;
        if (seen) continue;
        g_strlcpy(done[nd++], des, 24);
        AstMeas *m = g_new(AstMeas, A.nmeas);
        int nm = 0;
        for (int k = 0; k < A.nmeas; k++) {
            const Meas *q = &A.meas[k];
            if (strcmp(q->desig, des)) continue;
            m[nm].jd_utc = q->jd; m[nm].ra = q->ra; m[nm].dec = q->dec; m[nm].mag = q->mag;
            m[nm].sig = isfinite(q->sig_ra) && isfinite(q->sig_dec) ? hypot(q->sig_ra, q->sig_dec) / M_SQRT2 : 0.5;
            nm++;
        }
        AstMatch best[6];
        int nb = astfield_identify(&A.af, A.own, m, nm, best, 6);
        GtkTreeIter pi;
        gtk_tree_store_append(st, &pi, NULL);
        char head[96];
        if (nb && best[0].verdict == ID_MATCH) g_snprintf(head, sizeof head, _("es %s"), A.af.o[best[0].obj].name);
        else if (nb && best[0].verdict == ID_MAYBE) g_snprintf(head, sizeof head, _("¿%s?"), A.af.o[best[0].obj].name);
        else g_snprintf(head, sizeof head, "%s", _("no coincide con ninguno conocido"));
        char mv[64] = "";
        if (nb && isfinite(best[0].rate)) g_snprintf(mv, sizeof mv, _("%d pos., %.2f\"/min AP %.0f°"), nm, best[0].rate, best[0].pa);
        else g_snprintf(mv, sizeof mv, _("%d pos."), nm);
        gtk_tree_store_set(st, &pi, IC_OBJ, des, IC_VERDICT, head, IC_DPOS, mv, IC_MEAS, des, IC_DESIG, "", -1);
        for (int b = 0; b < nb; b++) {
            const AstMatch *x = &best[b];
            const AstObj *o = &A.af.o[x->obj];
            if (x->verdict == ID_NO && b >= 3) break;
            char dp[24], dr[24] = "", da[24] = "", dm[24] = "", vv[16] = "";
            g_snprintf(dp, sizeof dp, "%.1f", x->dpos);
            if (isfinite(x->drate)) g_snprintf(dr, sizeof dr, "%+.2f", x->drate);
            if (isfinite(x->dpa)) g_snprintf(da, sizeof da, "%+.0f", x->dpa);
            if (isfinite(x->dmag)) g_snprintf(dm, sizeof dm, "%+.1f", x->dmag);
            if (isfinite(o->mag)) g_snprintf(vv, sizeof vv, "%.1f", o->mag);
            const char *vd = x->verdict == ID_MATCH ? _("✓ coincide") : x->verdict == ID_MAYBE ? _("posible") : _("no");
            GtkTreeIter ci;
            gtk_tree_store_append(st, &ci, &pi);
            gtk_tree_store_set(st, &ci, IC_OBJ, o->name, IC_VERDICT, vd, IC_DPOS, dp, IC_DRATE, dr, IC_DPA, da, IC_DMAG, dm, IC_V, vv,
                               IC_FAM, fam_label(o->fam), IC_DESIG, o->fam == FAM_OWN ? "" : o->desig, IC_MEAS, des, -1);
        }
        g_free(m);
    }
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Identificar los objetos medidos"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 _("_Usar esa designación"), 1, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 900, 460);
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(st));
    const char *hd[] = { N_("Objeto"), N_("Resultado"), N_("Δ posición \""), N_("Δ velocidad \"/min"), N_("Δ dirección °"), N_("Δ mag"), "V", N_("Tipo") };
    for (int k = 0; k < 8; k++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (k >= 2 && k <= 6) g_object_set(r, "xalign", 1.0, NULL);
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(k == 6 ? hd[k] : _(hd[k]), r, "text", k, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    gtk_tree_view_expand_all(GTK_TREE_VIEW(tv));
    gtk_box_pack_start(GTK_BOX(box), scrolled(tv), TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Para cada objeto medido se comparan la posición prevista de los asteroides conocidos (y de las órbitas "
                                      "propias) en la hora de cada medición, la velocidad y la dirección del movimiento y el brillo. "
                                      "«Coincide» quiere decir que todo cae dentro de los errores; «posible», cerca. Elegí un asteroide y "
                                      "«Usar esa designación» para reportarlo con su número o su designación provisoria."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 860, -1);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), box, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    while (gtk_dialog_run(GTK_DIALOG(dlg)) == 1) {
        GtkTreeIter it; GtkTreeModel *m;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it)) continue;
        char *desig = NULL, *meas = NULL;
        gtk_tree_model_get(m, &it, IC_DESIG, &desig, IC_MEAS, &meas, -1);
        if (desig && desig[0] && meas) {
            int n = 0;
            for (int k = 0; k < A.nmeas; k++) if (!strcmp(A.meas[k].desig, meas)) { g_strlcpy(A.meas[k].desig, desig, sizeof A.meas[k].desig); n++; }
            g_strlcpy(A.last_desig, desig, sizeof A.last_desig);
            fill_meas();
            redraw();
            say(_("%d mediciones de %s pasan a %s"), n, meas, desig);
            g_free(desig); g_free(meas);
            break;
        }
        g_free(desig); g_free(meas);
    }
    gtk_widget_destroy(dlg);
    g_object_unref(st);
}

/* ------------------------------------------------------------------ header sanitization */

static void act_hdrfix(GtkAction *a, gpointer p) {
    (void)a; (void)p;
    if (!A.nfr) return;
    HfConfig hc;
    config_hfconfig(&A.cfg, &hc);
    HfList *L = g_new0(HfList, A.nfr);
    char **names = g_new0(char *, A.nfr);
    for (int i = 0; i < A.nfr; i++) {
        hf_analyze(&A.fr[i]->im.hdr, A.fr[i]->w, A.fr[i]->h, &hc, &L[i]);
        names[i] = A.fr[i]->name;
    }
    static int backup = 0;
    if (hdrfix_dialog(GTK_WINDOW(A.win), A.nfr, names, L, &backup)) {
        GString *errs = g_string_new(NULL);
        for (int i = 0; i < A.nfr; i++) {
            Frame *f = A.fr[i];
            char err[400];
            int any = 0;
            for (int j = 0; j < L[i].n; j++) if (L[i].it[j].kind != HF_NOTE && L[i].it[j].on) any = 1;
            if (!any) continue;
            if (backup && hdrfix_backup(f->path, err, sizeof err)) { g_string_append_printf(errs, "%s: %s\n", f->name, err); continue; }
            if (frame_fix_header(f, &L[i], hc.software, A.cfg.date_is_mid, A.cfg.time_offset, err, sizeof err))
                g_string_append_printf(errs, "%s: %s\n", f->name, err);
            update_series_row(i);
        }
        char t[200];
        hdrfix_summary(A.nfr, L, t, sizeof t);
        if (errs->len) error_box(_("No se pudieron escribir algunas cabeceras"), errs->str);
        else say("%s", t);
        g_string_free(errs, TRUE);
        fill_header();
        redraw();
    }
    for (int i = 0; i < A.nfr; i++) hf_list_free(&L[i]);
    g_free(L); g_free(names);
}

static void act_orbit(GtkAction *a, gpointer p) {
    (void)a; (void)p;
    OrbDlg d; memset(&d, 0, sizeof d);
    d.dlg = gtk_dialog_new_with_buttons(_("Órbita"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                        GTK_STOCK_SAVE_AS, 1, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(d.dlg), 940, 640);
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);

    /* sources */
    GtkWidget *src = gtk_hbox_new(FALSE, 8);
    GtkWidget *left = gtk_vbox_new(FALSE, 4);
    char t[96]; g_snprintf(t, sizeof t, _("Mediciones de esta sesión (%d)"), A.nmeas);
    d.use_meas = gtk_check_button_new_with_label(t);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d.use_meas), A.orb_use_meas);
    gtk_widget_set_sensitive(d.use_meas, A.nmeas > 0);
    gtk_box_pack_start(GTK_BOX(left), d.use_meas, FALSE, FALSE, 0);
    d.files = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_INT);
    d.files_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(d.files));
    GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(_("Reportes (80 columnas o ADES PSV)"), gtk_cell_renderer_text_new(), "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(d.files_view), col);
    GtkWidget *sw = scrolled(d.files_view);
    gtk_widget_set_size_request(sw, 360, 90);
    gtk_box_pack_start(GTK_BOX(left), sw, TRUE, TRUE, 0);
    GtkWidget *fb = gtk_hbox_new(FALSE, 4);
    GtkWidget *add = gtk_button_new_with_mnemonic(_("_Agregar reportes…")), *rem = gtk_button_new_with_mnemonic(_("_Quitar"));
    gtk_button_set_image(GTK_BUTTON(rem), gtk_image_new_from_stock(GTK_STOCK_REMOVE, GTK_ICON_SIZE_BUTTON));
    gtk_button_set_image(GTK_BUTTON(add), gtk_image_new_from_stock(GTK_STOCK_ADD, GTK_ICON_SIZE_BUTTON));
    gtk_box_pack_start(GTK_BOX(fb), add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fb), rem, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), fb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(src), left, TRUE, TRUE, 0);

    GtkWidget *tab = gtk_table_new(6, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(tab), 4); gtk_table_set_col_spacings(GTK_TABLE(tab), 6);
#define ROW(r, text, w) do { GtkWidget *l_ = gtk_label_new(text); gtk_misc_set_alignment(GTK_MISC(l_), 1, 0.5); \
        gtk_table_attach(GTK_TABLE(tab), l_, 0, 1, r, r + 1, GTK_FILL, 0, 0, 0); \
        gtk_table_attach(GTK_TABLE(tab), w, 1, 2, r, r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0); } while (0)
    d.object = gtk_combo_box_new_text();
    ROW(0, _("Objeto"), d.object);
    d.count = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(d.count), 0, 0.5);
    gtk_table_attach(GTK_TABLE(tab), d.count, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);
    d.start = gtk_entry_new();
    gtk_widget_set_tooltip_text(d.start, _("AAAA-MM-DD HH:MM en UTC. Vacío: la noche siguiente a la última observación."));
    ROW(2, _("Efemérides desde (UTC)"), d.start);
    GtkWidget *sr = gtk_hbox_new(FALSE, 4);
    d.step = gtk_spin_button_new_with_range(0.1, 720, 1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(d.step), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.step), 24);
    d.rows = gtk_spin_button_new_with_range(1, 500, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.rows), 7);
    gtk_box_pack_start(GTK_BOX(sr), d.step, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sr), gtk_label_new(_("horas,")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sr), d.rows, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(sr), gtk_label_new(_("renglones")), FALSE, FALSE, 0);
    ROW(3, _("Cada"), sr);
    d.code = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d.code), 5);
    gtk_entry_set_max_length(GTK_ENTRY(d.code), 3);
    gtk_entry_set_text(GTK_ENTRY(d.code), A.cfg.mpc_code);
    gtk_widget_set_tooltip_text(d.code, _("Código MPC del lugar para las efemérides (el propio, de Preferencias, si queda así)"));
    ROW(4, _("Para el observatorio"), d.code);
#undef ROW
    GtkWidget *bb = gtk_hbox_new(FALSE, 6);
    GtkWidget *calc = gtk_button_new_with_mnemonic(_("_Calcular la órbita"));
    gtk_button_set_image(GTK_BUTTON(calc), gtk_image_new_from_stock(GTK_STOCK_EXECUTE, GTK_ICON_SIZE_BUTTON));
    GtkWidget *dl = gtk_button_new_with_label(_("Bajar códigos del MPC"));
    gtk_widget_set_tooltip_text(dl, _("Lista de observatorios del MPC (para reportes de otros lugares)"));
    gtk_box_pack_start(GTK_BOX(bb), calc, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bb), dl, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(tab), bb, 1, 2, 5, 6, GTK_FILL, 0, 0, 4);
    gtk_box_pack_start(GTK_BOX(src), tab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), src, FALSE, FALSE, 0);

    d.tv = gtk_text_view_new();
    PangoFontDescription *mono = pango_font_description_from_string("Monospace 9");
    gtk_widget_modify_font(d.tv, mono);
    pango_font_description_free(mono);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(d.tv), FALSE);
    gtk_box_pack_start(GTK_BOX(box), scrolled(d.tv), TRUE, TRUE, 0);
    GtkWidget *note = gtk_label_new(_("Con una sola noche sale una órbita provisoria de Väisälä: sirve para volver a encontrar el objeto "
                                    "(en las imágenes reducidas se marca dónde debería estar y el radio de búsqueda). "
                                    "Con varias noches se ajustan los seis elementos por mínimos cuadrados."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d.dlg)->vbox), box, TRUE, TRUE, 0);

    g_signal_connect(add, "clicked", G_CALLBACK(orb_add), &d);
    g_signal_connect(rem, "clicked", G_CALLBACK(orb_remove), &d);
    g_signal_connect(d.use_meas, "toggled", G_CALLBACK(orb_use_meas), &d);
    g_signal_connect(calc, "clicked", G_CALLBACK(orb_compute), &d);
    g_signal_connect(dl, "clicked", G_CALLBACK(orb_download), &d);
    orb_files_refresh(&d);
    if (A.have_orb) orb_show(&d);
    gtk_widget_show_all(d.dlg);
    while (gtk_dialog_run(GTK_DIALOG(d.dlg)) == 1) {
        GtkWidget *fc = gtk_file_chooser_dialog_new(_("Guardar la órbita"), GTK_WINDOW(d.dlg), GTK_FILE_CHOOSER_ACTION_SAVE,
                                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
        /* in the folder of the orbits, with a name that says what it is: object, dates, observations, arc, method */
        char name[256];
        if (A.have_orb && A.orb.ok) astfield_own_filename(&A.orb, name, sizeof name);
        else g_snprintf(name, sizeof name, "orbita.agorb");
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), orbits_dir());
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), name);
        GtkWidget *show = gtk_check_button_new_with_mnemonic(_("_Mostrarla sobre las imágenes, con los asteroides conocidos"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(show), A.have_orb && A.orb.ok);
        gtk_widget_set_sensitive(show, A.have_orb && A.orb.ok);
        gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), show);
        if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
            char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
            GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d.tv));
            GtkTextIter s0, s1; gtk_text_buffer_get_bounds(tb, &s0, &s1);
            char *txt = gtk_text_buffer_get_text(tb, &s0, &s1, FALSE);
            /* the text for people, and the block that Astrometria reads back */
            char *blk = NULL; size_t blen = 0;
            FILE *mf = open_memstream(&blk, &blen);
            if (mf) { if (A.have_orb) orbit_job_save_block(mf, &A.orb); fclose(mf); }
            char *all = g_strconcat(txt, blk ? blk : "", NULL);
            if (!g_file_set_contents(path, all, -1, NULL)) error_box(_("No se pudo guardar"), path);
            else {
                say(_("Guardado %s"), path);
                if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(show))) {
                    char err[512];
                    if (own_add(path, 2, err, sizeof err)) error_box(_("No se pudo cargar la órbita"), err);
                }
            }
            g_free(all); free(blk);
            g_free(txt); g_free(path);
        }
        gtk_widget_destroy(fc);
    }
    gtk_widget_destroy(d.dlg);
    free(d.o);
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
    if (e->button == 1 && A.trailing && cur_frame()) {
        A.tr_drag = 1; A.tr_sx0 = A.tr_sx1 = e->x; A.tr_sy0 = A.tr_sy1 = e->y;
        return TRUE;
    }
    if (e->button == 1 || e->button == 2) {
        A.dragging = 1; A.dragged = 0;
        A.drag_x = e->x; A.drag_y = e->y; A.drag_cx = A.cx; A.drag_cy = A.cy;
        return TRUE;
    }
    return FALSE;
}

static gboolean on_button_release(GtkWidget *w, GdkEventButton *e, gpointer d) {
    (void)w; (void)d;
    if (A.tr_drag && e->button == 1) {
        A.tr_drag = 0;
        redraw();
        Frame *f = cur_frame();
        if (f && hypot(A.tr_sx1 - A.tr_sx0, A.tr_sy1 - A.tr_sy0) > 4) {
            double x1, y1, x2, y2;
            s2f(f, A.tr_sx0, A.tr_sy0, &x1, &y1); s2f(f, A.tr_sx1, A.tr_sy1, &x2, &y2);
            measure_trail(f, x1, y1, x2, y2);
        } else say(_("Arrastrá a lo largo de la traza, del comienzo al final"));
        return TRUE;
    }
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
    if (A.tr_drag) { A.tr_sx1 = e->x; A.tr_sy1 = e->y; redraw(); }
    if (A.dragging) {
        double dx = e->x - A.drag_x, dy = e->y - A.drag_y;
        if (fabs(dx) + fabs(dy) > 3) A.dragged = 1;
        if (A.dragged) {
            double ddx, ddy; scr2d(dx / A.zoom, dy / A.zoom, &ddx, &ddy);
            A.cx = A.drag_cx - ddx; A.cy = A.drag_cy - ddy;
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
    double ddx, ddy; scr2d(dx * step, -dy * step, &ddx, &ddy);   /* dy > 0 is up on the screen */
    A.cx += ddx; A.cy += ddy;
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
        if (A.trailing) { toggle("Trail"); return TRUE; }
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
    case GDK_t: case GDK_T: toggle("Trail"); return TRUE;
    case GDK_f: case GDK_F: activate("Track"); return TRUE;
    case GDK_c: case GDK_C: toggle("Catalog"); return TRUE;
    case GDK_k: case GDK_K: toggle("ShowAst"); return TRUE;
    case GDK_i: case GDK_I: activate("Identify"); return TRUE;
    case GDK_j: case GDK_J: activate("JplSel"); return TRUE;
    case GDK_s: case GDK_S: toggle("Stars"); return TRUE;
    case GDK_h: case GDK_H: activate("Auto"); return TRUE;
    case GDK_b: case GDK_B: toggle("Blink"); return TRUE;
    case GDK_x: case GDK_X: toggle("FlipX"); return TRUE;
    case GDK_y: case GDK_Y: toggle("FlipY"); return TRUE;
    case GDK_bracketright: activate("RotCW"); return TRUE;
    case GDK_bracketleft: activate("RotCCW"); return TRUE;
    case GDK_n: case GDK_N: activate("NorthUp"); return TRUE;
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
        { "Ctrl+O", N_("Abrir imágenes FITS") }, { "Ctrl+W", N_("Cerrar la imagen") },
        { N_("Espacio, AvPág"), N_("Imagen siguiente de la serie") }, { N_("Retroceso, RePág"), N_("Imagen anterior") },
        { "B", N_("Blink: recorrer la serie (B o Esc para parar); velocidad 1×, 2×, 5× o 10× junto al botón") },
        { "D", N_("Detectar y medir las estrellas") }, { "Ctrl+D", N_("Detectar en toda la serie (Esc cancela)") },
        { "S", N_("Mostrar u ocultar las estrellas detectadas") }, { N_("Clic"), N_("Elegir la estrella más cercana") },
        { "R", N_("Reducir la placa de esta imagen") }, { "Ctrl+R", N_("Reducir toda la serie") },
        { "C", N_("Mostrar u ocultar el catálogo") },
        { "A", N_("Alinear la serie con esta imagen (y quitar el alineado)") },
        { "M", N_("Medir: clic sobre el objeto en cada imagen") }, { N_("Mayús+clic"), N_("Medir sin activar el modo") },
        { "F", N_("Seguir el objeto marcado en las demás imágenes de la serie") },
        { "T", N_("Astrometría sobre la traza: arrastrar del comienzo al final de la traza") },
        { "K", N_("Mostrar los asteroides conocidos del campo y las órbitas propias") },
        { "I", N_("Identificar los objetos medidos con los asteroides conocidos") },
        { "J", N_("Pedir a JPL la covarianza del asteroide elegido (su elipse de incertidumbre)") },
        { "Ctrl+M", N_("Reporte al MPC") }, { "Ctrl+B", N_("Órbita (Väisälä o mínimos cuadrados) y efemérides") },
        { N_("+ / −, rueda"), N_("Acercar / alejar") }, { "0", N_("Imagen completa") }, { "1", N_("Escala 1:1") },
        { N_("Flechas, arrastrar"), N_("Mover la imagen") },
        { "H", N_("Niveles automáticos") }, { "X", N_("Espejo este-oeste") }, { "Y", N_("Invertir arriba-abajo (fila 1 arriba)") },
        { "] [", N_("Girar la vista 90° en sentido horario / antihorario") }, { "N", N_("Norte arriba, este a la izquierda") },
        { "V, F12", N_("Visión nocturna") }, { "P, F11", N_("Pantalla completa (Esc para salir)") },
        { "Ctrl+E", N_("Exportar las estrellas a CSV") }, { "F1", N_("Esta lista") },
    };
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Teclas"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL, GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    int n = (int)(sizeof K / sizeof K[0]);
    GtkWidget *t = gtk_table_new((guint)n, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 16); gtk_table_set_row_spacings(GTK_TABLE(t), 3);
    gtk_container_set_border_width(GTK_CONTAINER(t), 12);
    for (int i = 0; i < n; i++) {
        GtkWidget *k = gtk_label_new(NULL);
        char *mk = g_markup_printf_escaped("<b>%s</b>", _(K[i][0]));
        gtk_label_set_markup(GTK_LABEL(k), mk); g_free(mk);
        gtk_misc_set_alignment(GTK_MISC(k), 1, 0.5);
        GtkWidget *v = gtk_label_new(_(K[i][1])); gtk_misc_set_alignment(GTK_MISC(v), 0, 0.5);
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
    const AboutText t = { "astrometria", "Astrometria", AG_VERSION,
        "Astrometry of small Solar System bodies, plate solving and preliminary orbits",
        _("Astrometría de imágenes CCD, solución de placa, reportes al Minor Planet Center y órbitas "
                 "preliminares de asteroides y cometas.") };
    about_show(GTK_WINDOW(A.win), &t, NULL, NULL, NULL);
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
    GtkWidget *obsname, *aperture_m, *fratio, *design, *detector, *ack, *comment, *telprev;
    GtkWidget *focal, *pixw, *pixh, *sat, *fliph, *flipv, *pa, *varpa, *varfocal, *pointing;
    GtkWidget *catkind, *vizier, *uastdir, *csv, *magb, *magf, *timeout;
    GtkWidget *kappa, *minpix, *minfwhm, *mesh, *edge, *maxs, *method, *gain, *aperture;
    GtkWidget *order, *maxres, *matchr, *writelog, *savewcs;
    GtkWidget *datemode, *offset, *band, *clearband, *magdec;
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

static const char BAND_CODES[] = "-GVRIgri", CLEAR_CODES[] = "GRV";

static GtkWidget *combo(const char *const *items, int active) {
    GtkWidget *c = gtk_combo_box_new_text();
    for (int i = 0; items[i]; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(c), _(items[i]));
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
    gtk_entry_set_text(GTK_ENTRY(P->obsname), c->obs_name);
    gtk_entry_set_text(GTK_ENTRY(P->ack), c->ack); gtk_entry_set_text(GTK_ENTRY(P->comment), c->comment);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->aperture_m), c->tel_aperture);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->fratio), c->tel_fratio);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->design), !strcmp(c->tel_design, "Refractor") ? 1 : !strcmp(c->tel_design, "Schmidt") ? 2 : 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->detector), !strcmp(c->detector, "CMOS") ? 1 : 0);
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
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P->writelog), c->write_log);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P->savewcs), c->save_wcs);
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->datemode), c->date_is_mid);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(P->offset), c->time_offset);
    (void)b;
    { const char *p = strchr(BAND_CODES, c->band[0] ? c->band[0] : '-'); gtk_combo_box_set_active(GTK_COMBO_BOX(P->band), p ? (int)(p - BAND_CODES) : 0); }
    { const char *p = strchr(CLEAR_CODES, c->clear_band[0]); gtk_combo_box_set_active(GTK_COMBO_BOX(P->clearband), p ? (int)(p - CLEAR_CODES) : 0); }
    gtk_combo_box_set_active(GTK_COMBO_BOX(P->magdec), c->mag_decimals == 2 ? 1 : 0);
}

static void prefs_read(Prefs *P, Config *c) {
#define ETXT(w, dst) g_strlcpy(dst, gtk_entry_get_text(GTK_ENTRY(w)), sizeof dst)
#define SV(w) gtk_spin_button_get_value(GTK_SPIN_BUTTON(w))
    ETXT(P->code, c->mpc_code);
    c->lon = SV(P->lon); c->lat = SV(P->lat); c->alt = SV(P->alt);
    ETXT(P->observer, c->observer); ETXT(P->measurer, c->measurer); ETXT(P->contact1, c->contact1);
    ETXT(P->contact2, c->contact2); ETXT(P->email, c->email); ETXT(P->telescope, c->telescope);
    ETXT(P->obsname, c->obs_name); ETXT(P->ack, c->ack); ETXT(P->comment, c->comment);
    c->tel_aperture = gtk_spin_button_get_value(GTK_SPIN_BUTTON(P->aperture_m));
    c->tel_fratio = gtk_spin_button_get_value(GTK_SPIN_BUTTON(P->fratio));
    { static const char *const D[] = { "Reflector", "Refractor", "Schmidt" }; int i = gtk_combo_box_get_active(GTK_COMBO_BOX(P->design));
      g_strlcpy(c->tel_design, D[i < 0 || i > 2 ? 0 : i], sizeof c->tel_design); }
    g_strlcpy(c->detector, gtk_combo_box_get_active(GTK_COMBO_BOX(P->detector)) == 1 ? "CMOS" : "CCD", sizeof c->detector);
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
    c->write_log = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P->writelog));
    c->save_wcs = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P->savewcs));
    c->date_is_mid = gtk_combo_box_get_active(GTK_COMBO_BOX(P->datemode));
    c->time_offset = SV(P->offset);
    { int i = gtk_combo_box_get_active(GTK_COMBO_BOX(P->band));
      if (i <= 0) c->band[0] = 0; else g_snprintf(c->band, sizeof c->band, "%c", BAND_CODES[i]); }
    { int i = gtk_combo_box_get_active(GTK_COMBO_BOX(P->clearband));
      g_snprintf(c->clear_band, sizeof c->clear_band, "%c", CLEAR_CODES[i < 0 ? 0 : i]); }
    c->mag_decimals = gtk_combo_box_get_active(GTK_COMBO_BOX(P->magdec)) == 1 ? 2 : 1;
#undef ETXT
#undef SV
}

static void on_import_cfg(GtkButton *b, gpointer d) {
    Prefs *P = d;
    GtkWidget *top = gtk_widget_get_toplevel(GTK_WIDGET(b));
    GtkWidget *fc = gtk_file_chooser_dialog_new(_("Importar la configuración de Astrometrica"), GTK_WINDOW(top), GTK_FILE_CHOOSER_ACTION_OPEN,
                                                GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new(); gtk_file_filter_set_name(ff, _("Configuración de Astrometrica (*.cfg)"));
    gtk_file_filter_add_pattern(ff, "*.cfg"); gtk_file_filter_add_pattern(ff, "*.CFG");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        Config c; prefs_read(P, &c);
        char notes[1024];
        int n = config_import_astrometrica(&c, path, notes, sizeof notes);
        if (n < 0) error_box(_("No se pudo leer el archivo"), path);
        else {
            prefs_fill(P, &c);
            char *msg = g_strdup_printf(_("Se tomaron %d valores de %s.\n\n%s\nRevisalos y apretá Aceptar para guardarlos."), n, path, notes);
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
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Preferencias"), GTK_WINDOW(A.win), GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    GtkWidget *nb = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), nb, TRUE, TRUE, 0);

    GtkWidget *t = page(nb, _("Sitio"), 5);
    P.code = entry_with("", 4); P.lon = spin(-180, 180, 0.0001, 4, 0); P.lat = spin(-90, 90, 0.0001, 4, 0); P.alt = spin(-500, 9000, 1, 0, 0);
    P.obsname = entry_with("", 30);
    table_row(t, 0, _("Código MPC"), P.code, _("del observatorio, código IAU (500 = geocéntrico)"));
    table_row(t, 1, _("Observatorio"), P.obsname, _("nombre"));
    table_row(t, 2, _("Longitud"), P.lon, _("° (este positiva; Uruguay es negativa)"));
    table_row(t, 3, _("Latitud"), P.lat, "°");
    table_row(t, 4, _("Altura"), P.alt, "m");

    /* what the MPC asks for in the head of a report */
    t = page(nb, _("Reporte"), 12);
    P.observer = entry_with("", 30); P.measurer = entry_with("", 30); P.contact1 = entry_with("", 30);
    P.contact2 = entry_with("", 30); P.email = entry_with("", 30); P.telescope = entry_with("", 30);
    P.ack = entry_with("", 30); P.comment = entry_with("", 30);
    P.aperture_m = spin(0, 20, 0.01, 2, 0); P.fratio = spin(0, 100, 0.1, 1, 0);
    static const char *const DES[] = { N_("Reflector"), N_("Refractor"), N_("Schmidt"), NULL };
    static const char *const DET[] = { "CCD", "CMOS", NULL };
    P.design = combo(DES, 0); P.detector = combo(DET, 0);
    table_row(t, 0, _("Observadores"), P.observer, _("OBS: iniciales y apellido, separados por comas"));
    table_row(t, 1, _("Medidores"), P.measurer, "MEA");
    table_row(t, 2, _("Contacto"), P.contact1, _("CON: nombre de quien manda el reporte"));
    table_row(t, 3, _("Institución o dirección"), P.contact2, "CON");
    table_row(t, 4, _("Correo"), P.email, _("AC2: ahí llega el acuse de recibo"));
    table_row(t, 5, _("Apertura"), P.aperture_m, _("m"));
    table_row(t, 6, _("Relación focal"), P.fratio, _("f/ (0 = no se informa)"));
    table_row(t, 7, _("Tipo"), P.design, NULL);
    table_row(t, 8, _("Detector"), P.detector, NULL);
    table_row(t, 9, _("Telescopio (TEL)"), P.telescope, _("vacío = se arma con lo de arriba"));
    table_row(t, 10, _("Acuse (ACK)"), P.ack, _("vacío = objeto y fecha"));
    table_row(t, 11, _("Comentario (COM)"), P.comment, NULL);

    t = page(nb, _("Instrumento"), 9);
    P.focal = spin(0, 100000, 1, 1, 0); P.pixw = spin(0, 100, 0.01, 2, 0); P.pixh = spin(0, 100, 0.01, 2, 0);
    P.sat = spin(0, 1e7, 100, 0, 0);
    P.fliph = gtk_check_button_new_with_label(_("horizontal")); P.flipv = gtk_check_button_new_with_label(_("vertical"));
    GtkWidget *flips = gtk_hbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(flips), P.fliph, FALSE, FALSE, 0); gtk_box_pack_start(GTK_BOX(flips), P.flipv, FALSE, FALSE, 0);
    P.pa = spin(0, 360, 0.5, 1, 0); P.varpa = spin(0, 180, 1, 0, 180); P.varfocal = spin(0, 50, 0.5, 1, 5); P.pointing = spin(0, 120, 0.5, 1, 5);
    table_row(t, 0, _("Distancia focal"), P.focal, _("mm (FOCALLEN de la cabecera tiene prioridad)"));
    table_row(t, 1, _("Píxel, ancho"), P.pixw, _("µm con el binning (XPIXSZ tiene prioridad)"));
    table_row(t, 2, _("Píxel, alto"), P.pixh, "µm");
    table_row(t, 3, _("Saturación"), P.sat, _("ADU (0 = la del tipo de dato)"));
    table_row(t, 4, _("Espejado"), flips, _("orientación habitual de las imágenes"));
    table_row(t, 5, _("Ángulo de posición"), P.pa, _("° (informativo: el emparejado acepta cualquier rotación)"));
    table_row(t, 6, _("Tolerancia del ángulo"), P.varpa, "°");
    table_row(t, 7, _("Tolerancia de la focal"), P.varfocal, "%");
    table_row(t, 8, _("Error de apuntado"), P.pointing, _("' (cuánto puede estar corrido el centro)"));

    t = page(nb, _("Catálogo"), 7);
    static const char *const KINDS[] = { N_("Gaia DR3 por VizieR (en línea)"), N_("Paquetes Gaia de Uranographia (local)"), N_("Tabla CSV propia"), NULL };
    P.catkind = combo(KINDS, 0);
    P.vizier = entry_with("", 26); P.uastdir = entry_with("", 34); P.csv = entry_with("", 34);
    P.magb = spin(-2, 25, 0.5, 1, 10); P.magf = spin(0, 25, 0.5, 1, 18); P.timeout = spin(5, 600, 5, 0, 60);
    table_row(t, 0, _("Catálogo"), P.catkind, NULL);
    table_row(t, 1, _("Servidor VizieR"), P.vizier, _("vizier.cds.unistra.fr (se guarda una copia local)"));
    table_row(t, 2, _("Carpeta de paquetes"), P.uastdir, _("*.uast de Uranographia"));
    table_row(t, 3, _("Tabla CSV"), P.csv, _("AR y Dec en grados y magnitud"));
    table_row(t, 4, _("Magnitud más brillante"), P.magb, NULL);
    table_row(t, 5, _("Magnitud más débil"), P.magf, NULL);
    table_row(t, 6, _("Espera de la descarga"), P.timeout, "s");

    t = page(nb, _("Detección"), 9);
    P.kappa = spin(1, 50, 0.5, 1, 5); P.minpix = spin(1, 200, 1, 0, 5); P.minfwhm = spin(0, 20, 0.05, 2, 0.8);
    P.mesh = spin(16, 512, 8, 0, 64); P.edge = spin(0, 100, 1, 0, 5); P.maxs = spin(10, 100000, 100, 0, 5000);
    static const char *const METHODS[] = { N_("Momentos (rápido)"), N_("Ajuste gaussiano (preciso)"), NULL };
    P.method = combo(METHODS, 1);
    P.gain = spin(0.01, 100, 0.05, 2, 1); P.aperture = spin(0, 100, 0.5, 1, 0);
    table_row(t, 0, _("Umbral de detección"), P.kappa, _("σ del fondo, sobre la imagen suavizada"));
    table_row(t, 1, _("Píxeles mínimos"), P.minpix, NULL);
    table_row(t, 2, _("FWHM mínima"), P.minfwhm, _("px (más finos: píxeles calientes, rayos cósmicos)"));
    table_row(t, 3, _("Celda del fondo"), P.mesh, "px");
    table_row(t, 4, _("Ignorar el borde"), P.edge, "px");
    table_row(t, 5, _("Máximo de estrellas"), P.maxs, NULL);
    table_row(t, 6, _("Centroide"), P.method, NULL);
    table_row(t, 7, _("Ganancia"), P.gain, _("e⁻/ADU, si la cabecera no trae EGAIN o GAIN"));
    table_row(t, 8, _("Radio de apertura"), P.aperture, _("px (0 = 1,5 FWHM de cada estrella)"));

    t = page(nb, _("Reducción"), 5);
    static const char *const ORDERS[] = { N_("1 — lineal (6 constantes)"), N_("2 — cuadrático"), N_("3 — cúbico"), NULL };
    P.order = combo(ORDERS, 1);
    P.maxres = spin(0, 10, 0.05, 2, 0.5); P.matchr = spin(0.5, 20, 0.25, 2, 2);
    table_row(t, 0, _("Orden del ajuste"), P.order, _("con pocas estrellas baja solo"));
    table_row(t, 1, _("Residuo máximo"), P.maxres, _("\" (estrellas peores quedan fuera; 0 = 3σ)"));
    table_row(t, 2, _("Radio de emparejado"), P.matchr, "px");
    P.writelog = gtk_check_button_new_with_label(_("Escribir el registro astrometria.log"));
    P.savewcs = gtk_check_button_new_with_label(_("Guardar la placa como WCS en cada imagen"));
    table_row(t, 3, _("Registro"), P.writelog, _("en la carpeta de las imágenes: placa y todas las estrellas"));
    table_row(t, 4, "WCS", P.savewcs, _("TAN-SIP en la cabecera; los datos no se tocan"));

    t = page(nb, _("Tiempo e informe"), 8);
    static const char *const DATES[] = { N_("el comienzo de la exposición"), N_("la mitad de la exposición"), NULL };
    P.datemode = combo(DATES, 0);
    P.offset = spin(-3600, 3600, 0.1, 2, 0);
    static const char *const BANDS[] = { N_("según el filtro de cada imagen"), "G (Gaia)", "V", "R", "I", "g (SDSS)", "r (SDSS)", "i (SDSS)", NULL };
    static const char *const CLEARS[] = { "G (Gaia)", "R", "V", NULL };
    P.band = combo(BANDS, 0);
    P.clearband = combo(CLEARS, 0);
    static const char *const DECS[] = { N_("una (14.2)"), N_("dos (14.23)"), NULL };
    P.magdec = combo(DECS, 0);
    P.blink = spin(50, 10000, 50, 0, A.blink_ms); P.mem = spin(64, 65536, 64, 0, A.mem_mb);
    table_row(t, 0, _("DATE-OBS indica"), P.datemode, NULL);
    table_row(t, 1, _("Corrección del reloj"), P.offset, _("s, se suma a la hora de la cabecera"));
    table_row(t, 2, _("Fotometría en la banda"), P.band, _("de Gaia G con BP−RP para V, R, I, g, r, i"));
    table_row(t, 3, _("Sin filtro (clear)"), P.clearband, _("banda de las imágenes sin filtro o con luminancia"));
    table_row(t, 4, _("Decimales de la magnitud"), P.magdec, NULL);
    table_row(t, 5, _("Intervalo del blink"), P.blink, "ms");
    table_row(t, 6, _("Memoria para imágenes"), P.mem, _("MB (las demás se releen del disco)"));
    GtkWidget *lang = i18n_combo_new();
    table_row(t, 7, _("Idioma"), lang, _("de todas las aplicaciones de Sculptor Astro Soft"));

    prefs_fill(&P, &A.cfg);
    GtkWidget *imp = gtk_button_new_with_mnemonic(_("_Importar de Astrometrica…"));
    gtk_widget_set_tooltip_text(imp, _("Leer sitio, instrumento y parámetros de un archivo .cfg de Astrometrica"));
    g_signal_connect(imp, "clicked", G_CALLBACK(on_import_cfg), &P);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->action_area), imp, FALSE, FALSE, 0);
    gtk_button_box_set_child_secondary(GTK_BUTTON_BOX(GTK_DIALOG(dlg)->action_area), imp, TRUE);

    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        Config old = A.cfg;
        prefs_read(&P, &A.cfg);
        A.blink_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(P.blink));
        A.mem_mb = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(P.mem));
        if (i18n_combo_apply(lang)) i18n_restart_notice(GTK_WINDOW(A.win));
        if (old.date_is_mid != A.cfg.date_is_mid || old.time_offset != A.cfg.time_offset) {
            for (int i = 0; i < A.nfr; i++) frame_retime(A.fr[i], A.cfg.date_is_mid, A.cfg.time_offset);
            fill_series(); select_series_row(A.cur); update_frame_info();
        }
        if (old.cat_kind != A.cfg.cat_kind || old.mag_bright != A.cfg.mag_bright || old.mag_faint != A.cfg.mag_faint ||
            strcmp(old.uast_dir, A.cfg.uast_dir) || strcmp(old.csv_path, A.cfg.csv_path) || strcmp(old.vizier, A.cfg.vizier))
            catcache_free(&A.cc);
        if (A.blink_id) stop_blink_action();
        save_settings();
        say(_("Preferencias guardadas"));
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

/* a quarter-circle arrow; dir = 1 clockwise */
static void icon_rot(cairo_t *cr, int dir) {
    cairo_set_source_rgb(cr, 0.55, 0.6, 0.7);
    cairo_rectangle(cr, 7, 7, 10, 10); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.15, 0.35, 0.8); cairo_set_line_width(cr, 1.8);
    if (dir > 0) {
        cairo_arc(cr, 12, 12, 9, -M_PI * 0.95, -M_PI * 0.15); cairo_stroke(cr);
        double ex = 12 + 9 * cos(-M_PI * 0.15), ey = 12 + 9 * sin(-M_PI * 0.15);
        cairo_move_to(cr, ex + 2.5, ey + 1.5); cairo_line_to(cr, ex - 3.2, ey + 1.2); cairo_line_to(cr, ex + 1.4, ey - 4.2);
    } else {
        cairo_arc_negative(cr, 12, 12, 9, -M_PI * 0.05, -M_PI * 0.85); cairo_stroke(cr);
        double ex = 12 + 9 * cos(-M_PI * 0.85), ey = 12 + 9 * sin(-M_PI * 0.85);
        cairo_move_to(cr, ex - 2.5, ey + 1.5); cairo_line_to(cr, ex + 3.2, ey + 1.2); cairo_line_to(cr, ex - 1.4, ey - 4.2);
    }
    cairo_close_path(cr); cairo_fill(cr);
}
static void icon_rotcw(cairo_t *cr) { icon_rot(cr, 1); }
static void icon_rotccw(cairo_t *cr) { icon_rot(cr, -1); }
/* N up and E to the left */
static void icon_northup(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.75, 0.6, 0.1); cairo_set_line_width(cr, 1.6);
    cairo_move_to(cr, 15, 20); cairo_line_to(cr, 15, 8); cairo_move_to(cr, 15, 20); cairo_line_to(cr, 5, 20); cairo_stroke(cr);
    cairo_move_to(cr, 15, 4.5); cairo_line_to(cr, 12.2, 9.5); cairo_line_to(cr, 17.8, 9.5); cairo_close_path(cr); cairo_fill(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 8.5);
    cairo_set_source_rgb(cr, 0.15, 0.15, 0.2);
    cairo_move_to(cr, 17.5, 10); cairo_show_text(cr, "N");
    cairo_move_to(cr, 3, 17); cairo_show_text(cr, "E");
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
static void icon_track(cairo_t *cr) {
    cairo_set_source_rgb(cr, 1, 0.55, 0.1);
    for (int i = 0; i < 4; i++) { cairo_new_path(cr); cairo_arc(cr, 4 + i * 5.3, 18 - i * 4.2, 1.6 + 0.3 * i, 0, 2 * M_PI); cairo_fill(cr); }
    cairo_set_source_rgb(cr, 0.3, 0.3, 0.4); cairo_set_line_width(cr, 1.2);
    cairo_rectangle(cr, 15.5, 2.5, 7, 7); cairo_stroke(cr);
}

static void icon_trail(cairo_t *cr) {
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgb(cr, 0.3, 0.3, 0.4); cairo_set_line_width(cr, 3.2);
    cairo_move_to(cr, 4, 19); cairo_line_to(cr, 20, 6); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 1, 0.55, 0.1);
    for (int i = 0; i <= 4; i++) { cairo_new_path(cr); cairo_arc(cr, 4 + i * 4, 19 - i * 3.25, 1.5, 0, 2 * M_PI); cairo_fill(cr); }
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

static void icon_orbit(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.3, 0.3, 0.4); cairo_set_line_width(cr, 1.2);
    cairo_save(cr); cairo_translate(cr, 12, 12); cairo_rotate(cr, -0.45); cairo_scale(cr, 1, 0.55);
    cairo_arc(cr, 1.5, 0, 9.5, 0, 2 * M_PI); cairo_restore(cr); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.98, 0.75, 0.1); cairo_arc(cr, 8.5, 13.5, 2.6, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.95, 0.35, 0.95); cairo_arc(cr, 19.5, 8.5, 1.8, 0, 2 * M_PI); cairo_fill(cr);
}

/* a rock with its arrow of motion */
static void icon_asteroids(cairo_t *cr) {
    cairo_set_source_rgb(cr, 0.35, 0.3, 0.28);
    cairo_move_to(cr, 4, 11); cairo_curve_to(cr, 3, 6, 9, 3, 12, 6); cairo_curve_to(cr, 16, 8, 14, 14, 10, 15);
    cairo_curve_to(cr, 6, 16, 5, 14, 4, 11); cairo_close_path(cr); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.95, 0.5, 0.1); cairo_set_line_width(cr, 1.5);
    cairo_move_to(cr, 12, 14); cairo_line_to(cr, 19.5, 20); cairo_stroke(cr);
    cairo_move_to(cr, 21.5, 21.5); cairo_line_to(cr, 16.5, 20.8); cairo_line_to(cr, 19.8, 17.2); cairo_close_path(cr); cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.2, 0.4, 0.9); cairo_arc(cr, 19, 5, 1.4, 0, 2 * M_PI); cairo_fill(cr);
}
/* the measured object and a known one, side by side */
static void icon_identify(cairo_t *cr) {
    cairo_set_line_width(cr, 1.4);
    cairo_set_source_rgb(cr, 1, 0.55, 0.1); cairo_rectangle(cr, 3.5, 7.5, 8, 8); cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.1, 0.55, 0.2); cairo_arc(cr, 15.5, 11.5, 4.5, 0, 2 * M_PI); cairo_stroke(cr);
    cairo_move_to(cr, 13.5, 11.5); cairo_line_to(cr, 15, 13.3); cairo_line_to(cr, 17.8, 9.6); cairo_stroke(cr);
}

static void make_icons(void) {
    static const SculptorIcon I[] = {
        { "ag-detect", icon_detect }, { "ag-stars", icon_stars }, { "ag-blink", icon_blink },
        { "ag-night", icon_night }, { "ag-flipx", icon_flipx }, { "ag-rotcw", icon_rotcw }, { "ag-rotccw", icon_rotccw }, { "ag-northup", icon_northup }, { "ag-plate", icon_plate }, { "ag-catalog", icon_catalog },
        { "ag-align", icon_align }, { "ag-measure", icon_measure }, { "ag-track", icon_track }, { "ag-trail", icon_trail }, { "ag-report", icon_report },
        { "ag-orbit", icon_orbit }, { "ag-asteroids", icon_asteroids }, { "ag-identify", icon_identify } };
    sculptor_icons_add(I, (int)G_N_ELEMENTS(I));
}

/* ------------------------------------------------------------------ menus and toolbar */

static const GtkActionEntry ACTIONS[] = {
    { "FileMenu", NULL, N_("_Archivo"), NULL, NULL, NULL },
    { "Open", GTK_STOCK_OPEN, N_("_Abrir imágenes…"), "<control>O", N_("Abrir imágenes FITS (Ctrl+O)"), G_CALLBACK(act_open) },
    { "Close", GTK_STOCK_CLOSE, N_("_Cerrar la imagen"), "<control>W", NULL, G_CALLBACK(act_close) },
    { "CloseAll", NULL, N_("Cerrar _todas"), "<control><shift>W", NULL, G_CALLBACK(act_close_all) },
    { "ExportCsv", GTK_STOCK_SAVE_AS, N_("_Exportar estrellas (CSV)…"), "<control>E", NULL, G_CALLBACK(act_export_csv) },
    { "ExportPng", NULL, N_("Exportar la _vista (PNG)…"), NULL, NULL, G_CALLBACK(act_export_png) },
    { "Quit", GTK_STOCK_QUIT, N_("_Salir"), "<control>Q", NULL, G_CALLBACK(act_quit) },
    { "ImageMenu", NULL, N_("_Imagen"), NULL, NULL, NULL },
    { "Detect", "ag-detect", N_("_Detectar estrellas"), NULL, N_("Detectar y medir las estrellas de esta imagen (D)"), G_CALLBACK(act_detect) },
    { "DetectAll", NULL, N_("Detectar en toda la _serie"), "<control>D", N_("Detectar en todas las imágenes (Ctrl+D)"), G_CALLBACK(act_detect_all) },
    { "Reduce", "ag-plate", N_("_Reducir la placa"), NULL, N_("Identificar las estrellas del catálogo y reducir la placa (R)"), G_CALLBACK(act_reduce) },
    { "ReduceAll", NULL, N_("Reducir toda la s_erie"), "<control>R", N_("Reducir la placa de todas las imágenes (Ctrl+R)"), G_CALLBACK(act_reduce_all) },
    { "Center", NULL, N_("Centro _aproximado…"), NULL, N_("Centro del campo cuando la cabecera no lo trae"), G_CALLBACK(act_center) },
    { "Track", "ag-track", N_("_Seguir el objeto en la serie"), NULL, N_("Buscar y medir el objeto en las demás imágenes a partir de una o dos marcas (F)"), G_CALLBACK(act_track) },
    { "HdrFix", NULL, N_("Sanear las _cabeceras…"), NULL, N_("Completar y corregir las palabras clave FITS de toda la serie (fecha, hora, masa de aire, sitio, cámara…)"), G_CALLBACK(act_hdrfix) },
    { "Report", "ag-report", N_("Re_porte al MPC…"), "<control>M", N_("Reporte de las mediciones (80 columnas o ADES)"), G_CALLBACK(act_report) },
    { "Orbit", "ag-orbit", N_("Ó_rbita…"), "<control>B", N_("Órbita del objeto: Väisälä con una noche, mínimos cuadrados con varias (también desde reportes)"), G_CALLBACK(act_orbit) },
    { "AstMenu", NULL, N_("Ast_eroides"), NULL, NULL, NULL },
    { "Identify", "ag-identify", N_("_Identificar los objetos medidos…"), NULL, N_("Comparar lo medido con los asteroides conocidos y las órbitas propias: posición, movimiento y brillo (I)"), G_CALLBACK(act_identify) },
    { "AstCatalog", NULL, N_("Órbitas de _asteroides…"), NULL, N_("Descargar o actualizar el MPCORB o el astorb, y las órbitas propias que se muestran"), G_CALLBACK(act_ast_catalog) },
    { "EllMenu", NULL, N_("_Elipses de incertidumbre"), NULL, NULL, NULL },
    { "JplSel", NULL, N_("Pedir la covarianza a _JPL del seleccionado"), NULL, N_("La órbita de JPL con su covarianza: la elipse verdadera, con su orientación (J)"), G_CALLBACK(act_jpl_sel) },
    { "JplAll", NULL, N_("Pedir la covarianza a JPL de _todos los del campo"), NULL, N_("De a uno, como pide JPL; hasta 100"), G_CALLBACK(act_jpl_all) },
    { "LoadOrbit", NULL, N_("_Cargar una órbita propia…"), NULL, N_("Una órbita guardada desde la ventana Órbita, para verla sobre las imágenes"), G_CALLBACK(act_load_orbit) },
    { "Prev", GTK_STOCK_GO_BACK, N_("Imagen _anterior"), NULL, N_("Imagen anterior (Retroceso)"), G_CALLBACK(act_prev) },
    { "Next", GTK_STOCK_GO_FORWARD, N_("Imagen _siguiente"), NULL, N_("Imagen siguiente (Espacio)"), G_CALLBACK(act_next) },
    { "ViewMenu", NULL, N_("_Ver"), NULL, NULL, NULL },
    { "ZoomIn", GTK_STOCK_ZOOM_IN, N_("_Acercar"), "<control>plus", N_("Acercar (+)"), G_CALLBACK(act_zoom_in) },
    { "ZoomOut", GTK_STOCK_ZOOM_OUT, N_("A_lejar"), "<control>minus", N_("Alejar (−)"), G_CALLBACK(act_zoom_out) },
    { "RotCW", "ag-rotcw", N_("Girar 90° en sentido _horario"), NULL, N_("Girar la vista 90° en sentido horario, en todas las imágenes (])"), G_CALLBACK(act_rot_cw) },
    { "RotCCW", "ag-rotccw", N_("Girar 90° en sentido _antihorario"), NULL, N_("Girar la vista 90° en sentido antihorario, en todas las imágenes ([)"), G_CALLBACK(act_rot_ccw) },
    { "NorthUp", "ag-northup", N_("_Norte arriba, este a la izquierda"), NULL, N_("Orientar la vista como el cielo, según la placa o el WCS (N)"), G_CALLBACK(act_north_up) },
    { "OrientReset", NULL, N_("_Orientación del archivo"), NULL, N_("Sin giros ni espejos: fila 1 abajo, como en DS9"), G_CALLBACK(act_orient_reset) },
    { "Fit", GTK_STOCK_ZOOM_FIT, N_("Imagen _completa"), "<control>0", N_("Ver la imagen entera (0)"), G_CALLBACK(act_fit) },
    { "Zoom1", GTK_STOCK_ZOOM_100, N_("Escala _1:1"), "<control>1", N_("Un píxel de la imagen por píxel de pantalla (1)"), G_CALLBACK(act_zoom1) },
    { "Auto", NULL, N_("_Niveles automáticos"), NULL, N_("Niveles automáticos (H)"), G_CALLBACK(act_auto) },
    { "ThemeMenu", NULL, N_("_Aspecto de la ventana"), NULL, NULL, NULL },
    { "Prefs", GTK_STOCK_PREFERENCES, N_("Pre_ferencias…"), NULL, NULL, G_CALLBACK(act_prefs) },
    { "HelpMenu", NULL, N_("Ay_uda"), NULL, NULL, NULL },
    { "SpeedMenu", NULL, N_("_Velocidad del blink"), NULL, NULL, NULL },
    { "Keys", GTK_STOCK_HELP, N_("_Teclas…"), "F1", N_("Todas las teclas"), G_CALLBACK(act_keys) },
    { "About", GTK_STOCK_ABOUT, N_("_Acerca de…"), NULL, NULL, G_CALLBACK(act_about) },
};

static const GtkToggleActionEntry TOGGLES[] = {
    { "Stars", "ag-stars", N_("_Mostrar las estrellas"), NULL, N_("Mostrar u ocultar las estrellas detectadas (S)"), NULL, TRUE },
    { "Blink", "ag-blink", N_("_Blink"), NULL, N_("Recorrer la serie (B)"), NULL, FALSE },
    { "Align", "ag-align", N_("A_linear la serie"), NULL, N_("Alinear todas las imágenes con esta, para animarlas (A)"), NULL, FALSE },
    { "Measure", "ag-measure", N_("_Medir el objeto"), NULL, N_("Clic sobre el objeto en cada imagen (M)"), NULL, FALSE },
    { "Trail", "ag-trail", N_("Astrometría sobre la _traza"), NULL, N_("Arrastrar a lo largo de la traza de un objeto rápido: posiciones a lo largo de la exposición (T)"), G_CALLBACK(on_trail_toggle), FALSE },
    { "Catalog", "ag-catalog", N_("Mostrar el _catálogo"), NULL, N_("Estrellas del catálogo sobre la imagen (C)"), NULL, FALSE },
    { "EllU", NULL, N_("Del _MPCORB (parámetro U)"), NULL, N_("Estimada con el U del MPC: la deriva a lo largo de la órbita desde la última observación"), G_CALLBACK(on_ell_toggle), FALSE },
    { "EllCEU", NULL, N_("Del _astorb (CEU)"), NULL, N_("La incertidumbre de efemérides de Lowell, a lo largo de la órbita"), G_CALLBACK(on_ell_toggle), FALSE },
    { "EllCov", NULL, N_("De la _covarianza (JPL)"), NULL, N_("La covarianza de la órbita de JPL, pedida por objeto; las órbitas propias muestran siempre la suya"), G_CALLBACK(on_ell_toggle), FALSE },
    { "ShowAst", "ag-asteroids", N_("Mostrar asteroides en la _región"), NULL, N_("Los asteroides conocidos del campo, con la dirección de su movimiento, y las órbitas propias (K)"), G_CALLBACK(on_ast_toggle), FALSE },
    { "FlipX", "ag-flipx", N_("_Espejo este-oeste"), NULL, N_("Espejar la imagen (X)"), NULL, FALSE },
    { "FlipY", NULL, N_("_Invertir arriba-abajo"), NULL, N_("Fila 1 arriba en lugar de abajo (Y)"), NULL, FALSE },
    { "Night", "ag-night", N_("Visión _nocturna"), "F12", N_("Rojo sobre negro en toda la aplicación (V o F12)"), NULL, FALSE },
    { "Full", GTK_STOCK_FULLSCREEN, N_("_Pantalla completa"), "F11", N_("Solo la imagen (P o F11; Esc para salir)"), NULL, FALSE },
};

static const GtkRadioActionEntry SPEEDS[] = {
    { "Speed1", NULL, N_("_1× (normal)"), NULL, N_("Una imagen cada el intervalo de Preferencias"), 0 },
    { "Speed2", NULL, "_2×", NULL, NULL, 1 },
    { "Speed5", NULL, "_5×", NULL, NULL, 2 },
    { "Speed10", NULL, "1_0×", NULL, NULL, 3 },
};

static const GtkRadioActionEntry ELLSIG[] = {
    { "Ell1", NULL, N_("1σ (una desviación estándar)"), NULL, NULL, 0 },
    { "Ell3", NULL, N_("3σ (casi seguro adentro: para buscar)"), NULL, NULL, 1 },
};

static const GtkRadioActionEntry THEMES[] = {
    { "ThemeSystem", NULL, N_("Tema del _sistema"), NULL, NULL, 0 },
    { "ThemeClassic", NULL, N_("_Clásico Unix (Motif / NeXT)"), NULL, NULL, 1 },
};

static const char *UI =
    "<ui>"
    " <menubar name='Menu'>"
    "  <menu action='FileMenu'><menuitem action='Open'/><menuitem action='Close'/><menuitem action='CloseAll'/><separator/>"
    "   <menuitem action='ExportCsv'/><menuitem action='ExportPng'/><separator/><menuitem action='Quit'/></menu>"
    "  <menu action='ImageMenu'><menuitem action='Detect'/><menuitem action='DetectAll'/><menuitem action='Stars'/><separator/>"
    "   <menuitem action='Reduce'/><menuitem action='ReduceAll'/><menuitem action='Catalog'/><menuitem action='Center'/><menuitem action='HdrFix'/><separator/>"
    "   <menuitem action='Prev'/><menuitem action='Next'/><menuitem action='Align'/><menuitem action='Blink'/>"
    "   <menu action='SpeedMenu'><menuitem action='Speed1'/><menuitem action='Speed2'/><menuitem action='Speed5'/><menuitem action='Speed10'/></menu><separator/>"
    "   <menuitem action='Measure'/><menuitem action='Track'/><menuitem action='Trail'/><menuitem action='Report'/><menuitem action='Orbit'/><separator/>"
    "   <menu action='AstMenu'><menuitem action='ShowAst'/><menuitem action='Identify'/>"
    "    <menu action='EllMenu'><menuitem action='EllU'/><menuitem action='EllCEU'/><menuitem action='EllCov'/><separator/>"
    "     <menuitem action='Ell1'/><menuitem action='Ell3'/><separator/><menuitem action='JplSel'/><menuitem action='JplAll'/></menu>"
    "    <separator/><menuitem action='LoadOrbit'/><menuitem action='AstCatalog'/></menu></menu>"
    "  <menu action='ViewMenu'><menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='Fit'/><menuitem action='Zoom1'/><separator/>"
    "   <menuitem action='FlipX'/><menuitem action='FlipY'/><menuitem action='RotCCW'/><menuitem action='RotCW'/><menuitem action='NorthUp'/><menuitem action='OrientReset'/><separator/><menuitem action='Auto'/><separator/>"
    "   <menuitem action='Night'/><menuitem action='Full'/>"
    "   <menu action='ThemeMenu'><menuitem action='ThemeSystem'/><menuitem action='ThemeClassic'/></menu><separator/>"
    "   <menuitem action='Prefs'/></menu>"
    "  <menu action='HelpMenu'><menuitem action='Keys'/><menuitem action='About'/></menu>"
    " </menubar>"
    " <toolbar name='Tools'>"
    "  <toolitem action='Open'/><separator/>"
    "  <toolitem action='Detect'/><toolitem action='Reduce'/><toolitem action='Catalog'/><separator/>"
    "  <toolitem action='Align'/><toolitem action='Prev'/><toolitem action='Next'/><toolitem action='Blink'/><toolitem action='Stars'/><separator/>"
    "  <toolitem action='Measure'/><toolitem action='Track'/><toolitem action='Trail'/><toolitem action='Report'/><toolitem action='Orbit'/><separator/>"
    "  <toolitem action='ShowAst'/><toolitem action='Identify'/><separator/>"
    "  <toolitem action='ZoomIn'/><toolitem action='ZoomOut'/><toolitem action='Fit'/><toolitem action='Zoom1'/><separator/>"
    "  <toolitem action='FlipX'/><toolitem action='RotCCW'/><toolitem action='RotCW'/><toolitem action='NorthUp'/><separator/>"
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
    GtkTreeViewColumn *c = text_col(A.series_view, _("Imagen"), FC_NAME, 0);
    GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
    g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
    g_list_free(cells);
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(c, 110);
    gtk_tree_view_column_set_expand(c, TRUE);
    text_col(A.series_view, "UT", FC_TIME, 0);
    text_col(A.series_view, _("Exp"), FC_EXP, 1);
    /* filter, stars, FWHM and plate stay in the third information line, for the image on view */
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.series_view)), "changed", G_CALLBACK(on_series_sel), NULL);
    GtkWidget *frame = gtk_frame_new(_("Serie"));
    gtk_container_add(GTK_CONTAINER(frame), scrolled(A.series_view));
    return frame;
}

/* ------------------------------------------------------------------ levels widgets: the histogram of Photometria
 *
 * It adjusts only the view. Drag the black and white handles, wheel to zoom the histogram, middle button to
 * move along it, double click to see the whole range. With "Relativo" the levels follow the sky of each image
 * (in units of background and sigma), so the series looks the same when it is animated. */

#define HB_MAX 1024

static double h_x2v(double x) { int w = A.histo_area->allocation.width; return A.hlo + (A.hhi - A.hlo) * x / (w > 1 ? w - 1 : 1); }
static double h_v2x(double v) { int w = A.histo_area->allocation.width; return (v - A.hlo) / (A.hhi - A.hlo) * (w > 1 ? w - 1 : 1); }

static void histo_full_range(const Frame *f) {
    double lo, hi; frame_levels(f, &lo, &hi);
    A.hlo = fmin(f->min, lo); A.hhi = fmax(f->max, hi);
    if (!(A.hhi > A.hlo)) A.hhi = A.hlo + 1;
    A.hbins_ok = 0;
}

/* around black and white, so a saturated star does not squash the sky against the border */
static void histo_work_range(const Frame *f) {
    double b, w; frame_levels(f, &b, &w);
    double span = w - b;
    histo_full_range(f);
    if (!(span > 0)) return;
    double lo = fmax(b - 0.6 * span, A.hlo), hi = fmin(w + 1.2 * span, A.hhi);
    if (!(hi > lo)) return;
    A.hlo = fmin(lo, b); A.hhi = fmax(hi, w);
    A.hbins_ok = 0;
}

static void histo_bins(void) {
    Frame *f = cur_frame();
    A.hbins_ok = 0;
    if (!f || !f->im.data) return;
    int nb = A.histo_area->allocation.width;
    if (nb < 16) nb = 16;
    if (nb > HB_MAX) nb = HB_MAX;
    A.hnb = nb;
    memset(A.hbins, 0, sizeof A.hbins);
    double k = nb / (A.hhi - A.hlo);
    size_t n = (size_t)f->w * f->h;
    for (size_t i = 0; i < n; i++) {
        float v = f->im.data[i];
        if (!(v >= A.hlo && v < A.hhi)) continue;
        int b = (int)((v - A.hlo) * k);
        if (b >= 0 && b < nb) A.hbins[b]++;
    }
    A.hbins_ok = 1;
}

static gboolean on_histo_expose(GtkWidget *wd, GdkEventExpose *ev, gpointer d) {
    (void)ev; (void)d;
    cairo_t *cr = gdk_cairo_create(wd->window);
    int W = wd->allocation.width, Hh = wd->allocation.height;
    GtkStyle *st = gtk_widget_get_style(wd);
    gdk_cairo_set_source_color(cr, &st->base[GTK_STATE_NORMAL]);
    cairo_paint(cr);
    Frame *f = cur_frame();
    if (!f || !f->im.data) {
        gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_INSENSITIVE]);
        cairo_move_to(cr, 8, Hh / 2.0); cairo_show_text(cr, _("Sin imagen"));
        cairo_destroy(cr);
        return TRUE;
    }
    int want = W < 16 ? 16 : W > HB_MAX ? HB_MAX : W;
    if (!A.hbins_ok || A.hnb != want) histo_bins();
    int logy = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(A.logy_check));
    double mx = 1;
    for (int i = 0; i < A.hnb; i++) { double v = logy ? log10(1 + A.hbins[i]) : A.hbins[i]; if (v > mx) mx = v; }
    double b, w; frame_levels(f, &b, &w);
    double xb = h_v2x(b), xw = h_v2x(w);
    cairo_set_source_rgba(cr, A.night ? 0.3 : 0.5, A.night ? 0 : 0.6, A.night ? 0 : 0.8, 0.15);
    cairo_rectangle(cr, xb, 0, xw - xb, Hh); cairo_fill(cr);
    if (A.night) cairo_set_source_rgba(cr, 0.8, 0, 0, 0.9); else gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_NORMAL]);
    cairo_move_to(cr, 0, Hh);
    for (int i = 0; i < A.hnb; i++) {
        double v = logy ? log10(1 + A.hbins[i]) : A.hbins[i];
        double x = (double)i * W / A.hnb, y = Hh - 2 - (Hh - 6) * v / mx;
        cairo_line_to(cr, x, y); cairo_line_to(cr, x + (double)W / A.hnb, y);
    }
    cairo_line_to(cr, W, Hh); cairo_close_path(cr); cairo_fill(cr);
    /* transfer curve */
    cairo_set_line_width(cr, 1);
    cairo_set_source_rgba(cr, A.night ? 0.6 : 0.9, A.night ? 0 : 0.5, 0, 0.9);
    for (int x = 0; x < W; x++) {
        double t = (h_x2v(x) - b) / (w - b);
        double y = Hh - 1 - (Hh - 2) * display_curve(t);
        if (x == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    /* handles */
    double xs[2] = { xb, xw };
    for (int k = 0; k < 2; k++) {
        if (A.night) cairo_set_source_rgb(cr, 1, 0, 0); else cairo_set_source_rgb(cr, k ? 0.9 : 0.1, k ? 0.9 : 0.1, k ? 0.9 : 0.1);
        cairo_set_line_width(cr, 2);
        cairo_move_to(cr, xs[k] + 0.5, 0); cairo_line_to(cr, xs[k] + 0.5, Hh); cairo_stroke(cr);
        cairo_move_to(cr, xs[k] - 5, Hh); cairo_line_to(cr, xs[k] + 5, Hh); cairo_line_to(cr, xs[k], Hh - 8); cairo_close_path(cr);
        cairo_fill_preserve(cr);
        cairo_set_source_rgb(cr, 0.4, 0.4, 0.4); cairo_set_line_width(cr, 1); cairo_stroke(cr);
    }
    char t[64];
    gdk_cairo_set_source_color(cr, &st->text[GTK_STATE_NORMAL]);
    if (A.night) cairo_set_source_rgb(cr, 0.8, 0, 0);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9);
    g_snprintf(t, sizeof t, "%.6g", A.hlo); cairo_move_to(cr, 2, 10); cairo_show_text(cr, t);
    g_snprintf(t, sizeof t, "%.6g", A.hhi);
    cairo_text_extents_t te; cairo_text_extents(cr, t, &te);
    cairo_move_to(cr, W - te.x_advance - 2, 10); cairo_show_text(cr, t);
    cairo_destroy(cr);
    return TRUE;
}

/* black and white typed or dragged: manual levels, kept relative to the sky if asked */
static void set_manual_levels(const Frame *f, double b, double w) {
    A.man_lo = b; A.man_hi = w;
    double sig = f->sigma > 0 ? f->sigma : 1;
    A.rel_lo = (b - f->bg) / sig; A.rel_hi = (w - f->bg) / sig;
    A.preset = PRESET_MANUAL;
}

static void sync_level_widgets(void) {
    Frame *f = cur_frame();
    A.updating = 1;
    gtk_combo_box_set_active(GTK_COMBO_BOX(A.preset_combo), A.preset);
    gtk_combo_box_set_active(GTK_COMBO_BOX(A.xf_combo), A.xf);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(A.gamma_spin), A.gamma);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.rel_check), A.rel);
    if (f) {
        double lo, hi; frame_levels(f, &lo, &hi);
        double span = fabs(A.hhi - A.hlo) + fabs(hi) + 1;
        int digits = span > 1000 ? 1 : span > 10 ? 2 : 4;
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(A.lo_spin), (guint)digits);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(A.hi_spin), (guint)digits);
        double step = (A.hhi - A.hlo) / 200;
        if (!(step > 0)) step = 1;
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(A.lo_spin), step, step * 10);
        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(A.hi_spin), step, step * 10);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(A.lo_spin), lo);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(A.hi_spin), hi);
        char s[160];
        g_snprintf(s, sizeof s, _("fondo %.1f ± %.1f   mín %.0f   máx %.0f"), f->bg, f->sigma, f->min, f->max);
        gtk_label_set_text(GTK_LABEL(A.hstats), s);
    } else gtk_label_set_text(GTK_LABEL(A.hstats), "");
    A.updating = 0;
    if (A.histo_area) gtk_widget_queue_draw(A.histo_area);
}

/* a new image on view: the histogram follows it, unless the user zoomed it */
static void histo_new_frame(void) {
    Frame *f = cur_frame();
    A.hbins_ok = 0;
    if (f && !A.huser) histo_work_range(f);
    sync_level_widgets();
}

static void levels_changed(void) {
    sync_level_widgets();
    rerender();
}

static gboolean on_histo_press(GtkWidget *wd, GdkEventButton *ev, gpointer d) {
    (void)d;
    Frame *f = cur_frame();
    if (!f) return TRUE;
    if (ev->type == GDK_2BUTTON_PRESS) { histo_full_range(f); A.huser = 0; gtk_widget_queue_draw(wd); return TRUE; }
    if (ev->type != GDK_BUTTON_PRESS) return TRUE;
    double b, w; frame_levels(f, &b, &w);
    if (ev->button == 1) {
        double xb = h_v2x(b), xw = h_v2x(w);
        A.hdrag = fabs(ev->x - xb) <= fabs(ev->x - xw) ? 1 : 2;
        double v = h_x2v(ev->x);
        if (A.hdrag == 1 && v < w) set_manual_levels(f, v, w);
        else if (A.hdrag == 2 && v > b) set_manual_levels(f, b, v);
        levels_changed();
    } else if (ev->button == 2) {
        A.hdrag = 3; A.hdrag_x = ev->x; A.hdrag_lo = A.hlo; A.hdrag_hi = A.hhi;
    }
    return TRUE;
}

static gboolean on_histo_motion(GtkWidget *wd, GdkEventMotion *ev, gpointer d) {
    (void)d;
    Frame *f = cur_frame();
    if (f && A.hdrag) {
        double b, w; frame_levels(f, &b, &w);
        double v = h_x2v(ev->x);
        if (A.hdrag == 1 && v < w) { set_manual_levels(f, v, w); levels_changed(); }
        else if (A.hdrag == 2 && v > b) { set_manual_levels(f, b, v); levels_changed(); }
        else if (A.hdrag == 3) {
            double span = A.hdrag_hi - A.hdrag_lo, dv = (ev->x - A.hdrag_x) / fmax(1, wd->allocation.width) * span;
            A.hlo = A.hdrag_lo - dv; A.hhi = A.hdrag_hi - dv; A.hbins_ok = 0; A.huser = 1;
            gtk_widget_queue_draw(wd);
        }
    }
    gdk_event_request_motions(ev);
    return TRUE;
}

static gboolean on_histo_release(GtkWidget *wd, GdkEventButton *ev, gpointer d) {
    (void)wd; (void)ev; (void)d;
    A.hdrag = 0;
    return TRUE;
}

static gboolean on_histo_scroll(GtkWidget *wd, GdkEventScroll *ev, gpointer d) {
    (void)d;
    if (!cur_frame()) return TRUE;
    double c = h_x2v(ev->x);
    double k = ev->direction == GDK_SCROLL_UP ? 1 / 1.4 : ev->direction == GDK_SCROLL_DOWN ? 1.4 : 1;
    double lo = c - (c - A.hlo) * k, hi = c + (A.hhi - c) * k;
    if (hi - lo > 1e-9 * (fabs(lo) + fabs(hi)) + 1e-12) { A.hlo = lo; A.hhi = hi; A.huser = 1; }
    A.hbins_ok = 0;
    gtk_widget_queue_draw(wd);
    return TRUE;
}

static void on_histo_size(GtkWidget *wd, GtkAllocation *a, gpointer d) { (void)wd; (void)a; (void)d; A.hbins_ok = 0; }

static void on_preset(GtkComboBox *c, gpointer d) {
    (void)d;
    if (A.updating) return;
    int p = gtk_combo_box_get_active(c);
    if (p < 0) return;
    Frame *f = cur_frame();
    if (p == PRESET_MANUAL && f) { double b, w; frame_levels(f, &b, &w); set_manual_levels(f, b, w); }
    A.preset = p;
    A.huser = 0;
    if (f) histo_work_range(f);
    levels_changed();
    save_settings();
}

static void on_xf(GtkComboBox *c, gpointer d) {
    (void)d;
    if (A.updating) return;
    A.xf = gtk_combo_box_get_active(c);
    levels_changed();
    save_settings();
}

static void on_levels_spin(GtkSpinButton *s, gpointer d) {
    (void)s; (void)d;
    if (A.updating) return;
    Frame *f = cur_frame();
    A.gamma = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.gamma_spin));
    if (f && (GtkWidget *)s != A.gamma_spin) {
        double b = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.lo_spin)), w = gtk_spin_button_get_value(GTK_SPIN_BUTTON(A.hi_spin));
        if (w <= b) return;
        set_manual_levels(f, b, w);
        if (b < A.hlo || w > A.hhi) histo_full_range(f);
    }
    levels_changed();
}

static void on_logy(GtkToggleButton *b, gpointer d) { (void)b; (void)d; gtk_widget_queue_draw(A.histo_area); }

static void on_rel(GtkToggleButton *b, gpointer d) {
    (void)d;
    if (A.updating) return;
    A.rel = gtk_toggle_button_get_active(b);
    save_settings();
}

static GtkWidget *build_histo(void) {
    GtkWidget *vb = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 3);
    A.histo_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(A.histo_area, 150, 64);
    gtk_widget_set_tooltip_text(A.histo_area, _("Arrastrar: mover negro o blanco · Rueda: zoom en el histograma · "
                                              "Botón del medio: correr · Doble clic: todo el rango"));
    gtk_widget_add_events(A.histo_area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                        GDK_POINTER_MOTION_HINT_MASK | GDK_SCROLL_MASK);
    g_signal_connect(A.histo_area, "expose-event", G_CALLBACK(on_histo_expose), NULL);
    g_signal_connect(A.histo_area, "button-press-event", G_CALLBACK(on_histo_press), NULL);
    g_signal_connect(A.histo_area, "button-release-event", G_CALLBACK(on_histo_release), NULL);
    g_signal_connect(A.histo_area, "motion-notify-event", G_CALLBACK(on_histo_motion), NULL);
    g_signal_connect(A.histo_area, "scroll-event", G_CALLBACK(on_histo_scroll), NULL);
    g_signal_connect(A.histo_area, "size-allocate", G_CALLBACK(on_histo_size), NULL);
    GtkWidget *fr = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(fr), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(fr), A.histo_area);
    gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);

    A.hstats = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(A.hstats), 0, 0.5);
    PangoFontDescription *small = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(A.hstats, small);
    pango_font_description_free(small);
    gtk_box_pack_start(GTK_BOX(vb), A.hstats, FALSE, FALSE, 0);

    GtkWidget *t = gtk_table_new(3, 4, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(t), 4); gtk_table_set_row_spacings(GTK_TABLE(t), 2);
    A.preset_combo = gtk_combo_box_new_text();
    for (int i = 0; i < 5; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(A.preset_combo), _(PRESET_NAMES[i]));
    gtk_widget_set_tooltip_text(A.preset_combo, _("Ajustes rápidos (H = Automático)"));
    A.xf_combo = gtk_combo_box_new_text();
    for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(A.xf_combo), _(XF_NAMES[i]));
    gtk_widget_set_tooltip_text(A.xf_combo, _("Función de transferencia"));
    A.lo_spin = spin(-1e30, 1e30, 1, 1, 0);
    A.hi_spin = spin(-1e30, 1e30, 1, 1, 1);
    A.gamma_spin = spin(0.1, 5, 0.05, 2, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(A.lo_spin), 6);
    gtk_entry_set_width_chars(GTK_ENTRY(A.hi_spin), 6);
    gtk_entry_set_width_chars(GTK_ENTRY(A.gamma_spin), 4);
    gtk_widget_set_tooltip_text(A.lo_spin, _("Punto negro (ADU)"));
    gtk_widget_set_tooltip_text(A.hi_spin, _("Punto blanco (ADU)"));
    gtk_widget_set_tooltip_text(A.gamma_spin, _("Medios tonos (gamma)"));
    struct { const char *l; GtkWidget *w; int c, r; } cells[] = {
        { NULL, A.preset_combo, 0, 0 }, { NULL, A.xf_combo, 2, 0 },
        { _("Negro"), A.lo_spin, 0, 1 }, { _("Blanco"), A.hi_spin, 2, 1 }, { _("Gamma"), A.gamma_spin, 0, 2 } };
    for (size_t i = 0; i < G_N_ELEMENTS(cells); i++) {
        if (cells[i].l) {
            GtkWidget *l = gtk_label_new(cells[i].l); gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
            gtk_table_attach(GTK_TABLE(t), l, (guint)cells[i].c, (guint)cells[i].c + 1, (guint)cells[i].r, (guint)cells[i].r + 1, GTK_FILL, 0, 0, 0);
            gtk_table_attach(GTK_TABLE(t), cells[i].w, (guint)cells[i].c + 1, (guint)cells[i].c + 2, (guint)cells[i].r, (guint)cells[i].r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
        } else
            gtk_table_attach(GTK_TABLE(t), cells[i].w, (guint)cells[i].c, (guint)cells[i].c + 2, (guint)cells[i].r, (guint)cells[i].r + 1, GTK_FILL | GTK_EXPAND, 0, 0, 0);
    }
    A.logy_check = gtk_check_button_new_with_label(_("Log"));
    gtk_widget_set_tooltip_text(A.logy_check, _("Eje vertical logarítmico"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.logy_check), TRUE);
    A.rel_check = gtk_check_button_new_with_label(_("Relativo"));
    gtk_widget_set_tooltip_text(A.rel_check, _("Los niveles manuales siguen el fondo y la σ de cada imagen, "
                                             "así la serie se ve igual al animarla aunque cambie el cielo"));
    GtkWidget *hb = gtk_hbox_new(FALSE, 2);
    gtk_box_pack_start(GTK_BOX(hb), A.logy_check, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), A.rel_check, FALSE, FALSE, 0);
    gtk_table_attach(GTK_TABLE(t), hb, 2, 4, 2, 3, GTK_FILL, 0, 0, 0);
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);
    /* a smaller type for the levels, so the side panel can be narrow */
    {
        PangoFontDescription *sm = pango_font_description_from_string("Sans 8");
        GtkWidget *ws[] = { A.preset_combo, A.xf_combo, A.lo_spin, A.hi_spin, A.gamma_spin, A.logy_check, A.rel_check };
        for (size_t i = 0; i < G_N_ELEMENTS(ws); i++) {
            gtk_widget_modify_font(ws[i], sm);
            GtkWidget *ch = GTK_IS_BIN(ws[i]) ? gtk_bin_get_child(GTK_BIN(ws[i])) : NULL;
            if (ch) gtk_widget_modify_font(ch, sm);
        }
        GList *kids = gtk_container_get_children(GTK_CONTAINER(t));
        for (GList *k = kids; k; k = k->next) if (GTK_IS_LABEL(k->data)) gtk_widget_modify_font(GTK_WIDGET(k->data), sm);
        g_list_free(kids);
        pango_font_description_free(sm);
    }
    g_signal_connect(A.preset_combo, "changed", G_CALLBACK(on_preset), NULL);
    g_signal_connect(A.xf_combo, "changed", G_CALLBACK(on_xf), NULL);
    g_signal_connect(A.lo_spin, "value-changed", G_CALLBACK(on_levels_spin), NULL);
    g_signal_connect(A.hi_spin, "value-changed", G_CALLBACK(on_levels_spin), NULL);
    g_signal_connect(A.gamma_spin, "value-changed", G_CALLBACK(on_levels_spin), NULL);
    g_signal_connect(A.logy_check, "toggled", G_CALLBACK(on_logy), NULL);
    g_signal_connect(A.rel_check, "toggled", G_CALLBACK(on_rel), NULL);
    GtkWidget *frame = gtk_frame_new(_("Histograma"));
    gtk_container_add(GTK_CONTAINER(frame), vb);
    return frame;
}

/* tab titles in a smaller type: the four fit in the narrow side panel */
static GtkWidget *tab_label(const char *t) {
    GtkWidget *l = gtk_label_new(t);
    PangoFontDescription *sm = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(l, sm);
    pango_font_description_free(sm);
    return l;
}

static GtkWidget *build_right(void) {
    GtkWidget *box = gtk_vbox_new(FALSE, 4);

    gtk_box_pack_start(GTK_BOX(box), build_histo(), FALSE, FALSE, 0);

    /* tabs: stars and header */
    GtkWidget *nb = gtk_notebook_new();

    A.stars_store = gtk_list_store_new(SC_NCOL, G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE,
                                       G_TYPE_DOUBLE, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    A.stars_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.stars_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.stars_view), TRUE);
    struct { const char *t; int c; } cols[] = { { "#", SC_N }, { "x", SC_X }, { "y", SC_Y }, { _("Flujo"), SC_FLUX },
                                                { "FWHM", SC_FWHM }, { "SNR", SC_SNR }, { _("Marcas"), SC_FLAGS }, { "AR", SC_RA }, { _("Dec"), SC_DEC } };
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
    gtk_widget_set_tooltip_text(A.stars_view, _("Marcas: S saturada, B cerca del borde, E alargada, G sin ajuste gaussiano.\n"
                                              "x e y en convención FITS (centro del primer píxel = 1, 1)."));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(A.stars_view)), "changed", G_CALLBACK(on_star_sel), NULL);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.stars_view), tab_label(_("Estrellas")));

    /* reference stars of the plate */
    A.ref_store = gtk_list_store_new(RC_NCOL, G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_STRING);
    A.ref_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.ref_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.ref_view), TRUE);
    struct { const char *t; int c; const char *fmt; } rc[] = { { "#", RC_N, NULL }, { "x", RC_X, "%.2f" }, { "y", RC_Y, "%.2f" },
        { _("Mag"), RC_MAG, "%.2f" }, { "dAR\"", RC_DRA, "%+.2f" }, { "dDec\"", RC_DDEC, "%+.2f" }, { _("Usada"), RC_USED, NULL } };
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
    gtk_widget_set_tooltip_text(A.ref_view, _("Estrellas del catálogo identificadas en la imagen, con su residuo (ajuste − catálogo).\n"
                                            "Las que superan el residuo máximo quedan fuera del ajuste (X roja en la imagen)."));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.ref_view), tab_label(_("Referencia")));

    /* measurements of the moving object */
    GtkWidget *mb = gtk_vbox_new(FALSE, 3);
    GtkWidget *row = gtk_hbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(row), 2);
    GtkWidget *hint = gtk_label_new(_("M y clic en el objeto"));
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(row), hint, TRUE, TRUE, 0);
    A.advance_check = gtk_check_button_new_with_label(_("Pasar a la siguiente"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.advance_check), A.auto_advance);
    gtk_widget_set_tooltip_text(A.advance_check, _("Después de medir, mostrar la imagen siguiente de la serie"));
    g_signal_connect(A.advance_check, "toggled", G_CALLBACK(on_advance), NULL);
    gtk_box_pack_start(GTK_BOX(row), A.advance_check, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mb), row, FALSE, FALSE, 0);
    A.meas_store = gtk_list_store_new(MC_NCOL, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                      G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    A.meas_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.meas_store));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(A.meas_view), TRUE);
    text_col(A.meas_view, _("Objeto"), MC_DESIG, 0);
    text_col(A.meas_view, _("Im."), MC_IMAGE, 1);
    text_col(A.meas_view, "UT", MC_TIME, 0);
    text_col(A.meas_view, "AR", MC_RA, 0);
    text_col(A.meas_view, _("Dec"), MC_DEC, 0);
    text_col(A.meas_view, _("Mag"), MC_MAG, 1);
    text_col(A.meas_view, "SNR", MC_SNR, 1);
    g_signal_connect(A.meas_view, "row-activated", G_CALLBACK(on_meas_activated), NULL);
    gtk_box_pack_start(GTK_BOX(mb), scrolled(A.meas_view), TRUE, TRUE, 0);
    GtkWidget *bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 4);
    GtkWidget *del = gtk_button_new_with_mnemonic(_("_Borrar"));
    gtk_button_set_image(GTK_BUTTON(del), gtk_image_new_from_stock(GTK_STOCK_DELETE, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(del, "clicked", G_CALLBACK(act_meas_delete), NULL);
    GtkWidget *rep_b = gtk_button_new_with_mnemonic(_("Re_porte…"));
    gtk_activatable_set_related_action(GTK_ACTIVATABLE(rep_b), gtk_action_group_get_action(A.actions, "Report"));
    gtk_button_set_label(GTK_BUTTON(rep_b), _("Reporte…"));
    gtk_container_add(GTK_CONTAINER(bb), del);
    gtk_container_add(GTK_CONTAINER(bb), rep_b);
    gtk_box_pack_start(GTK_BOX(mb), bb, FALSE, FALSE, 2);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), mb, tab_label(_("Mediciones")));
    A.notebook = nb;

    {   /* the asteroids of the field */
        GtkWidget *ab = gtk_vbox_new(FALSE, 2);
        A.ast_store = gtk_list_store_new(AC_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
        A.ast_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.ast_store));
        const char *ah[] = { N_("Objeto"), "V", "\"/min", N_("AP"), N_("Tipo") };
        for (int k = 0; k < 5; k++) {
            GtkCellRenderer *r = gtk_cell_renderer_text_new();
            g_object_set(r, "ypad", 0, NULL);
            if (k >= 1 && k <= 3) g_object_set(r, "xalign", 1.0, NULL);
            GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(k == 1 || k == 2 ? ah[k] : _(ah[k]), r, "text", k, NULL);
            gtk_tree_view_column_set_resizable(c, TRUE);
            gtk_tree_view_append_column(GTK_TREE_VIEW(A.ast_view), c);
        }
        gtk_widget_set_tooltip_text(A.ast_view, _("Doble clic: centrar la imagen en el asteroide. AP: ángulo de posición del movimiento, desde el norte por el este."));
        g_signal_connect(A.ast_view, "row-activated", G_CALLBACK(on_ast_row), NULL);
        g_signal_connect(A.ast_view, "cursor-changed", G_CALLBACK(on_ast_cursor), NULL);
        gtk_box_pack_start(GTK_BOX(ab), scrolled(A.ast_view), TRUE, TRUE, 0);
        {   /* the ellipses, at hand: each one can go with the others */
            GtkWidget *eb = gtk_hbox_new(FALSE, 2);
            const char *an[] = { "EllU", "EllCEU", "EllCov" };
            const char *lb[] = { "U", "CEU", N_("Cov.") };
            PangoFontDescription *sf = pango_font_description_from_string("Sans 8");
            GtkWidget *el = gtk_label_new(_("Elipses:"));
            gtk_widget_modify_font(el, sf);
            gtk_box_pack_start(GTK_BOX(eb), el, FALSE, FALSE, 0);
            for (int k = 0; k < 3; k++) {
                GtkWidget *cb = gtk_check_button_new_with_label(k == 2 ? _(lb[k]) : lb[k]);
                A.ell_cb[k] = cb;
                gtk_activatable_set_use_action_appearance(GTK_ACTIVATABLE(cb), FALSE);
                gtk_activatable_set_related_action(GTK_ACTIVATABLE(cb), gtk_action_group_get_action(A.actions, an[k]));
                GtkWidget *child = gtk_bin_get_child(GTK_BIN(cb));
                if (child) gtk_widget_modify_font(child, sf);
                gtk_box_pack_start(GTK_BOX(eb), cb, FALSE, FALSE, 0);
            }
            GtkWidget *jb = gtk_button_new_with_label("JPL");
            GtkWidget *jc = gtk_bin_get_child(GTK_BIN(jb));
            if (jc) gtk_widget_modify_font(jc, sf);
            gtk_widget_set_tooltip_text(jb, _("Pedir a JPL la covarianza del asteroide elegido (J)"));
            g_signal_connect(jb, "clicked", G_CALLBACK(act_jpl_sel), NULL);
            gtk_box_pack_end(GTK_BOX(eb), jb, FALSE, FALSE, 0);
            pango_font_description_free(sf);
            gtk_box_pack_start(GTK_BOX(ab), eb, FALSE, FALSE, 0);
        }
        A.ast_info = gtk_label_new(_("Imagen → Asteroides → Mostrar asteroides en la región (K)"));
        gtk_label_set_line_wrap(GTK_LABEL(A.ast_info), TRUE);
        gtk_widget_set_size_request(A.ast_info, 220, -1);
        gtk_misc_set_alignment(GTK_MISC(A.ast_info), 0, 0.5);
        PangoFontDescription *fd = pango_font_description_from_string("Sans 8");
        gtk_widget_modify_font(A.ast_info, fd);
        pango_font_description_free(fd);
        gtk_box_pack_start(GTK_BOX(ab), A.ast_info, FALSE, FALSE, 2);
        gtk_notebook_append_page(GTK_NOTEBOOK(nb), ab, tab_label(_("Asteroides")));
    }

    A.hdr_store = gtk_list_store_new(1, G_TYPE_STRING);
    A.hdr_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(A.hdr_store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(A.hdr_view), FALSE);
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "family", _("Monospace"), "ypad", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(A.hdr_view), gtk_tree_view_column_new_with_attributes(_("Tarjeta"), r, "text", 0, NULL));
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(A.hdr_view), TRUE);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), scrolled(A.hdr_view), tab_label(_("Cabecera")));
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
    gtk_window_set_title(GTK_WINDOW(A.win), "Sculptor Astrometria");
    gtk_window_set_default_size(GTK_WINDOW(A.win), 1280, 820);
    g_signal_connect(A.win, "delete-event", G_CALLBACK(on_delete), NULL);
    g_signal_connect(A.win, "key-press-event", G_CALLBACK(on_key), NULL);

    A.actions = gtk_action_group_new("main");
    gtk_action_group_set_translation_domain(A.actions, GETTEXT_PACKAGE);
    gtk_action_group_add_actions(A.actions, ACTIONS, G_N_ELEMENTS(ACTIONS), NULL);
    gtk_action_group_add_toggle_actions(A.actions, TOGGLES, G_N_ELEMENTS(TOGGLES), NULL);
    gtk_action_group_add_radio_actions(A.actions, THEMES, G_N_ELEMENTS(THEMES), A.theme, G_CALLBACK(on_theme_radio), NULL);
    gtk_action_group_add_radio_actions(A.actions, SPEEDS, G_N_ELEMENTS(SPEEDS), A.blink_speed, G_CALLBACK(on_speed_radio), NULL);
    gtk_action_group_add_radio_actions(A.actions, ELLSIG, G_N_ELEMENTS(ELLSIG), A.cfg.ell_sigma == 1 ? 0 : 1, G_CALLBACK(on_ell_sigma), NULL);
    {   /* the ellipses chosen last time (their handler only sets the bits back) */
        int m = A.cfg.ell_show;
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "EllU")), (m & 1) != 0);
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "EllCEU")), (m & 2) != 0);
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "EllCov")), (m & 4) != 0);
    }
    A.ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(A.ui, A.actions, 0);
    gtk_ui_manager_add_ui_from_string(A.ui, UI, -1, NULL);
    gtk_window_add_accel_group(GTK_WINDOW(A.win), gtk_ui_manager_get_accel_group(A.ui));
    gtk_action_set_is_important(gtk_action_group_get_action(A.actions, "Open"), TRUE);
    gtk_action_set_is_important(gtk_action_group_get_action(A.actions, "Detect"), TRUE);
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Open"), _("Abrir"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Detect"), _("Detectar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Stars"), _("Estrellas"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Reduce"), _("Reducir"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Catalog"), _("Catálogo"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Align"), _("Alinear"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Measure"), _("Medir"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Report"), _("Reporte"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Orbit"), _("Órbita"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "ShowAst"), _("Asteroides"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Identify"), _("Identificar"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Prev"), _("Anterior"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Next"), _("Siguiente"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Fit"), _("Completa"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Zoom1"), "1:1");
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "FlipX"), _("Espejo"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Night"), _("Noche"));
    gtk_action_set_short_label(gtk_action_group_get_action(A.actions, "Full"), _("Pantalla"));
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
    {   /* the speed of the blink, right after its button */
        A.speed_combo = gtk_combo_box_new_text();
        static const char *const SP[] = { "1×", "2×", "5×", "10×" };
        for (int i = 0; i < 4; i++) gtk_combo_box_append_text(GTK_COMBO_BOX(A.speed_combo), SP[i]);
        gtk_combo_box_set_active(GTK_COMBO_BOX(A.speed_combo), A.blink_speed);
        gtk_widget_set_tooltip_text(A.speed_combo, _("Velocidad del blink (1× = el intervalo de Preferencias)"));
        gtk_widget_set_can_focus(A.speed_combo, FALSE);
        g_signal_connect(A.speed_combo, "changed", G_CALLBACK(on_speed_combo), NULL);
        GtkWidget *vb = gtk_vbox_new(FALSE, 0), *al = gtk_alignment_new(0.5, 0.5, 0, 0), *lab = gtk_label_new(_("Velocidad"));
        gtk_container_add(GTK_CONTAINER(al), A.speed_combo);
        gtk_box_pack_start(GTK_BOX(vb), al, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(vb), lab, FALSE, FALSE, 0);
        GtkToolItem *ti = gtk_tool_item_new();
        gtk_container_add(GTK_CONTAINER(ti), vb);
        GtkWidget *bi = gtk_ui_manager_get_widget(A.ui, "/Tools/Blink");
        int at = bi ? gtk_toolbar_get_item_index(GTK_TOOLBAR(A.toolbar), GTK_TOOL_ITEM(bi)) + 1 : -1;
        gtk_toolbar_insert(GTK_TOOLBAR(A.toolbar), ti, at);
    }
    {   /* the magnitude limit of the asteroids, right after their button */
        A.ast_scale = gtk_hscale_new_with_range(10, 23, 0.5);
        gtk_range_set_value(GTK_RANGE(A.ast_scale), A.cfg.ast_mag);
        gtk_scale_set_digits(GTK_SCALE(A.ast_scale), 1);
        gtk_scale_set_value_pos(GTK_SCALE(A.ast_scale), GTK_POS_RIGHT);
        gtk_widget_set_size_request(A.ast_scale, 110, -1);
        gtk_widget_set_can_focus(A.ast_scale, FALSE);
        gtk_widget_set_tooltip_text(A.ast_scale, _("Magnitud límite de los asteroides que se muestran (V)"));
        g_signal_connect(A.ast_scale, "value-changed", G_CALLBACK(on_ast_mag), NULL);
        GtkWidget *vb = gtk_vbox_new(FALSE, 0), *lab = gtk_label_new(_("Mag. límite"));
        gtk_box_pack_start(GTK_BOX(vb), A.ast_scale, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(vb), lab, FALSE, FALSE, 0);
        GtkToolItem *ti = gtk_tool_item_new();
        gtk_container_add(GTK_CONTAINER(ti), vb);
        GtkWidget *bi = gtk_ui_manager_get_widget(A.ui, "/Tools/ShowAst");
        int at = bi ? gtk_toolbar_get_item_index(GTK_TOOLBAR(A.toolbar), GTK_TOOL_ITEM(bi)) + 1 : -1;
        gtk_toolbar_insert(GTK_TOOLBAR(A.toolbar), ti, at);
    }
    sculptor_toolbar_apply(A.toolbar, A.night);   /* 20 px, solo íconos: criterio de la familia */
    {   /* the menu bar, and at its right what is being downloaded or prepared */
        GtkWidget *mb = gtk_hbox_new(FALSE, 0);
        gtk_box_pack_start(GTK_BOX(mb), A.menubar, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(mb), tasks_widget(), FALSE, FALSE, 4);
        gtk_box_pack_start(GTK_BOX(vbox), mb, FALSE, FALSE, 0);
    }
    if (0)
    gtk_box_pack_start(GTK_BOX(vbox), A.menubar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), A.toolbar, FALSE, FALSE, 0);

    A.hpaned_l = gtk_hpaned_new();
    A.hpaned_r = gtk_hpaned_new();
    gtk_box_pack_start(GTK_BOX(vbox), A.hpaned_l, TRUE, TRUE, 0);
    A.left = build_series();
    gtk_widget_set_size_request(A.left, 160, -1);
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
    {   /* above the image: a notice when the series is not calibrated */
        GtkWidget *cv = gtk_vbox_new(FALSE, 0);
        A.cal_bar = gtk_info_bar_new_with_buttons(GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
        gtk_info_bar_set_message_type(GTK_INFO_BAR(A.cal_bar), GTK_MESSAGE_WARNING);
        A.cal_lab = gtk_label_new("");
        gtk_label_set_ellipsize(GTK_LABEL(A.cal_lab), PANGO_ELLIPSIZE_END);
        gtk_misc_set_alignment(GTK_MISC(A.cal_lab), 0, 0.5);
        gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(A.cal_bar))), A.cal_lab);
        g_signal_connect(A.cal_bar, "response", G_CALLBACK(gtk_widget_hide), NULL);
        gtk_widget_set_no_show_all(A.cal_bar, TRUE);
        gtk_box_pack_start(GTK_BOX(cv), A.cal_bar, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(cv), cf, TRUE, TRUE, 0);
        gtk_paned_pack1(GTK_PANED(A.hpaned_r), cv, TRUE, TRUE);
    }
    A.right = build_right();
    gtk_widget_set_size_request(A.right, 255, -1);
    gtk_paned_pack2(GTK_PANED(A.hpaned_r), A.right, FALSE, TRUE);
    gtk_paned_set_position(GTK_PANED(A.hpaned_l), 255);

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
    else {
        char top[1024];                 /* Windows: …\share\astrometria, junto a bin\ */
        if (sas_prog_dir(top, sizeof top)) g_snprintf(A.datadir, sizeof A.datadir, "%s\\share\\astrometria", top);
        else g_strlcpy(A.datadir, DATADIR, sizeof A.datadir);
    }
    g_free(cand); g_free(dir);
}

int main(int argc, char **argv) {
    sas_crash_handler("astrometria");   /* Windows: si se cae, dice dónde */
    sas_args_utf8(&argc, &argv);         /* Windows: los nombres de archivo con tildes, en UTF-8 */
    sas_attach_console();                /* Windows: el modo de línea de comandos escribe en la consola */
    config_migrate_old_name();      /* antes Astrographia: se lleva la configuración y los datos */
    i18n_init(LOCALEDIR);
    int r = cli_main(argc, argv);
    if (r >= 0) return r;

    memset(&A, 0, sizeof A);
    A.cur = -1; A.sel = -1; A.show_stars = 1; A.blink_ms = 500; A.mem_mb = 1024; A.trail_k10 = 30;
    config_defaults(&A.cfg);
    catcache_init(&A.cc);
    A.auto_advance = 1;
    A.gamma = 1; A.rel = 1;
    g_snprintf(A.confdir, sizeof A.confdir, "%s/astrometria", g_get_user_config_dir());
    find_datadir(argv[0]);
    load_settings();

    gtk_init(&argc, &argv);
    g_set_application_name("Astrometria");
    app_icon_init();
    const SplashText st = { "Astrometria", "Astrometry of small Solar System bodies, plate solving and preliminary orbits",
        AG_VERSION };
    splash_show(splash_png, sizeof splash_png, &st);
    splash_step(0.3, _("Preparando el tema y los íconos…"));
    A.rc_default = g_strdupv(gtk_rc_get_default_files());
    make_icons();
    apply_theme();
    splash_step(0.6, _("Armando la ventana…"));
    build_window();
    splash_close();
    gtk_widget_show_all(A.win);
    say(_("Astrometria %s — abrí una serie de imágenes FITS con Ctrl+O"), AG_VERSION);
    /* reports to the MPC on the command line go to the orbit; the rest are images */
    A.orb_files = g_ptr_array_new_with_free_func(g_free); A.orb_use_meas = 1;
    int nimg = 0;
    for (int i = 1; i < argc; i++) {
        const char *x = strrchr(argv[i], '.');
        if (x && (!g_ascii_strcasecmp(x, ".txt") || !g_ascii_strcasecmp(x, ".psv") || !g_ascii_strcasecmp(x, ".obs")))
            g_ptr_array_add(A.orb_files, g_strdup(argv[i]));
        else argv[1 + nimg++] = argv[i];
    }
    if (nimg) open_files(argv + 1, nimg);
    if (A.orb_files->len) say(_("%u reportes para la órbita: Imagen → Órbita… (Ctrl+B)"), A.orb_files->len);
    {   /* the orbits of the asteroids, the own ones, and whether to update them */
        char err[256];
        if (!A.astdb_ok) {
            A.astdb_ok = mpcorb_open(&A.astdb, config_ast_path(), err, sizeof err) == 0;
            if (A.astdb_ok) mpcorb_open_unc(&A.astdb, config_unc_path(), err, sizeof err);
        }
        A.ast_sel = -1;
        own_load_saved();
        g_timeout_add(1200, ast_startup_check, NULL);
    }
    gtk_widget_grab_focus(A.canvas);
    gtk_main();
    return 0;
}
