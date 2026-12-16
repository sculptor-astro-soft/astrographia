/*
 * The start-up window of the Sculptor Astro Soft desktop apps: the medallion of the app, what it is, Sculptor Astro
 * Soft, and how far the loading has gone. Dark, so it does not dazzle at the telescope.
 *
 * The same file in Uranographia, Photometria, Astrometria and Heliographia (and Selenographia to come): each app
 * passes its own medallion (a PNG compiled in, from art/splash of Uranographia) and its own texts.
 */
#include "splash.h"
#include "i18n.h"
#include <math.h>
#include <pango/pangocairo.h>
#ifndef _WIN32
#include <fontconfig/fontconfig.h>
#include <pango/pangofc-fontmap.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "../core/sas_compat.h"

static GtkWidget *win, *area;
static GdkPixbuf *logo;
static int logo_top, logo_bot = 168;   /* rows of the disc in the medallion */
static SplashText tx;
static double frac;
static char msg[128];
static gint64 shown_at;

/* The type of the window: Marcellus SC and EB Garamond (bundled, see load_fonts), each with a fallback. */
#ifndef SPLASH_TITLE_FONT
#define SPLASH_TITLE_FONT "Marcellus SC, Serif 27"
#endif
#ifndef SPLASH_TAG_FONT
#define SPLASH_TAG_FONT "EB Garamond, Serif Italic 13"
#endif
#ifndef SPLASH_BODY_FONT
#define SPLASH_BODY_FONT "Sans 11.5"
#endif
#ifndef SPLASH_BRAND_FONT
#define SPLASH_BRAND_FONT "Marcellus SC, Serif 11.5"
#endif
#ifndef SPLASH_SMALL_FONT
#define SPLASH_SMALL_FONT "Sans 8.5"
#endif
#ifndef SPLASH_TITLE_CAPS
#define SPLASH_TITLE_CAPS 3   /* 0 as written, 1 spaced capitals, 2 small capitals (smcp), 3 a small-capitals font */
#endif

/* The splash lettering (Marcellus SC, EB Garamond italic; SIL OFL) travels with each app in
 * data/fonts and is registered with fontconfig for this process only, so it looks the same
 * wherever the app runs, whether or not the fonts are installed. */
#ifndef DATADIR
#define DATADIR "."
#endif
static void load_fonts(void) {
    static const char *files[] = { "MarcellusSC-Regular.ttf", "EBGaramond-Italic.ttf" };
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    char *exedir = exe ? g_path_get_dirname(exe) : g_strdup(".");
    char top[1024];
    char *dirs[3] = { sas_prog_dir(top, sizeof top) ? g_build_filename(top, "share", "astrometria", "fonts", NULL)
                                                    : g_build_filename(DATADIR, "fonts", NULL),
                      g_build_filename(exedir, "data", "fonts", NULL),
                      g_build_filename("data", "fonts", NULL) };
    gboolean any = FALSE;
    for (size_t f = 0; f < G_N_ELEMENTS(files); f++)
        for (int d = 0; d < 3; d++) {
            char *path = g_build_filename(dirs[d], files[f], NULL);
#ifdef _WIN32                     /* solo para este proceso, como con fontconfig */
            gboolean ok = g_file_test(path, G_FILE_TEST_IS_REGULAR) && sas_add_font(path);
#else
            gboolean ok = g_file_test(path, G_FILE_TEST_IS_REGULAR) &&
                          FcConfigAppFontAddFile(FcConfigGetCurrent(), (const FcChar8 *)path);
#endif
            g_free(path);
            if (ok) { any = TRUE; break; }
        }
#ifndef _WIN32
    if (any) {
        PangoFontMap *fm = pango_cairo_font_map_get_default();
        if (PANGO_IS_FC_FONT_MAP(fm)) pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(fm));
    }
#else
    (void)any;
#endif
    for (int d = 0; d < 3; d++) g_free(dirs[d]);
    g_free(exedir); g_free(exe);
}

static void gold(cairo_t *cr) { cairo_set_source_rgb(cr, 0.85, 0.69, 0.33); }

static void text(cairo_t *cr, const char *font, const char *s, double x, double y, double w) {
    PangoLayout *ly = pango_cairo_create_layout(cr);
    PangoFontDescription *fd = pango_font_description_from_string(font);
    pango_layout_set_font_description(ly, fd);
    if (w > 0) { pango_layout_set_width(ly, (int)(w * PANGO_SCALE)); pango_layout_set_wrap(ly, PANGO_WRAP_WORD); }
    pango_layout_set_markup(ly, s, -1);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, ly);
    pango_font_description_free(fd);
    g_object_unref(ly);
}

static PangoLayout *layout(cairo_t *cr, const char *font, const char *markup, double w) {
    PangoLayout *ly = pango_cairo_create_layout(cr);
    PangoFontDescription *fd = pango_font_description_from_string(font);
    pango_layout_set_font_description(ly, fd);
    if (w > 0) { pango_layout_set_width(ly, (int)(w * PANGO_SCALE)); pango_layout_set_wrap(ly, PANGO_WRAP_WORD); }
    pango_layout_set_markup(ly, markup, -1);
    pango_font_description_free(fd);
    return ly;
}

/* Draws a layout and lets it go. */
static void show(cairo_t *cr, PangoLayout *ly, double x, double y) {
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, ly);
    g_object_unref(ly);
}

/* Rows of the medallion where the disc starts and ends (its PNG has a transparent margin). */
static void logo_rows(void) {
    logo_top = 0; logo_bot = 168;
    if (!logo || !gdk_pixbuf_get_has_alpha(logo)) return;
    int w = gdk_pixbuf_get_width(logo), h = gdk_pixbuf_get_height(logo), rs = gdk_pixbuf_get_rowstride(logo);
    const guchar *p = gdk_pixbuf_get_pixels(logo);
    int a = -1, b = -1;
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++)
            if (p[r * rs + c * 4 + 3] > 40) { if (a < 0) a = r; b = r; break; }
    if (a >= 0) { logo_top = a; logo_bot = b + 1; }
}

static gboolean expose(GtkWidget *w, GdkEventExpose *ev, gpointer d) {
    (void)ev; (void)d;
    GtkAllocation al; gtk_widget_get_allocation(w, &al);
    double W = al.width, H = al.height;
    cairo_t *cr = gdk_cairo_create(gtk_widget_get_window(w));
    /* night sky */
    cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, 0, H);
    cairo_pattern_add_color_stop_rgb(g, 0, 0.05, 0.07, 0.12);
    cairo_pattern_add_color_stop_rgb(g, 1, 0.02, 0.03, 0.05);
    cairo_set_source(cr, g); cairo_paint(cr); cairo_pattern_destroy(g);
    /* The medallion's disc sits halfway between the top edge and the loading line. */
    double ly = floor((H - 34 - (logo_bot - logo_top)) / 2) - logo_top, dy = ly - 34;
    unsigned long long seed = 11;
    for (int i = 0; i < 220; i++) {
        double r[3];
        for (int k = 0; k < 3; k++) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; r[k] = (double)((seed >> 11) & 0xFFFFF) / 0xFFFFF; }
        double m = r[2] * r[2], sx = r[0] * W, sy = r[1] * (H - 40);
        if ((sx > 18 && sx < 206 && sy > 26 + dy && sy < 210 + dy) || (sx > 214 && sy > 24 + dy && sy < 206 + dy)) continue;   /* medallion and text */
        cairo_set_source_rgba(cr, 1, 1, 1, 0.15 + 0.45 * (1 - m));
        cairo_arc(cr, sx, sy, 0.4 + 1.1 * (1 - m) * (1 - m), 0, 2 * M_PI);
        cairo_fill(cr);
    }
    /* thin gold frame */
    gold(cr); cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, 0.5, 0.5, W - 1, H - 1); cairo_stroke(cr);
    /* the medallion */
    if (logo) {
        gdk_cairo_set_source_pixbuf(cr, logo, 28, ly);
        cairo_paint(cr);
    }
    /* The text is a short block centred on the medallion's disc: title, description, and
     * the brand with the version, a little apart. */
    double x = 222, tw = W - x - 26;
    double top = ly + logo_top, bot = ly + logo_bot;
    char *e;
    if (SPLASH_TITLE_CAPS == 1) {          /* spaced capitals */
        char *up = g_utf8_strup(tx.title, -1);
        e = g_markup_printf_escaped("<span letter_spacing=\"2600\">%s</span>", up); g_free(up);
    } else if (SPLASH_TITLE_CAPS == 2)     /* true small capitals of the font (OpenType smcp) */
        e = g_markup_printf_escaped("<span font_features=\"smcp\" letter_spacing=\"1800\">%s</span>", tx.title);
    else if (SPLASH_TITLE_CAPS == 3)       /* a font that is small capitals by itself (Cinzel, … SC) */
        e = g_markup_printf_escaped("<span letter_spacing=\"1800\">%s</span>", tx.title);
    else e = g_markup_escape_text(tx.title, -1);
    PangoLayout *lt = layout(cr, SPLASH_TITLE_FONT, e, 0); g_free(e);
    e = g_markup_escape_text(tx.tagline, -1);
    PangoLayout *ld = layout(cr, SPLASH_BODY_FONT, e, tw); g_free(e);
    PangoLayout *lb = layout(cr, SPLASH_BRAND_FONT, "Sculptor Astro Soft", 0);
    e = g_markup_printf_escaped(_("versión %s · software libre, GPL v3"), tx.version);
    PangoLayout *lv = layout(cr, SPLASH_SMALL_FONT, e, 0); g_free(e);
    PangoRectangle it, id, ib, iv;
    pango_layout_get_pixel_extents(lt, &it, NULL); pango_layout_get_pixel_extents(ld, &id, NULL);
    pango_layout_get_pixel_extents(lb, &ib, NULL); pango_layout_get_pixel_extents(lv, &iv, NULL);
    double gap_bv = 7;                     /* brand and version go together */
    double gap = 18;                     /* between title, description and brand */
    double y = (top + bot - (it.height + id.height + ib.height + gap_bv + iv.height + 2 * gap)) / 2;
    cairo_set_source_rgb(cr, 0.95, 0.95, 0.95); show(cr, lt, x, y - it.y); y += it.height + gap;
    cairo_set_source_rgb(cr, 0.78, 0.80, 0.84); show(cr, ld, x, y - id.y); y += id.height + gap;
    gold(cr);                                     show(cr, lb, x, y - ib.y); y += ib.height + gap_bv;
    cairo_set_source_rgb(cr, 0.55, 0.58, 0.64); show(cr, lv, x, y - iv.y);
    /* loading */
    cairo_set_source_rgb(cr, 0.55, 0.58, 0.64);
    e = g_markup_escape_text(msg, -1); text(cr, SPLASH_SMALL_FONT, e, 28, H - 34, 0); g_free(e);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.12);
    cairo_rectangle(cr, 28, H - 14, W - 56, 3); cairo_fill(cr);
    gold(cr);
    cairo_rectangle(cr, 28, H - 14, (W - 56) * fmin(fmax(frac, 0), 1), 3); cairo_fill(cr);
    cairo_destroy(cr);
    return TRUE;
}

static void pump(void) {
    /* above the app's own window, which may already be shown while it finishes loading */
    if (win && gtk_widget_get_window(win)) gdk_window_raise(gtk_widget_get_window(win));
    while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
}

void splash_show(const unsigned char *png, size_t len, const SplashText *t) {
    load_fonts();
    tx = *t;
    if (png && len) {
        GdkPixbufLoader *l = gdk_pixbuf_loader_new();
        if (gdk_pixbuf_loader_write(l, png, len, NULL) && gdk_pixbuf_loader_close(l, NULL)) {
            logo = gdk_pixbuf_loader_get_pixbuf(l);
            if (logo) { g_object_ref(logo); logo_rows(); }
        } else gdk_pixbuf_loader_close(l, NULL);
        g_object_unref(l);
    }
    win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win), t->title);
    gtk_window_set_type_hint(GTK_WINDOW(win), GDK_WINDOW_TYPE_HINT_SPLASHSCREEN);
    gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 600, 256);
    area = gtk_drawing_area_new();
    g_signal_connect(area, "expose-event", G_CALLBACK(expose), NULL);
    gtk_container_add(GTK_CONTAINER(win), area);
    snprintf(msg, sizeof msg, _("Iniciando…"));
    gtk_widget_show_all(win);
    shown_at = g_get_monotonic_time();
    /* let the window manager map it and the first frame be drawn */
    for (int i = 0; i < 20; i++) { pump(); g_usleep(5000); }
}

void splash_step(double f, const char *m) {
    if (!win) return;
    frac = f;
    snprintf(msg, sizeof msg, "%s", m);
    gtk_widget_queue_draw(area);
    pump();
}

void splash_close(void) {
    if (!win) return;
    splash_step(1.0, _("Listo."));
    /* stays long enough to be read, even when the loading is quick */
    while ((g_get_monotonic_time() - shown_at) < 1600000) { pump(); g_usleep(20000); }
    gtk_widget_destroy(win);
    win = NULL;
    if (logo) g_object_unref(logo);
    logo = NULL;
    pump();
}
