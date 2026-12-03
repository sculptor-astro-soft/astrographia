/* app_icon.h — the window icon of the desktop apps of Sculptor Astro Soft (the same file in every app).
 *
 * The icon is the drawing of the app's splash medallion without its ring, drawn by tools/app_icon.py at
 * several sizes and compiled into the program (app_icon_img.h), so the taskbar and the window list show
 * it even when the program runs from the build folder or nothing was installed. */
#ifndef APP_ICON_H
#define APP_ICON_H

/* After gtk_init and before the first window (the splash included): the default icon of every window. */
void app_icon_init(void);

#endif
