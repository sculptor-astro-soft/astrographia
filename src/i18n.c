/* i18n.c — see i18n.h. The same file in every desktop app of Sculptor Astro Soft. */
#include "i18n.h"
#include <locale.h>
#include <string.h>
#include "../core/sas_compat.h"

static const char *const CODES[] = { "auto", "es", "en", "fr", "pt" };
/* each language by its own name, so it can be found whatever the language in use */
static const char *const NAMES[] = { NULL, "Español", "English", "Français", "Português" };
#define NCODES (sizeof CODES / sizeof CODES[0])

static char pref[8] = "auto", lang[8] = "es";

static char *pref_path(void) {
    return g_build_filename(g_get_user_config_dir(), "sculptor-astro-soft", "idioma", NULL);
}

static int code_index(const char *c) {
    for (size_t i = 0; i < NCODES; i++)
        if (!strcmp(CODES[i], c)) return (int)i;
    return -1;
}

static void read_pref(void) {
    char *p = pref_path(), *txt = NULL;
    if (g_file_get_contents(p, &txt, NULL, NULL)) {
        g_strstrip(txt);
        if (code_index(txt) >= 0) g_strlcpy(pref, txt, sizeof pref);
        g_free(txt);
    }
    g_free(p);
}

/* The system's language, when it is one of ours: from LANGUAGE, LC_ALL, LC_MESSAGES, LANG. */
static const char *system_lang(void) {
    const char *const *names = g_get_language_names();
    for (int i = 0; names[i]; i++) {
        const char *n = names[i];
        if (!strcmp(n, "C") || !strcmp(n, "POSIX")) break;
        for (size_t k = 1; k < NCODES; k++)
            if (!strncmp(n, CODES[k], 2) && (n[2] == 0 || n[2] == '_' || n[2] == '.' || n[2] == '@')) return CODES[k];
    }
    return "en";
}

/* gettext ignores LANGUAGE while the messages locale is "C": look for any real one. */
static void messages_locale(void) {
#ifdef _WIN32
    return;                       /* Windows no tiene locales «xx_YY.UTF-8»; libintl usa LANGUAGE igual */
#endif
    const char *cur = setlocale(LC_MESSAGES, NULL);
    if (cur && strcmp(cur, "C") && strcmp(cur, "POSIX")) return;
    static const char *const TRY[][5] = {
        { "es_UY.UTF-8", "es_ES.UTF-8", "es_AR.UTF-8", "es_MX.UTF-8", NULL },
        { "en_US.UTF-8", "en_GB.UTF-8", NULL },
        { "fr_FR.UTF-8", "fr_CA.UTF-8", NULL },
        { "pt_BR.UTF-8", "pt_PT.UTF-8", NULL },
    };
    for (size_t k = 0; k < 4; k++)
        if (!strcmp(CODES[k + 1], lang))
            for (int i = 0; TRY[k][i]; i++)
                if (setlocale(LC_MESSAGES, TRY[k][i])) return;
    static const char *const ANY[] = { "C.UTF-8", "en_US.UTF-8", "es_ES.UTF-8", "fr_FR.UTF-8", "pt_BR.UTF-8", NULL };
    for (int i = 0; ANY[i]; i++)
        if (setlocale(LC_MESSAGES, ANY[i])) return;
}

void i18n_init(const char *localedir) {
    setlocale(LC_ALL, "");
    setlocale(LC_NUMERIC, "C");
    read_pref();
    g_strlcpy(lang, strcmp(pref, "auto") ? pref : system_lang(), sizeof lang);
    g_setenv("LANGUAGE", lang, TRUE);
    messages_locale();
    gtk_disable_setlocale();      /* gtk_init would set LC_NUMERIC back to the system's */

    /* run from the build folder: the .mo files compiled next to the program */
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) exe = g_file_read_link("/proc/curproc/exe", NULL);
    char *dir = NULL;
    if (exe) {
        char *d = g_path_get_dirname(exe);
        char *mo = g_build_filename(d, "locale", "en", "LC_MESSAGES", GETTEXT_PACKAGE ".mo", NULL);
        if (g_file_test(mo, G_FILE_TEST_IS_REGULAR)) dir = g_build_filename(d, "locale", NULL);
        g_free(mo); g_free(d); g_free(exe);
    }
    char top[1024];                /* Windows: …\share\locale, junto a bin\ */
    if (!dir && sas_prog_dir(top, sizeof top)) dir = g_build_filename(top, "share", "locale", NULL);
    bindtextdomain(GETTEXT_PACKAGE, dir ? dir : localedir);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
    g_free(dir);
}

const char *i18n_pref(void) { return pref; }
const char *i18n_lang(void) { return lang; }

GtkWidget *i18n_combo_new(void) {
    GtkWidget *c = gtk_combo_box_new_text();
    for (size_t i = 0; i < NCODES; i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(c), NAMES[i] ? NAMES[i] : _("Automático (el del sistema)"));
    int k = code_index(pref);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), k < 0 ? 0 : k);
    gtk_widget_set_tooltip_text(c, _("El idioma de todas las aplicaciones de Sculptor Astro Soft. "
                                     "Se aplica al volver a abrirlas."));
    return c;
}

void i18n_restart_notice(GtkWindow *parent) {
    GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s",
        _("El idioma nuevo se verá al volver a abrir las aplicaciones de Sculptor Astro Soft."));
    gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
}

gboolean i18n_combo_apply(GtkWidget *combo) {
    int k = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
    if (k < 0 || !strcmp(CODES[k], pref)) return FALSE;
    char *p = pref_path(), *d = g_path_get_dirname(p);
    g_mkdir_with_parents(d, 0755);
    char *txt = g_strconcat(CODES[k], "\n", NULL);
    gboolean ok = g_file_set_contents(p, txt, -1, NULL);
    if (ok) g_strlcpy(pref, CODES[k], sizeof pref);
    g_free(txt); g_free(d); g_free(p);
    return ok;
}

void i18n_dialog(GtkWindow *parent) {
    GtkWidget *d = gtk_dialog_new_with_buttons(_("Idioma"), parent, GTK_DIALOG_MODAL,
        _("Cancelar"), GTK_RESPONSE_CANCEL, _("_Aceptar"), GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    GtkWidget *hb = gtk_hbox_new(FALSE, 8), *c = i18n_combo_new();
    gtk_container_set_border_width(GTK_CONTAINER(hb), 10);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Idioma:")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), c, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    gboolean changed = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK && i18n_combo_apply(c);
    gtk_widget_destroy(d);
    if (changed) i18n_restart_notice(parent);
}
