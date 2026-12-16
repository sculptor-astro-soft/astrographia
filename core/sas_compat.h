/*
 * sas_compat — lo que cambia entre Linux (o BSD) y Windows, en un solo lugar.  El mismo archivo en todas las
 * apps de escritorio de Sculptor Astro Soft; no usa GLib, así que sirve también al núcleo y a sus pruebas.
 *
 * En Linux y BSD no cambia nada: los nombres de POSIX siguen siendo los de siempre.
 *
 * En Windows, el código escribe las rutas en UTF-8, igual que en Linux, y este archivo hace que las funciones
 * de POSIX las entiendan: fopen, open, mkdir, stat, rename, remove, unlink, access y opendir/readdir pasan por
 * las versiones «anchas» de Windows (_wfopen, CreateDirectoryW…), así que los nombres con tildes y eñes
 * andan.  fopen y open abren siempre en binario (Windows, si no, cambia los fines de línea).  rename
 * reemplaza el destino si existe, como en POSIX.
 *
 * `make windows` lo incluye en todos los archivos con -include, así el código común no necesita cambios;
 * también se puede incluir a mano (en Windows, después de los encabezados del sistema).  Para los
 * encabezados que Windows no tiene (sys/mman.h, sys/wait.h) están los de core/winstub/.
 *
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 */
#ifndef SAS_COMPAT_H
#define SAS_COMPAT_H

#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>

/* La carpeta de datos del usuario, sin la app: $XDG_DATA_HOME o ~/.local/share; en Windows,
 * %LOCALAPPDATA% (la misma que usa GLib).  Devuelve out. */
char *sas_user_data_dir(char *out, size_t n);

/* La carpeta de caché del usuario, sin la app: $XDG_CACHE_HOME o ~/.cache; en Windows, %LOCALAPPDATA%
 * (la de GLib en Windows es la caché de Internet Explorer). */
char *sas_user_cache_dir(char *out, size_t n);

/* La carpeta temporal: $TMPDIR o /tmp; en Windows, %TEMP%. */
char *sas_tmp_dir(char *out, size_t n);

/* ¿Es c un separador de carpetas?  '/', y en Windows también '\\'. */
#ifdef _WIN32
#define SAS_IS_SEP(c) ((c) == '/' || (c) == '\\')
#else
#define SAS_IS_SEP(c) ((c) == '/')
#endif

/* El último separador de carpetas de una ruta ('/', y en Windows también '\\'), o NULL. */
const char *sas_last_sep(const char *path);

/* En Windows, la carpeta de arriba de bin\ (donde están share\ y lib\); en Linux, 0 (usar DATADIR). */
int sas_prog_dir(char *out, size_t n);

/* Borra una carpeta con todo lo que tiene (como rm -rf).  0 si anduvo. */
int sas_rmtree(const char *path);

/* Corre un programa y espera que termine, sin mostrar lo que escribe; argv[0] se busca en el PATH (en
 * Windows, primero junto al programa: ahí va curl.exe).  Devuelve el código de salida, o -1 si no se pudo
 * correr (127 si no se encontró, como la shell). */
int sas_run(char *const argv[]);

/* Abre para leer un archivo comprimido con gzip, ya descomprimido (en Linux con «gzip -dc»; en Windows
 * con zlib, a un temporal que se borra al cerrarlo).  Se cierra con sas_gunzip_close. */
FILE *sas_gunzip_open(const char *path);
int sas_gunzip_close(FILE *f);

/* Windows: argv en UTF-8 (el de main viene en la página de códigos ANSI y pierde las eñes).
 * En Linux no hace nada. */
void sas_args_utf8(int *argc, char ***argv);

/* Windows: un programa con ventanas no tiene consola; si se lo llama desde una (modo de línea de
 * comandos), escribe en ella.  En Linux no hace nada. */
void sas_attach_console(void);

/* Windows: si el programa se cae, muestra un aviso con dónde fue (módulo y desplazamiento, y la pila) y lo
 * deja en %LOCALAPPDATA%\\<app>\\error.txt, para poder mandarlo.  En Linux no hace nada. */
void sas_crash_handler(const char *app);

/* Registra una fuente TTF solo para este proceso (Windows; en Linux lo hace fontconfig).  1 si anduvo. */
int sas_add_font(const char *path);

/* stat() con la ruta en UTF-8 (en Windows llena st_mode, st_size y st_mtime). */
int sas_stat(const char *path, struct stat *st);

#ifdef _WIN32

/* primero todo lo del sistema que declara los nombres que se redefinen abajo */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <direct.h>
#include <dirent.h>
#include <process.h>
#include <time.h>
#include <unistd.h>

FILE *sas_fopen(const char *path, const char *mode);
int sas_open(const char *path, int flags, ...);
int sas_mkdir(const char *path);
int sas_rename(const char *from, const char *to);
int sas_remove(const char *path);
int sas_access(const char *path, int mode);
int sas_fsync(int fd);
char *sas_strcasestr(const char *hay, const char *needle);
char *sas_mkdtemp(char *tmpl);
int sas_mkstemp(char *tmpl);
ssize_t sas_pread(int fd, void *buf, size_t n, off_t off);
char *sas_realpath(const char *path, char *resolved);
int sas_setenv(const char *name, const char *value, int overwrite);
struct tm *sas_gmtime_r(const time_t *t, struct tm *out);
struct tm *sas_localtime_r(const time_t *t, struct tm *out);

/* Lanza un programa de consola sin abrirle una ventana (g_spawn_* de GLib 2.56 se la abre), con la
 * salida de errores en *errfd (para leer el avance) y la entrada y la salida a NUL.  *process es el
 * HANDLE (sirve como GPid para g_child_watch_add).  0 si anduvo; 127 si no se encontró el programa. */
int sas_spawn_hidden(char *const argv[], void **process, int *errfd);

/* Termina un proceso lanzado con g_spawn_* (en Windows, GPid es el HANDLE del proceso). */
int sas_terminate(void *process);

/* open_memstream: lo escrito queda en un temporal, y fclose lo pasa a *buf y *len, como en POSIX
 * (no se actualiza con fflush: el código de la familia lo usa solo después de fclose). */
FILE *sas_open_memstream(char **buf, size_t *len);
int sas_fclose(FILE *f);

struct sas_dirent { char d_name[780]; };
typedef struct SasDir SasDir;
SasDir *sas_opendir(const char *path);
struct sas_dirent *sas_readdir(SasDir *d);
int sas_closedir(SasDir *d);

#define fopen(p, m)     sas_fopen(p, m)
#define fclose(f)       sas_fclose(f)
#define open_memstream(b, l) sas_open_memstream(b, l)
#define open(...)       sas_open(__VA_ARGS__)
#define mkdir(p, mode)  sas_mkdir(p)
#define rename(a, b)    sas_rename(a, b)
#define remove(p)       sas_remove(p)
#define unlink(p)       sas_remove(p)
#define access(p, m)    sas_access(p, m)
#define fsync(fd)       sas_fsync(fd)
static inline int sas_fchmod(int fd, int m) { (void)fd; (void)m; return 0; }   /* Windows no tiene permisos */
#define fchmod(fd, m)   sas_fchmod(fd, m)
#define strcasestr(h, n) sas_strcasestr(h, n)
#define mkdtemp(t)      sas_mkdtemp(t)
#define mkstemp(t)      sas_mkstemp(t)
#define pread(fd, b, n, o) sas_pread(fd, b, n, o)
#define realpath(p, r)  sas_realpath(p, r)
#define setenv(n, v, o) sas_setenv(n, v, o)
#undef gmtime_r
#undef localtime_r
#define gmtime_r(t, o)    sas_gmtime_r(t, o)
#define localtime_r(t, o) sas_localtime_r(t, o)
#define DIR             SasDir
#define dirent          sas_dirent
#define opendir(p)      sas_opendir(p)
#define readdir(d)      sas_readdir(d)
#define closedir(d)     sas_closedir(d)
/* Con _FILE_OFFSET_BITS=64, MinGW escribe stat() como _stati64() (y struct stat como struct _stati64, que
 * no se toca porque no lleva paréntesis). */
#if defined(_FILE_OFFSET_BITS) && _FILE_OFFSET_BITS == 64
#define _stati64(p, st) sas_stat(p, st)
#endif

#endif /* _WIN32 */

#endif
