/* Astrometria — work in the background. See tasks.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "tasks.h"
#include "i18n.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../core/sas_compat.h"

struct Task {
    char      label[64];
    char      detail[96];
    double    frac;
    int       cancel, finished, ok;
    char      err[256];
    TaskDone  done;
    gpointer  ud;
    /* download */
    GPid      pid;
    int       is_dl, tried_wget;
    char     *url, *dest, *part;
    GIOChannel *errch;
    guint     errwatch;
    GThread  *errthread;      /* Windows: lee el avance de curl… */
    int       errfd;          /* …de esta tubería */
    /* thread */
    TaskFn    fn;
    GThread  *th;
};

static GMutex mtx;
static GList *tasks;                 /* running */
static GtkWidget *box, *bar, *lab, *ev;
static guint tick_id, hide_id;
static int night;

/* ------------------------------------------------------------------ the indicator */

static void refresh(void) {
    if (!box) return;
    g_mutex_lock(&mtx);
    int n = g_list_length(tasks);
    if (n) {
        Task *t = tasks->data;
        char s[200];
        if (n > 1) g_snprintf(s, sizeof s, "%s (+%d)", t->label, n - 1); else g_snprintf(s, sizeof s, "%s", t->label);
        gtk_label_set_text(GTK_LABEL(lab), s);
        if (t->frac >= 0) gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), t->frac > 1 ? 1 : t->frac);
        else gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
        GString *tip = g_string_new(NULL);
        for (GList *l = tasks; l; l = l->next) {
            Task *u = l->data;
            if (u->frac >= 0) g_string_append_printf(tip, "%s: %.0f %%", u->label, u->frac * 100);
            else g_string_append_printf(tip, "%s", u->label);
            if (u->detail[0]) g_string_append_printf(tip, " — %s", u->detail);
            if (l->next) g_string_append_c(tip, '\n');
        }
        g_string_append(tip, _("\n(clic derecho para cancelar)"));
        gtk_widget_set_tooltip_text(ev, tip->str);
        g_string_free(tip, TRUE);
        gtk_widget_show(bar);
        gtk_widget_show(box);
    }
    g_mutex_unlock(&mtx);
}

static gboolean on_hide(gpointer d) {
    (void)d;
    hide_id = 0;
    if (!tasks && box) gtk_widget_hide(box);
    return FALSE;
}

static void show_result(const Task *t) {
    if (!box) return;
    char s[200];
    g_snprintf(s, sizeof s, t->ok ? "✓ %s" : "✗ %s", t->label);
    gtk_label_set_text(GTK_LABEL(lab), s);
    gtk_widget_hide(bar);
    gtk_widget_set_tooltip_text(ev, t->ok ? t->label : t->err);
    gtk_widget_show(box);
    if (hide_id) g_source_remove(hide_id);
    hide_id = g_timeout_add_seconds(t->ok ? 6 : 20, on_hide, NULL);
}

static gboolean on_tick(gpointer d) {
    (void)d;
    if (!tasks) { tick_id = 0; return FALSE; }
    refresh();
    return TRUE;
}

static void ensure_tick(void) {
    if (!tick_id) tick_id = g_timeout_add(250, on_tick, NULL);
    refresh();
}

static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer d) {
    (void)w; (void)d;
    if (e->button == 3 && tasks) {
        GtkWidget *q = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO, "%s",
                                              _("¿Cancelar lo que se está descargando o preparando?"));
        int r = gtk_dialog_run(GTK_DIALOG(q));
        gtk_widget_destroy(q);
        if (r == GTK_RESPONSE_YES) tasks_cancel_all();
        return TRUE;
    }
    if (e->button == 1 && !tasks && box) gtk_widget_hide(box);
    return FALSE;
}

GtkWidget *tasks_widget(void) {
    if (box) return ev;
    ev = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(ev), FALSE);
    box = gtk_hbox_new(FALSE, 4);
    bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(bar, 70, 10);
    gtk_progress_bar_set_pulse_step(GTK_PROGRESS_BAR(bar), 0.1);
    lab = gtk_label_new("");
    PangoFontDescription *fd = pango_font_description_from_string("Sans 8");
    gtk_widget_modify_font(lab, fd);
    pango_font_description_free(fd);
    GtkWidget *al = gtk_alignment_new(0.5, 0.5, 1, 0);
    gtk_container_add(GTK_CONTAINER(al), bar);
    gtk_box_pack_start(GTK_BOX(box), lab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), al, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(ev), box);
    gtk_container_set_border_width(GTK_CONTAINER(ev), 2);
    g_signal_connect(ev, "button-press-event", G_CALLBACK(on_press), NULL);
    gtk_widget_show_all(ev);
    gtk_widget_hide(box);
    gtk_widget_set_no_show_all(box, TRUE);
    tasks_set_night(night);
    return ev;
}

void tasks_set_night(int n) {
    night = n;
    if (!lab) return;
    if (n) { GdkColor r = { 0, 0xd000, 0x1000, 0x1000 }; gtk_widget_modify_fg(lab, GTK_STATE_NORMAL, &r); }
    else gtk_widget_modify_fg(lab, GTK_STATE_NORMAL, NULL);
}

/* ------------------------------------------------------------------ finishing */

static void finish(Task *t) {
    g_mutex_lock(&mtx);
    tasks = g_list_remove(tasks, t);
    g_mutex_unlock(&mtx);
    if (t->cancel && t->ok == 0 && !t->err[0]) g_snprintf(t->err, sizeof t->err, "%s", _("cancelado"));
    show_result(t);
    if (tasks) refresh();
    if (t->done) t->done(t, t->ok, t->err, t->ud);
    if (t->th) g_thread_join(t->th);
    g_free(t->url); g_free(t->dest); g_free(t->part);
    g_free(t);
}

void task_progress(Task *t, double frac, const char *detail) {
    g_mutex_lock(&mtx);
    t->frac = frac;
    if (detail) g_snprintf(t->detail, sizeof t->detail, "%s", detail);
    g_mutex_unlock(&mtx);
}

int task_cancelled(Task *t) { return t->cancel; }
int tasks_busy(void) { return tasks != NULL; }

void tasks_cancel_all(void) {
    g_mutex_lock(&mtx);
    for (GList *l = tasks; l; l = l->next) {
        Task *t = l->data;
        t->cancel = 1;
#ifdef _WIN32
        if (t->is_dl && t->pid) sas_terminate(t->pid);     /* en Windows GPid es el HANDLE del proceso */
#else
        if (t->is_dl && t->pid > 0) kill(t->pid, SIGTERM);
#endif
    }
    g_mutex_unlock(&mtx);
}

/* ------------------------------------------------------------------ downloads */

static int start_child(Task *t);

/* curl --progress-bar writes "###   45.3%" with carriage returns; wget writes "  45%" in its dots */
static void parse_progress(Task *t, const char *buf) {
    /* the last percentage in what came */
    double last = -1;
    for (const char *p = buf; (p = strchr(p, '%')); p++) {
        const char *q = p;
        while (q > buf && (q[-1] == '.' || q[-1] == ',' || (q[-1] >= '0' && q[-1] <= '9'))) q--;
        if (q < p) { char num[16]; size_t l = (size_t)(p - q) < 15 ? (size_t)(p - q) : 15; memcpy(num, q, l); num[l] = 0;
            for (char *k = num; *k; k++) if (*k == ',') *k = '.';
            last = atof(num); }
    }
    if (last >= 0) task_progress(t, last / 100.0, NULL);
}

static gboolean on_err(GIOChannel *ch, GIOCondition c, gpointer d) {
    Task *t = d;
    if (c & (G_IO_IN | G_IO_PRI)) {
        char buf[1024];
        gsize n = 0;
        GIOStatus st = g_io_channel_read_chars(ch, buf, sizeof buf - 1, &n, NULL);
        if (n > 0) { buf[n] = 0; parse_progress(t, buf); }
        if (st == G_IO_STATUS_EOF) { t->errwatch = 0; return FALSE; }
        return TRUE;
    }
    t->errwatch = 0;
    return FALSE;
}

#ifdef _WIN32
/* Windows: un hilo lee la salida de errores de curl hasta que se cierra (los canales de GLib sobre
 * tuberías no avisan bien en Windows) */
static gpointer err_reader(gpointer d) {
    Task *t = d;
    int fd = t->errfd;
    char buf[1024];
    int n;
    while ((n = _read(fd, buf, sizeof buf - 1)) > 0) { buf[n] = 0; parse_progress(t, buf); }
    _close(fd);
    return NULL;
}
#endif

static void on_child(GPid pid, gint status, gpointer d) {
    Task *t = d;
    g_spawn_close_pid(pid);
    t->pid = 0;
#ifdef _WIN32
    if (t->errthread) { g_thread_join(t->errthread); t->errthread = NULL; }
#endif
    if (t->errwatch) { g_source_remove(t->errwatch); t->errwatch = 0; }
    if (t->errch) { g_io_channel_unref(t->errch); t->errch = NULL; }
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (!t->cancel && code == 0) {
        if (rename(t->part, t->dest) == 0) t->ok = 1;
        else g_snprintf(t->err, sizeof t->err, "%s: %s", t->dest, g_strerror(errno));
    } else {
        unlink(t->part);
        if (!t->cancel && code == 127 && !t->tried_wget) { t->tried_wget = 1; if (start_child(t) == 0) return; }
        if (!t->cancel) g_snprintf(t->err, sizeof t->err, _("no se pudo descargar %s (código %d de %s)"), t->url, code, t->tried_wget ? "wget" : "curl");
    }
    finish(t);
}

static int start_child(Task *t) {
    char *curl[] = { "curl", "-f", "-L", "--progress-bar", "--connect-timeout", "30", "-o", t->part, t->url, NULL };
    char *wget[] = { "wget", "--progress=dot:mega", "-T", "60", "-O", t->part, t->url, NULL };
    gint errfd = -1;
#ifdef _WIN32
    /* sin ventana de consola, y el avance leído por un hilo; curl.exe va junto al programa */
    void *proc = NULL;
    int r = sas_spawn_hidden(t->tried_wget ? wget : curl, &proc, &errfd);
    if (r != 0) {
        if (!t->tried_wget) { t->tried_wget = 1; return start_child(t); }
        g_snprintf(t->err, sizeof t->err, _("no se encontró curl ni wget: %s"), "curl.exe");
        return -1;
    }
    t->pid = proc;
    t->errfd = errfd;                     /* el hilo lo lee y lo cierra */
    t->errthread = errfd >= 0 ? g_thread_new("curl", err_reader, t) : NULL;
    g_child_watch_add(t->pid, on_child, t);
    return 0;
#endif
    GError *e = NULL;
    if (!g_spawn_async_with_pipes(NULL, t->tried_wget ? wget : curl, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
                                  G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, &t->pid, NULL, NULL, &errfd, &e)) {
        if (!t->tried_wget) { t->tried_wget = 1; if (e) g_error_free(e); return start_child(t); }
        g_snprintf(t->err, sizeof t->err, _("no se encontró curl ni wget: %s"), e ? e->message : "");
        if (e) g_error_free(e);
        return -1;
    }
    t->errch = g_io_channel_unix_new(errfd);
    g_io_channel_set_encoding(t->errch, NULL, NULL);
    g_io_channel_set_flags(t->errch, G_IO_FLAG_NONBLOCK, NULL);
    g_io_channel_set_close_on_unref(t->errch, TRUE);
    t->errwatch = g_io_add_watch(t->errch, G_IO_IN | G_IO_PRI | G_IO_HUP | G_IO_ERR, on_err, t);
    g_child_watch_add(t->pid, on_child, t);
    return 0;
}

static Task *task_new(const char *label, TaskDone done, gpointer ud) {
    Task *t = g_new0(Task, 1);
    g_snprintf(t->label, sizeof t->label, "%s", label);
    t->frac = -1;
    t->done = done; t->ud = ud;
    g_mutex_lock(&mtx);
    tasks = g_list_append(tasks, t);
    g_mutex_unlock(&mtx);
    if (hide_id) { g_source_remove(hide_id); hide_id = 0; }
    return t;
}

static gboolean fail_later(gpointer d) { finish(d); return FALSE; }

Task *task_download(const char *label, const char *url, const char *dest, TaskDone done, gpointer ud) {
    Task *t = task_new(label, done, ud);
    t->is_dl = 1;
    t->url = g_strdup(url);
    t->dest = g_strdup(dest);
    t->part = g_strconcat(dest, ".part", NULL);
    char *dir = g_path_get_dirname(dest);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    if (start_child(t)) { g_idle_add(fail_later, t); return t; }
    ensure_tick();
    return t;
}

/* ------------------------------------------------------------------ threads */

static gboolean thread_done(gpointer d) { finish(d); return FALSE; }

static gpointer thread_main(gpointer d) {
    Task *t = d;
    char err[256] = "";
    int r = t->fn(t, t->ud, err, sizeof err);
    t->ok = r == 0 && !t->cancel;
    if (!t->ok) g_snprintf(t->err, sizeof t->err, "%s", err[0] ? err : _("cancelado"));
    g_idle_add(thread_done, t);
    return NULL;
}

Task *task_thread(const char *label, TaskFn fn, TaskDone done, gpointer ud) {
    Task *t = task_new(label, done, ud);
    t->fn = fn;
    t->th = g_thread_new("astrometria-task", thread_main, t);
    ensure_tick();
    return t;
}
