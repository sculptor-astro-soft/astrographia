/* Sculptor Astro Core — reference catalogues. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#define _GNU_SOURCE
#include "catalog.h"
#include "gettext.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define D2R (M_PI / 180.0)

double ang_sep_deg(double ra1, double dec1, double ra2, double dec2) {
    double a = sin((dec2 - dec1) * D2R / 2), b = sin((ra2 - ra1) * D2R / 2);
    double h = a * a + cos(dec1 * D2R) * cos(dec2 * D2R) * b * b;
    return 2 * asin(sqrt(fmin(h, 1))) / D2R;
}

void cat_init(Catalog *c) { memset(c, 0, sizeof *c); }
void cat_free(Catalog *c) { free(c->s); cat_init(c); }

int cat_add(Catalog *c, const CatStar *s) {
    if (c->n == c->cap) {
        int cap = c->cap ? c->cap * 2 : 1024;
        void *p = realloc(c->s, (size_t)cap * sizeof *c->s);
        if (!p) return -1;
        c->s = p; c->cap = cap;
    }
    c->s[c->n++] = *s;
    return 0;
}

void cat_propagate(Catalog *c, double jd) {
    double year = 2000.0 + (jd - 2451545.0) / 365.25;
    for (int i = 0; i < c->n; i++) {
        CatStar *s = &c->s[i];
        double dt = year - s->epoch;
        if (s->pmra != 0 || s->pmdec != 0) {
            double cd = cos(s->dec * D2R);
            s->dec += s->pmdec * dt / 3.6e6;
            if (cd > 1e-6) s->ra += s->pmra * dt / 3.6e6 / cd;
            s->ra = fmod(s->ra + 360.0, 360.0);
        }
        s->epoch = year;
    }
}

static int in_field(double ra, double dec, double mag, double ra0, double dec0, double r, double mb, double mf) {
    return mag >= mb && mag <= mf && ang_sep_deg(ra, dec, ra0, dec0) <= r;
}

/* ------------------------------------------------------------------ Uranographia packs */

static int32_t le32(const unsigned char *b) { return (int32_t)((uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24); }
static unsigned le16(const unsigned char *b) { return (unsigned)b[0] | (unsigned)b[1] << 8; }
static float lef32(const unsigned char *b) { uint32_t u = (uint32_t)le32(b); float f; memcpy(&f, &u, 4); return f; }

/* pack = 1: UAST v2 (5-byte records, positions relative to the cell); pack = 0: deep.bin (float positions) */
static int read_starfile(Catalog *c, const char *path, int pack, double ra0, double dec0, double r, double mb, double mf) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char h[20];
    int cell, ncells; double lo = 0, hi = 99; size_t hdr;
    if (pack) {
        if (fread(h, 1, 20, f) != 20 || memcmp(h, "UAST", 4) || le16(h + 4) != 2) { fclose(f); return -1; }
        cell = (int)le16(h + 6); lo = lef32(h + 8); hi = lef32(h + 12); ncells = le32(h + 16); hdr = 20;
    } else {
        if (fread(h, 1, 4, f) != 4) { fclose(f); return -1; }
        cell = 2; ncells = le32(h); hdr = 4; lo = 7; hi = 11;
    }
    if (cell <= 0 || 360 % cell || ncells != (360 / cell) * (180 / cell)) { fclose(f); return -1; }
    if (mf < lo || mb >= hi) { fclose(f); return 0; }
    int nra = 360 / cell, nde = 180 / cell;
    int32_t *idx = malloc(((size_t)ncells + 1) * 4);
    unsigned char *raw = malloc(((size_t)ncells + 1) * 4);
    if (!idx || !raw || fread(raw, 4, (size_t)ncells + 1, f) != (size_t)ncells + 1) { free(idx); free(raw); fclose(f); return -1; }
    for (int i = 0; i <= ncells; i++) idx[i] = le32(raw + 4 * (size_t)i);
    free(raw);
    size_t data = hdr + 4 * ((size_t)ncells + 1), rec = pack ? 5 : 10;
    int blo = (int)floor((dec0 - r + 90) / cell), bhi = (int)floor((dec0 + r + 90) / cell);
    if (blo < 0) blo = 0;
    if (bhi > nde - 1) bhi = nde - 1;
    unsigned char *buf = NULL; size_t bufcap = 0;
    int added = 0;
    for (int b = blo; b <= bhi; b++)
        for (int ra = 0; ra < nra; ra++) {
            double cra = ra * cell + cell / 2.0, cde = b * cell - 90 + cell / 2.0;
            if (ang_sep_deg(cra, cde, ra0, dec0) > r + cell * 0.75) continue;
            int i = b * nra + ra, k0 = idx[i], k1 = idx[i + 1];
            if (k1 <= k0) continue;
            size_t need = (size_t)(k1 - k0) * rec;
            if (need > bufcap) { unsigned char *nb = realloc(buf, need); if (!nb) continue; buf = nb; bufcap = need; }
            if (fseeko(f, (off_t)(data + (size_t)k0 * rec), SEEK_SET) || fread(buf, 1, need, f) != need) continue;
            for (int k = 0; k < k1 - k0; k++) {
                const unsigned char *at = buf + (size_t)k * rec;
                CatStar s = { 0 };
                if (pack) {
                    s.mag = lo + at[4] / 100.0;
                    if (s.mag > mf) break;                  /* sorted by magnitude inside the cell */
                    s.ra = ra * cell + le16(at) / 65535.0 * cell;
                    s.dec = b * cell - 90 + le16(at + 2) / 65535.0 * cell;
                } else {
                    s.mag = (short)le16(at + 8) / 100.0;
                    if (s.mag > mf) break;
                    s.ra = lef32(at); s.dec = lef32(at + 4);
                }
                s.epoch = 2016.0;
                if (in_field(s.ra, s.dec, s.mag, ra0, dec0, r, mb, mf)) { if (cat_add(c, &s)) break; added++; }
            }
        }
    free(buf); free(idx); fclose(f);
    return added;
}

int cat_load_uast(Catalog *c, const char *dir, double ra, double dec, double radius, double mb, double mf) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int files = 0;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        char path[4096];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (l > 5 && !strcmp(e->d_name + l - 5, ".uast")) { if (read_starfile(c, path, 1, ra, dec, radius, mb, mf) >= 0) files++; }
        else if (!strcmp(e->d_name, "deep.bin")) { if (read_starfile(c, path, 0, ra, dec, radius, mb, mf) >= 0) files++; }
    }
    closedir(d);
    snprintf(c->name, sizeof c->name, _("Gaia DR3 (paquetes de Uranographia)"));
    snprintf(c->mag_band, sizeof c->mag_band, "V");
    c->has_pm = 0;
    return files ? c->n : -1;
}

/* ------------------------------------------------------------------ tables */

static int split(char *line, char **f, int max) {
    int n = 0;
    char *p = line;
    int tabs = strchr(line, '\t') != NULL, commas = !tabs && strchr(line, ',') != NULL, semis = !tabs && !commas && strchr(line, ';');
    while (*p && n < max) {
        while (!tabs && !commas && !semis && (*p == ' ')) p++;
        if (!*p) break;
        f[n++] = p;
        char sep = tabs ? '\t' : commas ? ',' : semis ? ';' : ' ';
        char *q = strchr(p, sep);
        if (!q) { p += strlen(p); break; }
        *q = 0; p = q + 1;
    }
    for (int i = 0; i < n; i++) {
        while (*f[i] == ' ' || *f[i] == '"') f[i]++;
        size_t l = strlen(f[i]);
        while (l && (f[i][l - 1] == ' ' || f[i][l - 1] == '"' || f[i][l - 1] == '\r' || f[i][l - 1] == '\n')) f[i][--l] = 0;
    }
    return n;
}

static int is_number(const char *s, double *v) {
    if (!s || !*s) return 0;
    char *e; errno = 0;
    double d = strtod(s, &e);
    while (*e == ' ') e++;
    if (e == s || *e || errno) return 0;
    *v = d;
    return 1;
}

static int col_index(char **f, int n, const char *const *names) {
    for (int k = 0; names[k]; k++)
        for (int i = 0; i < n; i++) if (!strcasecmp(f[i], names[k])) return i;
    return -1;
}

static const char *const RA_NAMES[] = { "RA_ICRS", "ra", "RAJ2000", "RA_deg", "RAdeg", "alpha", NULL };
static const char *const DE_NAMES[] = { "DE_ICRS", "dec", "DEJ2000", "DE_deg", "DEdeg", "delta", NULL };
static const char *const MAG_NAMES[] = { "Gmag", "phot_g_mean_mag", "mag", "Vmag", "Rmag", "f.mag", "rmag", "vmag", NULL };
static const char *const PMRA_NAMES[] = { "pmRA", "pmra", NULL };
static const char *const PMDE_NAMES[] = { "pmDE", "pmdec", NULL };
static const char *const BP_NAMES[] = { "BPmag", "phot_bp_mean_mag", "bp", NULL };
static const char *const RP_NAMES[] = { "RPmag", "phot_rp_mean_mag", "rp", NULL };
static const char *const BPRP_NAMES[] = { "BP-RP", "bp_rp", "bprp", NULL };

static int parse_rows(Catalog *c, char *text, double ra0, double dec0, double r, double mb, double mf, int vizier) {
    char *f[64];
    int cra = -1, cde = -1, cmag = -1, cpa = -1, cpd = -1, cbp = -1, crp = -1, cbr = -1, have_cols = 0, skip = 0, got = 0;
    char *save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        if (l && line[l - 1] == '\r') line[--l] = 0;
        if (!l || line[0] == '#') continue;
        if (skip) { skip--; continue; }
        char copy[4096];
        snprintf(copy, sizeof copy, "%s", line);
        int n = split(copy, f, 64);
        if (n < 3) continue;
        if (!have_cols) {
            double v;
            if (!is_number(f[0], &v)) {
                /* a header line with column names */
                cra = col_index(f, n, RA_NAMES); cde = col_index(f, n, DE_NAMES); cmag = col_index(f, n, MAG_NAMES);
                cpa = col_index(f, n, PMRA_NAMES); cpd = col_index(f, n, PMDE_NAMES);
                cbp = col_index(f, n, BP_NAMES); crp = col_index(f, n, RP_NAMES); cbr = col_index(f, n, BPRP_NAMES);
                if (cmag >= 0) {
                    /* band from the column name: Gmag -> G, Vmag -> V, phot_g_mean_mag -> G, mag -> ? */
                    const char *m = f[cmag];
                    if (!strncasecmp(m, "phot_g", 6)) m = "G";
                    size_t ml = strlen(m);
                    if (ml > 3 && !strcasecmp(m + ml - 3, "mag")) snprintf(c->mag_band, sizeof c->mag_band, "%.*s", (int)(ml - 3), m);
                    else if (!strcasecmp(m, "mag")) snprintf(c->mag_band, sizeof c->mag_band, "?");
                    else snprintf(c->mag_band, sizeof c->mag_band, "%.3s", m);
                }
                if (cra < 0 || cde < 0) { cra = 0; cde = 1; }
                if (cmag < 0) cmag = 2;
                have_cols = 1;
                if (vizier) skip = 2;     /* VizieR: a line of units and a line of dashes follow */
                continue;
            }
            cra = 0; cde = 1; cmag = 2; have_cols = 1;
        }
        if (n <= cra || n <= cde) continue;
        CatStar s = { 0 };
        double v;
        if (!is_number(f[cra], &s.ra) || !is_number(f[cde], &s.dec)) continue;
        s.mag = (n > cmag && is_number(f[cmag], &v)) ? v : 99;
        if (cpa >= 0 && n > cpa && is_number(f[cpa], &v)) s.pmra = v;
        if (cpd >= 0 && n > cpd && is_number(f[cpd], &v)) s.pmdec = v;
        double b, rr;
        if (cbr >= 0 && n > cbr && is_number(f[cbr], &v)) { s.bprp = v; s.has_color = 1; }
        else if (cbp >= 0 && crp >= 0 && n > cbp && n > crp && is_number(f[cbp], &b) && is_number(f[crp], &rr)) { s.bprp = b - rr; s.has_color = 1; }
        /* colours mean something only next to a Gaia G */
        if (s.has_color && strcmp(c->mag_band, "G")) s.has_color = 0;
        if (s.has_color) c->has_color = 1;
        s.epoch = vizier ? 2016.0 : 2000.0;
        if (s.pmra != 0 || s.pmdec != 0) c->has_pm = 1;
        if (s.ra < 0 || s.ra >= 360 || s.dec < -90 || s.dec > 90) continue;
        if (r > 0 && !in_field(s.ra, s.dec, s.mag, ra0, dec0, r, mb, mf)) continue;
        if (r <= 0 && (s.mag < mb || s.mag > mf)) continue;
        if (cat_add(c, &s)) break;
        got++;
    }
    return got;
}

int cat_parse_vizier_tsv(Catalog *c, const char *text, double mb, double mf) {
    char *t = strdup(text);
    if (!t) return -1;
    snprintf(c->mag_band, sizeof c->mag_band, "G");
    int n = parse_rows(c, t, 0, 0, 0, mb, mf, 1);
    free(t);
    return n;
}

static char *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    struct stat st;
    if (fstat(fileno(f), &st) || st.st_size > (1 << 28)) { fclose(f); return NULL; }
    char *b = malloc((size_t)st.st_size + 1);
    if (b && fread(b, 1, (size_t)st.st_size, f) != (size_t)st.st_size) { free(b); b = NULL; }
    if (b) { b[st.st_size] = 0; if (len) *len = (size_t)st.st_size; }
    fclose(f);
    return b;
}

int cat_load_table(Catalog *c, const char *path, double ra, double dec, double radius, double mb, double mf) {
    char *t = slurp(path, NULL);
    if (!t) return -1;
    const char *b = strrchr(path, '/');
    snprintf(c->name, sizeof c->name, "%s", b ? b + 1 : path);
    snprintf(c->mag_band, sizeof c->mag_band, "G");
    int vizier = strstr(t, "#RESOURCE") != NULL || strstr(t, "VizieR") != NULL;
    int n = parse_rows(c, t, ra, dec, radius, mb, mf, vizier);
    free(t);
    return n;
}

/* ------------------------------------------------------------------ VizieR */

static int run(char *const argv[]) {
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int fd = open("/dev/null", 0);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
        execvp(argv[0], argv);
        _exit(127);
    }
    int st;
    while (waitpid(p, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void mkdirs(const char *dir) {
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

int cat_fetch_gaia(Catalog *c, const char *server, const char *cachedir, double ra, double dec, double radius,
                   double mb, double mf, int timeout_s, char *err, size_t errlen) {
    char cache[4096], tmp[4200], url[1024], tos[16];
    mkdirs(cachedir);
    snprintf(cache, sizeof cache, "%s/gaiadr3c_%.4f_%+.4f_r%.1f_m%.1f-%.1f.tsv", cachedir, ra, dec, radius * 60, mb, mf);
    snprintf(c->name, sizeof c->name, "Gaia DR3");
    snprintf(c->mag_band, sizeof c->mag_band, "G");
    struct stat st;
    if (stat(cache, &st) || st.st_size < 200) {
        snprintf(url, sizeof url, "https://%s/viz-bin/asu-tsv?-source=I/355/gaiadr3&-c=%.6f%%20%s%.6f&-c.rm=%.2f"
                 "&-out=RA_ICRS,DE_ICRS,pmRA,pmDE,Gmag,BPmag,RPmag&-out.max=100000&-sort=Gmag&Gmag=%.2f..%.2f",
                 server, ra, dec < 0 ? "-" : "%2B", fabs(dec), radius * 60, mb, mf);
        snprintf(tmp, sizeof tmp, "%s.part", cache);
        snprintf(tos, sizeof tos, "%d", timeout_s);
        char *curl[] = { "curl", "-s", "-f", "-L", "--max-time", tos, "-o", tmp, url, NULL };
        char *wget[] = { "wget", "-q", "-T", tos, "-O", tmp, url, NULL };
        int r = run(curl);
        if (r == 127 || r < 0) r = run(wget);
        if (r == 127) { snprintf(err, errlen, _("no se encontró curl ni wget")); unlink(tmp); return -1; }
        if (r != 0) { snprintf(err, errlen, _("VizieR (%s) no respondió (¿sin conexión?)"), server); unlink(tmp); return -1; }
        size_t len;
        char *t = slurp(tmp, &len);
        if (!t || !strstr(t, "RA_ICRS")) {
            snprintf(err, errlen, _("VizieR (%s) devolvió algo que no es una tabla"), server);
            free(t); unlink(tmp); return -1;
        }
        free(t);
        if (rename(tmp, cache)) { snprintf(err, errlen, _("no se pudo guardar en %s"), cachedir); unlink(tmp); return -1; }
    }
    char *t = slurp(cache, NULL);
    if (!t) { snprintf(err, errlen, _("no se pudo leer %s"), cache); return -1; }
    int n = parse_rows(c, t, ra, dec, radius, mb, mf, 1);
    free(t);
    c->has_pm = 1;
    if (n <= 0) { snprintf(err, errlen, _("VizieR no tiene estrellas en ese campo y rango de magnitudes")); unlink(cache); return -1; }
    return n;
}
