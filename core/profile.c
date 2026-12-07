/* Sculptor Astro Core — radial profiles and PSF fits (from Photometria). Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "profile.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

int radial_profile(const Image *im, double cx, double cy, double rmax, double *r, double *v, int maxn) {
    int n = 0;
    int x0 = (int)floor(cx - rmax), x1 = (int)ceil(cx + rmax);
    int y0 = (int)floor(cy - rmax), y1 = (int)ceil(cy + rmax);
    for (int y = y0; y <= y1; y++) {
        if (y < 0 || y >= im->h) continue;
        for (int x = x0; x <= x1; x++) {
            if (x < 0 || x >= im->w) continue;
            double d = hypot(x - cx, y - cy);
            if (d > rmax) continue;
            float f = im->data[(size_t)y * im->w + x];
            if (isnan(f) || n >= maxn) continue;
            r[n] = d; v[n] = f; n++;
        }
    }
    return n;
}

/* ---------- Levenberg-Marquardt para 4 parámetros ---------- */

typedef double (*Model)(const double *p, double r);

static double moffat_m(const double *p, double r)   /* p: A, α, β, B */
{
    return p[3] + p[0] * pow(1 + (r / p[1]) * (r / p[1]), -p[2]);
}

static double gauss_m(const double *p, double r)    /* p: A, σ, −, B */
{
    return p[3] + p[0] * exp(-0.5 * r * r / (p[1] * p[1]));
}

/* Resuelve A·x = b (n ≤ 4) por eliminación gaussiana con pivoteo. */
static int solve(double A[4][4], double *b, int n)
{
    for (int i = 0; i < n; i++) {
        int piv = i;
        for (int k = i + 1; k < n; k++) if (fabs(A[k][i]) > fabs(A[piv][i])) piv = k;
        if (fabs(A[piv][i]) < 1e-300) return -1;
        if (piv != i) {
            for (int k = 0; k < n; k++) { double t = A[i][k]; A[i][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[i]; b[i] = b[piv]; b[piv] = t;
        }
        for (int k = i + 1; k < n; k++) {
            double f = A[k][i] / A[i][i];
            for (int j = i; j < n; j++) A[k][j] -= f * A[i][j];
            b[k] -= f * b[i];
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        for (int j = i + 1; j < n; j++) b[i] -= A[i][j] * b[j];
        b[i] /= A[i][i];
    }
    return 0;
}

static double chi2(Model m, const double *p, const double *r, const double *v, int n)
{
    double s = 0;
    for (int i = 0; i < n; i++) { double d = v[i] - m(p, r[i]); s += d * d; }
    return s;
}

/* free[k] = 1 si el parámetro k se ajusta. */
static int lm_fit(Model m, double *p, const int *freep, const double *r, const double *v, int n,
                  const double *lo, const double *hi)
{
    int idx[4], nf = 0;
    for (int k = 0; k < 4; k++) if (freep[k]) idx[nf++] = k;
    double lambda = 1e-3, c0 = chi2(m, p, r, v, n);
    for (int it = 0; it < 200; it++) {
        double JTJ[4][4] = { { 0 } }, JTr[4] = { 0 };
        for (int i = 0; i < n; i++) {
            double f0 = m(p, r[i]), res = v[i] - f0, J[4];
            for (int a = 0; a < nf; a++) {
                int k = idx[a];
                double h = 1e-6 * (fabs(p[k]) + 1e-6), sv = p[k];
                p[k] = sv + h;
                J[a] = (m(p, r[i]) - f0) / h;
                p[k] = sv;
            }
            for (int a = 0; a < nf; a++) {
                JTr[a] += J[a] * res;
                for (int b = 0; b < nf; b++) JTJ[a][b] += J[a] * J[b];
            }
        }
        double A[4][4], dx[4];
        for (int a = 0; a < nf; a++) {
            for (int b = 0; b < nf; b++) A[a][b] = JTJ[a][b];
            A[a][a] *= 1 + lambda;
            dx[a] = JTr[a];
        }
        if (solve(A, dx, nf)) return -1;
        double q[4];
        memcpy(q, p, sizeof q);
        for (int a = 0; a < nf; a++) {
            int k = idx[a];
            q[k] += dx[a];
            if (q[k] < lo[k]) q[k] = lo[k];
            if (q[k] > hi[k]) q[k] = hi[k];
        }
        double c1 = chi2(m, q, r, v, n);
        if (c1 < c0) {
            double rel = (c0 - c1) / (c0 + 1e-300);
            memcpy(p, q, sizeof q);
            c0 = c1;
            lambda *= 0.3;
            if (rel < 1e-10) break;
        } else {
            lambda *= 10;
            if (lambda > 1e12) break;
        }
    }
    return 0;
}

static void initial(const double *r, const double *v, int n, double sky0, double fwhm0,
                    double *amp, double *sky, double *fwhm)
{
    double vmax = -INFINITY, rmax = 0;
    for (int i = 0; i < n; i++) { if (v[i] > vmax) vmax = v[i]; if (r[i] > rmax) rmax = r[i]; }
    double b = sky0;
    if (isnan(b)) {
        /* Fondo inicial: mediana del cuarto exterior. */
        double s = 0; int k = 0;
        for (int i = 0; i < n; i++) if (r[i] > 0.75 * rmax) { s += v[i]; k++; }
        b = k ? s / k : 0;
    }
    *sky = b;
    *amp = vmax - b > 0 ? vmax - b : 1;
    if (isnan(fwhm0) || fwhm0 <= 0) {
        /* Radio donde cae a la mitad. */
        double half = b + 0.5 * (*amp), rh = 2;
        double best = INFINITY;
        for (int i = 0; i < n; i++) if (fabs(v[i] - half) < best) { best = fabs(v[i] - half); rh = r[i]; }
        fwhm0 = 2 * (rh > 0.5 ? rh : 0.5);
    }
    *fwhm = fwhm0;
}

void psf_fit_moffat(const double *r, const double *v, int n, double sky0, double fwhm0, PsfFit *f)
{
    memset(f, 0, sizeof *f);
    if (n < 6) return;
    double amp, sky, fw;
    initial(r, v, n, sky0, fwhm0, &amp, &sky, &fw);
    double beta = 2.5;
    double alpha = fw / (2 * sqrt(pow(2, 1 / beta) - 1));
    double p[4] = { amp, alpha, beta, sky };
    const int fr[4] = { 1, 1, 1, 1 };
    const double lo[4] = { 0, 0.05, 0.6, -INFINITY }, hi[4] = { INFINITY, 1e4, 30, INFINITY };
    if (lm_fit(moffat_m, p, fr, r, v, n, lo, hi)) return;
    f->amp = p[0]; f->alpha = p[1]; f->beta = p[2]; f->sky = p[3];
    f->fwhm = 2 * p[1] * sqrt(pow(2, 1 / p[2]) - 1);
    f->rms = sqrt(chi2(moffat_m, p, r, v, n) / n);
    f->ok = isfinite(f->fwhm) && f->fwhm > 0;
}

void psf_fit_gauss(const double *r, const double *v, int n, double sky0, double fwhm0, PsfFit *f)
{
    memset(f, 0, sizeof *f);
    if (n < 5) return;
    double amp, sky, fw;
    initial(r, v, n, sky0, fwhm0, &amp, &sky, &fw);
    double p[4] = { amp, fw / 2.3548200450309493, 0, sky };
    const int fr[4] = { 1, 1, 0, 1 };
    const double lo[4] = { 0, 0.05, 0, -INFINITY }, hi[4] = { INFINITY, 1e4, 0, INFINITY };
    if (lm_fit(gauss_m, p, fr, r, v, n, lo, hi)) return;
    f->amp = p[0]; f->sigma = p[1]; f->sky = p[3];
    f->fwhm = 2.3548200450309493 * p[1];
    f->rms = sqrt(chi2(gauss_m, p, r, v, n) / n);
    f->ok = isfinite(f->fwhm) && f->fwhm > 0;
}

double psf_moffat_eval(const PsfFit *f, double r)
{
    double p[4] = { f->amp, f->alpha, f->beta, f->sky };
    return moffat_m(p, r);
}

double psf_gauss_eval(const PsfFit *f, double r)
{
    double p[4] = { f->amp, f->sigma, 0, f->sky };
    return gauss_m(p, r);
}
