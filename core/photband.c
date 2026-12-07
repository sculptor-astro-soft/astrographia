/* Sculptor Astro Core — photometric bands. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "photband.h"
#include "gettext.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* the filter name, lower case, without spaces, quotes, dashes and the word "filter" */
static void norm(const char *in, char *out, int len) {
    int k = 0;
    for (const char *p = in ? in : ""; *p && k < len - 1; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '\'' || c == '"' || c == '-' || c == '_' || c == '.' || c == '(' || c == ')') continue;
        out[k++] = (char)tolower(c);
    }
    out[k] = 0;
    char *w = strstr(out, "filter");
    if (w) memmove(w, w + 6, strlen(w + 6) + 1);
    w = strstr(out, "filtro");
    if (w) memmove(w, w + 6, strlen(w + 6) + 1);
}

static int is(const char *s, const char *const *list) {
    for (int i = 0; list[i]; i++) if (!strcmp(s, list[i])) return 1;
    return 0;
}

char filter_band(const char *filter, char clear_band, FilterKind *kind) {
    char f[64], raw[64];
    norm(filter, f, sizeof f);
    /* the case matters for single letters: "R" is Cousins, "r'" is SDSS */
    int k = 0;
    for (const char *p = filter ? filter : ""; *p && k < 63; p++) if (*p != ' ' && *p != '\'' && *p != '"') raw[k++] = *p;
    raw[k] = 0;
    int prime = filter && strchr(filter, '\'') != NULL;
    FilterKind kd = FILT_CLEAR;
    char b = 0;
    static const char *const CLEAR[] = { "", "c", "cl", "clear", "clr", "l", "lum", "luminance", "luminancia", "lrgb", "none",
                                         "no", "open", "empty", "unfiltered", "sinfiltro", "w", "white", "uv/ir", "uvir",
                                         "uvircut", "ircut", "ir/uv", "nofilter", "blank", NULL };
    static const char *const NARROW[] = { "ha", "halpha", "h", "hydrogenalpha", "oiii", "o3", "sii", "s2", "hb", "hbeta",
                                          "nii", "cn", "c2", "methane", "ch4", NULL };
    if (is(f, CLEAR)) kd = FILT_CLEAR;
    else if (is(f, NARROW) || strstr(f, "nm") || strstr(f, "alpha")) kd = FILT_NARROW;
    else if (!strcmp(f, "red") || !strcmp(f, "rojo")) { kd = FILT_RGB; b = 'R'; }
    else if (!strcmp(f, "green") || !strcmp(f, "verde")) { kd = FILT_RGB; b = 'V'; }
    else if (!strcmp(f, "blue") || !strcmp(f, "azul")) { kd = FILT_RGB; b = 'B'; }
    else {
        /* Johnson-Cousins and SDSS, with the usual decorations */
        static const struct { const char *name; char band; } BR[] = {
            { "v", 'V' }, { "johnsonv", 'V' }, { "bessellv", 'V' }, { "vj", 'V' }, { "vband", 'V' }, { "photv", 'V' },
            { "b", 'B' }, { "johnsonb", 'B' }, { "bessellb", 'B' }, { "bj", 'B' }, { "photb", 'B' },
            { "rc", 'R' }, { "cousinsr", 'R' }, { "bessellr", 'R' }, { "rj", 'R' }, { "photr", 'R' }, { "rband", 'R' },
            { "ic", 'I' }, { "cousinsi", 'I' }, { "besselli", 'I' }, { "photi", 'I' },
            { "sg", 'g' }, { "sloang", 'g' }, { "gp", 'g' }, { "sdssg", 'g' },
            { "sr", 'r' }, { "sloanr", 'r' }, { "rp", 'r' }, { "sdssr", 'r' },
            { "si", 'i' }, { "sloani", 'i' }, { "ip", 'i' }, { "sdssi", 'i' },
            { "sz", 'z' }, { "sloanz", 'z' }, { "zp", 'z' }, { "sdssz", 'z' },
            { "gaiag", 'G' }, { "g_gaia", 'G' },
            { NULL, 0 } };
        for (int i = 0; BR[i].name; i++) if (!strcmp(f, BR[i].name)) { b = BR[i].band; kd = FILT_BROAD; break; }
        if (!b && strlen(f) == 1) {
            /* one letter: upper case Johnson-Cousins, lower case (or with a prime) SDSS */
            char c = raw[0];
            if (prime || (c >= 'a' && c <= 'z')) {
                if (strchr("griz", tolower((unsigned char)c))) { b = (char)tolower((unsigned char)c); kd = FILT_BROAD; }
            } else if (c == 'R' || c == 'I') { b = c; kd = FILT_BROAD; }
            else if (c == 'G') { b = 'V'; kd = FILT_RGB; }   /* a lone "G" on a filter wheel is green */
        }
        if (!b) kd = FILT_UNKNOWN;
    }
    if (kd == FILT_CLEAR || kd == FILT_NARROW || kd == FILT_UNKNOWN) b = clear_band ? clear_band : 'G';
    if (kind) *kind = kd;
    return b;
}

void filter_label(const char *filter, char *out, int len) {
    FilterKind k;
    char b = filter_band(filter, 'G', &k);
    if (!filter || !*filter || k == FILT_CLEAR) { snprintf(out, (size_t)len, "%s", filter && *filter ? filter : _("sin filtro")); return; }
    if (k == FILT_RGB) { snprintf(out, (size_t)len, "%s (≈ %c)", filter, b); return; }
    snprintf(out, (size_t)len, "%s", filter);
}

/* coefficients in powers of x = BP - RP, Gaia DR3 documentation, Tables 5.8 (SDSS12) and 5.9 (Johnson-Cousins):
 * G - X = c0 + c1 x + c2 x^2 + c3 x^3 + c4 x^4 */
static const struct { char band; double c[5]; double lo, hi; } REL[] = {
    { 'V', { -0.02704, 0.01424, -0.2156, 0.01426, 0 }, -0.5, 5.0 },
    { 'R', { -0.02275, 0.3961, -0.1243, -0.01396, 0.003775 }, 0.0, 4.0 },
    { 'I', { 0.01753, 0.76, -0.0991, 0, 0 }, -0.5, 4.5 },
    { 'g', { 0.2199, -0.6365, -0.1548, 0.0064, 0 }, 0.3, 3.0 },
    { 'r', { -0.09837, 0.08592, 0.1907, -0.1701, 0.02263 }, 0.0, 3.0 },
    { 'i', { -0.293, 0.6404, -0.09609, -0.002104, 0 }, 0.5, 2.0 },
};

int gaia_band_ok(char band) {
    if (band == 'G') return 1;
    for (size_t i = 0; i < sizeof REL / sizeof REL[0]; i++) if (REL[i].band == band) return 1;
    return 0;
}

int gaia_to_band(char band, double G, double x, double *m) {
    if (band == 'G') { *m = G; return 0; }
    for (size_t i = 0; i < sizeof REL / sizeof REL[0]; i++) {
        if (REL[i].band != band) continue;
        if (x < REL[i].lo || x > REL[i].hi) return -1;
        const double *c = REL[i].c;
        double d = c[0] + x * (c[1] + x * (c[2] + x * (c[3] + x * c[4])));
        *m = G - d;
        return 0;
    }
    return -1;
}
