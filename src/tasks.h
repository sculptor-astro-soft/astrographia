/* Astrographia — work in the background: downloads (curl or wget) and long jobs in a thread, shown by a small
 * indicator at the right of the menu bar: what is going on, a thin bar, and a tick for a few seconds when it ends.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_TASKS_H
#define AG_TASKS_H

#include <gtk/gtk.h>

typedef struct Task Task;

/* ok = 1 when it worked; err says why not (or "cancelled"). Called in the main loop. */
typedef void (*TaskDone)(Task *t, int ok, const char *err, gpointer ud);
/* Runs in a thread: report with task_progress, look at task_cancelled; return 0 on success. */
typedef int (*TaskFn)(Task *t, gpointer ud, char *err, size_t errlen);

/* The indicator, to pack once at the right of the menu bar. */
GtkWidget *tasks_widget(void);

/* Downloads url to dest (to dest.part, renamed at the end). */
Task *task_download(const char *label, const char *url, const char *dest, TaskDone done, gpointer ud);
/* A job in a thread. */
Task *task_thread(const char *label, TaskFn fn, TaskDone done, gpointer ud);

void task_progress(Task *t, double frac, const char *detail);     /* from any thread; frac < 0 = unknown */
int  task_cancelled(Task *t);
int  tasks_busy(void);
void tasks_cancel_all(void);
/* the night colours follow the rest of the window */
void tasks_set_night(int night);

#endif
