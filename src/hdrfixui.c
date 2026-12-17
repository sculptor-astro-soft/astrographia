/* The window of the header sanitization. See hdrfixui.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "hdrfixui.h"
#include "i18n.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

enum { C_ON, C_INCONS, C_KEY, C_ACTION, C_VALUE, C_IMAGES, C_REASON, C_FRAME, C_ITEM, C_ACTIVE, C_N };

typedef struct {
    int n;
    HfList *lists;
    GtkTreeStore *store;
    GtkWidget *ok, *summary;
} Dlg;

static void count(const Dlg *d, int *on, int *total, int *notes, int *keys_on) {
    *on = *total = *notes = 0;
    if (keys_on) *keys_on = 0;
    for (int i = 0; i < d->n; i++)
        for (int j = 0; j < d->lists[i].n; j++) {
            const HfItem *it = &d->lists[i].it[j];
            if (it->kind == HF_NOTE) { (*notes)++; continue; }
            (*total)++;
            if (it->on) (*on)++;
        }
}

static void update_summary(Dlg *d) {
    int on, total, notes;
    count(d, &on, &total, &notes, NULL);
    char t[300];
    if (!total) g_snprintf(t, sizeof t, _("<b>Nada que agregar ni corregir</b> en %d imágenes."), d->n);
    else g_snprintf(t, sizeof t, _("<b>%d de %d cambios tildados</b> en %d imágenes; %d avisos para revisar a mano."), on, total, d->n, notes);
    gtk_label_set_markup(GTK_LABEL(d->summary), t);
    gtk_widget_set_sensitive(d->ok, on > 0);
}

/* the group row shows ticked, unticked or mixed */
static void refresh_parent(Dlg *d, GtkTreeIter *parent) {
    GtkTreeIter c;
    int non = 0, noff = 0;
    gboolean more = gtk_tree_model_iter_children(GTK_TREE_MODEL(d->store), &c, parent);
    while (more) {
        int fr, item;
        gtk_tree_model_get(GTK_TREE_MODEL(d->store), &c, C_FRAME, &fr, C_ITEM, &item, -1);
        if (d->lists[fr].it[item].on) non++; else noff++;
        more = gtk_tree_model_iter_next(GTK_TREE_MODEL(d->store), &c);
    }
    gtk_tree_store_set(d->store, parent, C_ON, non > 0, C_INCONS, non > 0 && noff > 0, -1);
}

static void on_toggle(GtkCellRendererToggle *cr, gchar *path, gpointer data) {
    (void)cr;
    Dlg *d = data;
    GtkTreeIter it;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(d->store), &it, path)) return;
    int fr, item;
    gboolean on, incons;
    gtk_tree_model_get(GTK_TREE_MODEL(d->store), &it, C_FRAME, &fr, C_ITEM, &item, C_ON, &on, C_INCONS, &incons, -1);
    if (fr < 0) {
        int want = incons ? 1 : !on;
        GtkTreeIter c;
        gboolean more = gtk_tree_model_iter_children(GTK_TREE_MODEL(d->store), &c, &it);
        while (more) {
            int f2, i2;
            gtk_tree_model_get(GTK_TREE_MODEL(d->store), &c, C_FRAME, &f2, C_ITEM, &i2, -1);
            d->lists[f2].it[i2].on = want;
            gtk_tree_store_set(d->store, &c, C_ON, want, -1);
            more = gtk_tree_model_iter_next(GTK_TREE_MODEL(d->store), &c);
        }
        refresh_parent(d, &it);
    } else {
        d->lists[fr].it[item].on = !d->lists[fr].it[item].on;
        gtk_tree_store_set(d->store, &it, C_ON, d->lists[fr].it[item].on, -1);
        GtkTreeIter p;
        if (gtk_tree_model_iter_parent(GTK_TREE_MODEL(d->store), &p, &it)) refresh_parent(d, &p);
    }
    update_summary(d);
}

static const char *action_text(const HfItem *it) {
    return it->kind == HF_ADD ? _("Agregar") : _("Corregir");
}

static GtkWidget *scrolled(GtkWidget *w) {
    GtkWidget *s = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(s), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(s), w);
    return s;
}

gboolean hdrfix_dialog(GtkWindow *parent, int n, char *const *names, HfList *lists, int *backup) {
    Dlg d = { n, lists, NULL, NULL, NULL };
    GtkWidget *dlg = gtk_dialog_new_with_buttons(_("Sanear las cabeceras FITS"), parent, GTK_DIALOG_MODAL,
                                                 GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    d.ok = gtk_dialog_add_button(GTK_DIALOG(dlg), _("_Escribir en las imágenes"), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 1180, 680);
    GtkWidget *box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    d.summary = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(d.summary), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), d.summary, FALSE, FALSE, 0);

    /* the changes: one row per keyword and action, the images inside */
    d.store = gtk_tree_store_new(C_N, G_TYPE_BOOLEAN, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT, G_TYPE_BOOLEAN);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < lists[i].n; j++) {
            HfItem *it = &lists[i].it[j];
            if (it->kind == HF_NOTE) continue;
            /* was this keyword and action already grouped? */
            int seen = 0;
            for (int i2 = 0; i2 <= i && !seen; i2++)
                for (int j2 = 0; j2 < (i2 == i ? j : lists[i2].n); j2++) {
                    const HfItem *o = &lists[i2].it[j2];
                    if (o->kind == it->kind && !strcmp(o->key, it->key)) { seen = 1; break; }
                }
            if (seen) continue;
            GtkTreeIter p;
            gtk_tree_store_append(d.store, &p, NULL);
            int cnt = 0, same = 1;
            const char *first = it->value, *last = it->value;
            for (int i2 = i; i2 < n; i2++)
                for (int j2 = 0; j2 < lists[i2].n; j2++) {
                    HfItem *o = &lists[i2].it[j2];
                    if (o->kind != it->kind || strcmp(o->key, it->key)) continue;
                    if (strcmp(o->value, first)) same = 0;
                    last = o->value;
                    cnt++;
                    GtkTreeIter c;
                    gtk_tree_store_append(d.store, &c, &p);
                    char act[120];
                    if (o->kind == HF_FIX && o->old[0]) g_snprintf(act, sizeof act, _("era «%s»"), o->old);
                    else act[0] = 0;
                    gtk_tree_store_set(d.store, &c, C_ON, (gboolean)o->on, C_INCONS, FALSE, C_KEY, names[i2], C_ACTION, act,
                                       C_VALUE, o->value, C_IMAGES, "", C_REASON, strcmp(o->reason, it->reason) ? o->reason : "", C_FRAME, i2, C_ITEM, j2, C_ACTIVE, TRUE, -1);
                }
            char val[160], imgs[40];
            if (same) g_snprintf(val, sizeof val, "%s", first);
            else g_snprintf(val, sizeof val, "%s … %s", first, last);
            g_snprintf(imgs, sizeof imgs, "%d / %d", cnt, n);
            gtk_tree_store_set(d.store, &p, C_ON, TRUE, C_INCONS, FALSE, C_KEY, it->key, C_ACTION, action_text(it),
                               C_VALUE, val, C_IMAGES, imgs, C_REASON, it->reason, C_FRAME, -1, C_ITEM, -1, C_ACTIVE, TRUE, -1);
            refresh_parent(&d, &p);
        }
    GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(d.store));
    GtkCellRenderer *tog = gtk_cell_renderer_toggle_new();
    g_signal_connect(tog, "toggled", G_CALLBACK(on_toggle), &d);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("", tog, "active", C_ON, "inconsistent", C_INCONS, NULL));
    static const char *const heads[] = { N_("Palabra / imagen"), N_("Acción"), N_("Valor"), N_("Imágenes"), N_("Por qué") };
    static const int cols[] = { C_KEY, C_ACTION, C_VALUE, C_IMAGES, C_REASON };
    for (int k = 0; k < 5; k++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (cols[k] == C_VALUE) g_object_set(r, "family", "Monospace", NULL);
        if (cols[k] == C_REASON) g_object_set(r, "wrap-mode", PANGO_WRAP_WORD, "wrap-width", 360, NULL);
        GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes(_(heads[k]), r, "text", cols[k], NULL);
        gtk_tree_view_column_set_resizable(col, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    }
    GtkWidget *pan = gtk_vpaned_new();
    GtkWidget *f1 = gtk_frame_new(_("Cambios propuestos (abrí cada uno para ver las imágenes)"));
    gtk_container_add(GTK_CONTAINER(f1), scrolled(tv));
    gtk_paned_pack1(GTK_PANED(pan), f1, TRUE, FALSE);

    /* the notes: what cannot be fixed alone */
    GtkListStore *ns = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < lists[i].n; j++) {
            const HfItem *it = &lists[i].it[j];
            if (it->kind != HF_NOTE) continue;
            /* the same text in several images goes once */
            int seen = 0;
            for (int i2 = 0; i2 <= i && !seen; i2++)
                for (int j2 = 0; j2 < (i2 == i ? j : lists[i2].n); j2++)
                    if (lists[i2].it[j2].kind == HF_NOTE && !strcmp(lists[i2].it[j2].reason, it->reason)) { seen = 1; break; }
            if (seen) continue;
            int cnt = 0;
            for (int i2 = i; i2 < n; i2++)
                for (int j2 = 0; j2 < lists[i2].n; j2++)
                    if (lists[i2].it[j2].kind == HF_NOTE && !strcmp(lists[i2].it[j2].reason, it->reason)) { cnt++; break; }
            char where[300];
            if (cnt == 1) g_snprintf(where, sizeof where, "%s", names[i]);
            else if (cnt == n) g_snprintf(where, sizeof where, _("todas"));
            else g_snprintf(where, sizeof where, _("%d imágenes"), cnt);
            GtkTreeIter t;
            gtk_list_store_append(ns, &t);
            gtk_list_store_set(ns, &t, 0, it->key, 1, where, 2, it->reason, -1);
        }
    GtkWidget *nv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(ns));
    static const char *const nh[] = { N_("Palabra"), N_("Imágenes"), N_("Aviso") };
    for (int k = 0; k < 3; k++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        if (k == 2) g_object_set(r, "wrap-mode", PANGO_WRAP_WORD, "wrap-width", 600, NULL);
        gtk_tree_view_append_column(GTK_TREE_VIEW(nv), gtk_tree_view_column_new_with_attributes(_(nh[k]), r, "text", k, NULL));
    }
    GtkWidget *f2 = gtk_frame_new(_("Avisos (no se arreglan solos)"));
    gtk_container_add(GTK_CONTAINER(f2), scrolled(nv));
    gtk_paned_pack2(GTK_PANED(pan), f2, TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(pan), 360);
    gtk_box_pack_start(GTK_BOX(box), pan, TRUE, TRUE, 0);

    GtkWidget *note = gtk_label_new(_("Solo se reescribe la cabecera: los píxeles quedan intactos, byte por byte. Cada palabra que entra "
                                      "lleva al final del comentario el nombre del programa y una línea HISTORY que dice de dónde salió, "
                                      "con la fecha; las corregidas dicen también qué valor tenían."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 900, -1);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), note, FALSE, FALSE, 0);
    GtkWidget *bk = gtk_check_button_new_with_mnemonic(_("Guardar antes una _copia de cada archivo (.bak)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(bk), *backup);
    gtk_box_pack_start(GTK_BOX(box), bk, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(dlg)->vbox), box, TRUE, TRUE, 0);
    update_summary(&d);
    gtk_widget_show_all(dlg);
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    *backup = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(bk));
    gtk_widget_destroy(dlg);
    g_object_unref(d.store);
    g_object_unref(ns);
    return r == GTK_RESPONSE_OK;
}

void hdrfix_summary(int n, const HfList *lists, char *out, size_t len) {
    int add = 0, fix = 0, imgs = 0;
    for (int i = 0; i < n; i++) {
        int any = 0;
        for (int j = 0; j < lists[i].n; j++) {
            const HfItem *it = &lists[i].it[j];
            if (it->kind == HF_NOTE) continue;     /* los avisos no se escriben: no cuentan */
            if (it->on) { if (it->kind == HF_ADD) add++; else fix++; any = 1; }
        }
        imgs += any;
    }
    g_snprintf(out, len, _("%d palabras agregadas y %d corregidas en %d imágenes"), add, fix, imgs);
}

int hdrfix_backup(const char *path, char *err, size_t errlen) {
    char *bak = g_strconcat(path, ".bak", NULL);
    int rc = 0;
    if (!g_file_test(bak, G_FILE_TEST_EXISTS)) {
        gchar *buf = NULL; gsize len = 0;
        GError *e = NULL;
        if (!g_file_get_contents(path, &buf, &len, &e) || !g_file_set_contents(bak, buf, (gssize)len, &e)) {
            g_snprintf(err, errlen, "%s", e ? e->message : path);
            if (e) g_error_free(e);
            rc = -1;
        }
        g_free(buf);
    }
    g_free(bak);
    return rc;
}
