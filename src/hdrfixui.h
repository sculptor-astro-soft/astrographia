/* The window of the header sanitization: what hdrfix proposes for every image of the series, grouped by keyword,
 * to tick or untick before writing. The same file in Astrographia and Photometria (GTK 2).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef HDRFIXUI_H
#define HDRFIXUI_H

#include <gtk/gtk.h>
#include "../core/hdrfix.h"

/* n images, names[i] and the proposals lists[i] (their .on is changed by the person). Returns TRUE to apply;
 * *backup = 1 if a copy of each file must be kept first. */
gboolean hdrfix_dialog(GtkWindow *parent, int n, char *const *names, HfList *lists, int *backup);

/* "3 palabras agregadas en 5 imágenes; 1 corregida" for the status line */
void hdrfix_summary(int n, const HfList *lists, char *out, size_t len);

/* Copies path to path.bak (if it does not exist yet). 0 on success. */
int  hdrfix_backup(const char *path, char *err, size_t errlen);

#endif
