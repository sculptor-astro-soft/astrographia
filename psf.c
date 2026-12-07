/* Sculptor Astro Core — measuring one star: centroid by moments, elliptical Gaussian fit,
 * aperture photometry with a local sky annulus.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * SNR (Merline & Howell 1995), with the sky noise measured in the annulus (it already holds
 * the read noise and the dark current):
 *     sigma^2 = g*N + n_ap * (1 + n_ap / n_sky) * (g * sigma_sky)^2      [e-^2]
 *     SNR = g*N / sigma
 */
#include "detect.h"
#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FWHM_SIGMA 2.3548200450309493   /* 2 sqrt(2 ln 2) */

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Fraction of the pixel centred at offset (dx, dy) that falls inside radius r (5x5 sub-sampling at the edge). */
static double pixfrac(double dx, double dy, double r) {
    double d = sqrt(dx * dx + dy * dy);
    if (d <= r - 0.7072) return 1;
    if (d >= r + 0.7072) return 0;
    int n = 0;
    for (int j = 0; j < 5; j++)
        for (int i = 0; i < 5; i++) {
            double sx = dx + (i - 2) * 0.2, sy = dy + (j - 2) * 0.2;
            if (sx * sx + sy * sy <= r * r) n++;
        }
    return n / 25.0;
}

/* Solves A x = b (n <= 8) by Gaussian elimination with partial pivoting. A and b are destroyed. */
static int solve(int n, double A[8][8], double b[8], double x[8]) {
    for (int c = 0; c < n; c++) {
        int piv = c;
        for (int r = c + 1; r < n; r++) if (fabs(A[r][c]) > fabs(A[piv][c])) piv = r;
        if (fabs(A[piv][c]) < 1e-300) return -1;
        if (piv != c) {
            for (int k = 0; k < n; k++) { double t = A[c][k]; A[c][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[c]; b[c] = b[piv]; b[piv] = t;
        }
        for (int r = c + 1; r < n; r++) {
            double f = A[r][c] / A[c][c];
            for (int k = c; k < n; k++) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    for (int r = n - 1; r >= 0; r--) {
        double s = b[r];
        for (int k = r + 1; k < n; k++) s -= A[r][k] * x[k];
        x[r] = s / A[r][r];
    }
    return 0;
}

static float pix(const Image *im, int x, int y) {
    if (x < 0 || y < 0 || x >= im->w || y >= im->h) return NAN;
    return im->data[(size_t)y * im->w + x];
}

/* --- elliptical Gaussian, axes along x and y: p = { A, x0, y0, sx, sy, B } ---
 *
 * Weighted least squares. Each pixel has the variance of the sky, measured in the annulus (it holds
 * the read noise and the dark current), plus the Poisson noise of the star:
 *     var_i = sigma_sky^2 + max(model_i - B, 0) / g                    [ADU^2]
 * taken from the model, not from the pixel (a noisy pixel would weigh itself). Without weights the
 * star's core, where the position is measured and the noise is largest, counts like the sky and the
 * centroid error of bright stars came out up to 2x optimistic.
 * The weights are held fixed during each Levenberg-Marquardt step and renewed when it is accepted.
 */

typedef struct { int x0, y0, x1, y1; double sat; double sky_var, gain; double *w; } Box;

static double gauss_model(const double p[6], int x, int y, double *e) {
    double dx = x - p[1], dy = y - p[2], ux = dx / p[3], uy = dy / p[4];
    *e = exp(-0.5 * (ux * ux + uy * uy));
    return p[5] + p[0] * *e;
}

static int box_ok(const Image *im, const Box *b, int x, int y, float *v) {
    *v = pix(im, x, y);
    return isfinite(*v) && !(b->sat > 0 && *v >= b->sat);   /* saturated cores are left out */
}

/* weights 1/var_i from the model p */
static void gauss_weights(const Image *im, const Box *b, const double p[6]) {
    int k = 0;
    for (int y = b->y0; y <= b->y1; y++)
        for (int x = b->x0; x <= b->x1; x++, k++) {
            float v;
            if (!box_ok(im, b, x, y, &v)) { b->w[k] = 0; continue; }
            double e, m = gauss_model(p, x, y, &e);
            double var = b->sky_var + fmax(m - p[5], 0) / b->gain;
            b->w[k] = var > 0 ? 1 / var : 0;
        }
}

static double gauss_chi2(const Image *im, const Box *b, const double p[6], double JtJ[8][8], double Jtr[8], int *npts) {
    double chi2 = 0;
    int n = 0, k = 0;
    if (JtJ) { memset(JtJ, 0, sizeof(double) * 64); memset(Jtr, 0, sizeof(double) * 8); }
    for (int y = b->y0; y <= b->y1; y++)
        for (int x = b->x0; x <= b->x1; x++, k++) {
            float v;
            if (!box_ok(im, b, x, y, &v) || b->w[k] <= 0) continue;
            double e, r = v - gauss_model(p, x, y, &e), w = b->w[k];
            double dx = x - p[1], dy = y - p[2];
            chi2 += w * r * r; n++;
            if (JtJ) {
                double J[6] = { e, p[0] * e * dx / (p[3] * p[3]), p[0] * e * dy / (p[4] * p[4]),
                                p[0] * e * dx * dx / (p[3] * p[3] * p[3]), p[0] * e * dy * dy / (p[4] * p[4] * p[4]), 1 };
                for (int i = 0; i < 6; i++) {
                    Jtr[i] += w * J[i] * r;
                    for (int c = i; c < 6; c++) JtJ[i][c] += w * J[i] * J[c];
                }
            }
        }
    if (JtJ) for (int i = 0; i < 6; i++) for (int c = 0; c < i; c++) JtJ[i][c] = JtJ[c][i];
    if (npts) *npts = n;
    return chi2;
}

/* Inverse of the 6x6 normal matrix, column by column. */
static int inv6(double H[8][8], double Hi[8][8]) {
    for (int c = 0; c < 6; c++) {
        double A[8][8], e[8] = { 0 }, x[8];
        memcpy(A, H, sizeof A);
        e[c] = 1;
        if (solve(6, A, e, x)) return -1;
        for (int r = 0; r < 6; r++) Hi[r][c] = x[r];
    }
    return 0;
}

/* Levenberg-Marquardt. Returns 0 and fills p and the centroid errors on success.
 *
 * Errors: the "sandwich" covariance H^-1 M H^-1, with H = J^T W J and M = J^T W S W J, where S is
 * the variance of each pixel estimated from the data (sky + Poisson of what is there). When the model
 * is right, S = W^-1 and this is the usual H^-1; when the star is not Gaussian (Moffat wings, seeing,
 * guiding) it stays honest, where scaling H^-1 by the reduced chi^2 made bright stars look worse
 * than they are. */
static int gauss_fit(const Image *im, Box *b, double p[6], double *ex, double *ey) {
    size_t nb = (size_t)(b->x1 - b->x0 + 1) * (b->y1 - b->y0 + 1);
    b->w = malloc(nb * sizeof(double));
    if (!b->w) return -1;
    int ret = -1;
    double JtJ[8][8], Jtr[8], lambda = 1e-3;
    int n;
    gauss_weights(im, b, p);
    double chi2 = gauss_chi2(im, b, p, JtJ, Jtr, &n);
    if (n < 12) goto out;
    double x00 = p[1], y00 = p[2];
    for (int it = 0; it < 60; it++) {
        double A[8][8], r[8], d[8];
        memcpy(A, JtJ, sizeof A); memcpy(r, Jtr, sizeof r);
        for (int i = 0; i < 6; i++) A[i][i] *= 1 + lambda;
        if (solve(6, A, r, d)) goto out;
        double q[6];
        for (int i = 0; i < 6; i++) q[i] = p[i] + d[i];
        if (q[3] < 0.15 || q[4] < 0.15 || q[0] <= 0) { lambda *= 10; if (lambda > 1e10) goto out; continue; }
        double c2 = gauss_chi2(im, b, q, NULL, NULL, NULL);
        if (c2 < chi2) {
            double rel = (chi2 - c2) / (chi2 > 0 ? chi2 : 1);
            memcpy(p, q, sizeof q);
            gauss_weights(im, b, p);                  /* new model, new weights */
            chi2 = gauss_chi2(im, b, p, JtJ, Jtr, &n);
            lambda = fmax(lambda / 10, 1e-9);
            if (rel < 1e-9 && fabs(d[1]) < 1e-5 && fabs(d[2]) < 1e-5) break;
        } else {
            lambda *= 10;
            if (lambda > 1e10) break;
        }
    }
    if (p[0] <= 0 || p[3] < 0.15 || p[4] < 0.15 || p[3] > 60 || p[4] > 60) goto out;
    if (fabs(p[1] - x00) > 0.5 * (b->x1 - b->x0) || fabs(p[2] - y00) > 0.5 * (b->y1 - b->y0)) goto out;

    double Hi[8][8], M[8][8];
    if (inv6(JtJ, Hi)) goto out;
    memset(M, 0, sizeof M);
    int k = 0;
    for (int y = b->y0; y <= b->y1; y++)
        for (int x = b->x0; x <= b->x1; x++, k++) {
            float v;
            if (!box_ok(im, b, x, y, &v) || b->w[k] <= 0) continue;
            double e, dx = x - p[1], dy = y - p[2];
            gauss_model(p, x, y, &e);
            double J[6] = { e, p[0] * e * dx / (p[3] * p[3]), p[0] * e * dy / (p[4] * p[4]),
                            p[0] * e * dx * dx / (p[3] * p[3] * p[3]), p[0] * e * dy * dy / (p[4] * p[4] * p[4]), 1 };
            double S = b->sky_var + fmax(v - p[5], 0) / b->gain, w = b->w[k], ws = w * w * S;
            for (int i = 0; i < 6; i++) for (int c = i; c < 6; c++) M[i][c] += ws * J[i] * J[c];
        }
    for (int i = 0; i < 6; i++) for (int c = 0; c < i; c++) M[i][c] = M[c][i];
    for (int c = 1; c <= 2; c++) {
        double v = 0;                                  /* (Hi M Hi)[c][c] */
        for (int i = 0; i < 6; i++) for (int j = 0; j < 6; j++) v += Hi[c][i] * M[i][j] * Hi[j][c];
        if (c == 1) *ex = sqrt(fmax(v, 0)); else *ey = sqrt(fmax(v, 0));
    }
    ret = 0;
out:
    free(b->w);
    b->w = NULL;
    return ret;
}

/* --- local sky in an annulus --- */

static int annulus_sky(const Image *im, double cx, double cy, double rin, double rout, double *bg, double *sig, int *edge) {
    int x0 = (int)floor(cx - rout), x1 = (int)ceil(cx + rout), y0 = (int)floor(cy - rout), y1 = (int)ceil(cy + rout);
    *edge = x0 < 0 || y0 < 0 || x1 >= im->w || y1 >= im->h;
    size_t cap = (size_t)(x1 - x0 + 1) * (y1 - y0 + 1), n = 0;
    float *v = malloc(cap * sizeof(float));
    if (!v) return 0;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d2 < rin * rin || d2 > rout * rout) continue;
            float f = pix(im, x, y);
            if (isfinite(f)) v[n++] = f;
        }
    size_t k = n >= 12 ? stats_clip(v, n, 3.0, 5, bg, sig) : 0;
    free(v);
    return (int)k;
}

int star_measure(const Image *im, const BgMesh *m, double x0, double y0, const DetectParams *p, Star *s) {
    memset(s, 0, sizeof *s);
    double mbsig, mbg = m ? bgmesh_at(m, x0, y0, &mbsig) : NAN;
    if (!m) {
        /* no mesh (cursor measurement before detection): sky from a wide annulus */
        int e;
        if (!annulus_sky(im, x0, y0, 12, 24, &mbg, &mbsig, &e)) return -1;
    }

    /* 1. centroid and size by moments inside a Gaussian window (like SExtractor's XWIN).
     * Every pixel counts, negative ones too, so the sky noise does not bias the size; the window
     * follows the star and the measured second moments are corrected for it:
     *     sigma_star^2 = m s^2 / (s^2 - m)      (m = windowed moment, s = window sigma) */
    double cx = x0, cy = y0, s_w = 2.0, sig = 1.5, mxx = 1, myy = 1, mxy = 0;
    int ok = 0;
    for (int it = 0; it < 80; it++) {
        double sw = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
        int half = (int)ceil(3.5 * s_w);
        for (int y = (int)floor(cy) - half; y <= (int)floor(cy) + half + 1; y++)
            for (int x = (int)floor(cx) - half; x <= (int)floor(cx) + half + 1; x++) {
                float v = pix(im, x, y);
                if (!isfinite(v)) continue;
                double dx = x - cx, dy = y - cy;
                double wv = (v - mbg) * exp(-(dx * dx + dy * dy) / (2 * s_w * s_w));
                sw += wv; sx += wv * dx; sy += wv * dy; sxx += wv * dx * dx; syy += wv * dy * dy; sxy += wv * dx * dy;
            }
        if (sw <= 0) return -1;
        double ox = sx / sw, oy = sy / sw;
        mxx = sxx / sw - ox * ox; myy = syy / sw - oy * oy; mxy = sxy / sw - ox * oy;
        double m = 0.5 * (mxx + myy), s2 = s_w * s_w;
        double shift = hypot(ox, oy);
        cx += ox; cy += oy;
        if (hypot(cx - x0, cy - y0) > 15) return -1;     /* walked away: nothing here */
        double old = s_w;
        if (m <= 0.02) sig = 0.3;
        else if (m >= 0.9 * s2) { s_w = fmin(s_w * 1.6, 25); continue; }   /* star wider than the window */
        else sig = sqrt(m * s2 / (s2 - m));
        s_w = clampd(sig, 0.7, 25);
        ok = 1;
        if (shift < 0.0005 && fabs(s_w - old) < 0.002 * old) break;
    }
    if (!ok) return -1;
    double fwhm = FWHM_SIGMA * sig;

    /* elongation from the corrected second-moment matrix (any orientation) */
    int elongated = 0;
    {
        double s2 = s_w * s_w, det = mxx * myy - mxy * mxy;
        if (det > 1e-9) {
            /* C_star = (C_m^-1 - s^-2 I)^-1 */
            double i11 = myy / det - 1 / s2, i22 = mxx / det - 1 / s2, i12 = -mxy / det;
            double d2 = i11 * i22 - i12 * i12;
            if (d2 > 1e-12 && i11 > 0 && i22 > 0) {
                double c11 = i22 / d2, c22 = i11 / d2, c12 = -i12 / d2;
                double tr = c11 + c22, dt = c11 * c22 - c12 * c12, disc = sqrt(fmax(tr * tr / 4 - dt, 0));
                double l1 = tr / 2 + disc, l2 = tr / 2 - disc;
                if (l2 > 1e-6 && sqrt(l1 / l2) > 1.5) elongated = 1;
            }
        }
    }

    /* 2. local sky */
    double rap = p->aperture > 0 ? p->aperture : clampd(1.5 * fwhm, 2, 40);
    double rin = fmax(rap + 3, 2.5 * fwhm), rout = rin + fmax(6, 2 * fwhm);
    double bg = mbg, bgsig = mbsig;
    int edge = 0;
    int nsky = annulus_sky(im, cx, cy, rin, rout, &bg, &bgsig, &edge);
    if (nsky < 12) { bg = mbg; bgsig = mbsig; nsky = 0; }
    if (edge) s->flags |= STAR_EDGE;

    /* 3. Gaussian fit for the precise centroid */
    double fx = fwhm, fy = fwhm, ex = 0, ey = 0;
    if (p->method == CENTROID_GAUSS) {
        int half = (int)clampd(ceil(1.6 * fwhm) + 1, 3, 30);
        double g = p->gain > 0 ? p->gain : 1;
        Box b = { (int)lround(cx) - half, (int)lround(cy) - half, (int)lround(cx) + half, (int)lround(cy) + half,
                  p->satlevel > 0 ? p->satlevel * 0.999 : 0, bgsig * bgsig, g, NULL };
        if (b.x0 < 0) b.x0 = 0;
        if (b.y0 < 0) b.y0 = 0;
        if (b.x1 >= im->w) b.x1 = im->w - 1;
        if (b.y1 >= im->h) b.y1 = im->h - 1;
        double pk = 0;
        for (int y = b.y0; y <= b.y1; y++)
            for (int x = b.x0; x <= b.x1; x++) { float v = pix(im, x, y); if (isfinite(v) && v - bg > pk) pk = v - bg; }
        double sg = fwhm / FWHM_SIGMA;
        double q[6] = { pk, cx, cy, sg, sg, bg };
        if (pk > 0 && bgsig > 0 && gauss_fit(im, &b, q, &ex, &ey) == 0 && hypot(q[1] - cx, q[2] - cy) < fmax(1.0, fwhm)) {
            cx = q[1]; cy = q[2];
            fx = FWHM_SIGMA * q[3]; fy = FWHM_SIGMA * q[4];
            fwhm = 0.5 * (fx + fy);
        } else {
            s->flags |= STAR_NOFIT;
        }
    }

    /* 4. aperture photometry around the final centre */
    rap = p->aperture > 0 ? p->aperture : clampd(1.5 * fwhm, 2, 40);
    double sum = 0, area = 0, peak = 0;
    int sat = 0;
    for (int y = (int)floor(cy - rap - 1); y <= (int)ceil(cy + rap + 1); y++)
        for (int x = (int)floor(cx - rap - 1); x <= (int)ceil(cx + rap + 1); x++) {
            double f = pixfrac(x - cx, y - cy, rap);
            if (f <= 0) continue;
            float v = pix(im, x, y);
            if (!isfinite(v)) { if (x < 0 || y < 0 || x >= im->w || y >= im->h) s->flags |= STAR_EDGE; continue; }
            sum += f * v; area += f;
            if (v - bg > peak) peak = v - bg;
            if (p->satlevel > 0 && v >= p->satlevel * 0.999) sat = 1;
        }
    if (area <= 0) return -1;
    if (sat) s->flags |= STAR_SATURATED;
    double N = sum - area * bg, g = p->gain > 0 ? p->gain : 1;
    double ksky = nsky > 0 ? 1 + area / nsky : 1;
    double var = g * fmax(N, 0) + area * ksky * (g * bgsig) * (g * bgsig);
    s->x = cx; s->y = cy; s->ex = ex; s->ey = ey;
    s->fwhm = fwhm; s->fwhm_x = fx; s->fwhm_y = fy;
    s->peak = peak; s->flux = N; s->bg = bg; s->bgsig = bgsig;
    s->snr = var > 0 ? g * N / sqrt(var) : 0;
    s->rap = rap;
    if (elongated && s->snr >= 15) s->flags |= STAR_ELONGATED;   /* below that, the noise alone deforms the star */
    return 0;
}
