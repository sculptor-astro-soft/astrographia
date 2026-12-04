/* about.h — the «Acerca de» window of the desktop apps of Sculptor Astro Soft (the same file in every app).
 *
 * The same window in every program of the Sculptor Observatorium suite: the medallion, the name, the version and
 * the motto of the splash; what the program does and whom it owes; the developer; links to the web site, the
 * code and the voluntary contribution; and the other programs of the suite, each a link to its page. */
#ifndef ABOUT_H
#define ABOUT_H

#include <gtk/gtk.h>

typedef struct {
    const char *id;        /* the command and repo: "uranographia" */
    const char *name;      /* "Uranographia" (the window says «Sculptor Uranographia») */
    const char *version;
    const char *tagline;   /* the motto of the splash, in English */
    const char *details;   /* what it does and whom it owes, already translated; NULL for none */
} AboutText;

/* Shows the window and returns when it is closed.  extra (translated) adds a button before «Cerrar»; when the
 * window is closed with it, on_extra(data) is called.  extra NULL: only «Cerrar». */
void about_show(GtkWindow *parent, const AboutText *t, const char *extra, void (*on_extra)(gpointer), gpointer data);

#endif
