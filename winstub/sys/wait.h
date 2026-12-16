/* Windows: los programas devuelven el código de salida tal cual (GLib, sas_run). */
#ifndef SAS_WINSTUB_WAIT_H
#define SAS_WINSTUB_WAIT_H
#define WIFEXITED(s)   1
#define WEXITSTATUS(s) (s)
#define WIFSIGNALED(s) 0
#define WTERMSIG(s)    0
#endif
