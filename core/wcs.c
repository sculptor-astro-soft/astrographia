/* Astrographia — world coordinates. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "wcs.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)

void tan_project(double ra0, double dec0, double ra, double dec, double *xi, double *eta) {
    double a = (ra - ra0) * D2R, d = dec * D2R, d0 = dec0 * D2R;
    double den = sin(d) * sin(d0) + cos(d) * cos(d0) * cos(a);
    *xi = cos(d) * sin(a) / den;
    *eta = (sin(d) * cos(d0) - cos(d) * sin(d0) * cos(a)) / den;
}

void tan_deproject(double ra0, double dec0, double xi, double eta, double *ra, double *dec) {
    double d0 = dec0 * D2R;
    double den = cos(d0) - eta * sin(d0);
    double a = atan2(xi, den);
    *ra = fmod(ra0 + a * R2D + 720.0, 360.0);
    *dec = atan2((sin(d0) + eta * cos(d0)) * cos(a), den) * R2D;
}

static void invert(Wcs *w) {
    double det = w->cd[0][0] * w->cd[1][1] - w->cd[0][1] * w->cd[1][0];
    if (det == 0) { w->valid = 0; return; }
    w->icd[0][0] = w->cd[1][1] / det;  w->icd[0][1] = -w->cd[0][1] / det;
    w->icd[1][0] = -w->cd[1][0] / det; w->icd[1][1] = w->cd[0][0] / det;
}

void wcs_set(Wcs *w, double ra0, double dec0, double crpix1, double crpix2, const double cd[2][2]) {
    memset(w, 0, sizeof *w);
    w->crval[0] = ra0; w->crval[1] = dec0;
    w->crpix[0] = crpix1; w->crpix[1] = crpix2;
    memcpy(w->cd, cd, sizeof w->cd);
    w->valid = 1;
    invert(w);
}

int wcs_from_header(const Header *h, Wcs *w) {
    memset(w, 0, sizeof *w);
    char c1[72] = "", c2[72] = "";
    if (!hdr_get_str(h, "CTYPE1", c1, sizeof c1) || !hdr_get_str(h, "CTYPE2", c2, sizeof c2)) return 0;
    if (strncmp(c1, "RA---TAN", 8) || strncmp(c2, "DEC--TAN", 8)) return 0;
    if (strstr(c1, "SIP") || strstr(c1, "TPV") || hdr_find(h, "A_ORDER") >= 0 || hdr_find(h, "PV1_1") >= 0) w->distorted = 1;
    if (!hdr_get_double(h, "CRVAL1", &w->crval[0]) || !hdr_get_double(h, "CRVAL2", &w->crval[1])) return 0;
    if (!hdr_get_double(h, "CRPIX1", &w->crpix[0]) || !hdr_get_double(h, "CRPIX2", &w->crpix[1])) return 0;
    double cd11, cd12 = 0, cd21 = 0, cd22;
    if (hdr_get_double(h, "CD1_1", &cd11) && hdr_get_double(h, "CD2_2", &cd22)) {
        hdr_get_double(h, "CD1_2", &cd12); hdr_get_double(h, "CD2_1", &cd21);
    } else {
        double cdelt1, cdelt2;
        if (!hdr_get_double(h, "CDELT1", &cdelt1) || !hdr_get_double(h, "CDELT2", &cdelt2)) return 0;
        double pc11 = 1, pc12 = 0, pc21 = 0, pc22 = 1, crota = 0;
        if (hdr_get_double(h, "PC1_1", &pc11) || hdr_find(h, "PC2_2") >= 0) {
            hdr_get_double(h, "PC1_2", &pc12); hdr_get_double(h, "PC2_1", &pc21); hdr_get_double(h, "PC2_2", &pc22);
        } else if (hdr_get_double(h, "CROTA2", &crota)) {
            double c = cos(crota * D2R), s = sin(crota * D2R);
            pc11 = c; pc12 = -s * cdelt2 / cdelt1; pc21 = s * cdelt1 / cdelt2; pc22 = c;
        }
        cd11 = cdelt1 * pc11; cd12 = cdelt1 * pc12; cd21 = cdelt2 * pc21; cd22 = cdelt2 * pc22;
    }
    w->cd[0][0] = cd11; w->cd[0][1] = cd12; w->cd[1][0] = cd21; w->cd[1][1] = cd22;
    w->valid = 1;
    invert(w);
    return w->valid;
}

void wcs_to_header(const Wcs *w, Header *h) {
    hdr_set_str(h, "CTYPE1", "RA---TAN", "gnomonic projection");
    hdr_set_str(h, "CTYPE2", "DEC--TAN", "gnomonic projection");
    hdr_set_double(h, "CRVAL1", w->crval[0], "[deg] RA of reference point");
    hdr_set_double(h, "CRVAL2", w->crval[1], "[deg] Dec of reference point");
    hdr_set_double(h, "CRPIX1", w->crpix[0], "reference pixel");
    hdr_set_double(h, "CRPIX2", w->crpix[1], "reference pixel");
    hdr_set_double(h, "CD1_1", w->cd[0][0], NULL);
    hdr_set_double(h, "CD1_2", w->cd[0][1], NULL);
    hdr_set_double(h, "CD2_1", w->cd[1][0], NULL);
    hdr_set_double(h, "CD2_2", w->cd[1][1], NULL);
    hdr_set_str(h, "RADESYS", "ICRS", NULL);
    hdr_set_double(h, "EQUINOX", 2000.0, NULL);
}

void wcs_pix2sky(const Wcs *w, double x, double y, double *ra, double *dec) {
    double dx = x + 1 - w->crpix[0], dy = y + 1 - w->crpix[1];
    double xi = (w->cd[0][0] * dx + w->cd[0][1] * dy) * D2R;
    double eta = (w->cd[1][0] * dx + w->cd[1][1] * dy) * D2R;
    tan_deproject(w->crval[0], w->crval[1], xi, eta, ra, dec);
}

int wcs_sky2pix(const Wcs *w, double ra, double dec, double *x, double *y) {
    double a = (ra - w->crval[0]) * D2R, d = dec * D2R, d0 = w->crval[1] * D2R;
    if (sin(d) * sin(d0) + cos(d) * cos(d0) * cos(a) <= 0) return 0;
    double xi, eta;
    tan_project(w->crval[0], w->crval[1], ra, dec, &xi, &eta);
    xi *= R2D; eta *= R2D;
    *x = w->icd[0][0] * xi + w->icd[0][1] * eta + w->crpix[0] - 1;
    *y = w->icd[1][0] * xi + w->icd[1][1] * eta + w->crpix[1] - 1;
    return 1;
}

double wcs_scale(const Wcs *w) {
    return sqrt(fabs(w->cd[0][0] * w->cd[1][1] - w->cd[0][1] * w->cd[1][0])) * 3600.0;
}

int wcs_flipped(const Wcs *w) {
    /* sky with east to the left of north has det(CD) < 0 */
    return w->cd[0][0] * w->cd[1][1] - w->cd[0][1] * w->cd[1][0] > 0;
}

double wcs_rotation(const Wcs *w) {
    /* angle from +y of the image to north, counted towards east */
    double pa = atan2(w->cd[0][1], w->cd[1][1]) * R2D;
    return fmod(pa + 360.0, 360.0);
}

static void sexa(double v, char *out, int len, int decimals, int sign, int degw) {
    char s = v < 0 ? '-' : '+';
    v = fabs(v);
    double scale = pow(10, decimals);
    double tot = floor(v * 3600.0 * scale + 0.5) / scale;   /* round once, at the last digit */
    int a = (int)(tot / 3600); tot -= a * 3600.0;
    int b = (int)(tot / 60);   tot -= b * 60.0;
    if (sign) snprintf(out, (size_t)len, "%c%0*d %02d %0*.*f", s, degw, a, b, decimals ? decimals + 3 : 2, decimals, tot);
    else      snprintf(out, (size_t)len, "%0*d %02d %0*.*f", degw, a, b, decimals ? decimals + 3 : 2, decimals, tot);
}

void fmt_ra(double ra_deg, char *out, int len, int decimals) {
    double h = fmod(fmod(ra_deg, 360.0) + 360.0, 360.0) / 15.0;
    sexa(h, out, len, decimals, 0, 2);
    if (!strncmp(out, "24", 2)) sexa(0, out, len, decimals, 0, 2);
}

void fmt_dec(double dec_deg, char *out, int len, int decimals) { sexa(dec_deg, out, len, decimals, 1, 2); }
