/* Astrographia — report to the Minor Planet Center. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "report.h"
#include "../core/timeconv.h"
#include "../core/wcs.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char B62[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static void trim(const char *in, char *out, size_t len) {
    while (*in == ' ') in++;
    snprintf(out, len, "%s", in);
    size_t l = strlen(out);
    while (l && out[l - 1] == ' ') out[--l] = 0;
}

void mpc_pack(const char *desig, char out[13]) {
    char d[32];
    trim(desig, d, sizeof d);
    memset(out, ' ', 12); out[12] = 0;
    size_t l = strlen(d);
    int alldig = l > 0;
    for (size_t i = 0; i < l; i++) if (!isdigit((unsigned char)d[i])) alldig = 0;
    if (alldig) {
        long n = atol(d);
        char p[8];
        if (n < 100000) snprintf(p, sizeof p, "%05ld", n);
        else if (n < 620000) snprintf(p, sizeof p, "%c%04ld", B62[n / 10000], n % 10000);
        else {
            long k = n - 620000;
            p[0] = '~';
            for (int i = 4; i >= 1; i--) { p[i] = B62[k % 62]; k /= 62; }
            p[5] = 0;
        }
        memcpy(out, p, 5);
        return;
    }
    /* provisional: "2010 AB12" or "2010 AB" */
    int y; char h1, h2; int cyc = 0, nr = 0;
    if (sscanf(d, "%4d %c%c%n", &y, &h1, &h2, &nr) >= 3 && y >= 1800 && y < 2100 && isupper((unsigned char)h1) && isupper((unsigned char)h2)) {
        if (d[nr]) cyc = atoi(d + nr);
        char p[8];
        p[0] = (char)('A' + y / 100 - 10);       /* 18 -> I, 19 -> J, 20 -> K */
        p[1] = (char)('0' + (y / 10) % 10); p[2] = (char)('0' + y % 10);
        p[3] = h1;
        p[4] = cyc < 100 ? (char)('0' + cyc / 10) : B62[cyc / 10];
        p[5] = (char)('0' + cyc % 10);
        p[6] = h2; p[7] = 0;
        memcpy(out + 5, p, 7);
        return;
    }
    /* anything else (a temporary name of the observer): letters and digits only, 7 at most ("objeto#1" -> "objeto1") */
    for (size_t i = 0, k = 0; i < l && k < 7; i++) if (isalnum((unsigned char)d[i])) out[5 + k++] = d[i];
}

static void mpc_date(double jd, char *out, size_t len) {
    double j = floor(jd * 1e5 + 0.5) / 1e5;
    int y, mo, d, h, mi; double s;
    cal_from_jd(j, &y, &mo, &d, &h, &mi, &s);
    double frac = (h * 3600 + mi * 60 + s) / 86400.0;
    if (frac >= 0.999995) frac = 0.99999;
    snprintf(out, len, "%04d %02d %08.5f", y, mo, d + frac);
}

void report_mpc80(FILE *o, const Config *c, const Meas *m, int n, const char *net) {
    fprintf(o, "COD %s\n", c->mpc_code);
    if (c->contact1[0] || c->contact2[0])
        fprintf(o, "CON %s%s%s%s%s%s\n", c->contact1, c->contact1[0] && c->contact2[0] ? ", " : "", c->contact2,
                c->email[0] ? " [" : "", c->email, c->email[0] ? "]" : "");
    if (c->observer[0]) fprintf(o, "OBS %s\n", c->observer);
    if (c->measurer[0]) fprintf(o, "MEA %s\n", c->measurer);
    if (c->telescope[0]) fprintf(o, "TEL %s\n", c->telescope);
    fprintf(o, "NET %s\n", net);
    if (c->email[0]) fprintf(o, "AC2 %s\n", c->email);
    fprintf(o, "NUM %d\n", n);
    for (int i = 0; i < n; i++) {
        char des[13], date[24], ra[24], dec[24], mag[8] = "     ";
        mpc_pack(m[i].desig, des);
        mpc_date(m[i].jd, date, sizeof date);
        fmt_ra(m[i].ra, ra, sizeof ra, 2);
        fmt_dec(m[i].dec, dec, sizeof dec, 1);
        if (isfinite(m[i].mag) && m[i].mag > -5 && m[i].mag < 30)
            snprintf(mag, sizeof mag, c->mag_decimals == 2 ? "%5.2f" : "%4.1f ", m[i].mag);
        char band = m[i].band[0] ? m[i].band[0] : ' ';
        if (!isfinite(m[i].mag)) band = ' ';
        /* cols: 1-12 designation, 13 discovery, 14 note 1, 15 note 2 (C = CCD), 16-32 date, 33-44 RA,
         * 45-56 Dec, 57-65 blank, 66-70 magnitude, 71 band, 72-77 blank, 78-80 observatory code */
        fprintf(o, "%.12s  C%-17s%-12s%-12s         %.5s%c      %.3s\n", des, date, ra, dec, mag, band, c->mpc_code);
    }
}

static const char *design_of(const char *tel) {
    char t[128]; snprintf(t, sizeof t, "%s", tel);
    for (char *p = t; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (strstr(t, "refract")) return "Refractor";
    if (strstr(t, "schmidt")) return "Schmidt";
    return "Reflector";
}

void report_ades(FILE *o, const Config *c, const Meas *m, int n, const char *astcat) {
    double ap = atof(c->telescope);
    fprintf(o, "# version=2017\n# observatory\n! mpcCode %s\n", c->mpc_code);
    if (c->contact1[0] || c->email[0]) {
        fprintf(o, "# submitter\n! name %s\n", c->contact1[0] ? c->contact1 : c->observer);
        if (c->contact2[0]) fprintf(o, "! institution %s\n", c->contact2);
    }
    if (c->observer[0]) fprintf(o, "# observers\n! name %s\n", c->observer);
    if (c->measurer[0]) fprintf(o, "# measurers\n! name %s\n", c->measurer);
    fprintf(o, "# telescope\n! design %s\n! aperture %.2f\n! detector CCD\n", design_of(c->telescope), ap > 0 ? ap : 0.0);
    fprintf(o, "permID |provID     |trkSub  |mode|stn |obsTime                 |ra          |dec         |rmsRA|rmsDec|astCat|mag  |rmsMag|band|photCat\n");
    for (int i = 0; i < n; i++) {
        char d[32], perm[16] = "", prov[16] = "", trk[16] = "";
        trim(m[i].desig, d, sizeof d);
        int alldig = d[0] != 0;
        for (char *p = d; *p; p++) if (!isdigit((unsigned char)*p)) alldig = 0;
        int y; char a, b;
        if (alldig) snprintf(perm, sizeof perm, "%s", d);
        else if (sscanf(d, "%4d %c%c", &y, &a, &b) == 3 && y >= 1800 && isupper((unsigned char)a)) snprintf(prov, sizeof prov, "%s", d);
        else {
            /* trkSub: letters and digits, 8 at most */
            int k = 0;
            for (char *p = d; *p && k < 8; p++) if (isalnum((unsigned char)*p)) trk[k++] = *p;
            trk[k] = 0;
        }
        int yy, mo, dd, hh, mi; double ss;
        double jd = floor(m[i].jd * 86400 * 100 + 0.5) / 100 / 86400;   /* 0.01 s */
        cal_from_jd(jd, &yy, &mo, &dd, &hh, &mi, &ss);
        char t[40]; snprintf(t, sizeof t, "%04d-%02d-%02dT%02d:%02d:%05.2fZ", yy, mo, dd, hh, mi, ss);
        char mag[12] = "", rm[12] = "", band[4] = "", pc[12] = "";
        if (isfinite(m[i].mag)) {
            snprintf(mag, sizeof mag, "%.2f", m[i].mag);
            if (m[i].snr > 0) snprintf(rm, sizeof rm, "%.2f", fmax(1.0857 / m[i].snr, 0.01));
            snprintf(band, sizeof band, "%s", m[i].band);
            snprintf(pc, sizeof pc, "%s", astcat);
        }
        fprintf(o, "%-7s|%-11s|%-8s|CCD |%-4s|%-24s|%12.7f|%+12.7f|%5.3f|%6.3f|%-6s|%-5s|%-6s|%-4s|%s\n",
                perm, prov, trk, c->mpc_code, t, m[i].ra, m[i].dec, m[i].sig_ra, m[i].sig_dec, astcat, mag, rm, band, pc);
    }
}
