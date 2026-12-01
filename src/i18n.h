/* i18n.h — the languages of the desktop apps of Sculptor Astro Soft (the same file in every app).
 *
 * The text in the sources is Spanish and is marked with _( ) (or N_( ) where it sits in a static
 * table, and then _( ) where it is shown). English, French and Portuguese come from po/<lang>.po,
 * compiled to share/locale/<lang>/LC_MESSAGES/<app>.mo.
 *
 * The language is the system's when it is one of these four, English otherwise, unless the person
 * chose one in Preferences: that choice is shared by all the apps of the family and is kept in
 * $XDG_CONFIG_HOME/sculptor-astro-soft/idioma. Numbers are always written and read with a decimal
 * point (LC_NUMERIC stays "C"), whatever the language, so files and reports do not change. */
#ifndef I18N_H
#define I18N_H

#ifndef GETTEXT_PACKAGE
#error "GETTEXT_PACKAGE must name the app (the Makefile passes -DGETTEXT_PACKAGE)"
#endif
#include <glib/gi18n.h>
#include <gtk/gtk.h>

/* Before gtk_init: picks the language, binds the app's messages, keeps numbers in "C". */
void i18n_init(const char *localedir);

/* The choice in Preferences: "auto", "es", "en", "fr" or "pt". */
const char *i18n_pref(void);
/* The language in use now: "es", "en", "fr" or "pt". */
const char *i18n_lang(void);

/* For Preferences: a combo with the choices, the current one selected, and how to read it back.
 * i18n_combo_apply saves the choice; it returns TRUE when it changed (it shows after a restart). */
GtkWidget *i18n_combo_new(void);
gboolean i18n_combo_apply(GtkWidget *combo);

/* For apps without a Preferences dialog: a small dialog with the combo alone, and the notice
 * that the change shows when the apps are opened again. */
void i18n_dialog(GtkWindow *parent);
/* The notice alone, for a Preferences dialog that has the combo. */
void i18n_restart_notice(GtkWindow *parent);

#endif
