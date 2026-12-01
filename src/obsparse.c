/* Astrographia — reading astrometric reports. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "obsparse.h"
#include "../core/timeconv.h"
#include "i18n.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int b62(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 36;
    return -1;
}

static void strip(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s);
    while (l && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\n' || s[l - 1] == '\r')) s[--l] = 0;
}

/* packed provisional designation of 7 characters ("K10A12B") -> "2010 AB12"; comets keep a trailing fragment */
static int unpack_prov(const char *p, char *out, size_t len, int comet) {
    int c0 = b62(p[0]);
    if (c0 < 18 || c0 > 21 || !isdigit((unsigned char)p[1]) || !isdigit((unsigned char)p[2]) || !isupper((unsigned char)p[3])) return -1;
    int year = (c0 + 0) * 100 + (p[1] - '0') * 10 + (p[2] - '0');     /* I=18, J=19, K=20 */
    int cyc = b62(p[4]) * 10 + (p[5] - '0');
    if (b62(p[4]) < 0 || !isdigit((unsigned char)p[5])) return -1;
    char num[8] = "";
    if (comet) {
        if (cyc) snprintf(num, sizeof num, "%d", cyc);
        char frag = p[6];
        if (islower((unsigned char)frag)) snprintf(out, len, "%d %c%s-%c", year, p[3], num, toupper((unsigned char)frag));
        else if (isupper((unsigned char)frag)) snprintf(out, len, "%d %c%c%s", year, p[3], frag, num);   /* an A/ object with two letters */
        else snprintf(out, len, "%d %c%s", year, p[3], num);
    } else {
        if (cyc) snprintf(num, sizeof num, "%d", cyc);
        snprintf(out, len, "%d %c%c%s", year, p[3], p[6], num);
    }
    return 0;
}

void mpc_unpack(const char *c, char *out, size_t len) {
    char a[6], b[8];
    memcpy(a, c, 5); a[5] = 0;
    memcpy(b, c + 5, 7); b[7] = 0;
    char as[6], bs[8];
    strcpy(as, a); strcpy(bs, b); strip(as); strip(bs);
    /* periodic comet number: "0001P" */
    if (strlen(as) == 5 && isdigit((unsigned char)as[0]) && isdigit((unsigned char)as[3]) && strchr("PCDXI", as[4])) {
        snprintf(out, len, "%d%c", atoi(as), as[4]);
        return;
    }
    /* numbered minor planet */
    if (strlen(as) == 5) {
        if (as[0] == '~') {
            long k = 0;
            for (int i = 1; i < 5; i++) k = k * 62 + b62(as[i]);
            snprintf(out, len, "%ld", k + 620000);
            return;
        }
        int d0 = b62(as[0]), ok = d0 >= 0;
        for (int i = 1; i < 5; i++) if (!isdigit((unsigned char)as[i])) ok = 0;
        if (ok) { snprintf(out, len, "%ld", (long)d0 * 10000 + atol(as + 1)); return; }
    }
    /* comet with a provisional designation: col 5 is the type */
    if (strlen(b) == 7 && (c[4] == 'C' || c[4] == 'P' || c[4] == 'D' || c[4] == 'X' || c[4] == 'A' || c[4] == 'I')) {
        char d[24];
        if (!unpack_prov(b, d, sizeof d, 1)) { snprintf(out, len, "%c/%s", c[4], d); return; }
    }
    /* provisional minor planet */
    if (strlen(bs) == 7) {
        /* survey: PLS2040 -> 2040 P-L, T1S3138 -> 3138 T-1 */
        if (!strncmp(bs, "PLS", 3)) { snprintf(out, len, "%s P-L", bs + 3); return; }
        if (bs[0] == 'T' && bs[2] == 'S' && isdigit((unsigned char)bs[1])) { snprintf(out, len, "%s T-%c", bs + 3, bs[1]); return; }
        char d[24];
        if (!unpack_prov(bs, d, sizeof d, 0)) { snprintf(out, len, "%s", d); return; }
    }
    /* anything else: temporary designation of the observer */
    char all[13]; memcpy(all, c, 12); all[12] = 0; strip(all);
    snprintf(out, len, "%s", all);
}

static Obs *grow(Obs **o, int *n, int *cap) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 256;
        Obs *no = realloc(*o, (size_t)nc * sizeof(Obs));
        if (!no) return NULL;
        *o = no; *cap = nc;
    }
    Obs *x = &(*o)[(*n)++];
    memset(x, 0, sizeof *x);
    x->use = 1; x->mag = NAN; x->band = ' ';
    return x;
}

static double hms(const char *s, int *ok) {
    double h = 0, m = 0, x = 0;
    int k = sscanf(s, "%lf %lf %lf", &h, &m, &x);
    *ok = k >= 2;
    return h + m / 60 + x / 3600;
}

/* decimal places of the seconds field, for the weight */
static int decimals(const char *s, int width) {
    const char *p = memchr(s, '.', (size_t)width);
    if (!p) return 0;
    int k = 0;
    for (p++; p < s + width && isdigit((unsigned char)*p); p++) k++;
    return k;
}

static int parse_80(const char *line, Obs **o, int *n, int *cap, int *skipped) {
    size_t l = strlen(line);
    if (l < 80) {
        /* lines may lose their trailing spaces: the code is still at 78-80 if the line is long enough */
        if (l < 77) return 0;
    }
    char note2 = line[14];
    if (strchr("SsRrVvX", note2) && note2 != ' ') { (*skipped)++; return 0; }
    if (line[15] < '1' || line[15] > '2' || line[19] != ' ') return 0;
    char date[18], ra[13], dec[13], mag[6], code[4];
    memcpy(date, line + 15, 17); date[17] = 0;
    memcpy(ra, line + 32, 12); ra[12] = 0;
    memcpy(dec, line + 44, 12); dec[12] = 0;
    memcpy(mag, line + 65, 5); mag[5] = 0;
    memcpy(code, line + 77, 3); code[3] = 0;
    int y, mo; double d;
    if (sscanf(date, "%d %d %lf", &y, &mo, &d) != 3) return 0;
    int ok1, ok2;
    double rah = hms(ra, &ok1);
    const char *dp = dec; while (*dp == ' ') dp++;
    int neg = *dp == '-';
    double decd = hms(dp + (*dp == '-' || *dp == '+'), &ok2);
    if (!ok1 || !ok2) return 0;
    Obs *x = grow(o, n, cap);
    if (!x) return -1;
    mpc_unpack(line, x->desig, sizeof x->desig);
    double di = floor(d);
    x->jd_utc = jd_from_cal(y, mo, (int)di, 0, 0, 0) + (d - di);
    x->ra = rah * 15;
    x->dec = neg ? -decd : decd;
    memcpy(x->code, code, 4);
    char ms[6]; strcpy(ms, mag); strip(ms);
    if (ms[0]) { x->mag = atof(ms); x->band = line[70] == ' ' ? 'V' : line[70]; }
    /* weights: CCD of the last decades 0.5", older or coarser ones more */
    int dr = decimals(ra + 6, 6);
    x->sig = (note2 == 'C' || note2 == 'B' || note2 == 'c' || note2 == 'n') ? (y >= 2000 ? 0.5 : 1.0) : 1.5;
    if (dr < 2 && x->sig < 1.0) x->sig = 1.0;
    if (dr < 1) x->sig = fmax(x->sig, 3.0);
    return 1;
}

typedef struct { int perm, prov, trk, stn, time, ra, dec, rra, rdec, mag, band, mode; } AdesCols;

static int split(char *line, char **f, int max) {
    int k = 0;
    char *p = line;
    while (k < max) {
        f[k++] = p;
        char *q = strchr(p, '|');
        if (!q) break;
        *q = 0; p = q + 1;
    }
    for (int i = 0; i < k; i++) strip(f[i]);
    return k;
}

static int col_of(char **f, int k, const char *name) {
    for (int i = 0; i < k; i++) if (!strcmp(f[i], name)) return i;
    return -1;
}

static int read_ades(FILE *fp, Obs **o, int *n, int *cap, int *skipped) {
    char line[2048];
    AdesCols C; memset(&C, -1, sizeof C);
    int have = 0, added = 0;
    while (fgets(line, sizeof line, fp)) {
        if (line[0] == '#' || line[0] == '!' || !strchr(line, '|')) continue;
        char *f[64];
        int k = split(line, f, 64);
        if (col_of(f, k, "obsTime") >= 0 && col_of(f, k, "ra") >= 0) {
            C.perm = col_of(f, k, "permID"); C.prov = col_of(f, k, "provID"); C.trk = col_of(f, k, "trkSub");
            C.stn = col_of(f, k, "stn"); C.time = col_of(f, k, "obsTime"); C.ra = col_of(f, k, "ra"); C.dec = col_of(f, k, "dec");
            C.rra = col_of(f, k, "rmsRA"); C.rdec = col_of(f, k, "rmsDec"); C.mag = col_of(f, k, "mag"); C.band = col_of(f, k, "band");
            C.mode = col_of(f, k, "mode");
            have = 1;
            continue;
        }
        if (!have || C.time >= k || C.ra >= k || C.dec >= k) continue;
        if (C.mode >= 0 && C.mode < k && (!strcmp(f[C.mode], "RAD") || !strcmp(f[C.mode], "OCC"))) { (*skipped)++; continue; }
        int y, mo, d, h, mi; double s;
        if (sscanf(f[C.time], "%d-%d-%dT%d:%d:%lf", &y, &mo, &d, &h, &mi, &s) != 6) continue;
        Obs *x = grow(o, n, cap);
        if (!x) return -1;
        const char *des = "";
        if (C.perm >= 0 && C.perm < k && f[C.perm][0]) des = f[C.perm];
        else if (C.prov >= 0 && C.prov < k && f[C.prov][0]) des = f[C.prov];
        else if (C.trk >= 0 && C.trk < k) des = f[C.trk];
        snprintf(x->desig, sizeof x->desig, "%s", des);
        x->jd_utc = jd_from_cal(y, mo, d, h, mi, s);
        x->ra = atof(f[C.ra]); x->dec = atof(f[C.dec]);
        if (C.stn >= 0 && C.stn < k) snprintf(x->code, sizeof x->code, "%.3s", f[C.stn]);
        double r1 = C.rra >= 0 && C.rra < k ? atof(f[C.rra]) : 0, r2 = C.rdec >= 0 && C.rdec < k ? atof(f[C.rdec]) : 0;
        x->sig = r1 > 0 && r2 > 0 ? fmax(sqrt(0.5 * (r1 * r1 + r2 * r2)), 0.1) : 0.5;
        if (C.mag >= 0 && C.mag < k && f[C.mag][0]) {
            x->mag = atof(f[C.mag]);
            x->band = C.band >= 0 && C.band < k && f[C.band][0] ? f[C.band][strlen(f[C.band]) - 1] : 'V';
            if (C.band >= 0 && C.band < k && f[C.band][0] && f[C.band][0] != 'P' && strlen(f[C.band]) == 1) x->band = f[C.band][0];
        }
        added++;
    }
    return added;
}

int obs_read_file(const char *path, Obs **o, int *n, int *cap, int *skipped, char *err, size_t errlen) {
    FILE *fp = fopen(path, "r");
    if (!fp) { snprintf(err, errlen, _("no se pudo abrir %s: %s"), path, strerror(errno)); return -1; }
    /* what kind of file? */
    char line[2048];
    int ades = 0, lines = 0;
    while (fgets(line, sizeof line, fp) && lines < 200) {
        lines++;
        if (strstr(line, "# version=") || (strstr(line, "obsTime") && strchr(line, '|'))) { ades = 1; break; }
        if (strstr(line, "<ades") || strstr(line, "<optical>")) {
            fclose(fp);
            snprintf(err, errlen, _("%s: ADES en XML no está soportado; usá el formato PSV o 80 columnas"), path);
            return -1;
        }
    }
    rewind(fp);
    int before = *n, sk = 0, r;
    if (ades) r = read_ades(fp, o, n, cap, &sk);
    else {
        r = 0;
        while (fgets(line, sizeof line, fp)) {
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
            if (l < 77) continue;
            char pad[96]; snprintf(pad, sizeof pad, "%-80s", line);
            int k = parse_80(pad, o, n, cap, &sk);
            if (k < 0) { r = -1; break; }
            r += k;
        }
    }
    fclose(fp);
    if (skipped) *skipped += sk;
    if (r < 0) { snprintf(err, errlen, _("sin memoria")); return -1; }
    if (*n == before) { snprintf(err, errlen, _("%s: no se encontraron observaciones (¿es un reporte MPC de 80 columnas o ADES PSV?)"), path); return 0; }
    return *n - before;
}

int obs_from_meas(const Meas *m, int nm, const char *code, Obs **o, int *n, int *cap) {
    int k = 0;
    for (int i = 0; i < nm; i++) {
        Obs *x = grow(o, n, cap);
        if (!x) return -1;
        snprintf(x->desig, sizeof x->desig, "%s", m[i].desig);
        x->jd_utc = m[i].jd; x->ra = m[i].ra; x->dec = m[i].dec;
        snprintf(x->code, sizeof x->code, "%.3s", code);
        double s = sqrt(0.5 * (m[i].sig_ra * m[i].sig_ra + m[i].sig_dec * m[i].sig_dec));
        x->sig = s > 0.05 ? s : 0.3;
        if (isfinite(m[i].mag)) { x->mag = m[i].mag; x->band = m[i].band[0] ? m[i].band[0] : 'G'; }
        k++;
    }
    return k;
}

int obs_objects(const Obs *o, int n, const char ***names) {
    const char **v = malloc((size_t)(n + 1) * sizeof *v);
    int k = 0;
    for (int i = 0; i < n; i++) {
        int seen = 0;
        for (int j = 0; j < k; j++) if (!strcmp(v[j], o[i].desig)) { seen = 1; break; }
        if (!seen) v[k++] = o[i].desig;
    }
    *names = v;
    return k;
}

/* ------------------------------------------------------------------ observatory codes */

const char *obscodes_path(void) {
    static char p[4096];
    snprintf(p, sizeof p, "%s/astrographia/ObsCodes.html", g_get_user_data_dir());
    return p;
}

static int run(char *const argv[]) {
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

int obscodes_load(SiteList *l, int download, char *err, size_t errlen) {
    const char *path = obscodes_path();
    struct stat st;
    if (download || stat(path, &st) || st.st_size < 10000) {
        char dir[4096], tmp[4200];
        snprintf(dir, sizeof dir, "%s/astrographia", g_get_user_data_dir());
        g_mkdir_with_parents(dir, 0755);
        snprintf(tmp, sizeof tmp, "%s.part", path);
        char url[] = "https://www.minorplanetcenter.net/iau/lists/ObsCodes.html";
        char *curl[] = { "curl", "-s", "-f", "-L", "--max-time", "60", "-o", tmp, url, NULL };
        char *wget[] = { "wget", "-q", "-T", "60", "-O", tmp, url, NULL };
        int r = run(curl);
        if (r == 127 || r < 0) r = run(wget);
        if (r == 0 && !stat(tmp, &st) && st.st_size > 10000) rename(tmp, path);
        else {
            unlink(tmp);
            snprintf(err, errlen, r == 127 ? _("no se encontró curl ni wget para bajar la lista de observatorios")
                                            : _("no se pudo bajar la lista de observatorios del MPC (¿sin conexión?)"));
        }
    }
    int k = sites_load(l, path);
    if (k <= 0 && !err[0]) snprintf(err, errlen, _("no hay lista de observatorios en %s"), path);
    return k > 0 ? k : -1;
}

int site_from_config(const Config *c, Site *s) {
    site_from_geodetic(s, c->mpc_code, c->lon, c->lat, c->alt);
    snprintf(s->name, sizeof s->name, _("observatorio propio"));
    return c->lon != 0 || c->lat != 0;
}
