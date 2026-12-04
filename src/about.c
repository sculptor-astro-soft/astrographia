/* about.c — the «Acerca de» window of the desktop apps of Sculptor Astro Soft (the same file in every app). */
#include "about.h"
#include "i18n.h"
#include <string.h>

#define ABOUT_SITE      "https://sculptor-astro.net/"
#define ABOUT_PAYPAL    "https://www.paypal.com/ncp/payment/H5UYNH4LHFF68"
#define ABOUT_GITHUB    "https://github.com/sculptor-astro-soft/"
#define ABOUT_DEVELOPER "MSc. Santiago Roland Alvarez"

/* The programs of Sculptor Observatorium, in the order of the web site. */
static const struct { const char *id, *name; } SUITE[] = {
    { "uranographia", "Uranographia" }, { "astrographia", "Astrographia" }, { "heliographia", "Heliographia" },
    { "photometria", "Photometria" },   { "ephemerides", "Ephemerides" },   { "mechanica", "Mechanica" },
    { "selenographia", "Selenographia" }, { "planetographia", "Planetographia" }, { "telescopium", "Telescopium" },
};

/* The web site in Spanish for Spanish, in English for the rest. */
static const char *site(void) { return strcmp(i18n_lang(), "es") ? ABOUT_SITE "en/" : ABOUT_SITE; }

/* Opens a link in the browser: GIO first, xdg-open when GIO has no handler (a desktop without gvfs). */
static gboolean open_link(GtkLabel *l, const char *uri, gpointer d) {
    (void)d;
    GError *e = NULL;
    if (!gtk_show_uri(gtk_widget_get_screen(GTK_WIDGET(l)), uri, GDK_CURRENT_TIME, &e)) {
        g_clear_error(&e);
        char *argv[] = { (char *)"xdg-open", (char *)uri, NULL };
        g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    }
    return TRUE;
}

/* A label with Pango markup (links included), left aligned and wrapped to the window. */
static GtkWidget *text(const char *markup, int width) {
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), markup);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    if (width > 0) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_widget_set_size_request(l, width, -1); }
    g_signal_connect(l, "activate-link", G_CALLBACK(open_link), NULL);
    return l;
}

/* A small heading in the gold of the family. */
static GtkWidget *heading(const char *s) {
    char *m = g_markup_printf_escaped("<span weight=\"bold\" foreground=\"#B8902F\">%s</span>", s);
    GtkWidget *l = text(m, 0);
    g_free(m);
    return l;
}

/* The largest of the window icons (the medallion without its ring), up to 128 px. */
static GtkWidget *medallion(void) {
    GList *icons = gtk_window_get_default_icon_list();
    GdkPixbuf *best = NULL;
    for (GList *i = icons; i; i = i->next) {
        int w = gdk_pixbuf_get_width(i->data);
        if (w <= 128 && (!best || w > gdk_pixbuf_get_width(best))) best = i->data;
    }
    GtkWidget *img = best ? gtk_image_new_from_pixbuf(best) : gtk_image_new();
    g_list_free(icons);
    gtk_misc_set_alignment(GTK_MISC(img), 0.5, 0);
    return img;
}

void about_show(GtkWindow *parent, const AboutText *t, const char *extra, void (*on_extra)(gpointer), gpointer data) {
    const int W = 440;
    char *title = g_strdup_printf(_("Acerca de %s"), t->name);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL, NULL, NULL);
    g_free(title);
    if (extra) gtk_dialog_add_button(GTK_DIALOG(dlg), extra, 1);
    gtk_dialog_add_button(GTK_DIALOG(dlg), GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_CLOSE);
    gtk_window_set_resizable(GTK_WINDOW(dlg), FALSE);

    GtkWidget *top = gtk_hbox_new(FALSE, 18);
    gtk_container_set_border_width(GTK_CONTAINER(top), 14);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), top, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(top), medallion(), FALSE, FALSE, 0);
    GtkWidget *col = gtk_vbox_new(FALSE, 6);
    gtk_box_pack_start(GTK_BOX(top), col, TRUE, TRUE, 0);

    /* name, version and motto */
    char *v = g_strdup_printf(_("versión %s"), t->version);
    char *m = g_markup_printf_escaped("<span font=\"Marcellus SC, Serif 20\">Sculptor %s</span>\n"
                                      "<span size=\"small\">%s</span>\n<i>%s</i>", t->name, v, t->tagline);
    gtk_box_pack_start(GTK_BOX(col), text(m, W), FALSE, FALSE, 0);
    g_free(m); g_free(v);

    /* what it does and whom it owes */
    if (t->details && *t->details) {
        m = g_markup_escape_text(t->details, -1);
        GtkWidget *d = text(m, W);
        g_free(m);
        gtk_box_pack_start(GTK_BOX(col), d, FALSE, FALSE, 4);
    }

    /* the developer, the site, the code and the contribution */
    gtk_box_pack_start(GTK_BOX(col), heading(_("Desarrollo")), FALSE, FALSE, 4);
    m = g_markup_printf_escaped("%s\nSculptor Astro Soft · Uruguay\n"
                                "<a href=\"%s\">sculptor-astro.net</a>  ·  <a href=\"%s%s\">%s</a>",
                                ABOUT_DEVELOPER, site(), ABOUT_GITHUB, t->id, _("Código fuente"));
    gtk_box_pack_start(GTK_BOX(col), text(m, W), FALSE, FALSE, 0);
    g_free(m);

    gtk_box_pack_start(GTK_BOX(col), heading(_("Apoyá el desarrollo")), FALSE, FALSE, 4);
    m = g_markup_printf_escaped("%s\n<a href=\"%s\">%s</a>",
                                _("Es software libre (GPL v3 o posterior): gratis, y lo seguirá siendo. Si te resulta "
                                  "útil, podés apoyar su desarrollo con una contribución voluntaria."),
                                ABOUT_PAYPAL, _("Contribuir con PayPal"));
    gtk_box_pack_start(GTK_BOX(col), text(m, W), FALSE, FALSE, 0);
    g_free(m);

    /* the programs of the suite, each a link to its page; this one in bold */
    char *suite = g_markup_printf_escaped("<a href=\"%sescritorio/observatorium.html\">Sculptor Observatorium</a>", site());
    m = g_strdup_printf(_("Los programas de %s"), suite);
    g_free(suite);
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "<span weight=\"bold\" foreground=\"#B8902F\">%s</span>\n", m);
    g_free(m);
    for (size_t i = 0; i < G_N_ELEMENTS(SUITE); i++) {
        if (i) g_string_append(s, "  ·  ");
        if (!strcmp(SUITE[i].id, t->id)) g_string_append_printf(s, "<b>%s</b>", SUITE[i].name);
        else g_string_append_printf(s, "<a href=\"%sescritorio/%s.html\">%s</a>", site(), SUITE[i].id, SUITE[i].name);
    }
    GtkWidget *list = text(s->str, W);
    g_string_free(s, TRUE);
    gtk_box_pack_start(GTK_BOX(col), list, FALSE, FALSE, 4);

    gtk_widget_show_all(dlg);
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    if (r == 1 && on_extra) on_extra(data);
}
