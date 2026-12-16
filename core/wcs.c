/* Sculptor Astro Core — world coordinates. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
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
    if (strstr(c1, "TPV") || hdr_find(h, "PV1_1") >= 0) w->distorted = 1;
    if (strstr(c1, "SIP")) {
        long ao = 0, bo = 0, apo = 0, bpo = 0;
        hdr_get_int(h, "A_ORDER", &ao); hdr_get_int(h, "B_ORDER", &bo);
        hdr_get_int(h, "AP_ORDER", &apo); hdr_get_int(h, "BP_ORDER", &bpo);
        if (ao > 3 || bo > 3) w->distorted = 1;      /* higher orders than ours: read up to 3 */
        w->sip_order = (int)(ao < bo ? bo : ao);
        if (w->sip_order > 3) w->sip_order = 3;
        w->sip_inv_order = (int)(apo < bpo ? bpo : apo);
        if (w->sip_inv_order > 4) w->sip_inv_order = 4;
        char key[32];
        for (int p = 0; p <= 4; p++)
            for (int q = 0; p + q <= 4; q++) {
                if (p + q <= 3) {
                    snprintf(key, sizeof key, "A_%d_%d", p, q); hdr_get_double(h, key, &w->A[p][q]);
                    snprintf(key, sizeof key, "B_%d_%d", p, q); hdr_get_double(h, key, &w->B[p][q]);
                }
                snprintf(key, sizeof key, "AP_%d_%d", p, q); hdr_get_double(h, key, &w->AP[p][q]);
                snprintf(key, sizeof key, "BP_%d_%d", p, q); hdr_get_double(h, key, &w->BP[p][q]);
            }
    }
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
    int sip = w->sip_order >= 2;
    hdr_set_str(h, "CTYPE1", sip ? "RA---TAN-SIP" : "RA---TAN", sip ? "gnomonic projection with SIP distortion" : "gnomonic projection");
    hdr_set_str(h, "CTYPE2", sip ? "DEC--TAN-SIP" : "DEC--TAN", sip ? "gnomonic projection with SIP distortion" : "gnomonic projection");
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
    if (!sip) return;
    char key[32];
    hdr_set_int(h, "A_ORDER", w->sip_order, "SIP distortion, forward");
    for (int p = 0; p <= w->sip_order; p++) for (int q = 0; p + q <= w->sip_order; q++)
        if (p + q >= 2) { snprintf(key, sizeof key, "A_%d_%d", p, q); hdr_set_double(h, key, w->A[p][q], NULL); }
    hdr_set_int(h, "B_ORDER", w->sip_order, NULL);
    for (int p = 0; p <= w->sip_order; p++) for (int q = 0; p + q <= w->sip_order; q++)
        if (p + q >= 2) { snprintf(key, sizeof key, "B_%d_%d", p, q); hdr_set_double(h, key, w->B[p][q], NULL); }
    if (w->sip_inv_order >= 1) {
        hdr_set_int(h, "AP_ORDER", w->sip_inv_order, "SIP distortion, inverse");
        for (int p = 0; p <= w->sip_inv_order; p++) for (int q = 0; p + q <= w->sip_inv_order; q++)
            if (p + q >= 1) { snprintf(key, sizeof key, "AP_%d_%d", p, q); hdr_set_double(h, key, w->AP[p][q], NULL); }
        hdr_set_int(h, "BP_ORDER", w->sip_inv_order, NULL);
        for (int p = 0; p <= w->sip_inv_order; p++) for (int q = 0; p + q <= w->sip_inv_order; q++)
            if (p + q >= 1) { snprintf(key, sizeof key, "BP_%d_%d", p, q); hdr_set_double(h, key, w->BP[p][q], NULL); }
    }
}

static double sip_poly(const double c[][4], int order, double u, double v) {
    double s = 0, up = 1;
    for (int p = 0; p <= order; p++) {
        double vq = 1;
        for (int q = 0; p + q <= order; q++) { s += c[p][q] * up * vq; vq *= v; }
        up *= u;
    }
    return s;
}

static double sip_poly5(const double c[][5], int order, double u, double v) {
    double s = 0, up = 1;
    for (int p = 0; p <= order; p++) {
        double vq = 1;
        for (int q = 0; p + q <= order; q++) { s += c[p][q] * up * vq; vq *= v; }
        up *= u;
    }
    return s;
}

/* intermediate pixel offsets after the SIP distortion */
static void sip_forward(const Wcs *w, double u, double v, double *U, double *V) {
    if (w->sip_order >= 2) { *U = u + sip_poly(w->A, w->sip_order, u, v); *V = v + sip_poly(w->B, w->sip_order, u, v); }
    else { *U = u; *V = v; }
}

void wcs_pix2sky(const Wcs *w, double x, double y, double *ra, double *dec) {
    double dx, dy;
    sip_forward(w, x + 1 - w->crpix[0], y + 1 - w->crpix[1], &dx, &dy);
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
    double U = w->icd[0][0] * xi + w->icd[0][1] * eta, V = w->icd[1][0] * xi + w->icd[1][1] * eta;
    double u = U, v = V;
    if (w->sip_order >= 2) {
        if (w->sip_inv_order >= 1) { u = U + sip_poly5(w->AP, w->sip_inv_order, U, V); v = V + sip_poly5(w->BP, w->sip_inv_order, U, V); }
        /* Newton on the forward polynomial, so the result is exact even without (or with a rough) inverse */
        for (int it = 0; it < 20; it++) {
            double fu, fv, h = 1e-3, a, b, c, d;
            sip_forward(w, u, v, &fu, &fv);
            double eu = U - fu, ev = V - fv;
            if (fabs(eu) + fabs(ev) < 1e-10) break;
            double fu1, fv1, fu2, fv2;
            sip_forward(w, u + h, v, &fu1, &fv1); sip_forward(w, u, v + h, &fu2, &fv2);
            a = (fu1 - fu) / h; b = (fu2 - fu) / h; c = (fv1 - fv) / h; d = (fv2 - fv) / h;
            double det = a * d - b * c;
            if (fabs(det) < 1e-12) break;
            u += (eu * d - ev * b) / det; v += (ev * a - eu * c) / det;
        }
    }
    *x = u + w->crpix[0] - 1;
    *y = v + w->crpix[1] - 1;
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
