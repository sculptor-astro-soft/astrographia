/* sculptor_icons — barra de herramientas común a las apps de escritorio de
 * Sculptor Astro Soft. Ver sculptor_icons.h. Mismo archivo en todas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "sculptor_icons.h"

GtkIconSize sculptor_toolbar_icon_size(void)
{
    GtkIconSize s = gtk_icon_size_from_name("sculptor-toolbar");
    if (s == GTK_ICON_SIZE_INVALID) s = gtk_icon_size_register("sculptor-toolbar", 20, 20);
    return s;
}

static GdkPixbuf *render(SculptorIconDraw draw, int sz)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sz, sz);
    cairo_t *cr = cairo_create(s);
    cairo_scale(cr, sz / 24.0, sz / 24.0);
    draw(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    /* ARGB32 premultiplicado (palabras de 32 bits nativas) → RGBA de GdkPixbuf. */
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, sz, sz);
    const unsigned char *src = cairo_image_surface_get_data(s);
    unsigned char *dst = gdk_pixbuf_get_pixels(pb);
    int ss = cairo_image_surface_get_stride(s), ds = gdk_pixbuf_get_rowstride(pb);
    for (int y = 0; y < sz; y++)
        for (int x = 0; x < sz; x++) {
            guint32 v = *(const guint32 *)(src + y * ss + x * 4);
            unsigned a = v >> 24, r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255;
            unsigned char *o = dst + y * ds + x * 4;
            o[0] = (unsigned char)(a ? r * 255 / a : 0);
            o[1] = (unsigned char)(a ? g * 255 / a : 0);
            o[2] = (unsigned char)(a ? b * 255 / a : 0);
            o[3] = (unsigned char)a;
        }
    cairo_surface_destroy(s);
    return pb;
}

void sculptor_icons_add(const SculptorIcon *icons, int n)
{
    GtkIconSize tb = sculptor_toolbar_icon_size();
    GtkIconFactory *fac = gtk_icon_factory_new();
    for (int i = 0; i < n; i++) {
        GtkIconSet *set = gtk_icon_set_new();
        static const int sizes[] = { 16, 20, 24 };
        for (int k = 0; k < 3; k++) {
            GdkPixbuf *pb = render(icons[i].draw, sizes[k]);
            GtkIconSource *src = gtk_icon_source_new();
            gtk_icon_source_set_pixbuf(src, pb);
            gtk_icon_source_set_size(src, k == 0 ? GTK_ICON_SIZE_MENU : k == 1 ? tb : GTK_ICON_SIZE_LARGE_TOOLBAR);
            gtk_icon_source_set_size_wildcarded(src, k == 2);
            gtk_icon_set_add_source(set, src);
            gtk_icon_source_free(src);
            g_object_unref(pb);
        }
        gtk_icon_factory_add(fac, icons[i].stock_id, set);
        gtk_icon_set_unref(set);
    }
    gtk_icon_factory_add_default(fac);
    g_object_unref(fac);
}

void sculptor_toolbar_apply(GtkWidget *toolbar, int night)
{
    if (!toolbar || !GTK_IS_TOOLBAR(toolbar)) return;
    GtkToolbar *t = GTK_TOOLBAR(toolbar);
    gtk_toolbar_set_icon_size(t, sculptor_toolbar_icon_size());
    gtk_toolbar_set_style(t, night ? GTK_TOOLBAR_TEXT : GTK_TOOLBAR_ICONS);
    int n = gtk_toolbar_get_n_items(t);
    for (int i = 0; i < n; i++) {
        GtkWidget *ch = gtk_bin_get_child(GTK_BIN(gtk_toolbar_get_nth_item(t, i)));
        if (ch && GTK_IS_BUTTON(ch)) gtk_widget_set_can_focus(ch, FALSE);
    }
}
