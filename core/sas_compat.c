/*
 * sas_compat — ver sas_compat.h.  El mismo archivo en todas las apps de escritorio de Sculptor Astro Soft.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior.
 */
#define _GNU_SOURCE
#undef DATADIR          /* en Windows, DATADIR es también un tipo de objidl.h */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <shlobj.h>
#include <stdarg.h>
#include <zlib.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#endif
#include "sas_compat.h"

const char *sas_last_sep(const char *path)
{
    const char *s = strrchr(path, '/');
#ifdef _WIN32
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
#endif
    return s;
}

int sas_rmtree(const char *path)
{
    struct stat st;
    if (sas_stat(path, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            size_t n = strlen(path) + strlen(e->d_name) + 2;
            char *sub = malloc(n);
            if (!sub) break;
            snprintf(sub, n, "%s/%s", path, e->d_name);
            sas_rmtree(sub);
            free(sub);
        }
        if (d) closedir(d);
#ifdef _WIN32
        return remove(path);
#else
        return rmdir(path);
#endif
    }
    return remove(path);
}

#ifndef _WIN32

void sas_args_utf8(int *argc, char ***argv) { (void)argc; (void)argv; }
void sas_crash_handler(const char *app) { (void)app; }
void sas_attach_console(void) {}

char *sas_user_data_dir(char *out, size_t n)
{
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (xdg && xdg[0]) snprintf(out, n, "%s", xdg);
    else snprintf(out, n, "%s/.local/share", home && home[0] ? home : "/tmp");
    return out;
}

char *sas_user_cache_dir(char *out, size_t n)
{
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (xdg && xdg[0]) snprintf(out, n, "%s", xdg);
    else snprintf(out, n, "%s/.cache", home && home[0] ? home : "/tmp");
    return out;
}

char *sas_tmp_dir(char *out, size_t n)
{
    const char *t = getenv("TMPDIR");
    snprintf(out, n, "%s", t && t[0] ? t : "/tmp");
    return out;
}

int sas_prog_dir(char *out, size_t n) { (void)out; (void)n; return 0; }

int sas_stat(const char *path, struct stat *st) { return stat(path, st); }

int sas_add_font(const char *path) { (void)path; return 0; }

int sas_run(char *const argv[])
{
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
        execvp(argv[0], argv);
        _exit(127);
    }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

FILE *sas_gunzip_open(const char *path)
{
    /* el nombre va entre comillas simples: una comilla en él se cierra, se escapa y se reabre */
    size_t L = strlen(path) * 4 + 32;
    char *cmd = malloc(L);
    if (!cmd) return NULL;
    char *p = cmd + sprintf(cmd, "gzip -dc '");
    for (const char *s = path; *s; s++) { if (*s == '\'') { memcpy(p, "'\\''", 4); p += 4; } else *p++ = *s; }
    strcpy(p, "' 2>/dev/null");
    FILE *f = popen(cmd, "r");
    free(cmd);
    return f;
}

int sas_gunzip_close(FILE *f) { return pclose(f); }

#else /* _WIN32 */

/* UTF-8 → UTF-16, en memoria nueva (liberar con free). */
static wchar_t *wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) { errno = EINVAL; return NULL; }
    wchar_t *w = malloc((size_t)n * sizeof *w);
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    else errno = ENOMEM;
    return w;
}

/* Una ruta para Windows.  Las de /tmp/… (las pruebas de la familia las usan) van a la carpeta temporal. */
char *sas_tmp_dir(char *out, size_t n);
static wchar_t *wpath(const char *p)
{
    if (strncmp(p, "/tmp/", 5)) return wide(p);
    char t[700], full[1400];
    snprintf(full, sizeof full, "%s\\%s", sas_tmp_dir(t, sizeof t), p + 5);
    return wide(full);
}

static char *utf8(const wchar_t *w, char *out, size_t n)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL) && n) out[0] = 0;
    return out;
}

static void set_errno_win(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: errno = EEXIST; break;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: errno = EACCES; break;
    case ERROR_DISK_FULL: errno = ENOSPC; break;
    default: errno = EIO;
    }
}

char *sas_user_data_dir(char *out, size_t n)
{
    const char *xdg = getenv("XDG_DATA_HOME");      /* si está puesta (las pruebas la usan), manda */
    if (xdg && xdg[0]) { snprintf(out, n, "%s", xdg); return out; }
    wchar_t w[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, w) == S_OK) return utf8(w, out, n);
    const char *e = getenv("LOCALAPPDATA");
    snprintf(out, n, "%s", e && e[0] ? e : ".");
    return out;
}

char *sas_user_cache_dir(char *out, size_t n)
{
    const char *xdg = getenv("XDG_CACHE_HOME");
    if (xdg && xdg[0]) { snprintf(out, n, "%s", xdg); return out; }
    return sas_user_data_dir(out, n);
}

char *sas_tmp_dir(char *out, size_t n)
{
    wchar_t w[MAX_PATH + 1];
    DWORD k = GetTempPathW(MAX_PATH + 1, w);
    if (k == 0 || k > MAX_PATH) { snprintf(out, n, "."); return out; }
    if (k > 1 && (w[k - 1] == L'\\' || w[k - 1] == L'/')) w[k - 1] = 0;
    return utf8(w, out, n);
}

int sas_prog_dir(char *out, size_t n)
{
    wchar_t w[MAX_PATH];
    DWORD k = GetModuleFileNameW(NULL, w, MAX_PATH);
    if (k == 0 || k >= MAX_PATH) return 0;
    utf8(w, out, n);
    char *s = (char *)sas_last_sep(out);           /* …\bin\heliographia.exe → …\bin */
    if (s) *s = 0;
    s = (char *)sas_last_sep(out);
    if (s && !strcasecmp(s + 1, "bin")) *s = 0;    /* …\bin → … */
    return 1;
}

FILE *sas_fopen(const char *path, const char *mode)
{
    char m[16];                         /* siempre en binario: en modo texto Windows cambia los \n */
    snprintf(m, sizeof m - 1, "%s", mode);
    if (!strchr(m, 'b')) strcat(m, "b");
    mode = m;
    wchar_t *wp = wpath(path), *wm = wide(mode);
    FILE *f = wp && wm ? _wfopen(wp, wm) : NULL;
    free(wp); free(wm);
    return f;
}

int sas_open(const char *path, int flags, ...)
{
    int mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = va_arg(ap, int); va_end(ap); }
    wchar_t *w = wpath(path);
    if (!w) return -1;
    int fd = _wopen(w, flags | O_BINARY | O_NOINHERIT, mode ? (_S_IREAD | _S_IWRITE) : 0);
    free(w);
    return fd;
}

int sas_access(const char *path, int mode)
{
    wchar_t *w = wpath(path);
    if (!w) return -1;
    int r = _waccess(w, mode & ~1);     /* X_OK no existe en Windows */
    free(w);
    return r;
}

static int mkstemp_flags(char *tmpl, int extra)
{
    size_t len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX")) { errno = EINVAL; return -1; }
    static const char abc[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    unsigned v = (unsigned)GetTickCount() ^ ((unsigned)GetCurrentProcessId() << 16) ^ (unsigned)(size_t)tmpl;
    for (int tries = 0; tries < 100; tries++) {
        for (int i = 0; i < 6; i++) { v = v * 1103515245u + 12345u; tmpl[len - 6 + i] = abc[(v >> 16) % 36]; }
        int fd = sas_open(tmpl, O_RDWR | O_CREAT | O_EXCL | extra, 0600);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    return -1;
}

int sas_mkstemp(char *tmpl) { return mkstemp_flags(tmpl, 0); }

ssize_t sas_pread(int fd, void *buf, size_t n, off_t off)
{
    if (_lseeki64(fd, (long long)off, SEEK_SET) < 0) return -1;
    size_t got = 0;
    while (got < n) {
        int r = _read(fd, (char *)buf + got, (unsigned)(n - got > 0x40000000 ? 0x40000000 : n - got));
        if (r < 0) return -1;
        if (r == 0) break;
        got += (size_t)r;
    }
    return (ssize_t)got;
}

char *sas_realpath(const char *path, char *resolved)
{
    wchar_t *w = wpath(path), full[MAX_PATH];
    if (!w) return NULL;
    DWORD k = GetFullPathNameW(w, MAX_PATH, full, NULL);
    DWORD at = k && k < MAX_PATH ? GetFileAttributesW(full) : INVALID_FILE_ATTRIBUTES;
    free(w);
    if (at == INVALID_FILE_ATTRIBUTES) { errno = ENOENT; return NULL; }
    char tmp[MAX_PATH * 3];
    utf8(full, tmp, sizeof tmp);
    if (resolved) { strcpy(resolved, tmp); return resolved; }   /* POSIX: resolved tiene PATH_MAX */
    return _strdup(tmp);
}

int sas_setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && getenv(name)) return 0;
    return _putenv_s(name, value) == 0 ? 0 : -1;
}

struct tm *sas_gmtime_r(const time_t *t, struct tm *out)
{
    struct tm *r = gmtime(t);           /* msvcrt guarda el resultado por hilo */
    if (!r) return NULL;
    *out = *r;
    return out;
}

struct tm *sas_localtime_r(const time_t *t, struct tm *out)
{
    struct tm *r = localtime(t);
    if (!r) return NULL;
    *out = *r;
    return out;
}

/* Windows 7 no trae curl: va uno junto al programa (bin\curl.exe), y se prefiere ese al del PATH. */
static wchar_t *find_prog(const char *name)
{
    if (!sas_last_sep(name)) {
        char top[MAX_PATH * 3], p[MAX_PATH * 3 + 64];
        if (sas_prog_dir(top, sizeof top)) {
            snprintf(p, sizeof p, "%s\\bin\\%s%s", top, name, strchr(name, '.') ? "" : ".exe");
            wchar_t *w = wide(p);
            if (w && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) return w;
            free(w);
        }
        char e[600];
        snprintf(e, sizeof e, "%s%s", name, strchr(name, '.') ? "" : ".exe");
        wchar_t *we = wide(e), found[MAX_PATH];
        DWORD k = we ? SearchPathW(NULL, we, NULL, MAX_PATH, found, NULL) : 0;
        free(we);
        if (k > 0 && k < MAX_PATH) return _wcsdup(found);
        return NULL;
    }
    return wide(name);
}

/* una línea de comandos de Windows: cada argumento entre comillas, con las reglas de CommandLineToArgvW */
static void quote_arg(const wchar_t *a, wchar_t **buf, size_t *len, size_t *cap)
{
    size_t need = *len + wcslen(a) * 2 + 4;
    if (need > *cap) { *cap = need * 2; *buf = realloc(*buf, *cap * sizeof **buf); }
    wchar_t *o = *buf + *len;
    if (*len) *o++ = L' ';
    *o++ = L'"';
    for (const wchar_t *p = a; ; p++) {
        size_t bs = 0;
        while (*p == L'\\') { bs++; p++; }
        if (!*p) { for (size_t i = 0; i < bs * 2; i++) *o++ = L'\\'; break; }
        if (*p == L'"') { for (size_t i = 0; i < bs * 2 + 1; i++) *o++ = L'\\'; }
        else for (size_t i = 0; i < bs; i++) *o++ = L'\\';
        *o++ = *p;
    }
    *o++ = L'"';
    *o = 0;
    *len = (size_t)(o - *buf);
}

/* la línea de comandos de Windows para argv; NULL si falla */
static wchar_t *command_line(char *const argv[])
{
    wchar_t *cmd = NULL;
    size_t len = 0, cap = 0;
    for (int i = 0; argv[i]; i++) {
        wchar_t *w = wide(argv[i]);
        if (!w) { free(cmd); return NULL; }
        quote_arg(w, &cmd, &len, &cap);
        free(w);
    }
    return cmd;
}

int sas_spawn_hidden(char *const argv[], void **process, int *errfd)
{
    wchar_t *exe = find_prog(argv[0]);
    if (!exe) return 127;
    wchar_t *cmd = command_line(argv);
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, 0, NULL);
    if (!cmd || nul == INVALID_HANDLE_VALUE || !CreatePipe(&rd, &wr, &sa, 0)) {
        free(cmd); free(exe);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        return -1;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);      /* el hijo solo hereda la punta de escribir */
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul; si.hStdOutput = nul; si.hStdError = wr;
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(cmd); free(exe);
    CloseHandle(wr); CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return -1; }
    CloseHandle(pi.hThread);
    *process = pi.hProcess;
    *errfd = _open_osfhandle((intptr_t)rd, _O_RDONLY | _O_BINARY);
    return 0;
}

int sas_run(char *const argv[])
{
    wchar_t *exe = find_prog(argv[0]);
    if (!exe) return 127;
    wchar_t *cmd = NULL;
    size_t len = 0, cap = 0;
    for (int i = 0; argv[i]; i++) {
        wchar_t *w = wide(argv[i]);
        if (!w) { free(cmd); free(exe); return -1; }
        quote_arg(w, &cmd, &len, &cap);
        free(w);
    }
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(cmd); free(exe);
    if (!ok) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return (int)code;
}

FILE *sas_gunzip_open(const char *path)
{
    wchar_t *w = wpath(path);
    gzFile z = w ? gzopen_w(w, "rb") : NULL;
    free(w);
    if (!z) return NULL;
    char tmp[700], name[800];
    snprintf(name, sizeof name, "%s\\sasgzXXXXXX", sas_tmp_dir(tmp, sizeof tmp));
    int fd = mkstemp_flags(name, _O_TEMPORARY);     /* Windows lo borra al cerrarlo */
    FILE *f = fd >= 0 ? _fdopen(fd, "w+b") : NULL;
    if (!f) { if (fd >= 0) _close(fd); gzclose(z); return NULL; }
    char buf[65536];
    int n;
    while ((n = gzread(z, buf, sizeof buf)) > 0)
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) { n = -1; break; }
    gzclose(z);
    if (n < 0) { fclose(f); return NULL; }
    rewind(f);
    return f;
}

int sas_gunzip_close(FILE *f) { return fclose(f); }

static struct { FILE *f; char **buf; size_t *len; } memst[16];

FILE *sas_open_memstream(char **buf, size_t *len)
{
    char tmp[700], name[800];
    snprintf(name, sizeof name, "%s\\sasmsXXXXXX", sas_tmp_dir(tmp, sizeof tmp));
    int fd = mkstemp_flags(name, _O_TEMPORARY);
    FILE *f = fd >= 0 ? _fdopen(fd, "w+b") : NULL;
    if (!f) { if (fd >= 0) _close(fd); return NULL; }
    for (int i = 0; i < 16; i++)
        if (!memst[i].f) { memst[i].f = f; memst[i].buf = buf; memst[i].len = len; *buf = NULL; *len = 0; return f; }
    fclose(f);
    errno = EMFILE;
    return NULL;
}

#undef fclose
int sas_fclose(FILE *f)
{
    for (int i = 0; f && i < 16; i++)
        if (memst[i].f == f) {
            memst[i].f = NULL;
            fflush(f);
            long long n = _ftelli64(f);
            char *b = malloc(n > 0 ? (size_t)n + 1 : 1);
            if (b) {
                rewind(f);
                size_t got = n > 0 ? fread(b, 1, (size_t)n, f) : 0;
                b[got] = 0;
                *memst[i].len = got;
            }
            *memst[i].buf = b;
            return fclose(f);
        }
    return fclose(f);
}

int sas_terminate(void *process) { return TerminateProcess((HANDLE)process, 1) ? 0 : -1; }

int sas_mkdir(const char *path)
{
    wchar_t *w = wpath(path);
    if (!w) return -1;
    int r = CreateDirectoryW(w, NULL) ? 0 : (set_errno_win(), -1);
    free(w);
    return r;
}

int sas_stat(const char *path, struct stat *st)
{
    wchar_t *w = wpath(path);
    if (!w) return -1;
    WIN32_FILE_ATTRIBUTE_DATA a;
    BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, &a);
    free(w);
    if (!ok) { set_errno_win(); return -1; }
    memset(st, 0, sizeof *st);
    st->st_mode = (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? (S_IFDIR | 0755) : (S_IFREG | 0644);
    st->st_size = (off_t)(((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow);
    unsigned long long t = ((unsigned long long)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    st->st_mtime = (time_t)(t / 10000000ULL - 11644473600ULL);
    return 0;
}

int sas_rename(const char *from, const char *to)
{
    wchar_t *a = wpath(from), *b = wpath(to);
    int r = a && b && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) ? 0 : (set_errno_win(), -1);
    free(a); free(b);
    return r;
}

int sas_remove(const char *path)
{
    wchar_t *w = wpath(path);
    if (!w) return -1;
    DWORD at = GetFileAttributesW(w);
    BOOL ok = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(w) : DeleteFileW(w);
    free(w);
    if (!ok) { set_errno_win(); return -1; }
    return 0;
}

void sas_args_utf8(int *argc, char ***argv)
{
    int n = 0;
    wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!w) return;
    char **v = calloc((size_t)n + 1, sizeof *v);
    for (int i = 0; v && i < n; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL);
        v[i] = malloc(len > 0 ? (size_t)len : 1);
        if (v[i]) utf8(w[i], v[i], len > 0 ? (size_t)len : 1);
    }
    LocalFree(w);
    if (v) { *argc = n; *argv = v; }       /* queda hasta el final del programa */
}

static char crash_app[64];

/* «módulo+0x…» para una dirección */
static void where(void *addr, char *out, size_t n)
{
    HMODULE m = NULL;
    wchar_t w[MAX_PATH];
    char name[MAX_PATH * 3];
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)addr, &m) && GetModuleFileNameW(m, w, MAX_PATH)) {
        utf8(w, name, sizeof name);
        const char *b = sas_last_sep(name);
        snprintf(out, n, "%s+0x%lx", b ? b + 1 : name, (unsigned long)((char *)addr - (char *)m));
    } else snprintf(out, n, "%p", addr);
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *ep)
{
    char msg[4096], w[600];
    size_t k = 0;
    where(ep->ExceptionRecord->ExceptionAddress, w, sizeof w);
    k += (size_t)snprintf(msg + k, sizeof msg - k, "%s se cerró por un error (código 0x%08lx) en %s.\r\n",
                          crash_app, (unsigned long)ep->ExceptionRecord->ExceptionCode, w);
#ifdef _M_IX86
    k += (size_t)snprintf(msg + k, sizeof msg - k, "\r\nPila:\r\n");
    void **fp = (void **)ep->ContextRecord->Ebp;     /* el código se compila con -fno-omit-frame-pointer */
    for (int i = 0; i < 24 && fp && !IsBadReadPtr(fp, 2 * sizeof *fp) && k < sizeof msg - 200; i++) {
        where(fp[1], w, sizeof w);
        k += (size_t)snprintf(msg + k, sizeof msg - k, "  %s\r\n", w);
        if ((void **)fp[0] <= fp) break;
        fp = (void **)fp[0];
    }
#endif
    char dir[800], path[900];
    snprintf(path, sizeof path, "%s\\%s", sas_user_data_dir(dir, sizeof dir), crash_app);
    sas_mkdir(path);
    snprintf(path + strlen(path), sizeof path - strlen(path), "\\error.txt");
    FILE *f = sas_fopen(path, "wb");
    if (f) { fputs(msg, f); fclose(f); }
    snprintf(msg + k, sizeof msg - k, "\r\nQuedó guardado en %s.", path);
    wchar_t *wm = wide(msg);
    if (wm) MessageBoxW(NULL, wm, L"Sculptor Astro Soft", MB_OK | MB_ICONERROR);
    free(wm);
    return EXCEPTION_EXECUTE_HANDLER;
}

void sas_crash_handler(const char *app)
{
    snprintf(crash_app, sizeof crash_app, "%s", app);
    SetUnhandledExceptionFilter(on_crash);
}

void sas_attach_console(void)
{
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
    }
}

int sas_add_font(const char *path)
{
    wchar_t *w = wpath(path);
    int n = w ? AddFontResourceExW(w, FR_PRIVATE, 0) : 0;
    free(w);
    return n > 0;
}

int sas_fsync(int fd) { return _commit(fd); }

char *sas_strcasestr(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (!strncasecmp(hay, needle, n)) return (char *)hay;
    return n ? NULL : (char *)hay;
}

char *sas_mkdtemp(char *tmpl)
{
    size_t len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX")) { errno = EINVAL; return NULL; }
    static const char abc[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    unsigned v = (unsigned)GetTickCount() ^ ((unsigned)GetCurrentProcessId() << 16);
    for (int tries = 0; tries < 100; tries++) {
        for (int i = 0; i < 6; i++) { v = v * 1103515245u + 12345u; tmpl[len - 6 + i] = abc[(v >> 16) % 36]; }
        if (sas_mkdir(tmpl) == 0) return tmpl;
        if (errno != EEXIST) return NULL;
    }
    return NULL;
}

struct SasDir { HANDLE h; int first; WIN32_FIND_DATAW fd; struct sas_dirent e; };

SasDir *sas_opendir(const char *path)
{
    size_t n = strlen(path);
    char *pat = malloc(n + 3);
    if (!pat) return NULL;
    snprintf(pat, n + 3, "%s%s*", path, n && (path[n - 1] == '/' || path[n - 1] == '\\') ? "" : "\\");
    wchar_t *w = wpath(pat);
    free(pat);
    if (!w) return NULL;
    SasDir *d = calloc(1, sizeof *d);
    if (d) {
        d->h = FindFirstFileW(w, &d->fd);
        if (d->h == INVALID_HANDLE_VALUE) { set_errno_win(); free(d); d = NULL; }
        else d->first = 1;
    }
    free(w);
    return d;
}

struct sas_dirent *sas_readdir(SasDir *d)
{
    if (!d->first && !FindNextFileW(d->h, &d->fd)) return NULL;
    d->first = 0;
    utf8(d->fd.cFileName, d->e.d_name, sizeof d->e.d_name);
    return &d->e;
}

int sas_closedir(SasDir *d)
{
    if (!d) return -1;
    FindClose(d->h);
    free(d);
    return 0;
}

#endif /* _WIN32 */
