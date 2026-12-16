/* Sculptor Astro Core — dates and times. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "timeconv.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Meeus, Astronomical Algorithms, ch. 7 (Gregorian calendar). */
double jd_from_cal(int y, int mo, int d, int h, int mi, double s) {
    if (mo <= 2) { y -= 1; mo += 12; }
    int a = y / 100, b = 2 - a + a / 4;
    double day = d + (h + mi / 60.0 + s / 3600.0) / 24.0;
    return floor(365.25 * (y + 4716)) + floor(30.6001 * (mo + 1)) + day + b - 1524.5;
}

void cal_from_jd(double jd, int *y, int *mo, int *d, int *h, int *mi, double *s) {
    double z = floor(jd + 0.5), f = jd + 0.5 - z;
    double a = z;
    if (z >= 2299161) { double al = floor((z - 1867216.25) / 36524.25); a = z + 1 + al - floor(al / 4); }
    double b = a + 1524, c = floor((b - 122.1) / 365.25), dd = floor(365.25 * c), e = floor((b - dd) / 30.6001);
    *d = (int)(b - dd - floor(30.6001 * e));
    *mo = (int)(e < 14 ? e - 1 : e - 13);
    *y = (int)(*mo > 2 ? c - 4716 : c - 4715);
    double sec = f * 86400.0;
    *h = (int)(sec / 3600); sec -= *h * 3600.0;
    *mi = (int)(sec / 60);  sec -= *mi * 60.0;
    *s = sec;
}

int parse_fits_date(const char *date, const char *time, double *jd) {
    int y, mo, d, h = 0, mi = 0;
    double s = 0;
    char t;
    if (sscanf(date, "%4d-%2d-%2d%c%2d:%2d:%lf", &y, &mo, &d, &t, &h, &mi, &s) == 7 && (t == 'T' || t == ' ')) {
        /* full date and time */
    } else if (sscanf(date, "%4d-%2d-%2d", &y, &mo, &d) == 3) {
        h = mi = 0; s = 0;
        if (time && *time && sscanf(time, "%2d:%2d:%lf", &h, &mi, &s) < 2) return 0;
    } else if (sscanf(date, "%2d/%2d/%2d", &d, &mo, &y) == 3) {
        y += y < 50 ? 2000 : 1900;          /* pre-1999 FITS: DD/MM/YY */
        if (time && *time && sscanf(time, "%2d:%2d:%lf", &h, &mi, &s) < 2) return 0;
    } else return 0;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s >= 61) return 0;
    *jd = jd_from_cal(y, mo, d, h, mi, s);
    return 1;
}

int exposure_times(const Header *h, int start_is_mid, ExpTime *t) {
    memset(t, 0, sizeof *t);
    double e;
    if (hdr_get_double(h, "EXPTIME", &e) || hdr_get_double(h, "EXPOSURE", &e) || hdr_get_double(h, "EXP_TIME", &e))
        if (e >= 0 && e < 1e6) t->exptime = e;
    char ds[72], ts[72];
    double v;
    if (hdr_get_str(h, "DATE-AVG", ds, sizeof ds) && parse_fits_date(ds, NULL, &v)) {
        t->jd_mid = v; t->jd_start = v - t->exptime / 172800.0; t->source = 2; return 1;
    }
    if (hdr_get_double(h, "MJD-AVG", &v)) {
        t->jd_mid = v + 2400000.5; t->jd_start = t->jd_mid - t->exptime / 172800.0; t->source = 2; return 1;
    }
    int got = 0;
    if (hdr_get_str(h, "DATE-OBS", ds, sizeof ds)) {
        if (!hdr_get_str(h, "TIME-OBS", ts, sizeof ts) && !hdr_get_str(h, "UT", ts, sizeof ts) && !hdr_get_str(h, "UTSTART", ts, sizeof ts)) ts[0] = 0;
        if (parse_fits_date(ds, ts, &v)) { got = 1; t->source = 1; }
    }
    if (!got && hdr_get_double(h, "MJD-OBS", &v)) { v += 2400000.5; got = 1; t->source = 3; }
    if (!got && hdr_get_double(h, "JD", &v) && v > 2e6) { got = 1; t->source = 3; }
    if (!got) return 0;
    if (start_is_mid) { t->jd_mid = v; t->jd_start = v - t->exptime / 172800.0; }
    else { t->jd_start = v; t->jd_mid = v + t->exptime / 172800.0; }
    return 1;
}

void fmt_iso(double jd, char *out, int len, int decimals) {
    /* round at the requested decimal first, so 59.96 s never prints as 60.0 */
    double scale = pow(10, decimals);
    double secs = floor((jd - floor(jd - 0.5) - 0.5) * 86400.0 * scale + 0.5) / scale;
    double jd0 = floor(jd - 0.5) + 0.5;
    int y, mo, d, h, mi; double s;
    cal_from_jd(jd0, &y, &mo, &d, &h, &mi, &s);
    if (secs >= 86400.0) { cal_from_jd(jd0 + 1, &y, &mo, &d, &h, &mi, &s); secs -= 86400.0; }
    h = (int)(secs / 3600); secs -= h * 3600.0;
    mi = (int)(secs / 60);  secs -= mi * 60.0;
    snprintf(out, (size_t)len, "%04d-%02d-%02d %02d:%02d:%0*.*f", y, mo, d, h, mi, decimals ? decimals + 3 : 2, decimals, secs);
}
