/* Sculptor Astro Core — moving objects. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "track.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ following */

double track_fit(const double *t, const double *x, const double *y, int n, double t0,
                 double *x0, double *y0, double *vx, double *vy) {
    if (n < 2) return NAN;
    double st = 0, stt = 0, sx = 0, sy = 0, stx = 0, sty = 0;
    for (int i = 0; i < n; i++) {
        double u = t[i] - t0;
        st += u; stt += u * u; sx += x[i]; sy += y[i]; stx += u * x[i]; sty += u * y[i];
    }
    double D = n * stt - st * st;
    if (fabs(D) < 1e-18) return NAN;
    *vx = (n * stx - st * sx) / D; *x0 = (sx - *vx * st) / n;
    *vy = (n * sty - st * sy) / D; *y0 = (sy - *vy * st) / n;
    double r = 0;
    for (int i = 0; i < n; i++) {
        double u = t[i] - t0, dx = x[i] - (*x0 + *vx * u), dy = y[i] - (*y0 + *vy * u);
        r += dx * dx + dy * dy;
    }
    return sqrt(r / n);
}

static int support(double t0, double x0, double y0, double vx, double vy, const double *tf, TrackXY *const *cand,
                   const int *nc, int nf, double tol, int *pick, double *res) {
    int s = 0;
    double r2 = 0;
    for (int i = 0; i < nf; i++) {
        pick[i] = -1;
        double dt = tf[i] - t0;
        if (fabs(dt) < 1e-9) continue;
        double px = x0 + vx * dt, py = y0 + vy * dt, bd = tol;
        for (int k = 0; k < nc[i]; k++) {
            double d = hypot(cand[i][k].x - px, cand[i][k].y - py);
            if (d < bd) { bd = d; pick[i] = k; }
        }
        if (pick[i] >= 0) { s++; r2 += bd * bd; }
    }
    *res = s ? sqrt(r2 / s) : INFINITY;
    return s;
}

int track_search(double t0, double x0, double y0, const double *tf, TrackXY *const *cand, const int *ncand, int nf,
                 double vmax, double tol, double *vx, double *vy, int *pick) {
    int *tmp = malloc((size_t)(nf > 0 ? nf : 1) * sizeof(int));
    if (!tmp) return 0;
    int best = 0;
    double bres = INFINITY, bvx = 0, bvy = 0;
    for (int i = 0; i < nf; i++) {
        double dt = tf[i] - t0;
        if (fabs(dt) < 1e-9) continue;
        for (int k = 0; k < ncand[i]; k++) {
            double ux = (cand[i][k].x - x0) / dt, uy = (cand[i][k].y - y0) / dt;
            if (hypot(ux, uy) > vmax) continue;
            double res;
            int s = support(t0, x0, y0, ux, uy, tf, cand, ncand, nf, tol, tmp, &res);
            if (s > best || (s == best && s > 0 && res < bres)) { best = s; bres = res; bvx = ux; bvy = uy; }
        }
    }
    if (best == 0) { free(tmp); for (int i = 0; i < nf; i++) pick[i] = -1; return 0; }
    /* refine: least squares through the marked position and the candidates that agree, then look again */
    for (int round = 0; round < 3; round++) {
        double res;
        support(t0, x0, y0, bvx, bvy, tf, cand, ncand, nf, tol, tmp, &res);
        double *t = malloc((size_t)(nf + 1) * 3 * sizeof(double));
        if (!t) break;
        double *x = t + nf + 1, *y = x + nf + 1;
        int n = 0;
        t[n] = t0; x[n] = x0; y[n] = y0; n++;
        for (int i = 0; i < nf; i++) if (tmp[i] >= 0) { t[n] = tf[i]; x[n] = cand[i][tmp[i]].x; y[n] = cand[i][tmp[i]].y; n++; }
        double a0, b0, ux, uy;
        if (n >= 2 && isfinite(track_fit(t, x, y, n, t0, &a0, &b0, &ux, &uy))) { bvx = ux; bvy = uy; }
        free(t);
    }
    double res;
    best = support(t0, x0, y0, bvx, bvy, tf, cand, ncand, nf, tol, pick, &res);
    *vx = bvx; *vy = bvy;
    free(tmp);
    return best;
}

/* ------------------------------------------------------------------ trails */

typedef struct { const float *d; int w, h; int x0, y0, x1, y1; const unsigned char *use; } Box;   /* use: pixels of the box that count */

static double model(const double *p, double x, double y) {
    double c = cos(p[3]), s = sin(p[3]);
    double dx = x - p[0], dy = y - p[1];
    double u = dx * c + dy * s, v = -dx * s + dy * c;
    double sg = fabs(p[4]) + 1e-6, k = 1.0 / (M_SQRT2 * sg), L = fabs(p[2]);
    double along = 0.5 * (erf((u + L / 2) * k) - erf((u - L / 2) * k));
    return p[6] + p[5] * along * exp(-v * v / (2 * sg * sg));
}

static int solve7(double A[7][7], const double *b, double *x) {
    double M[7][8];
    for (int i = 0; i < 7; i++) { for (int j = 0; j < 7; j++) M[i][j] = A[i][j]; M[i][7] = b[i]; }
    for (int c = 0; c < 7; c++) {
        int p = c;
        for (int r = c + 1; r < 7; r++) if (fabs(M[r][c]) > fabs(M[p][c])) p = r;
        if (fabs(M[p][c]) < 1e-300) return -1;
        if (p != c) for (int k = 0; k < 8; k++) { double t = M[c][k]; M[c][k] = M[p][k]; M[p][k] = t; }
        for (int r = c + 1; r < 7; r++) { double f = M[r][c] / M[c][c]; for (int k = c; k < 8; k++) M[r][k] -= f * M[c][k]; }
    }
    for (int r = 6; r >= 0; r--) { double s = M[r][7]; for (int k = r + 1; k < 7; k++) s -= M[r][k] * x[k]; x[r] = s / M[r][r]; }
    return 0;
}

static double chi2(const Box *b, const double *p) {
    double s = 0;
    for (int y = b->y0; y <= b->y1; y++)
        for (int x = b->x0; x <= b->x1; x++) {
            float v = b->d[(size_t)y * b->w + x];
            if (!isfinite(v) || (b->use && !b->use[(size_t)(y - b->y0) * (b->x1 - b->x0 + 1) + (x - b->x0)])) continue;
            double r = v - model(p, x, y);
            s += r * r;
        }
    return s;
}

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

int trail_fit(const Image *im, double x1, double y1, double x2, double y2, double sigma0, Trail *t) {
    memset(t, 0, sizeof *t);
    if (!(sigma0 > 0.3)) sigma0 = 1.5;
    double L = hypot(x2 - x1, y2 - y1);
    double p[7] = { 0.5 * (x1 + x2), 0.5 * (y1 + y2), L, atan2(y2 - y1, x2 - x1), sigma0, 0, 0 };
    if (L < 0.5) p[3] = 0;
    double m = L / 2 + 5 * sigma0 + 4;
    Box b = { im->data, im->w, im->h, 0, 0, 0, 0, NULL };
    b.x0 = (int)floor(fmin(x1, x2) - m); b.x1 = (int)ceil(fmax(x1, x2) + m);
    b.y0 = (int)floor(fmin(y1, y2) - m); b.y1 = (int)ceil(fmax(y1, y2) + m);
    if (b.x0 < 0) b.x0 = 0;
    if (b.y0 < 0) b.y0 = 0;
    if (b.x1 > im->w - 1) b.x1 = im->w - 1;
    if (b.y1 > im->h - 1) b.y1 = im->h - 1;
    if (b.x1 - b.x0 < 4 || b.y1 - b.y0 < 4) return -1;
    /* starting sky and noise: median and spread of the box */
    int nb = (b.x1 - b.x0 + 1) * (b.y1 - b.y0 + 1), k = 0;
    float *tmp = malloc((size_t)nb * sizeof(float));
    if (!tmp) return -1;
    for (int y = b.y0; y <= b.y1; y++) for (int x = b.x0; x <= b.x1; x++) { float v = im->data[(size_t)y * im->w + x]; if (isfinite(v)) tmp[k++] = v; }
    if (k < 20) { free(tmp); return -1; }
    qsort(tmp, (size_t)k, sizeof(float), cmpf);
    p[6] = tmp[k / 2];
    double noise = (tmp[k / 2] - tmp[k / 6]) > 0 ? (tmp[k / 2] - tmp[k / 6]) / 0.967 : 1;   /* median - 16.7th percentile ≈ 0.967 sigma */
    free(tmp);
    /* where the trail really is: moments of the bright pixels in a corridor around the drawn segment, which need
     * not be drawn exactly */
    double R = fmax(6, 3 * 2.3548 * sigma0), ux = L > 0.5 ? (x2 - x1) / L : 1, uy = L > 0.5 ? (y2 - y1) / L : 0;
    double sw = 0, sx = 0, sy = 0;
    for (int pass = 0; pass < 2; pass++) {
        double cx = sw > 0 ? sx / sw : 0, cy = sw > 0 ? sy / sw : 0, sxx = 0, syy = 0, sxy = 0, w2 = 0;
        if (pass == 0) { sw = sx = sy = 0; }
        for (int y = b.y0; y <= b.y1; y++)
            for (int x = b.x0; x <= b.x1; x++) {
                double v = im->data[(size_t)y * im->w + x] - p[6];
                if (!(v > 2.5 * noise)) continue;
                double dx = x - x1, dy = y - y1, along = dx * ux + dy * uy, across = -dx * uy + dy * ux;
                if (fabs(across) > R || along < -R || along > L + R) continue;
                if (pass == 0) { sw += v; sx += v * x; sy += v * y; }
                else { double ex = x - cx, ey = y - cy; sxx += v * ex * ex; syy += v * ey * ey; sxy += v * ex * ey; w2 += v; }
            }
        if (sw <= 0) return -1;
        if (pass == 1 && w2 > 0) {
            sxx /= w2; syy /= w2; sxy /= w2;
            double th = 0.5 * atan2(2 * sxy, sxx - syy);
            if (cos(th - p[3]) < 0) th += M_PI;          /* keep the direction it was drawn in */
            double lam = 0.5 * (sxx + syy) + sqrt(0.25 * (sxx - syy) * (sxx - syy) + sxy * sxy);
            double Lm = sqrt(fmax(0, 12 * (lam - sigma0 * sigma0)));
            p[0] = cx; p[1] = cy;
            if (Lm > 2 * sigma0) { p[3] = th; p[2] = Lm; } else p[2] = fmax(L, 1);
            p[5] = sw / (sqrt(2 * M_PI) * sigma0 * fmax(p[2], 2 * sigma0));
        }
    }
    double xc0 = p[0], yc0 = p[1], L0 = p[2];
    /* only a corridor around the trail counts: stars in the corners of the box would pull the fit */
    int bw = b.x1 - b.x0 + 1, bh = b.y1 - b.y0 + 1;
    unsigned char *use = calloc((size_t)bw * bh, 1);
    if (!use) return -1;
    double cw = 4 * sigma0 + 3, ca = cos(p[3]), sa = sin(p[3]);
    int nuse = 0;
    for (int y = b.y0; y <= b.y1; y++)
        for (int x = b.x0; x <= b.x1; x++) {
            double dx = x - p[0], dy = y - p[1], u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
            if (fabs(v) <= cw && fabs(u) <= p[2] / 2 + cw + 2) { use[(size_t)(y - b.y0) * bw + (x - b.x0)] = 1; nuse++; }
        }
    b.use = use;
    double lambda = 1e-3, c0 = chi2(&b, p);
    double JtJ[7][7], g[7];
    int it;
    for (it = 0; it < 100; it++) {
        memset(JtJ, 0, sizeof JtJ); memset(g, 0, sizeof g);
        double h[7] = { 0.01, 0.01, 0.01, 1e-4, 0.005, 0, 0 };
        h[5] = 1e-3 * fmax(fabs(p[5]), 1e-6); h[6] = 1e-3 * fmax(fabs(p[6]), 1e-3) + 1e-3;
        for (int y = b.y0; y <= b.y1; y++)
            for (int x = b.x0; x <= b.x1; x++) {
                float v = im->data[(size_t)y * im->w + x];
                if (!isfinite(v) || !use[(size_t)(y - b.y0) * bw + (x - b.x0)]) continue;
                double m0 = model(p, x, y), J[7];
                for (int j = 0; j < 7; j++) {
                    double q[7]; memcpy(q, p, sizeof q); q[j] += h[j];
                    J[j] = (model(q, x, y) - m0) / h[j];
                }
                double r = v - m0;
                for (int a = 0; a < 7; a++) { g[a] += J[a] * r; for (int c = 0; c <= a; c++) JtJ[a][c] += J[a] * J[c]; }
            }
        for (int a = 0; a < 7; a++) for (int c = a + 1; c < 7; c++) JtJ[a][c] = JtJ[c][a];
        int improved = 0;
        for (int tries = 0; tries < 10; tries++) {
            double A[7][7], dp[7];
            memcpy(A, JtJ, sizeof A);
            for (int j = 0; j < 7; j++) A[j][j] *= 1 + lambda;
            if (solve7(A, g, dp)) { lambda *= 10; continue; }
            double q[7];
            for (int j = 0; j < 7; j++) q[j] = p[j] + dp[j];
            int sane = fabs(q[4]) > 0.3 && fabs(q[4]) < 20 && q[5] > 0 && fabs(q[2]) < 3 * L0 + 10 * sigma0 + 10 &&
                       hypot(q[0] - xc0, q[1] - yc0) < R + L0;
            double c1 = sane ? chi2(&b, q) : INFINITY;
            if (c1 < c0) {
                double rel = (c0 - c1) / c0;
                memcpy(p, q, sizeof p); c0 = c1;
                lambda = fmax(lambda / 10, 1e-9);
                improved = 1;
                if (rel < 1e-9) tries = 99;
                break;
            }
            lambda *= 10;
        }
        if (!improved) break;
    }
    /* covariance: (J^T J)^-1 times the residual variance */
    free(use);
    int npix = nuse;
    double s2 = c0 / fmax(1, npix - 7);
    for (int c = 0; c < 7; c++) {
        double e[7] = { 0 }, col[7];
        e[c] = 1;
        double A[7][7]; memcpy(A, JtJ, sizeof A);
        if (solve7(A, e, col)) return -1;   /* (use already freed) */
        for (int r = 0; r < 7; r++) t->cov[r][c] = col[r] * s2;
    }
    if (p[2] < 0) { p[2] = -p[2]; }
    p[4] = fabs(p[4]);
    t->xc = p[0]; t->yc = p[1]; t->len = p[2]; t->ang = p[3]; t->sigma = p[4]; t->amp = p[5]; t->bg = p[6];
    t->flux = p[5] * sqrt(2 * M_PI) * p[4] * p[2];
    t->rms = sqrt(s2);
    t->npix = npix; t->iter = it;
    /* SNR of the total flux against the sky noise over the trail's footprint (~ len x 3 sigma) */
    double area = (p[2] + 2 * p[4]) * 2.5 * p[4] * 2;
    /* against the sky noise, not the residuals: a star in the box must not lower it */
    t->snr = noise > 0 ? t->flux / (noise * sqrt(fmax(area, 1))) : 0;
    if (!isfinite(t->xc) || !isfinite(t->len) || t->amp <= 0 || t->sigma > 20 || t->sigma < 0.2) return -1;
    return 0;
}

void trail_ends(const Trail *t, double *x1, double *y1, double *x2, double *y2) {
    double c = cos(t->ang), s = sin(t->ang), h = t->len / 2;
    *x1 = t->xc - h * c; *y1 = t->yc - h * s;
    *x2 = t->xc + h * c; *y2 = t->yc + h * s;
}

int trail_points(const Trail *t, double spacing, int max, double *x, double *y, double *frac) {
    if (max < 2) return 0;
    int nseg = spacing > 0 ? (int)lround(t->len / spacing) : 1;
    if (nseg < 1) nseg = 1;
    if (nseg + 1 > max) nseg = max - 1;
    double x1, y1, x2, y2;
    trail_ends(t, &x1, &y1, &x2, &y2);
    for (int i = 0; i <= nseg; i++) {
        double f = (double)i / nseg;
        x[i] = x1 + f * (x2 - x1); y[i] = y1 + f * (y2 - y1); frac[i] = f;
    }
    return nseg + 1;
}

void trail_point_error(const Trail *t, double f, double *ex, double *ey) {
    /* point = (xc, yc) + (f - 1/2) len (cos ang, sin ang) */
    double c = cos(t->ang), s = sin(t->ang), d = f - 0.5;
    double Jx[4] = { 1, 0, d * c, -d * t->len * s }, Jy[4] = { 0, 1, d * s, d * t->len * c };
    double vx = 0, vy = 0;
    for (int a = 0; a < 4; a++) for (int b = 0; b < 4; b++) { vx += Jx[a] * t->cov[a][b] * Jx[b]; vy += Jy[a] * t->cov[a][b] * Jy[b]; }
    *ex = sqrt(fmax(vx, 0)); *ey = sqrt(fmax(vy, 0));
}
