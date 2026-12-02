/* sculptor_icons — barra de herramientas común a las apps de escritorio de
 * Sculptor Astro Soft (Uranographia, Photometria, Astrographia, Heliographia,
 * Selenographia). Mismo archivo en todas: si se cambia, cambiarlo en todas.
 *
 * Criterio de la familia:
 *   - íconos propios dibujados con Cairo en una grilla de 24×24;
 *   - se rasterizan a 16 (menús), 20 (barra) y 24 px;
 *   - la barra usa el tamaño registrado "sculptor-toolbar", de 20×20;
 *   - la barra muestra solo íconos, con el nombre y la tecla en el tooltip;
 *     en visión nocturna, solo texto (los íconos de color arruinan el rojo).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#ifndef SCULPTOR_ICONS_H
#define SCULPTOR_ICONS_H

#include <gtk/gtk.h>

typedef void (*SculptorIconDraw)(cairo_t *cr);   /* dibuja en 24×24 */

typedef struct {
    const char *stock_id;
    SculptorIconDraw draw;
} SculptorIcon;

/* El tamaño de ícono de la barra (20×20), registrado una sola vez. */
GtkIconSize sculptor_toolbar_icon_size(void);

/* Registra los íconos como stock ids (en 16, 20 y 24 px). */
void sculptor_icons_add(const SculptorIcon *icons, int n);

/* Aplica el criterio a una barra: 20 px, solo íconos (o solo texto de noche),
 * botones que no toman el foco del teclado. Llamarla también al cambiar la
 * visión nocturna. */
void sculptor_toolbar_apply(GtkWidget *toolbar, int night);

#endif
