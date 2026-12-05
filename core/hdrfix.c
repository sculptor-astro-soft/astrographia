/* hdrfix — FITS header sanitization. See hdrfix.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "hdrfix.h"
#include "gettext.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* the values are cut to the width of a card on purpose */
#if defined(__GNUC__) && __GNUC__ >= 7
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)

/* ------------------------------------------------------------------ cards */

static void key_of(const char *c, char kw[9]) {
    memcpy(kw, c, 8); kw[8] = 0;
    for (int i = 7; i >= 0 && kw[i] == ' '; i--) kw[i] = 0;
}

static int find(const Header *h, const char *key) {
    char kw[9];
    for (int i = 0; i < h->n; i++) {
        const char *c = HDR_CARD(h, i);
        key_of(c, kw);
        if (!strcmp(kw, key) && c[8] == '=') return i;
    }
    return -1;
}

/* Value of a card: strings unquoted and without trailing blanks. Returns 1 if found; *str = 1 if quoted. */
static int card_val(const char *c, char *out, size_t len, int *str) {
    const char *p = c + 10, *end = c + 80;
    size_t k = 0;
    while (p < end && *p == ' ') p++;
    if (str) *str = 0;
    if (p < end && *p == '\'') {
        if (str) *str = 1;
        p++;
        while (p < end) {
            if (*p == '\'') {
                if (p + 1 < end && p[1] == '\'') { if (k + 1 < len) out[k++] = '\''; p += 2; continue; }
                break;
            }
            if (k + 1 < len) out[k++] = *p;
            p++;
        }
    } else {
        while (p < end && *p != '/' && *p && k + 1 < len) out[k++] = *p++;
    }
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = 0;
    return 1;
}

static int get(const Header *h, const char *key, char *out, size_t len, int *str) {
    int i = find(h, key);
    if (i < 0) { if (len) out[0] = 0; return 0; }
    return card_val(HDR_CARD(h, i), out, len, str);
}

/* A number, quoted or not, with D exponents; *loose = 1 if it needed a decimal comma or had junk after it. */
static int to_num(const char *s, double *v, int *loose) {
    char b[80];
    size_t k = 0;
    int comma = 0;
    while (*s == ' ') s++;
    for (; *s && k + 1 < sizeof b; s++) {
        char c = *s;
        if (c == 'D' || c == 'd') c = 'E';
        if (c == ',') { c = '.'; comma = 1; }
        b[k++] = c;
    }
    b[k] = 0;
    char *e;
    double d = strtod(b, &e);
    if (e == b || !isfinite(d)) return 0;
    while (*e == ' ') e++;
    if (loose) *loose = comma || *e;
    *v = d;
    return 1;
}

static int get_num(const Header *h, const char *key, double *v) {
    char s[80];
    if (!get(h, key, s, sizeof s, NULL)) return 0;
    return to_num(s, v, NULL);
}

/* first of the keys that is present (and not blank); returns its index in keys[] or -1 */
static int first_of(const Header *h, const char *const *keys, char *out, size_t len, int *str) {
    for (int i = 0; keys[i]; i++)
        if (get(h, keys[i], out, len, str) && out[0]) return i;
    if (len) out[0] = 0;
    return -1;
}

static int blank(const char *s) {
    for (; *s; s++) if (*s != ' ') return 0;
    return 1;
}

/* ------------------------------------------------------------------ the list */

void hf_config_init(HfConfig *c) {
    memset(c, 0, sizeof *c);
    c->lat = c->lon = c->elev = NAN;
}

void hf_list_free(HfList *l) {
    free(l->it);
    l->it = NULL; l->n = l->cap = 0;
}

static HfItem *push(HfList *l, int kind, const char *key) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 32;
        HfItem *p = realloc(l->it, sizeof *p * (size_t)cap);
        if (!p) return NULL;
        l->it = p; l->cap = cap;
    }
    HfItem *it = &l->it[l->n++];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    it->on = kind != HF_NOTE;
    snprintf(it->key, sizeof it->key, "%s", key ? key : "");
    return it;
}

static void say(HfItem *it, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(it->reason, sizeof it->reason, fmt, ap);
    va_end(ap);
}

/* entries with a value */
static HfItem *put_str(HfList *l, int kind, const char *key, const char *val, const char *comment, const char *src) {
    HfItem *it = push(l, kind, key);
    if (!it) return NULL;
    snprintf(it->value, sizeof it->value, "%s", val);
    it->is_string = 1;
    snprintf(it->comment, sizeof it->comment, "%s", comment);
    snprintf(it->src, sizeof it->src, "%s", src);
    return it;
}

static HfItem *put_num(HfList *l, int kind, const char *key, const char *fmt, double v, const char *comment, const char *src) {
    HfItem *it = push(l, kind, key);
    if (!it) return NULL;
    snprintf(it->value, sizeof it->value, fmt, v);
    snprintf(it->comment, sizeof it->comment, "%s", comment);
    snprintf(it->src, sizeof it->src, "%s", src);
    return it;
}

static HfItem *note(HfList *l, const char *key) { return push(l, HF_NOTE, key); }

/* ------------------------------------------------------------------ time */

static double jd_cal(int y, int mo, int d, int h, int mi, double s) {
    if (mo <= 2) { y -= 1; mo += 12; }
    int a = y / 100, b = 2 - a + a / 4;
    return floor(365.25 * (y + 4716)) + floor(30.6001 * (mo + 1)) + d + (h + mi / 60.0 + s / 3600.0) / 24.0 + b - 1524.5;
}

static void cal_jd(double jd, int *y, int *mo, int *d, double *secs) {
    double z = floor(jd + 0.5), f = jd + 0.5 - z, a = z;
    if (z >= 2299161) { double al = floor((z - 1867216.25) / 36524.25); a = z + 1 + al - floor(al / 4); }
    double b = a + 1524, c = floor((b - 122.1) / 365.25), dd = floor(365.25 * c), e = floor((b - dd) / 30.6001);
    *d = (int)(b - dd - floor(30.6001 * e));
    *mo = (int)(e < 14 ? e - 1 : e - 13);
    *y = (int)(*mo > 2 ? c - 4716 : c - 4715);
    *secs = f * 86400.0;
}

/* "2026-12-01T02:11:00.000" (sep 'T') or only the time "02:11:00.000" (date 0), dec decimals of seconds */
static void fmt_time(double jd, int dec, int with_date, char *out, size_t len) {
    double scale = pow(10, dec);
    double jd0 = floor(jd - 0.5) + 0.5;
    double secs = floor((jd - jd0) * 86400.0 * scale + 0.5) / scale;
    if (secs >= 86400.0) { jd0 += 1; secs -= 86400.0; }
    int y, mo, d; double s0;
    cal_jd(jd0 + 1e-9, &y, &mo, &d, &s0);
    int hh = (int)(secs / 3600); secs -= hh * 3600.0;
    int mi = (int)(secs / 60); secs -= mi * 60.0;
    char t[32];
    if (dec) snprintf(t, sizeof t, "%02d:%02d:%0*.*f", hh, mi, dec + 3, dec, secs);
    else snprintf(t, sizeof t, "%02d:%02d:%02d", hh, mi, (int)floor(secs + 0.5));
    if (with_date) snprintf(out, len, "%04d-%02d-%02dT%s", y, mo, d, t);
    else snprintf(out, len, "%s", t);
}

/* A time of day "02:11:00.5", "02 11 00", "2:11"; returns the decimals of the seconds or -1 */
static int parse_tod(const char *s, int *h, int *mi, double *sec) {
    while (*s == ' ') s++;
    *sec = 0;
    char sep;
    int n = sscanf(s, "%d%c%d%c%lf", h, &sep, mi, &sep, sec);
    if (n < 3 || (sep != ':' && sep != ' ')) return -1;
    if (*h < 0 || *h > 23 || *mi < 0 || *mi > 59 || *sec < 0 || *sec >= 61) return -1;
    const char *dot = strchr(s, '.');
    if (!dot || n < 5) return 0;
    int dec = 0;
    for (dot++; isdigit((unsigned char)*dot); dot++) dec++;
    return dec > 3 ? 3 : dec;
}

typedef struct {
    int ok, has_time, dec;   /* dec: decimals of the seconds as written */
    int iso;                 /* already in the ISO form of FITS ('T', 4-digit year, no zone) */
    double jd;
} DateVal;

/* DATE-OBS in its many forms: ISO with T or space, with Z, old DD/MM/YY, YYYY/MM/DD, date only */
static DateVal parse_date(const char *s) {
    DateVal r = {0};
    int y, mo, d, h = 0, mi = 0, k = 0;
    double sec = 0;
    while (*s == ' ') s++;
    if ((s[4] == '-' || s[4] == '/') && (sscanf(s, "%4d-%2d-%2d%n", &y, &mo, &d, &k) == 3 || sscanf(s, "%4d/%2d/%2d%n", &y, &mo, &d, &k) == 3)) {
        r.iso = s[4] == '-';
    } else if (sscanf(s, "%2d/%2d/%2d%n", &d, &mo, &y, &k) == 3 && k == 8) {
        y += y < 50 ? 2000 : 1900;
        r.iso = 0;
    } else return r;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || y < 1800 || y > 2200) return r;
    const char *t = s + k;
    if (*t == 'T' || *t == ' ') {
        if (*t != 'T') r.iso = 0;
        int dec = parse_tod(t + 1, &h, &mi, &sec);
        if (dec < 0) return r;
        r.has_time = 1; r.dec = dec;
        const char *e = t + 1;
        while (*e && (isdigit((unsigned char)*e) || *e == ':' || *e == '.')) e++;
        while (*e == ' ') e++;
        if (*e) r.iso = 0;          /* Z, +00:00, comments... */
    } else if (*t) {
        r.iso = 0;
    }
    r.ok = 1;
    r.jd = jd_cal(y, mo, d, h, mi, sec);
    return r;
}

/* ------------------------------------------------------------------ angles */

int hf_parse_angle(const char *s, int is_string, int hours_if_sexa, double *deg) {
    while (*s == ' ') s++;
    if (!*s) return 0;
    int neg = 0;
    const char *p = s;
    if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
    while (*p == ' ') p++;
    double a = 0, b = 0, c = 0;
    char s1 = 0, s2 = 0;
    int n = sscanf(p, "%lf%c%lf%c%lf", &a, &s1, &b, &s2, &c);
    int sexa = n >= 3 && (s1 == ' ' || s1 == ':' || s1 == 'h' || s1 == 'd') && b >= 0 && b < 60;
    double v;
    if (sexa) {
        if (n < 5) c = 0;
        if (c < 0 || c >= 60) return 0;
        v = a + b / 60 + c / 3600;
        if (hours_if_sexa) v *= 15;
    } else {
        double x; int loose = 0;
        if (!to_num(p, &x, &loose) || loose) return 0;
        v = x;
        (void)is_string;
    }
    *deg = neg ? -v : v;
    return 1;
}

/* "+DD MM SS" (dec seconds decimals); hours: "HH MM SS.ss" without sign */
static void fmt_sexa(double v, int hours, int sign, int dec, char *out, size_t len) {
    int neg = v < 0;
    double a = fabs(v) / (hours ? 15.0 : 1.0);
    double scale = pow(10, dec);
    double tot = floor(a * 3600.0 * scale + 0.5) / scale;
    if (hours && tot >= 86400.0) tot -= 86400.0;
    int dd = (int)(tot / 3600); tot -= dd * 3600.0;
    int mm = (int)(tot / 60); tot -= mm * 60.0;
    char sg[2] = { sign ? (neg ? '-' : '+') : 0, 0 };
    if (dec) snprintf(out, len, "%s%02d %02d %0*.*f", sg, dd, mm, dec + 3, dec, tot);
    else snprintf(out, len, "%s%02d %02d %02d", sg, dd, mm, (int)floor(tot + 0.5));
}

/* ------------------------------------------------------------------ astronomy */

double hf_gmst_deg(double jd) {
    double t = (jd - 2451545.0) / 36525.0;
    double g = 280.46061837 + 360.98564736629 * (jd - 2451545.0) + t * t * (0.000387933 - t / 38710000.0);
    g = fmod(g, 360.0);
    return g < 0 ? g + 360 : g;
}

/* mean place from equinox e0 (Julian years) to the epoch of jd: Meeus 21.2 */
static void precess(double ra, double dec, double e0, double jd, double *ra1, double *dec1) {
    double jd0 = 2451545.0 + (e0 - 2000.0) * 365.25;
    double T = (jd0 - 2451545.0) / 36525.0, t = (jd - jd0) / 36525.0;
    double as = 1.0 / 3600 * D2R;
    double zeta = ((2306.2181 + 1.39656 * T - 0.000139 * T * T) * t + (0.30188 - 0.000344 * T) * t * t + 0.017998 * t * t * t) * as;
    double z = ((2306.2181 + 1.39656 * T - 0.000139 * T * T) * t + (1.09468 + 0.000066 * T) * t * t + 0.018203 * t * t * t) * as;
    double th = ((2004.3109 - 0.85330 * T - 0.000217 * T * T) * t - (0.42665 + 0.000217 * T) * t * t - 0.041833 * t * t * t) * as;
    double a = ra * D2R, d = dec * D2R;
    double A = cos(d) * sin(a + zeta);
    double B = cos(th) * cos(d) * cos(a + zeta) - sin(th) * sin(d);
    double C = sin(th) * cos(d) * cos(a + zeta) + cos(th) * sin(d);
    double r = atan2(A, B) + z;
    *ra1 = fmod(r * R2D + 720.0, 360.0);
    *dec1 = asin(C > 1 ? 1 : C < -1 ? -1 : C) * R2D;
}

void hf_altaz(double jd, double ra, double dec, double equinox, double lat, double lon,
              double *alt, double *az, double *ha_hours, double *lst_hours) {
    double r, d;
    precess(ra, dec, equinox, jd, &r, &d);
    double lst = fmod(hf_gmst_deg(jd) + lon + 720.0, 360.0);
    double H = lst - r;
    while (H > 180) H -= 360;
    while (H < -180) H += 360;
    double h = H * D2R, de = d * D2R, ph = lat * D2R;
    double sa = sin(ph) * sin(de) + cos(ph) * cos(de) * cos(h);
    double a = asin(sa > 1 ? 1 : sa < -1 ? -1 : sa);
    /* azimuth from the north through the east */
    double A = atan2(-cos(de) * sin(h), sin(de) * cos(ph) - cos(de) * sin(ph) * cos(h));
    if (alt) *alt = a * R2D;
    if (az) *az = fmod(A * R2D + 360.0, 360.0);
    if (ha_hours) *ha_hours = H / 15.0;
    if (lst_hours) *lst_hours = lst / 15.0;
}

/* Hardie (1962) above 10°, Kasten & Young (1989) below; NaN under the horizon */
double hf_airmass(double alt) {
    if (!(alt > 0)) return NAN;
    if (alt >= 10) {
        double s = 1.0 / sin(alt * D2R) - 1.0;
        return s + 1.0 - 0.0018167 * s - 0.002875 * s * s - 0.0008083 * s * s * s;
    }
    return 1.0 / (sin(alt * D2R) + 0.50572 * pow(alt + 6.07995, -1.6364));
}

/* Light time from the Earth to the Sun along the direction of the star (days): HJD = JD + this.
 * Sun of Meeus ch. 25 (0.01°), its longitude taken back to J2000 so it matches the star. */
double hf_helio_corr_days(double jd, double ra, double dec) {
    double T = (jd - 2451545.0) / 36525.0;
    double L0 = 280.46646 + 36000.76983 * T + 0.0003032 * T * T;
    double M = (357.52911 + 35999.05029 * T - 0.0001537 * T * T) * D2R;
    double e = 0.016708634 - 0.000042037 * T - 0.0000001267 * T * T;
    double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * sin(M) + (0.019993 - 0.000101 * T) * sin(2 * M) + 0.000289 * sin(3 * M);
    double lam = (L0 + C - 1.3971 * T - 0.0003 * T * T) * D2R;     /* true longitude, J2000 equinox */
    double nu = M + C * D2R;
    double R = 1.000001018 * (1 - e * e) / (1 + e * cos(nu));
    double eps = 23.4392911 * D2R;
    /* geocentric Sun; the Earth seen from the Sun is the opposite */
    double sx = R * cos(lam), sy = R * cos(eps) * sin(lam), sz = R * sin(eps) * sin(lam);
    double a = ra * D2R, d = dec * D2R;
    double ux = cos(d) * cos(a), uy = cos(d) * sin(a), uz = sin(d);
    double dot = -(sx * ux + sy * uy + sz * uz);
    return dot * 499.004784 / 86400.0;
}

/* ------------------------------------------------------------------ the analysis */

static const char *const K_TIME[] = { "TIME-OBS", "UT", "UTSTART", "UT-START", "UTC", "TIME", "UT-OBS", NULL };
static const char *const K_EXP[] = { "EXPTIME", "EXPOSURE", "XPOSURE", "ITIME", "EXP_TIME", "EXPOS", "TELAPSE", NULL };

/* the numeric keywords that programs read as numbers: a quoted value or a decimal comma gets fixed */
static const char *const K_NUMERIC[] = { "EXPTIME", "EXPOSURE", "AIRMASS", "CCD-TEMP", "SET-TEMP", "XBINNING", "YBINNING",
    "XPIXSZ", "YPIXSZ", "EGAIN", "FOCALLEN", "APTDIA", "JD", "MJD-OBS", "EQUINOX", "GAIN", "RDNOISE", NULL };

static int is_west_long_key(const char *k) { return !strcmp(k, "LONGITUD") || !strcmp(k, "LONG-OBS"); }

/* the time of day in the header, apart from DATE-OBS */
static int extra_time(const Header *h, int *which, int *hh, int *mi, double *sec, char *raw, size_t rawlen) {
    for (int i = 0; K_TIME[i]; i++) {
        if (!get(h, K_TIME[i], raw, rawlen, NULL) || !raw[0]) continue;
        if (parse_tod(raw, hh, mi, sec) >= 0) { *which = i; return 1; }
    }
    return 0;
}

static void normalize_imagetyp(const char *in, char *out, size_t len) {
    char l[40]; size_t k = 0;
    for (; *in && k + 1 < sizeof l; in++) l[k++] = (char)tolower((unsigned char)*in);
    l[k] = 0;
    if (strstr(l, "bias") || strstr(l, "zero") || strstr(l, "offset")) snprintf(out, len, "Bias Frame");
    else if (strstr(l, "dark")) snprintf(out, len, "Dark Frame");
    else if (strstr(l, "flat")) snprintf(out, len, "Flat Field");
    else if (strstr(l, "light") || strstr(l, "object") || strstr(l, "sci")) snprintf(out, len, "Light Frame");
    else out[0] = 0;
}

void hf_analyze(const Header *hd, int w, int hgt, const HfConfig *cfg, HfList *L) {
    char v[80], v2[80];
    int str = 0;
    HfItem *it;

    /* --- repeated keywords with different values */
    for (int i = 0; i < hd->n; i++) {
        const char *c = HDR_CARD(hd, i);
        if (c[8] != '=') continue;
        char k[9]; key_of(c, k);
        if (!k[0]) continue;
        int first = 1;
        for (int j = 0; j < i && first; j++) {
            char k2[9]; key_of(HDR_CARD(hd, j), k2);
            if (!strcmp(k, k2) && HDR_CARD(hd, j)[8] == '=') first = 0;
        }
        if (!first) continue;
        card_val(c, v, sizeof v, NULL);
        for (int j = i + 1; j < hd->n; j++) {
            char k2[9]; key_of(HDR_CARD(hd, j), k2);
            if (strcmp(k, k2) || HDR_CARD(hd, j)[8] != '=') continue;
            card_val(HDR_CARD(hd, j), v2, sizeof v2, NULL);
            if (strcmp(v, v2)) {
                it = note(L, k);
                if (it) say(it, _("%s aparece dos veces con valores distintos («%s» y «%s»); los programas leen el primero."), k, v, v2);
                break;
            }
        }
    }

    /* --- numbers written as text or with a decimal comma */
    for (int i = 0; K_NUMERIC[i]; i++) {
        int idx = find(hd, K_NUMERIC[i]);
        if (idx < 0) continue;
        card_val(HDR_CARD(hd, idx), v, sizeof v, &str);
        double x; int loose = 0;
        if (!v[0] || !to_num(v, &x, &loose)) continue;
        if (!str && !loose) continue;
        char *cm = strchr(HDR_CARD(hd, idx) + 10, '/');
        char com[48] = "";
        if (cm && !str) snprintf(com, sizeof com, "%.47s", cm + 1);
        else if (str) {          /* comment after the closing quote */
            const char *q = strchr(HDR_CARD(hd, idx) + 11, '\'');
            if (q) { const char *sl = strchr(q, '/'); if (sl) snprintf(com, sizeof com, "%.47s", sl + 1); }
        }
        char *pc = com; while (*pc == ' ') pc++;
        it = put_num(L, HF_FIX, K_NUMERIC[i], (fabs(x - round(x)) < 1e-12 && fabs(x) < 1e9) ? "%.0f" : "%.10g", x, pc, K_NUMERIC[i]);
        if (it) {
            snprintf(it->old, sizeof it->old, "%s%s%s", str ? "'" : "", v, str ? "'" : "");
            say(it, _("%s está escrito como texto o con coma decimal («%s»); muchos programas no lo leen como número."), K_NUMERIC[i], v);
        }
    }

    /* --- exposure */
    double exptime = NAN;
    int ke = -1;
    for (int i = 0; K_EXP[i]; i++) {
        double x;
        if (get_num(hd, K_EXP[i], &x) && x >= 0 && x < 1e6) { exptime = x; ke = i; break; }
    }
    if (ke > 0) {
        it = put_num(L, HF_ADD, "EXPTIME", "%.6g", exptime, "[s] Exposure time", K_EXP[ke]);
        if (it) say(it, _("Falta EXPTIME, el tiempo de exposición estándar: se toma de %s (%g s)."), K_EXP[ke], exptime);
    } else if (ke < 0) {
        it = note(L, "EXPTIME");
        if (it) say(it, _("No hay tiempo de exposición (EXPTIME ni EXPOSURE): la hora a mitad de la exposición no se puede saber."));
    }
    double e1, e2;
    if (get_num(hd, "EXPTIME", &e1) && get_num(hd, "EXPOSURE", &e2) && fabs(e1 - e2) > 0.01 * fmax(1, e1)) {
        it = note(L, "EXPOSURE");
        if (it) say(it, _("EXPTIME (%g s) y EXPOSURE (%g s) no coinciden; se usa EXPTIME."), e1, e2);
    }
    if (ke >= 0 && exptime > 7200) {
        it = note(L, K_EXP[ke]);
        if (it) say(it, _("%s = %g s es mucho: ¿está en milisegundos?"), K_EXP[ke], exptime);
    }

    /* --- date and time of the start */
    double jd0 = NAN;          /* start of the exposure, UTC */
    int dec = 0;
    const char *date_src = "DATE-OBS";
    int has_date = get(hd, "DATE-OBS", v, sizeof v, NULL) && v[0];
    char dkey[9] = "DATE-OBS";
    if (!has_date && get(hd, "DATE_OBS", v, sizeof v, NULL) && v[0]) { has_date = 1; strcpy(dkey, "DATE_OBS"); date_src = "DATE_OBS"; }
    int tw = -1, th = 0, tm = 0;
    double ts = 0;
    char traw[80];
    int has_tod = extra_time(hd, &tw, &th, &tm, &ts, traw, sizeof traw);
    if (has_date) {
        DateVal d = parse_date(v);
        if (!d.ok) {
            it = note(L, dkey);
            if (it) say(it, _("No se entiende la fecha de %s («%s»)."), dkey, v);
        } else {
            double jd = d.jd;
            dec = d.dec;
            int date_only = !d.has_time;
            if (date_only && has_tod) {
                int tdec = parse_tod(traw, &th, &tm, &ts);
                jd += (th + tm / 60.0 + ts / 3600.0) / 24.0;
                dec = tdec < 0 ? 0 : tdec;
            }
            if (date_only && !has_tod) {
                it = note(L, dkey);
                if (it) say(it, _("%s tiene solo la fecha y no hay hora (TIME-OBS, UT) en la cabecera."), dkey);
            } else {
                jd0 = jd;
                if (!d.iso || date_only || strcmp(dkey, "DATE-OBS")) {
                    char iso[40];
                    fmt_time(jd0, dec, 1, iso, sizeof iso);
                    it = put_str(L, strcmp(dkey, "DATE-OBS") ? HF_ADD : HF_FIX, "DATE-OBS", iso,
                                 "UTC date-time of exposure start", date_only ? K_TIME[tw] : date_src);
                    if (it) {
                        if (strcmp(dkey, "DATE-OBS")) say(it, _("Falta DATE-OBS; está como %s."), dkey);
                        else if (date_only) say(it, _("DATE-OBS tiene solo la fecha; la norma FITS pide fecha y hora juntas: se le agrega la hora de %s."), K_TIME[tw]);
                        else say(it, _("DATE-OBS no está en la forma de la norma FITS (AAAA-MM-DDThh:mm:ss)."));
                        snprintf(it->old, sizeof it->old, "%s", v);
                    }
                }
                if (d.has_time && has_tod) {
                    double t2 = floor(d.jd - 0.5) + 0.5 + (th + tm / 60.0 + ts / 3600.0) / 24.0;
                    double diff = fabs(t2 - d.jd) * 86400.0;
                    if (diff > 43200) diff = 86400 - diff;
                    if (diff > 1.5) {
                        it = note(L, K_TIME[tw]);
                        if (it) say(it, _("La hora de DATE-OBS y la de %s difieren en %.0f s; se usa DATE-OBS."), K_TIME[tw], diff);
                    }
                }
            }
        }
    } else {
        /* no DATE-OBS: from the other ways of saying it */
        double x;
        const char *src = NULL;
        if (get(hd, "DATE-BEG", v, sizeof v, NULL) && parse_date(v).ok && parse_date(v).has_time) { jd0 = parse_date(v).jd; dec = parse_date(v).dec; src = "DATE-BEG"; }
        else if (get(hd, "DATE-AVG", v, sizeof v, NULL) && parse_date(v).ok && parse_date(v).has_time && isfinite(exptime)) {
            jd0 = parse_date(v).jd - exptime / 172800.0; dec = 3; src = "DATE-AVG, EXPTIME"; }
        else if (get_num(hd, "MJD-OBS", &x) && x > 15000) { jd0 = x + 2400000.5; dec = 3; src = "MJD-OBS"; }
        else if (get_num(hd, "JD", &x) && x > 2.4e6) { jd0 = x; dec = 1; src = "JD"; }
        if (src) {
            char iso[40];
            fmt_time(jd0, dec, 1, iso, sizeof iso);
            it = put_str(L, HF_ADD, "DATE-OBS", iso, "UTC date-time of exposure start", src);
            if (it) say(it, _("Falta DATE-OBS, la fecha y hora del comienzo: se calcula de %s."), src);
        } else {
            it = note(L, "DATE-OBS");
            if (it) say(it, _("No hay fecha ni hora de la observación (DATE-OBS, MJD-OBS, JD)."));
        }
    }
    if (isfinite(jd0) && cfg->date_is_mid && isfinite(exptime)) {
        jd0 -= exptime / 172800.0;
        it = note(L, "DATE-OBS");
        if (it) say(it, _("En Preferencias DATE-OBS es la mitad de la exposición (la norma FITS dice el comienzo): lo que se agrega usa el comienzo = DATE-OBS − EXPTIME/2."));
    }
    double jdm = isfinite(jd0) ? jd0 + (isfinite(exptime) ? exptime : 0) / 172800.0 : NAN;

    if (isfinite(jd0)) {
        char t[40];
        if (find(hd, "UT") < 0) {
            fmt_time(jd0, dec, 0, t, sizeof t);
            it = put_str(L, HF_ADD, "UT", t, "UTC time of exposure start", "DATE-OBS");
            if (it) say(it, _("Falta UT, la hora del comienzo (la leen IRAF y otros programas): sale de DATE-OBS."));
        }
        if (find(hd, "JD") < 0) {
            it = put_num(L, HF_ADD, "JD", "%.6f", jd0, "JD (UTC) of exposure start", "DATE-OBS");
            if (it) say(it, _("Falta JD, la fecha juliana del comienzo."));
        }
        if (find(hd, "MJD-OBS") < 0) {
            it = put_num(L, HF_ADD, "MJD-OBS", "%.6f", jd0 - 2400000.5, "MJD (UTC) of exposure start", "DATE-OBS");
            if (it) say(it, _("Falta MJD-OBS, la fecha juliana modificada del comienzo (norma FITS)."));
        }
        if (isfinite(exptime) && find(hd, "DATE-AVG") < 0) {
            fmt_time(jdm, dec > 1 ? dec : 1, 1, t, sizeof t);
            it = put_str(L, HF_ADD, "DATE-AVG", t, "UTC date-time of mid-exposure", "DATE-OBS, EXPTIME");
            if (it) say(it, _("Falta DATE-AVG, la hora a mitad de la exposición (norma FITS): DATE-OBS + EXPTIME/2."));
        }
        if (find(hd, "TIMESYS") < 0) {
            it = put_str(L, HF_ADD, "TIMESYS", "UTC", "Time scale of the dates", "convention");
            if (it) say(it, _("Falta TIMESYS: las horas de la cabecera son UTC."));
        }
        time_t now = time(NULL);
        double jd_now = 2440587.5 + (double)now / 86400.0;
        if (jd0 > jd_now + 1) {
            it = note(L, "DATE-OBS");
            if (it) say(it, _("La fecha es posterior a hoy: ¿el reloj de la computadora de la cámara estaba mal?"));
        }
        int y, mo, d; double s;
        cal_jd(jd0, &y, &mo, &d, &s);
        if (y < 1995) {
            it = note(L, "DATE-OBS");
            if (it) say(it, _("La fecha es del año %d: ¿el reloj de la cámara sin configurar?"), y);
        }
    }

    /* --- site */
    double lat = NAN, lon = NAN, elev = NAN;
    char site_src[64] = "";
    int maxim_unset = 0;
    {
        static const char *const KLAT[] = { "SITELAT", "OBSGEO-B", "LAT-OBS", "LATITUDE", "OBSLAT", NULL };
        static const char *const KLON[] = { "SITELONG", "OBSGEO-L", "LONG-OBS", "LONGITUD", "OBSLONG", NULL };
        static const char *const KELE[] = { "SITEELEV", "OBSGEO-H", "ALT-OBS", "ALTITUDE", "OBSALT", NULL };
        int i = first_of(hd, KLAT, v, sizeof v, &str);
        int j = first_of(hd, KLON, v2, sizeof v2, NULL);
        double a, b;
        if (i >= 0 && j >= 0 && hf_parse_angle(v, str, 0, &a) && hf_parse_angle(v2, 1, 0, &b)) {
            if (fabs(a) < 1e-6 && fabs(b) < 1e-6) maxim_unset = 1;
            else if (is_west_long_key(KLON[j])) {
                /* NOAO wrote the longitude west positive; ESO east positive: only the Preferences can tell */
                if (isfinite(cfg->lon) && fabs(-b - cfg->lon) < 0.5) { lat = a; lon = -b; }
                else if (isfinite(cfg->lon) && fabs(b - cfg->lon) < 0.5) { lat = a; lon = b; }
                else {
                    it = note(L, KLON[j]);
                    if (it) say(it, _("%s = %s: en algunos observatorios se escribe positiva al oeste y en otros al este; sin el sitio en Preferencias no se puede saber cuál."), KLON[j], v2);
                }
            } else { lat = a; lon = b; }
            if (isfinite(lat)) snprintf(site_src, sizeof site_src, "%s, %s", KLAT[i], KLON[j]);
        }
        int k = first_of(hd, KELE, v, sizeof v, NULL);
        if (k >= 0 && to_num(v, &a, NULL) && a > -500 && a < 9000) elev = a;
        if (isfinite(lat) && (find(hd, "SITELAT") < 0 || find(hd, "SITELONG") < 0)) {
            char s1[24], s2[24];
            fmt_sexa(lat, 0, 1, 0, s1, sizeof s1);
            fmt_sexa(lon, 0, 1, 0, s2, sizeof s2);
            if (find(hd, "SITELAT") < 0 && (it = put_str(L, HF_ADD, "SITELAT", s1, "[deg] Site latitude", KLAT[i])))
                say(it, _("Falta SITELAT (latitud del sitio, como la escriben MaxIm y N.I.N.A.): sale de %s."), KLAT[i]);
            if (find(hd, "SITELONG") < 0 && (it = put_str(L, HF_ADD, "SITELONG", s2, "[deg] Site longitude, east +", KLON[j])))
                say(it, _("Falta SITELONG (longitud del sitio, positiva al este): sale de %s."), KLON[j]);
        }
        if (isfinite(elev) && k > 0 && find(hd, "SITEELEV") < 0 && (it = put_num(L, HF_ADD, "SITEELEV", "%.0f", elev, "[m] Site elevation", KELE[k])))
            say(it, _("Falta SITEELEV (altura del sitio): sale de %s."), KELE[k]);
    }
    if (!isfinite(lat) && isfinite(cfg->lat) && isfinite(cfg->lon)) {
        char s1[24], s2[24];
        fmt_sexa(cfg->lat, 0, 1, 0, s1, sizeof s1);
        fmt_sexa(cfg->lon, 0, 1, 0, s2, sizeof s2);
        int kind = maxim_unset ? HF_FIX : HF_ADD;
        if ((it = put_str(L, kind, "SITELAT", s1, "[deg] Site latitude", "preferences"))) {
            if (maxim_unset) { get(hd, "SITELAT", it->old, sizeof it->old, NULL); say(it, _("SITELAT y SITELONG están en 0 (el sitio no estaba configurado en el programa de captura): se ponen los de Preferencias.")); }
            else say(it, _("La cabecera no dice dónde se observó: la latitud sale de Preferencias."));
        }
        if ((it = put_str(L, kind, "SITELONG", s2, "[deg] Site longitude, east +", "preferences"))) {
            if (maxim_unset) { get(hd, "SITELONG", it->old, sizeof it->old, NULL); say(it, _("SITELONG en 0: se pone la de Preferencias.")); }
            else say(it, _("La longitud sale de Preferencias (positiva al este)."));
        }
        if (isfinite(cfg->elev) && find(hd, "SITEELEV") < 0 && !isfinite(elev) &&
            (it = put_num(L, HF_ADD, "SITEELEV", "%.0f", cfg->elev, "[m] Site elevation", "preferences")))
            say(it, _("La altura del sitio sale de Preferencias."));
        lat = cfg->lat; lon = cfg->lon;
        snprintf(site_src, sizeof site_src, "preferences");
        if (maxim_unset && find(hd, "AIRMASS") >= 0) {
            it = note(L, "AIRMASS");
            if (it) say(it, _("Con el sitio en 0, la masa de aire y la altura que escribió el programa de captura no sirven."));
        }
    } else if (isfinite(lat) && isfinite(cfg->lat) && isfinite(cfg->lon) &&
               (fabs(lat - cfg->lat) > 0.5 || fabs(remainder(lon - cfg->lon, 360.0)) > 0.5)) {
        it = note(L, "SITELONG");
        if (it) say(it, _("El sitio de la cabecera (%.2f°, %.2f°) no es el de Preferencias (%.2f°, %.2f°); se usa el de la cabecera."), lat, lon, cfg->lat, cfg->lon);
    } else if (!isfinite(lat) && !maxim_unset) {
        it = note(L, "SITELAT");
        if (it) say(it, _("No se sabe dónde se observó (ni en la cabecera ni en Preferencias): no se pueden calcular la altura ni la masa de aire."));
    }

    /* --- coordinates of the centre */
    double ra = NAN, de = NAN, equinox = 2000.0;
    char coord_src[48] = "";
    {
        double x;
        if (get_num(hd, "EQUINOX", &x) && x > 1800 && x < 2200) equinox = x;
        else if (get_num(hd, "EPOCH", &x) && x > 1800 && x < 2200) {
            equinox = x;
            if ((it = put_num(L, HF_ADD, "EQUINOX", "%.1f", x, "Equinox of the coordinates", "EPOCH")))
                say(it, _("Falta EQUINOX; el equinoccio está en EPOCH, que la norma FITS ya no usa."));
        }
        /* the WCS, if it is a plate solution, is the best centre */
        char ct[80];
        double cr1, cr2, cp1, cp2;
        if (w > 0 && hgt > 0 && get(hd, "CTYPE1", ct, sizeof ct, NULL) && strstr(ct, "RA---TAN") &&
            get_num(hd, "CRVAL1", &cr1) && get_num(hd, "CRVAL2", &cr2) && get_num(hd, "CRPIX1", &cp1) && get_num(hd, "CRPIX2", &cp2)) {
            double c11, c12, c21, c22, d1, d2, rot = 0;
            int ok = 1;
            if (get_num(hd, "CD1_1", &c11) && get_num(hd, "CD2_2", &c22)) {
                if (!get_num(hd, "CD1_2", &c12)) c12 = 0;
                if (!get_num(hd, "CD2_1", &c21)) c21 = 0;
            } else if (get_num(hd, "CDELT1", &d1) && get_num(hd, "CDELT2", &d2)) {
                double p11 = 1, p12 = 0, p21 = 0, p22 = 1;
                if (get_num(hd, "PC1_1", &p11)) { if (!get_num(hd, "PC1_2", &p12)) p12 = 0; if (!get_num(hd, "PC2_1", &p21)) p21 = 0; if (!get_num(hd, "PC2_2", &p22)) p22 = 1; }
                else if (get_num(hd, "CROTA2", &rot)) { double c = cos(rot * D2R), s = sin(rot * D2R); p11 = c; p12 = -s * d2 / d1; p21 = s * d1 / d2; p22 = c; }
                c11 = d1 * p11; c12 = d1 * p12; c21 = d2 * p21; c22 = d2 * p22;
            } else ok = 0;
            if (ok) {
                double dx = (w + 1) / 2.0 - cp1, dy = (hgt + 1) / 2.0 - cp2;
                double xi = (c11 * dx + c12 * dy) * D2R, eta = (c21 * dx + c22 * dy) * D2R;
                double a0 = cr1 * D2R, d0 = cr2 * D2R;
                double den = cos(d0) - eta * sin(d0);
                ra = fmod((a0 + atan2(xi, den)) * R2D + 720.0, 360.0);
                de = atan2(sin(d0) + eta * cos(d0), sqrt(xi * xi + den * den)) * R2D;
                if (!(get_num(hd, "EQUINOX", &x) && x > 1800)) equinox = 2000.0;
                snprintf(coord_src, sizeof coord_src, "WCS");
            }
        }
        double r1, d1;
        int has_obj = get(hd, "OBJCTRA", v, sizeof v, &str) && hf_parse_angle(v, str, 1, &r1) &&
                      get(hd, "OBJCTDEC", v2, sizeof v2, NULL) && hf_parse_angle(v2, 1, 0, &d1);
        if (has_obj && (fabs(r1) > 1e-9 || fabs(d1) > 1e-9)) {
            if (!coord_src[0]) { ra = r1; de = d1; snprintf(coord_src, sizeof coord_src, "OBJCTRA, OBJCTDEC"); }
        } else has_obj = 0;
        double r2 = NAN, d2 = NAN;
        int s2 = 0;
        int has_radec = get(hd, "RA", v, sizeof v, &s2) && get(hd, "DEC", v2, sizeof v2, NULL);
        if (has_radec) {
            /* RA as a quoted sexagesimal string is in hours; as a number, in degrees (N.I.N.A., Siril) */
            double a, b;
            int sexa = strchr(v, ':') || strchr(v, ' ');
            if (hf_parse_angle(v, s2, 1, &a) && hf_parse_angle(v2, 1, 0, &b)) { r2 = a; d2 = b; }
            else has_radec = 0;
            if (has_radec && !sexa && s2 && a < 24.0 && find(hd, "OBJCTRA") < 0) {
                it = note(L, "RA");
                if (it) say(it, _("RA = «%s» no dice si está en horas o en grados; se toma en grados."), v);
            }
            if (has_radec && !coord_src[0]) { ra = r2; de = d2; snprintf(coord_src, sizeof coord_src, "RA, DEC"); }
        }
        if (!coord_src[0]) {
            static const char *const KR[] = { "TELRA", "OBJRA", "CAT-RA", "RA_OBJ", NULL };
            static const char *const KD[] = { "TELDEC", "OBJDEC", "CAT-DEC", "DEC_OBJ", NULL };
            for (int i = 0; KR[i]; i++)
                if (get(hd, KR[i], v, sizeof v, &str) && get(hd, KD[i], v2, sizeof v2, NULL) &&
                    hf_parse_angle(v, str, 1, &r1) && hf_parse_angle(v2, 1, 0, &d1)) {
                    ra = r1; de = d1; snprintf(coord_src, sizeof coord_src, "%s, %s", KR[i], KD[i]); break;
                }
        }
        if (coord_src[0] && !(fabs(de) <= 90)) { ra = de = NAN; coord_src[0] = 0; }
        if (coord_src[0]) {
            char sa[32], sd[32];
            fmt_sexa(ra, 1, 0, 2, sa, sizeof sa);
            fmt_sexa(de, 0, 1, 1, sd, sizeof sd);
            if (!has_obj) {
                if ((it = put_str(L, HF_ADD, "OBJCTRA", sa, "[hms] RA of image centre", coord_src)))
                    say(it, _("Falta OBJCTRA (ascensión recta del centro, la que leen Astrometrica y MaxIm): sale de %s."), coord_src);
                if ((it = put_str(L, HF_ADD, "OBJCTDEC", sd, "[dms] Dec of image centre", coord_src)))
                    say(it, _("Falta OBJCTDEC (declinación del centro): sale de %s."), coord_src);
            }
            if (!has_radec && find(hd, "RA") < 0 && find(hd, "DEC") < 0) {
                if ((it = put_num(L, HF_ADD, "RA", "%.6f", ra, "[deg] RA of image centre", coord_src)))
                    say(it, _("Falta RA (en grados, la leen N.I.N.A., Siril y ASTAP): sale de %s."), coord_src);
                if ((it = put_num(L, HF_ADD, "DEC", "%.6f", de, "[deg] Dec of image centre", coord_src)))
                    say(it, _("Falta DEC (en grados): sale de %s."), coord_src);
            }
            if (find(hd, "EQUINOX") < 0 && find(hd, "EPOCH") < 0 && strcmp(coord_src, "WCS")) {
                it = note(L, "EQUINOX");
                if (it) say(it, _("No hay EQUINOX: las coordenadas se toman como J2000 (algunos programas de captura escriben las del día)."));
            }
        } else {
            it = note(L, "OBJCTRA");
            if (it) say(it, _("No hay coordenadas del centro (OBJCTRA, RA ni WCS): sin ellas no se calculan la altura ni la masa de aire."));
        }
    }

    /* --- altitude, azimuth, hour angle, airmass, sidereal time, HJD */
    if (isfinite(jdm) && isfinite(lat) && isfinite(ra)) {
        double alt, az, ha, lst;
        hf_altaz(jdm, ra, de, equinox, lat, lon, &alt, &az, &ha, &lst);
        char src[64];
        snprintf(src, sizeof src, "%s, %s, DATE-OBS", coord_src, site_src);
        char s[32];
        if (alt < 0) {
            it = note(L, "OBJCTALT");
            if (it) say(it, _("Con esta hora, sitio y coordenadas el campo queda %.0f° bajo el horizonte: revisá si la hora es local y no UT, o el signo de la longitud."), -alt);
        } else {
            if (find(hd, "OBJCTALT") < 0) {
                snprintf(s, sizeof s, "%.4f", alt);
                if ((it = put_str(L, HF_ADD, "OBJCTALT", s, "[deg] Altitude at mid-exposure", src)))
                    say(it, _("Falta OBJCTALT, la altura del centro a mitad de la exposición: %.1f°."), alt);
            } else {
                double a0;
                if (get(hd, "OBJCTALT", v, sizeof v, NULL) && to_num(v, &a0, NULL) && fabs(a0 - alt) > 1.0) {
                    it = note(L, "OBJCTALT");
                    if (it) say(it, _("OBJCTALT dice %.1f° y con la hora, el sitio y las coordenadas da %.1f°."), a0, alt);
                }
            }
            if (find(hd, "OBJCTAZ") < 0) {
                snprintf(s, sizeof s, "%.4f", az);
                if ((it = put_str(L, HF_ADD, "OBJCTAZ", s, "[deg] Azimuth, N through E", src)))
                    say(it, _("Falta OBJCTAZ, el acimut del centro (desde el norte por el este): %.1f°."), az);
            }
            if (find(hd, "OBJCTHA") < 0) {
                snprintf(s, sizeof s, "%.4f", ha);
                if ((it = put_str(L, HF_ADD, "OBJCTHA", s, "[h] Hour angle at mid-exposure", src)))
                    say(it, _("Falta OBJCTHA, el ángulo horario del centro: %+.2f h."), ha);
            }
            double X = hf_airmass(alt);
            double X0;
            int had = get_num(hd, "AIRMASS", &X0);
            if (!had && isfinite(X)) {
                if ((it = put_num(L, HF_ADD, "AIRMASS", "%.4f", X, "Airmass at mid-exposure (Hardie)", src)))
                    say(it, _("Falta AIRMASS, la masa de aire a mitad de la exposición: %.3f."), X);
            } else if (had && maxim_unset && isfinite(X)) {
                if ((it = put_num(L, HF_FIX, "AIRMASS", "%.4f", X, "Airmass at mid-exposure (Hardie)", src))) {
                    snprintf(it->old, sizeof it->old, "%.4f", X0);
                    say(it, _("AIRMASS se calculó con el sitio en 0; con el de Preferencias da %.3f."), X);
                }
            } else if (had && isfinite(X) && fabs(X0 - X) > fmax(0.03, 0.02 * X)) {
                it = note(L, "AIRMASS");
                if (it) say(it, _("AIRMASS dice %.3f y a mitad de la exposición da %.3f (¿calculada al comienzo, o con otro sitio?)."), X0, X);
            }
            if (alt < 20) {
                it = note(L, "AIRMASS");
                if (it) say(it, _("El campo está a %.0f° de altura: la extinción y la refracción diferencial pesan."), alt);
            }
        }
        if (find(hd, "LST") < 0 && find(hd, "ST") < 0) {
            fmt_sexa(lst * 15.0, 1, 0, 0, s, sizeof s);
            for (char *p = s; *p; p++) if (*p == ' ') *p = ':';
            if ((it = put_str(L, HF_ADD, "LST", s, "Local sidereal time, mid-exp.", site_src)))
                say(it, _("Falta LST, el tiempo sidéreo local a mitad de la exposición."));
        }
        if (find(hd, "JD-HELIO") < 0 && find(hd, "HJD") < 0) {
            double hjd = jdm + hf_helio_corr_days(jdm, ra, de);
            snprintf(src, sizeof src, "DATE-OBS, EXPTIME, %s", coord_src);
            if ((it = put_num(L, HF_ADD, "JD-HELIO", "%.6f", hjd, "HJD (UTC) at mid-exposure", src)))
                say(it, _("Falta JD-HELIO, la fecha juliana heliocéntrica a mitad de la exposición (para curvas de luz)."));
        }
    } else if (isfinite(jdm) && isfinite(ra) && !isfinite(lat)) {
        /* already said that the site is missing */
    }

    /* --- camera and telescope */
    {
        static const char *const KBX[] = { "XBINNING", "BINX", "CCDXBIN", "XBIN", "HBIN", NULL };
        static const char *const KBY[] = { "YBINNING", "BINY", "CCDYBIN", "YBIN", "VBIN", NULL };
        int i = first_of(hd, KBX, v, sizeof v, NULL), j = first_of(hd, KBY, v2, sizeof v2, NULL);
        double bx, by;
        if (i > 0 && to_num(v, &bx, NULL) && find(hd, "XBINNING") < 0) {
            if ((it = put_num(L, HF_ADD, "XBINNING", "%.0f", bx, "Binning factor in width", KBX[i]))) say(it, _("Falta XBINNING: sale de %s."), KBX[i]);
        }
        if (j > 0 && to_num(v2, &by, NULL) && find(hd, "YBINNING") < 0) {
            if ((it = put_num(L, HF_ADD, "YBINNING", "%.0f", by, "Binning factor in height", KBY[j]))) say(it, _("Falta YBINNING: sale de %s."), KBY[j]);
        }
        if (i < 0 && get(hd, "CCDSUM", v, sizeof v, NULL) && sscanf(v, "%lf %lf", &bx, &by) == 2) {
            if ((it = put_num(L, HF_ADD, "XBINNING", "%.0f", bx, "Binning factor in width", "CCDSUM"))) say(it, _("Falta XBINNING: sale de CCDSUM («%s»)."), v);
            if ((it = put_num(L, HF_ADD, "YBINNING", "%.0f", by, "Binning factor in height", "CCDSUM"))) say(it, _("Falta YBINNING: sale de CCDSUM («%s»)."), v);
        }

        static const char *const KPX[] = { "XPIXSZ", "PIXSIZE1", "PIXSIZE", "PIXELSZ", "XPIXELSZ", "PIXSZ", NULL };
        static const char *const KPY[] = { "YPIXSZ", "PIXSIZE2", "PIXSIZE", "PIXELSZ", "YPIXELSZ", "PIXSZ", NULL };
        i = first_of(hd, KPX, v, sizeof v, NULL);
        j = first_of(hd, KPY, v2, sizeof v2, NULL);
        double px, py;
        if (i > 0 && to_num(v, &px, NULL) && px > 0.5 && px < 100) {
            if ((it = put_num(L, HF_ADD, "XPIXSZ", "%.4g", px, "[um] Pixel width, binned", KPX[i]))) say(it, _("Falta XPIXSZ (ancho del píxel en µm): sale de %s."), KPX[i]);
        }
        if (j > 0 && to_num(v2, &py, NULL) && py > 0.5 && py < 100 && find(hd, "YPIXSZ") < 0) {
            if ((it = put_num(L, HF_ADD, "YPIXSZ", "%.4g", py, "[um] Pixel height, binned", KPY[j]))) say(it, _("Falta YPIXSZ: sale de %s."), KPY[j]);
        }
        if (i < 0 && cfg->pixel_um > 0) {
            if ((it = put_num(L, HF_ADD, "XPIXSZ", "%.4g", cfg->pixel_um, "[um] Pixel width, binned", "preferences"))) say(it, _("Falta XPIXSZ: sale de Preferencias (%.2f µm)."), cfg->pixel_um);
            if ((it = put_num(L, HF_ADD, "YPIXSZ", "%.4g", cfg->pixel_um, "[um] Pixel height, binned", "preferences"))) say(it, _("Falta YPIXSZ: sale de Preferencias."));
        }

        double g;
        if (find(hd, "EGAIN") < 0) {
            if (get_num(hd, "GAIN", &g) && g > 0 && g < 30 && fabs(g - round(g)) > 1e-6) {
                if ((it = put_num(L, HF_ADD, "EGAIN", "%.4g", g, "[e-/ADU] Electronic gain", "GAIN"))) say(it, _("Falta EGAIN (ganancia en e⁻/ADU): GAIN = %g parece estar en e⁻/ADU."), g);
            } else if (cfg->gain > 0) {
                if ((it = put_num(L, HF_ADD, "EGAIN", "%.4g", cfg->gain, "[e-/ADU] Electronic gain", "preferences"))) say(it, _("Falta EGAIN (ganancia en e⁻/ADU): sale de Preferencias (%.2f)."), cfg->gain);
            } else if (get_num(hd, "GAIN", &g)) {
                it = note(L, "EGAIN");
                if (it) say(it, _("GAIN = %g es el ajuste de ganancia de la cámara, no e⁻/ADU; la ganancia en e⁻/ADU va en Preferencias."), g);
            }
        }

        static const char *const KT[] = { "CCD-TEMP", "CCD_TEMP", "CCDTEMP", "DET-TEMP", "DETTEMP", "TEMPERAT", "SENSTEMP", NULL };
        i = first_of(hd, KT, v, sizeof v, NULL);
        if (i > 0 && to_num(v, &g, NULL) && g > -150 && g < 60) {
            if ((it = put_num(L, HF_ADD, "CCD-TEMP", "%.2f", g, "[C] Sensor temperature", KT[i]))) say(it, _("Falta CCD-TEMP (temperatura del sensor): sale de %s."), KT[i]);
        }

        static const char *const KF[] = { "FOCALLEN", "FOCAL", "FOCLEN", "FOCALLENGTH", NULL };
        i = first_of(hd, KF, v, sizeof v, NULL);
        if (i > 0 && to_num(v, &g, NULL) && g > 0) {
            if ((it = put_num(L, HF_ADD, "FOCALLEN", "%.1f", g < 20 ? g * 1000 : g, "[mm] Focal length", KF[i])))
                say(it, _("Falta FOCALLEN (distancia focal en mm): sale de %s."), KF[i]);
        } else if (i < 0 && cfg->focal_mm > 0) {
            if ((it = put_num(L, HF_ADD, "FOCALLEN", "%.1f", cfg->focal_mm, "[mm] Focal length", "preferences"))) say(it, _("Falta FOCALLEN: sale de Preferencias (%.0f mm)."), cfg->focal_mm);
        } else if (i == 0 && to_num(v, &g, NULL) && g > 0 && g < 20) {
            if ((it = put_num(L, HF_FIX, "FOCALLEN", "%.1f", g * 1000, "[mm] Focal length", "FOCALLEN (m)"))) {
                snprintf(it->old, sizeof it->old, "%s", v);
                say(it, _("FOCALLEN = %s parece estar en metros; MaxIm y los demás la esperan en milímetros."), v);
            }
        }
        if (find(hd, "APTDIA") < 0) {
            if (get_num(hd, "APERTURE", &g) && g > 0) {
                if ((it = put_num(L, HF_ADD, "APTDIA", "%.1f", g < 5 ? g * 1000 : g, "[mm] Aperture diameter", "APERTURE"))) say(it, _("Falta APTDIA (apertura en mm): sale de APERTURE."));
            } else if (cfg->aperture_mm > 0) {
                if ((it = put_num(L, HF_ADD, "APTDIA", "%.1f", cfg->aperture_mm, "[mm] Aperture diameter", "preferences"))) say(it, _("Falta APTDIA: sale de Preferencias (%.0f mm)."), cfg->aperture_mm);
            }
        }

        static const char *const KI[] = { "INSTRUME", "CAMERA", "DETECTOR", "CCDNAME", NULL };
        i = first_of(hd, KI, v, sizeof v, NULL);
        if (i > 0 && (it = put_str(L, HF_ADD, "INSTRUME", v, "Camera", KI[i]))) say(it, _("Falta INSTRUME (la cámara): sale de %s."), KI[i]);

        static const char *const KFI[] = { "FILTER", "FILTNAM", "FILTER1", "FILT-NAM", "FILTNAME", "INSFLNAM", "FILTERID", "FILTER-1", NULL };
        i = first_of(hd, KFI, v, sizeof v, NULL);
        if (i > 0 && (it = put_str(L, HF_ADD, "FILTER", v, "Filter", KFI[i]))) say(it, _("Falta FILTER: sale de %s («%s»)."), KFI[i], v);
        else if (i < 0 && find(hd, "FILTER") < 0) {
            it = note(L, "FILTER");
            if (it) say(it, _("No dice el filtro: se toma como sin filtro (clear)."));
        }

        static const char *const KIT[] = { "IMAGETYP", "OBSTYPE", "FRAMETYP", "IMAGETYPE", "IMGTYPE", "FRAME", NULL };
        i = first_of(hd, KIT, v, sizeof v, NULL);
        if (i > 0) {
            normalize_imagetyp(v, v2, sizeof v2);
            if (v2[0] && (it = put_str(L, HF_ADD, "IMAGETYP", v2, "Type of image", KIT[i]))) say(it, _("Falta IMAGETYP: %s dice «%s»."), KIT[i], v);
        }
    }

    /* --- people and things of the Preferences */
    {
        int idx = find(hd, "OBSERVER");
        if (cfg->observer[0] && (idx < 0 || (get(hd, "OBSERVER", v, sizeof v, NULL), blank(v)))) {
            if ((it = put_str(L, idx < 0 ? HF_ADD : HF_FIX, "OBSERVER", cfg->observer, "Observer", "preferences"))) {
                say(it, idx < 0 ? _("Falta OBSERVER: sale de Preferencias.") : _("OBSERVER está vacío: se completa con Preferencias."));
            }
        }
        idx = find(hd, "TELESCOP");
        if (cfg->telescope[0] && (idx < 0 || (get(hd, "TELESCOP", v, sizeof v, NULL), blank(v)))) {
            if ((it = put_str(L, idx < 0 ? HF_ADD : HF_FIX, "TELESCOP", cfg->telescope, "Telescope", "preferences")))
                say(it, idx < 0 ? _("Falta TELESCOP: sale de Preferencias.") : _("TELESCOP está vacío: se completa con Preferencias."));
        }
        if (!get(hd, "OBJECT", v, sizeof v, NULL) || blank(v)) {
            it = note(L, "OBJECT");
            if (it) say(it, _("OBJECT está vacío o falta: no se puede deducir; conviene escribir el nombre del objeto."));
        }
    }
    (void)dec;
}

/* ------------------------------------------------------------------ applying */

void hf_card(const HfItem *it, const char *software, char card[81]) {
    char val[80];
    if (it->is_string) {
        char q[72]; size_t k = 0;
        for (const char *p = it->value; *p && k + 2 < sizeof q; p++) { if (*p == '\'') q[k++] = '\''; q[k++] = *p; }
        q[k] = 0;
        snprintf(val, sizeof val, "'%-8s'", q);
    } else snprintf(val, sizeof val, "%20s", it->value);
    char com[72];
    const char *tag = software && *software ? software : "";
    char sw[24]; size_t k = 0;
    for (; tag[k] && tag[k] != ' ' && k + 1 < sizeof sw; k++) sw[k] = tag[k];
    sw[k] = 0;
    snprintf(com, sizeof com, "%s", it->comment);
    char tmp[128];
    int n = snprintf(tmp, sizeof tmp, "%-8.8s= %s / %s", it->key, val, com);
    if (sw[0] && n + (int)strlen(sw) + 3 <= 80) snprintf(tmp + n, sizeof tmp - (size_t)n, " [%s]", sw);
    memset(card, ' ', 80);
    size_t l = strlen(tmp);
    memcpy(card, tmp, l > 80 ? 80 : l);
    card[80] = 0;
}

void hf_history(const HfItem *it, const char *software, char *out, size_t len) {
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char day[16];
    strftime(day, sizeof day, "%Y-%m-%d", &tm);
    if (it->kind == HF_FIX && it->old[0])
        snprintf(out, len, "%s %s: %s fixed (was %s), from %s", software, day, it->key, it->old, it->src);
    else
        snprintf(out, len, "%s %s: %s %s from %s", software, day, it->key, it->kind == HF_FIX ? "fixed" : "added", it->src);
}

void hf_add_history(Header *hd, const char *text) {
    /* HISTORY holds 72 columns: cut between words, the rest goes on the next card */
    const char *p = text;
    int first = 1;
    while (*p) {
        char line[73];
        size_t room = first ? 72 : 70, n = strlen(p);
        if (n > room) {
            n = room;
            while (n > 20 && p[n] != ' ') n--;
            if (p[n] != ' ') n = room;
        }
        snprintf(line, sizeof line, "%s%.*s", first ? "" : "  ", (int)n, p);
        hdr_add_history(hd, line);
        p += n;
        while (*p == ' ') p++;
        first = 0;
    }
}

int hf_apply(Header *hd, const HfItem *items, int n, const char *software) {
    int done = 0;
    for (int i = 0; i < n; i++) {
        const HfItem *it = &items[i];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char card[81];
        hf_card(it, software, card);
        int idx = find(hd, it->key);
        if (idx >= 0) memcpy(HDR_CARD(hd, idx), card, 81);
        else hdr_append_raw(hd, card);
        done++;
    }
    for (int i = 0; i < n; i++) {
        const HfItem *it = &items[i];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char hist[200];
        hf_history(it, software, hist, sizeof hist);
        hf_add_history(hd, hist);
    }
    return done;
}

int hf_keys(const HfItem *items, int n, const char **keys, int max) {
    int k = 0;
    for (int i = 0; i < n && k + 1 < max; i++) {
        if (items[i].kind == HF_NOTE || !items[i].on || !items[i].key[0]) continue;
        int seen = 0;
        for (int j = 0; j < k; j++) if (!strcmp(keys[j], items[i].key)) seen = 1;
        if (!seen) keys[k++] = items[i].key;
    }
    keys[k] = NULL;
    return k;
}
