/* Sculptor Astro Core — known asteroids from MPCORB / astorb. See mpcorb.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "mpcorb.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__GNUC__) && __GNUC__ >= 7
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)
#define MAGIC "AGMPC002"
#define MAGIC_UNC "AGUNC001"

typedef struct {
    char     magic[8];
    uint32_t count, recsize;
    double   created, epoch;
    char     source[16];
    char     pad[16];
} FileHead;                      /* 64 bytes */

/* ------------------------------------------------------------------ families */

int mpc_family(const MpcRec *r) {
    int t = (int)(r->flags & 0x3f);
    if (r->flags & MPC_FLAG_NEO || (t >= MPC_ATIRA && t <= MPC_AMOR)) return FAM_NEA;
    switch (t) {
    case MPC_MARSCROSSER: return FAM_MARS;
    case MPC_HUNGARIA: return FAM_HUNGARIA;
    case MPC_HILDA: return FAM_HILDA;
    case MPC_TROJAN: return FAM_TROJAN;
    case MPC_CENTAUR: return FAM_CENTAUR;
    case MPC_PLUTINO: case MPC_RESONANT: case MPC_CUBEWANO: case MPC_SDO: return FAM_TNO;
    default: break;
    }
    /* by the elements (astorb, or an MPCORB without the type) */
    double q = r->a * (1 - r->e);
    if (q < 1.3) return FAM_NEA;
    if (q < 1.666 && r->a < 3.2) return FAM_MARS;
    if (r->a > 1.78 && r->a < 2.0 && r->inc > 16) return FAM_HUNGARIA;
    if (r->a > 3.7 && r->a < 4.2) return FAM_HILDA;
    if (r->a > 5.05 && r->a < 5.35) return FAM_TROJAN;
    if (r->a >= 5.5 && r->a < 30.1) return FAM_CENTAUR;
    if (r->a >= 30.1) return FAM_TNO;
    if (r->a >= 2.0 && r->a <= 3.7) return FAM_MBA;
    return FAM_OTHER;
}

const char *mpc_family_name(int fam) {
    static const char *const N[FAM_N] = { "NEA", "MC", "MBA", "Hun", "Hilda", "Trojan", "Cen", "TNO", "-" };
    return fam >= 0 && fam < FAM_N ? N[fam] : "-";
}

/* ------------------------------------------------------------------ parsing */

static double jd_cal(int y, int m, double d) {
    if (m <= 2) { y--; m += 12; }
    int a = y / 100, b = 2 - a + a / 4;
    return floor(365.25 * (y + 4716)) + floor(30.6001 * (m + 1)) + d + b - 1524.5;
}

static int pack_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 36;
    return -1;
}

double mpc_unpack_epoch(const char *s) {
    if (strlen(s) < 5) return NAN;
    int c = pack_digit(s[0]);
    if (c < 10) return NAN;
    if (!isdigit((unsigned char)s[1]) || !isdigit((unsigned char)s[2])) return NAN;
    int y = c * 100 + (s[1] - '0') * 10 + (s[2] - '0');
    int m = pack_digit(s[3]), d = pack_digit(s[4]);
    if (m < 1 || m > 12 || d < 1 || d > 31) return NAN;
    return jd_cal(y, m, d);
}

/* a slice of a line (1-based columns, inclusive) as a number; NAN if blank or bad */
static double col_num(const char *line, size_t len, int c0, int c1) {
    char b[48];
    if ((size_t)c0 > len) return NAN;
    int n = 0;
    for (int c = c0; c <= c1 && (size_t)c <= len && n < 47; c++) b[n++] = line[c - 1];
    b[n] = 0;
    char *e;
    double v = strtod(b, &e);
    if (e == b) return NAN;
    while (*e == ' ' || *e == '\r' || *e == '\n') e++;
    return *e ? NAN : v;
}

static void col_str(const char *line, size_t len, int c0, int c1, char *out, size_t outlen) {
    size_t k = 0;
    for (int c = c0; c <= c1 && (size_t)c <= len && k + 1 < outlen; c++) {
        char ch = line[c - 1];
        if (ch == '\n' || ch == '\r') break;
        out[k++] = ch;
    }
    out[k] = 0;
    while (k > 0 && out[k - 1] == ' ') out[--k] = 0;
    size_t s = 0;
    while (out[s] == ' ') s++;
    if (s) memmove(out, out + s, k - s + 1);
}

static int sane(const MpcRec *r) {
    return isfinite(r->epoch) && r->a > 0.05 && r->a < 2000 && r->e >= 0 && r->e < 0.9999 &&
           isfinite(r->M) && r->inc >= 0 && r->inc <= 180;
}

/* the number of a numbered packed designation: "00596" → 596, "A0345" → 100345, "~0000" → 620000 */
static uint32_t packed_number(const char *p) {
    size_t n = strlen(p);
    if (n != 5) return 0;
    if (p[0] == '~') {
        uint32_t v = 0;
        for (int i = 1; i < 5; i++) { int d = pack_digit(p[i]); if (d < 0) return 0; v = v * 62 + (uint32_t)d; }
        return 620000 + v;
    }
    int h = pack_digit(p[0]);
    if (h < 0) return 0;
    for (int i = 1; i < 5; i++) if (!isdigit((unsigned char)p[i])) return 0;
    return (uint32_t)h * 10000 + (uint32_t)atoi(p + 1);
}

int mpcorb_parse_line(const char *line, MpcRec *r) {
    size_t len = strlen(line);
    if (len < 103 || line[7] != ' ') return 0;
    memset(r, 0, sizeof *r);
    char ep[8];
    col_str(line, len, 1, 7, r->packed, sizeof r->packed);
    if (!r->packed[0]) return 0;
    double H = col_num(line, len, 9, 13), G = col_num(line, len, 15, 19);
    r->H = isfinite(H) ? (float)H : 99.0f;
    r->G = isfinite(G) ? (float)G : 0.15f;
    col_str(line, len, 21, 25, ep, sizeof ep);
    r->epoch = mpc_unpack_epoch(ep);
    r->M = col_num(line, len, 27, 35);
    r->peri = (float)col_num(line, len, 38, 46);
    r->node = (float)col_num(line, len, 49, 57);
    r->inc = (float)col_num(line, len, 60, 68);
    r->e = (float)col_num(line, len, 71, 79);
    r->a = col_num(line, len, 93, 103);
    if (len >= 165) {
        char hx[8];
        col_str(line, len, 162, 165, hx, sizeof hx);
        r->flags = (uint32_t)strtoul(hx, NULL, 16);
    }
    if (len >= 167) col_str(line, len, 167, 194, r->name, sizeof r->name);
    if (!r->name[0]) snprintf(r->name, sizeof r->name, "%s", r->packed);
    r->number = packed_number(r->packed);
    /* the uncertainty: U in column 106 (E, D, F: assumed eccentricity or double designation), rms in 138-141,
     * the last observation used in 195-202 */
    r->u = -1;
    if (len >= 106) {
        char c = line[105];
        if (c >= '0' && c <= '9') r->u = (int8_t)(c - '0');
        else if (c == 'E' || c == 'D' || c == 'F') r->u = 9;
    }
    double rms = col_num(line, len, 138, 141);
    r->rms = isfinite(rms) && rms >= 0 ? (float)rms : 0;
    double lo = col_num(line, len, 195, 202);
    if (isfinite(lo) && lo > 18000000 && isfinite(r->epoch)) {
        long v = (long)lo;
        int y = (int)(v / 10000), mo = (int)(v / 100 % 100), d = (int)(v % 100);
        if (mo >= 1 && mo <= 12 && d >= 1 && d <= 31) r->last_dt = (float)(jd_cal(y, mo, d) - r->epoch);
    }
    return sane(r);
}

/* packs a readable provisional designation "2010 AB12" → "K10A12B" (as the MPC); empty if it cannot */
static void pack_provisional(const char *s, char out[8]) {
    out[0] = 0;
    int y, n = 0;
    char l1, l2;
    if (sscanf(s, "%4d %c%c%n", &y, &l1, &l2, &n) < 3 || y < 1800 || y > 2099 || !isupper((unsigned char)l1) || !isupper((unsigned char)l2)) return;
    int cyc = 0;
    if (s[n]) { if (!isdigit((unsigned char)s[n])) return; cyc = atoi(s + n); }
    if (cyc > 619) return;
    const char *dig = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    char c = (char)('A' + y / 100 - 10);
    snprintf(out, 8, "%c%02d%c%c%d%c", c, y % 100, l1, cyc < 100 ? '0' + cyc / 10 : dig[cyc / 10], cyc % 10, l2);
}

int astorb_parse_line(const char *line, MpcRec *r) {
    size_t len = strlen(line);
    if (len < 181) return 0;
    memset(r, 0, sizeof *r);
    double num = col_num(line, len, 1, 6);
    char nm[24];
    col_str(line, len, 8, 25, nm, sizeof nm);
    if (!nm[0]) return 0;
    /* H and G: the slice from column 42 to 54, two numbers */
    char hg[16]; size_t k = 0;
    for (int c = 42; c <= 54 && (size_t)c <= len; c++) hg[k++] = line[c - 1];
    hg[k] = 0;
    float H = 99, G = 0.15f;
    if (sscanf(hg, "%f %f", &H, &G) < 1) H = 99;
    r->H = H; r->G = G;
    /* the elements, from column 106 on: epoch yyyymmdd, M, peri, node, i, e, a (separated by blanks) */
    long ep; double M, w, nd, inc, e, a;
    if (sscanf(line + 105, "%ld %lf %lf %lf %lf %lf %lf", &ep, &M, &w, &nd, &inc, &e, &a) != 7) return 0;
    int y = (int)(ep / 10000), mo = (int)(ep / 100 % 100), d = (int)(ep % 100);
    if (y < 1800 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    r->epoch = jd_cal(y, mo, d);
    r->M = M; r->peri = (float)w; r->node = (float)nd; r->inc = (float)inc; r->e = (float)e; r->a = a;
    r->u = -1;
    /* then: the date of the computation, the CEU (arcsec), its rate (arcsec/day) and its date */
    {
        const char *p = line + 105;
        int k = 0;
        while (*p && k < 7) { while (*p == ' ') p++; while (*p && *p != ' ') p++; k++; }   /* skip the 7 fields read */
        long comp, cdate; double ceu, rate;
        if (sscanf(p, "%ld %lf %lf %ld", &comp, &ceu, &rate, &cdate) == 4 && ceu >= 0) {
            int cy = (int)(cdate / 10000), cm = (int)(cdate / 100 % 100), cd = (int)(cdate % 100);
            if (cy > 1800 && cm >= 1 && cm <= 12 && cd >= 1 && cd <= 31) {
                r->ceu = (float)ceu; r->ceu_rate = (float)rate;
                r->ceu_dt = (float)(jd_cal(cy, cm, cd) - r->epoch);
            }
        }
    }
    if (isfinite(num) && num > 0) {
        r->number = (uint32_t)num;
        snprintf(r->name, sizeof r->name, "(%u) %s", r->number, nm);
        uint32_t v = r->number;
        if (v < 620000) snprintf(r->packed, sizeof r->packed, "%c%04u", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"[v / 10000], v % 10000);
    } else {
        snprintf(r->name, sizeof r->name, "%s", nm);
        pack_provisional(nm, r->packed);
    }
    return sane(r);
}

/* ------------------------------------------------------------------ conversion */

static int ends_with(const char *s, const char *t) {
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcmp(s + a - b, t);
}

static int unc_cmp(const void *a, const void *b) { return strncmp(((const MpcUnc *)a)->packed, ((const MpcUnc *)b)->packed, 8); }

static long convert_any(const char *in, const char *out, int unc_only, int (*progress)(void *ud, long lines), void *ud,
                        char *msg, size_t msglen);

long mpcorb_convert(const char *in, const char *out, int (*progress)(void *ud, long lines), void *ud,
                    char *msg, size_t msglen) {
    return convert_any(in, out, 0, progress, ud, msg, msglen);
}

long mpcorb_convert_unc(const char *in, const char *out, int (*progress)(void *ud, long lines), void *ud,
                        char *msg, size_t msglen) {
    return convert_any(in, out, 1, progress, ud, msg, msglen);
}

static long convert_any(const char *in, const char *out, int unc_only, int (*progress)(void *ud, long lines), void *ud,
                        char *msg, size_t msglen) {
    if (msg && msglen) msg[0] = 0;
    if (!in || !out) { if (msg && msglen) snprintf(msg, msglen, "no file"); return -1; }
    FILE *f;
    int piped = 0;
    if (ends_with(in, ".gz")) {
        /* the name goes between single quotes: a quote in it is closed, escaped and reopened */
        size_t L = strlen(in) * 4 + 32;
        char *cmd = malloc(L);
        if (!cmd) return -1;
        char *p = cmd + sprintf(cmd, "gzip -dc '");
        for (const char *s = in; *s; s++) { if (*s == '\'') { memcpy(p, "'\\''", 4); p += 4; } else *p++ = *s; }
        strcpy(p, "' 2>/dev/null");
        f = popen(cmd, "r");
        free(cmd);
        piped = 1;
    } else f = fopen(in, "r");
    if (!f) { snprintf(msg, msglen, "%s: %s", in, strerror(errno)); return -1; }
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.tmp", out);
    FILE *o = fopen(tmp, "wb");
    if (!o) { snprintf(msg, msglen, "%s: %s", tmp, strerror(errno)); if (piped) pclose(f); else fclose(f); return -1; }
    FileHead hd;
    memset(&hd, 0, sizeof hd);
    memcpy(hd.magic, unc_only ? MAGIC_UNC : MAGIC, 8);
    hd.recsize = unc_only ? sizeof(MpcUnc) : sizeof(MpcRec);
    fwrite(&hd, sizeof hd, 1, o);
    MpcUnc *ua = NULL; size_t ucap = 0;
    char line[512];
    long lines = 0, count = 0, ast = 0, mpc = 0;
    int format = 0;               /* 0 unknown, 1 MPCORB, 2 astorb */
    int nea_only = ends_with(in, "NEA.txt") || ends_with(in, "NEA.txt.gz");
    /* most common epoch: a small histogram of the first values */
    double ep_val[8] = {0}; long ep_cnt[8] = {0};
    int cancelled = 0;
    while (fgets(line, sizeof line, f)) {
        lines++;
        if (progress && lines % 20000 == 0 && progress(ud, lines)) { cancelled = 1; break; }
        MpcRec r;
        int ok = 0;
        if (format != 2) { ok = mpcorb_parse_line(line, &r); if (ok) mpc++; }
        if (!ok && format != 1) { ok = astorb_parse_line(line, &r); if (ok) ast++; }
        if (!ok) continue;
        if (!format && mpc + ast >= 50) format = mpc >= ast ? 1 : 2;
        if (unc_only) {
            if (!r.packed[0]) continue;
            if ((size_t)count >= ucap) {
                size_t nc = ucap ? ucap * 2 : 65536;
                MpcUnc *nu = realloc(ua, nc * sizeof *nu);
                if (!nu) { snprintf(msg, msglen, "memory"); cancelled = 2; break; }
                ua = nu; ucap = nc;
            }
            MpcUnc *u = &ua[count];
            memset(u, 0, sizeof *u);
            memcpy(u->packed, r.packed, 8);
            u->u = r.u; u->rms = r.rms; u->ceu = r.ceu; u->ceu_rate = r.ceu_rate;
            u->ceu_jd = r.ceu > 0 ? r.epoch + r.ceu_dt : 0;
            u->last_jd = r.last_dt != 0 ? r.epoch + r.last_dt : 0;
        } else if (fwrite(&r, sizeof r, 1, o) != 1) { snprintf(msg, msglen, "%s: %s", tmp, strerror(errno)); cancelled = 2; break; }
        count++;
        for (int k = 0; k < 8; k++) {
            if (ep_cnt[k] && ep_val[k] == r.epoch) { ep_cnt[k]++; break; }
            if (!ep_cnt[k]) { ep_val[k] = r.epoch; ep_cnt[k] = 1; break; }
        }
    }
    int st = piped ? pclose(f) : fclose(f);
    if (piped && st != 0 && !cancelled && count == 0) snprintf(msg, msglen, "gzip: %s", in);
    if (unc_only && !cancelled && count > 0) {
        qsort(ua, (size_t)count, sizeof *ua, unc_cmp);
        if (fwrite(ua, sizeof *ua, (size_t)count, o) != (size_t)count) { snprintf(msg, msglen, "%s: %s", tmp, strerror(errno)); cancelled = 2; }
    }
    free(ua);
    if (cancelled || count == 0) {
        fclose(o); unlink(tmp);
        if (cancelled == 1) snprintf(msg, msglen, "cancelled");
        else if (!msg[0]) snprintf(msg, msglen, "%s: no orbits", in);
        return -1;
    }
    int best = 0;
    for (int k = 1; k < 8; k++) if (ep_cnt[k] > ep_cnt[best]) best = k;
    hd.count = (uint32_t)count;
    hd.created = (double)time(NULL);
    hd.epoch = ep_val[best];
    snprintf(hd.source, sizeof hd.source, "%s", format == 2 ? "astorb" : nea_only ? "NEA" : "MPCORB");
    if (fseek(o, 0, SEEK_SET) || fwrite(&hd, sizeof hd, 1, o) != 1 || fflush(o) || fsync(fileno(o)) || fclose(o)) {
        snprintf(msg, msglen, "%s: %s", tmp, strerror(errno)); unlink(tmp); return -1;
    }
    if (rename(tmp, out)) { snprintf(msg, msglen, "%s: %s", out, strerror(errno)); unlink(tmp); return -1; }
    return count;
}

/* ------------------------------------------------------------------ open */

int mpcorb_open(MpcDb *db, const char *path, char *msg, size_t msglen) {
    memset(db, 0, sizeof *db);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { snprintf(msg, msglen, "%s: %s", path, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fd, &st) || (size_t)st.st_size < sizeof(FileHead)) { close(fd); snprintf(msg, msglen, "%s: too short", path); return -1; }
    size_t len = (size_t)st.st_size;
    void *m = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    int mapped = m != MAP_FAILED;
    if (!mapped) {
        m = malloc(len);
        if (!m || pread(fd, m, len, 0) != (ssize_t)len) { free(m); close(fd); snprintf(msg, msglen, "%s: %s", path, strerror(errno)); return -1; }
    }
    close(fd);
    const FileHead *hd = m;
    if (memcmp(hd->magic, MAGIC, 8) || hd->recsize != sizeof(MpcRec) ||
        sizeof(FileHead) + (size_t)hd->count * sizeof(MpcRec) > len) {
        if (mapped) munmap(m, len); else free(m);
        snprintf(msg, msglen, "%s: not an orbit file of this version", path);
        return -1;
    }
    db->map = m; db->maplen = len; db->mapped = mapped;
    db->rec = (const MpcRec *)((const char *)m + sizeof(FileHead));
    db->n = hd->count;
    db->created = hd->created;
    db->epoch = hd->epoch;
    snprintf(db->source, sizeof db->source, "%s", hd->source);
    return 0;
}

void mpcorb_close_unc(MpcDb *db) {
    if (db->umap) { if (db->umapped) munmap(db->umap, db->umaplen); else free(db->umap); }
    db->umap = NULL; db->unc = NULL; db->nunc = 0; db->umaplen = 0; db->unc_source[0] = 0; db->unc_created = 0;
}

void mpcorb_close(MpcDb *db) {
    mpcorb_close_unc(db);
    if (db->map) { if (db->mapped) munmap(db->map, db->maplen); else free(db->map); }
    memset(db, 0, sizeof *db);
}

int mpcorb_open_unc(MpcDb *db, const char *path, char *msg, size_t msglen) {
    mpcorb_close_unc(db);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { snprintf(msg, msglen, "%s: %s", path, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fd, &st) || (size_t)st.st_size < sizeof(FileHead)) { close(fd); snprintf(msg, msglen, "%s: too short", path); return -1; }
    size_t len = (size_t)st.st_size;
    void *m = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    int mapped = m != MAP_FAILED;
    if (!mapped) {
        m = malloc(len);
        if (!m || pread(fd, m, len, 0) != (ssize_t)len) { free(m); close(fd); snprintf(msg, msglen, "%s: %s", path, strerror(errno)); return -1; }
    }
    close(fd);
    const FileHead *hd = m;
    if (memcmp(hd->magic, MAGIC_UNC, 8) || hd->recsize != sizeof(MpcUnc) ||
        sizeof(FileHead) + (size_t)hd->count * sizeof(MpcUnc) > len) {
        if (mapped) munmap(m, len); else free(m);
        snprintf(msg, msglen, "%s: not an uncertainty file of this version", path);
        return -1;
    }
    db->umap = m; db->umaplen = len; db->umapped = mapped;
    db->unc = (const MpcUnc *)((const char *)m + sizeof(FileHead));
    db->nunc = hd->count;
    db->unc_created = hd->created;
    snprintf(db->unc_source, sizeof db->unc_source, "%s", hd->source);
    return 0;
}

const MpcUnc *mpcorb_unc_find(const MpcDb *db, const char *packed) {
    if (!db || !db->unc || !packed || !packed[0]) return NULL;
    MpcUnc key; memset(&key, 0, sizeof key);
    size_t L = strlen(packed); memcpy(key.packed, packed, L < 8 ? L : 8);
    return bsearch(&key, db->unc, db->nunc, sizeof key, unc_cmp);
}

/* ------------------------------------------------------------------ uncertainty ellipses */

/* sky offset (east, north; arcsec) per day of motion along the orbit, at the same instant */
static int along_dir(const State *st, const double O[3], double t, double *ex, double *ny) {
    double ra0, de0, ra1, de1;
    predict(st, O, t, &ra0, &de0, NULL, NULL);
    State s1 = *st;
    for (int k = 0; k < 3; k++) s1.r[k] += st->v[k] * 0.1;          /* a tenth of a day along the orbit */
    predict(&s1, O, t, &ra1, &de1, NULL, NULL);
    double dx = ra1 - ra0; if (dx > 180) dx -= 360; if (dx < -180) dx += 360;
    *ex = dx * cos(de0 * D2R) * 3600 / 0.1;
    *ny = (de1 - de0) * 3600 / 0.1;
    return isfinite(*ex) && isfinite(*ny) && hypot(*ex, *ny) > 0;
}

/* The error of a catalogue orbit is along the orbit: the major axis always goes that way. When the floor of the width
 * would be larger than the length (an orbit known to a few hundredths of arcsec) the ellipse is a circle, never one
 * turned 90° across the orbit. */
static void ell_along(double along, double across, double ex, double ny, MpcEll *e) {
    e->ok = 1;
    e->a = along; e->b = fmin(along, across);
    e->pa = fmod(atan2(ex, ny) * R2D + 360, 180);          /* the direction of the orbit on the sky */
}

void mpc_ell_from_u(const State *st, const double O[3], double t, int u, double rms, double last_jd, MpcEll *e) {
    memset(e, 0, sizeof *e);
    if (u < 0 || u > 9) return;
    double ex, ny;
    if (!along_dir(st, O, t, &ex, &ny)) return;
    /* RUNOFF (arcsec per decade in the longitude along the orbit): U = INT(ln RUNOFF / CONS) + 1, CONS = ln(648000)/9;
     * the geometric middle of the class. */
    const double CONS = log(648000.0) / 9;
    double runoff = u == 0 ? 0.5 : exp((u - 0.5) * CONS);
    double rr = sqrt(st->r[0] * st->r[0] + st->r[1] * st->r[1] + st->r[2] * st->r[2]);
    double vv = sqrt(st->v[0] * st->v[0] + st->v[1] * st->v[1] + st->v[2] * st->v[2]);
    if (!(rr > 0) || !(vv > 0)) return;
    /* a = 1 / (2/r − v²/k²): the mean motion n (rad/day) turns an angle along the orbit into days along it */
    const double K2 = 0.01720209895 * 0.01720209895;
    double ia = 2 / rr - vv * vv / K2;
    if (!(ia > 0)) return;
    double n = 0.01720209895 * pow(ia, 1.5);
    double dt = last_jd > 0 ? fabs(t - last_jd) : 0;
    double dlam = runoff * dt / 3652.5 / 206264.806;       /* rad */
    double floor_ = fmax(rms, 0.1);
    double along = hypot(dlam / n * hypot(ex, ny), floor_);
    double across = fmax(floor_, along * 0.05);
    ell_along(along, across, ex, ny, e);
}

void mpc_ell_from_ceu(const State *st, const double O[3], double t, double ceu, double rate, double ceu_jd, MpcEll *e) {
    memset(e, 0, sizeof *e);
    if (!(ceu > 0) || !(ceu_jd > 0)) return;
    double ex, ny;
    if (!along_dir(st, O, t, &ex, &ny)) return;
    /* the uncertainty grows away from the data both ways: before the date of the CEU too */
    double along = ceu + fabs(rate) * fabs(t - ceu_jd);
    double across = fmax(0.05, along * 0.05);
    ell_along(along, across, ex, ny, e);
}

void mpc_ell_from_cov(const double C[3], MpcEll *e) {
    memset(e, 0, sizeof *e);
    double vx = C[0], vy = C[1], cxy = C[2];
    if (!isfinite(vx) || !isfinite(vy) || !isfinite(cxy) || vx < 0 || vy < 0) return;
    double m = (vx + vy) / 2, d = sqrt(((vx - vy) / 2) * ((vx - vy) / 2) + cxy * cxy);
    e->a = sqrt(fmax(m + d, 0)); e->b = sqrt(fmax(m - d, 0));
    double th = 0.5 * atan2(2 * cxy, vx - vy);              /* from east towards north */
    e->pa = fmod(90 - th * R2D + 360, 180);
    e->ok = e->a > 0;
}

/* ------------------------------------------------------------------ search */

double hg_mag(double H, double G, double r, double delta, double phase) {
    double t = tan(phase * D2R / 2);
    double p1 = exp(-3.33 * pow(t, 0.63)), p2 = exp(-1.87 * pow(t, 1.22));
    double ph = (1 - G) * p1 + G * p2;
    if (!(ph > 0)) ph = 1e-6;
    return H + 5 * log10(r * delta) - 2.5 * log10(ph);
}

/* fast heliocentric equatorial position, two-body, of a record at TT jd */
static int fast_pos(const MpcRec *r, double t, double p[3]) {
    double a = r->a, e = r->e;
    double n = sqrt(GM_SUN / (a * a * a));               /* rad/day */
    double M = fmod(r->M * D2R + n * (t - r->epoch), 2 * M_PI);
    double E = e < 0.8 ? M : M_PI;
    for (int k = 0; k < 30; k++) {
        double d = (E - e * sin(E) - M) / (1 - e * cos(E));
        E -= d;
        if (fabs(d) < 1e-10) break;
    }
    double xp = a * (cos(E) - e), yp = a * sqrt(1 - e * e) * sin(E);
    double O = r->node * D2R, w = r->peri * D2R, i = r->inc * D2R;
    double cO = cos(O), sO = sin(O), cw = cos(w), sw = sin(w), ci = cos(i), si = sin(i);
    double x = xp * (cO * cw - sO * sw * ci) + yp * (-cO * sw - sO * cw * ci);
    double y = xp * (sO * cw + cO * sw * ci) + yp * (-sO * sw + cO * cw * ci);
    double z = xp * (sw * si) + yp * (cw * si);
    double eps = OBLIQ_J2000 * D2R, ce = cos(eps), se = sin(eps);
    p[0] = x; p[1] = ce * y - se * z; p[2] = se * y + ce * z;
    return 1;
}

static double ang_sep(double ra1, double de1, double ra2, double de2) {
    double s = sin(de1 * D2R) * sin(de2 * D2R) + cos(de1 * D2R) * cos(de2 * D2R) * cos((ra1 - ra2) * D2R);
    return acos(s > 1 ? 1 : s < -1 ? -1 : s) * R2D;
}

/* the error of two-body motion grows with the time from the epoch, faster near the planets */
static double margin_deg(const MpcRec *r, double dt_days) {
    double y = fabs(dt_days) / 365.25;
    int fam = mpc_family(r);
    double k = fam == FAM_NEA ? 6.0 : fam == FAM_TROJAN || fam == FAM_HILDA ? 1.5 : fam == FAM_TNO || fam == FAM_CENTAUR ? 0.3 : 0.8;
    return 0.05 + k * y + 0.05 * k * y * y;
}

typedef struct { const MpcRec *r; double sep, mag; } Cand;
static int cand_cmp(const void *a, const void *b) {
    const Cand *x = a, *y = b;
    return (x->sep > y->sep) - (x->sep < y->sep);
}
static int hit_cmp(const void *a, const void *b) {
    const MpcHit *x = a, *y = b;
    return (x->mag > y->mag) - (x->mag < y->mag);
}

static void place_rate(const State *s, const double O[3], const double Ov[3], double t, double *ra, double *dec, double *delta,
                       double *rsun, double *rate, double *pa) {
    predict(s, O, t, ra, dec, delta, rsun);
    if (!rate) return;
    double ra2, de2;
    double dt = 1.0 / 24;                           /* one hour; the observer moves with the Earth (its rotation aside) */
    double O2[3] = { O[0] + Ov[0] * dt, O[1] + Ov[1] * dt, O[2] + Ov[2] * dt };
    predict(s, O2, t + dt, &ra2, &de2, NULL, NULL);
    double dx = (ra2 - *ra);
    if (dx > 180) dx -= 360;
    if (dx < -180) dx += 360;
    dx *= cos(*dec * D2R);
    double dy = de2 - *dec;
    *rate = hypot(dx, dy) * 3600 / 60.0;            /* "/min */
    *pa = fmod(atan2(dx, dy) * R2D + 360, 360);
}

int mpcorb_search(const MpcDb *db, const MpcQuery *q, MpcHit **out, int (*progress)(void *ud, double frac), void *ud) {
    *out = NULL;
    if (!db->rec || !db->n) return 0;
    double t = utc_to_tdb(q->jd_utc);
    double Rsun = sqrt(q->O[0] * q->O[0] + q->O[1] * q->O[1] + q->O[2] * q->O[2]);
    size_t cap = 256, nc = 0;
    Cand *c = malloc(cap * sizeof *c);
    if (!c) return -1;
    /* the circle as a unit vector, to compare with a dot product first */
    double u0[3] = { cos(q->dec0 * D2R) * cos(q->ra0 * D2R), cos(q->dec0 * D2R) * sin(q->ra0 * D2R), sin(q->dec0 * D2R) };
    for (size_t i = 0; i < db->n; i++) {
        if (progress && (i & 0xffff) == 0 && progress(ud, 0.7 * (double)i / (double)db->n)) { free(c); return -1; }
        const MpcRec *r = &db->rec[i];
        double p[3];
        fast_pos(r, t, p);
        double d[3] = { p[0] - q->O[0], p[1] - q->O[1], p[2] - q->O[2] };
        double delta = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        double rr = sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        double cs = (d[0] * u0[0] + d[1] * u0[1] + d[2] * u0[2]) / delta;
        double lim = q->radius + margin_deg(r, t - r->epoch);
        if (lim < 180 && cs < cos(lim * D2R)) continue;
        if (q->mag_lim < 90) {
            if (r->H > 90) continue;
            double cph = (rr * rr + delta * delta - Rsun * Rsun) / (2 * rr * delta);
            double ph = acos(cph > 1 ? 1 : cph < -1 ? -1 : cph) * R2D;
            double m = hg_mag(r->H, r->G, rr, delta, ph);
            if (m > q->mag_lim + 1.0) continue;
        }
        if (nc == cap) { cap *= 2; Cand *n2 = realloc(c, cap * sizeof *c); if (!n2) { free(c); return -1; } c = n2; }
        c[nc].r = r; c[nc].sep = acos(cs > 1 ? 1 : cs) * R2D; c[nc].mag = 0;
        nc++;
    }
    /* the closest first, in case they are too many to integrate */
    qsort(c, nc, sizeof *c, cand_cmp);
    size_t maxr = q->max_refine > 0 ? (size_t)q->max_refine : 4000;
    {   /* far from the epoch each integration is longer: keep the total work about the same */
        double yrs = fabs(t - db->epoch) / 365.25;
        if (yrs > 1) { maxr = (size_t)(maxr / yrs); if (maxr < 300) maxr = 300; }
    }
    MpcHit *h = malloc((nc ? nc : 1) * sizeof *h);
    if (!h) { free(c); return -1; }
    int nh = 0;
    for (size_t k = 0; k < nc; k++) {
        if (progress && (k & 63) == 0 && progress(ud, 0.7 + 0.3 * (double)k / (double)nc)) { free(c); free(h); return -1; }
        const MpcRec *r = c[k].r;
        Elements el;
        memset(&el, 0, sizeof el);
        el.epoch = r->epoch; el.a = r->a; el.e = r->e; el.i = r->inc; el.node = r->node; el.peri = r->peri; el.M = r->M;
        State s0, s1;
        state_from_elements(&el, &s0);
        int refined = 1;
        if (fabs(t - r->epoch) > 20 && k < maxr) s0.pert = 1;
        else if (fabs(t - r->epoch) > 20) refined = 0;
        if (propagate(&s0, t, &s1)) continue;
        s1.pert = 0;                                 /* from here on, two-body for the nearby instants */
        MpcHit *x = &h[nh];
        memset(x, 0, sizeof *x);
        place_rate(&s1, q->O, q->Ov, t, &x->ra, &x->dec, &x->delta, &x->r, &x->rate, &x->pa);
        if (!isfinite(x->ra)) continue;
        x->sep = ang_sep(x->ra, x->dec, q->ra0, q->dec0);
        if (x->sep > q->radius) continue;
        double cph = (x->r * x->r + x->delta * x->delta - Rsun * Rsun) / (2 * x->r * x->delta);
        x->phase = acos(cph > 1 ? 1 : cph < -1 ? -1 : cph) * R2D;
        x->mag = r->H > 90 ? 99 : hg_mag(r->H, r->G, x->r, x->delta, x->phase);
        if (x->mag > q->mag_lim) continue;
        x->rec = r; x->st = s1; x->fam = mpc_family(r); x->refined = refined;
        nh++;
    }
    free(c);
    qsort(h, (size_t)nh, sizeof *h, hit_cmp);
    if (progress) progress(ud, 1.0);
    *out = h;
    return nh;
}

void mpcorb_place(const MpcHit *h, const double O[3], double jd_utc, double *ra, double *dec) {
    predict(&h->st, O, utc_to_tdb(jd_utc), ra, dec, NULL, NULL);
}
