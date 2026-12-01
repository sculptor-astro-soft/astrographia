/* Start-up window of the Sculptor Astro Soft desktop apps (the same file in all of them). */
#ifndef SAS_SPLASH_H
#define SAS_SPLASH_H

#include <gtk/gtk.h>
#include <stddef.h>

typedef struct {
    const char *title;     /* "Uranographia" */
    const char *tagline;   /* "Old-school star charts for observing" (shown in italics) */
    const char *about;     /* one or two lines of what the program does */
    const char *version;
} SplashText;

/* png: the app's medallion, 168 px, compiled in (splash_img.h); NULL for none. */
void splash_show(const unsigned char *png, size_t len, const SplashText *t);
/* How far the loading has gone (0 – 1) and what it is doing now. */
void splash_step(double frac, const char *msg);
void splash_close(void);

#endif
