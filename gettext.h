/* gettext.h — marks for translation in core/ (no GTK here, the same file in every desktop app).
 * In the program GETTEXT_PACKAGE names the app and the messages come from its catalogue (see
 * src/i18n.h); built without it (the core tests) they are the Spanish of the sources. */
#ifndef CORE_GETTEXT_H
#define CORE_GETTEXT_H
#ifdef GETTEXT_PACKAGE
#include <libintl.h>
#define _(s) dgettext(GETTEXT_PACKAGE, s)
#else
#define _(s) (s)
#endif
#define N_(s) (s)
#endif
