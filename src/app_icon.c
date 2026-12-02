/* app_icon.c — the window icon of the desktop apps of Sculptor Astro Soft (the same file in every app). */
#include <gtk/gtk.h>
#include "app_icon.h"
#include "app_icon_img.h"

void app_icon_init(void) {
    GList *list = NULL;
    for (size_t i = 0; i < G_N_ELEMENTS(app_icon_png); i++) {
        GdkPixbufLoader *l = gdk_pixbuf_loader_new();
        if (gdk_pixbuf_loader_write(l, app_icon_png[i].png, app_icon_png[i].len, NULL)
            && gdk_pixbuf_loader_close(l, NULL)) {
            GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(l);
            if (pb) list = g_list_append(list, g_object_ref(pb));
        } else gdk_pixbuf_loader_close(l, NULL);
        g_object_unref(l);
    }
    if (list) gtk_window_set_default_icon_list(list);
    g_list_free_full(list, g_object_unref);
}
