/* Sculptor Astro Core — background mesh and star detection.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "detect.h"
#include "stats.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ parameters */

void detect_defaults(DetectParams *p) {
    p->kappa = 5.0;
    p->minpix = 5;
    p->mesh = 64;
    p->edge = 5;
    p->maxstars = 5000;
    p->method = CENTROID_GAUSS;
    p->gain = 1.0;
    p->satlevel = 0;
    p->min_fwhm = 0.8;
    p->aperture = 0;
}

void detect_params_from_header(DetectParams *p, const Image *im) {
    double g;
    if ((hdr_get_double(&im->hdr, "EGAIN", &g) || hdr_get_double(&im->hdr, "GAIN", &g)) && g > 0.01 && g < 1000)
        p->gain = g;
    if (im->satlevel > 0) p->satlevel = im->satlevel;
}

/* ------------------------------------------------------------------ background mesh */

void bgmesh_free(BgMesh *m) { free(m->bg); free(m->sig); memset(m, 0, sizeof *m); }

static void median3x3(float *a, int nx, int ny) {
    float *o = malloc((size_t)nx * ny * sizeof(float));
    if (!o) return;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            float v[9]; int n = 0;
            for (int dj = -1; dj <= 1; dj++)
                for (int di = -1; di <= 1; di++) {
                    int ii = i + di, jj = j + dj;
                    if (ii < 0 || jj < 0 || ii >= nx || jj >= ny) continue;
                    float x = a[jj * nx + ii];
                    if (isfinite(x)) v[n++] = x;
                }
            o[j * nx + i] = n ? (float)stats_median(v, (size_t)n) : NAN;
        }
    memcpy(a, o, (size_t)nx * ny * sizeof(float));
    free(o);
}

int bgmesh_build(const Image *im, int cell, BgMesh *m) {
    memset(m, 0, sizeof *m);
    if (cell < 8) cell = 8;
    if (cell > im->w && cell > im->h) cell = im->w > im->h ? im->w : im->h;
    m->w = im->w; m->h = im->h; m->cell = cell;
    m->nx = (im->w + cell - 1) / cell;
    m->ny = (im->h + cell - 1) / cell;
    size_t nc = (size_t)m->nx * m->ny;
    m->bg = malloc(nc * sizeof(float));
    m->sig = malloc(nc * sizeof(float));
    float *buf = malloc((size_t)cell * cell * sizeof(float));
    if (!m->bg || !m->sig || !buf) { free(buf); bgmesh_free(m); return -1; }
    double gsum = 0, gsig = 0; int ngood = 0;
    for (int j = 0; j < m->ny; j++)
        for (int i = 0; i < m->nx; i++) {
            int x0 = i * cell, y0 = j * cell;
            int x1 = x0 + cell > im->w ? im->w : x0 + cell, y1 = y0 + cell > im->h ? im->h : y0 + cell;
            size_t n = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    float v = im->data[(size_t)y * im->w + x];
                    if (isfinite(v)) buf[n++] = v;
                }
            double med = NAN, sig = NAN;
            if (n >= 16 && n * 10 >= (size_t)(x1 - x0) * (y1 - y0)) {
                size_t k = stats_clip(buf, n, 3.0, 5, &med, &sig);
                /* crowded cell (a bright star or a nebula fills it): SExtractor's mode estimate */
                if (k > 2) {
                    double mean = 0; for (size_t q = 0; q < k; q++) mean += buf[q]; mean /= k;
                    if (sig > 0 && fabs(mean - med) / sig < 0.3) med = 2.5 * med - 1.5 * mean;
                }
            }
            m->bg[j * m->nx + i] = (float)med;
            m->sig[j * m->nx + i] = (float)sig;
            if (isfinite(med) && isfinite(sig)) { gsum += med; gsig += sig; ngood++; }
        }
    free(buf);
    /* cells without enough good pixels take the average of the image */
    for (size_t c = 0; c < nc; c++)
        if (!isfinite(m->bg[c]) || !isfinite(m->sig[c])) {
            m->bg[c] = ngood ? (float)(gsum / ngood) : 0;
            m->sig[c] = ngood ? (float)(gsig / ngood) : 1;
        }
    if (m->nx >= 3 || m->ny >= 3) { median3x3(m->bg, m->nx, m->ny); median3x3(m->sig, m->nx, m->ny); }
    return 0;
}

double bgmesh_at(const BgMesh *m, double x, double y, double *sig) {
    double fx = (x + 0.5) / m->cell - 0.5, fy = (y + 0.5) / m->cell - 0.5;
    int i0 = (int)floor(fx), j0 = (int)floor(fy);
    double tx = fx - i0, ty = fy - j0;
    if (i0 < 0) { i0 = 0; tx = 0; }
    if (j0 < 0) { j0 = 0; ty = 0; }
    if (i0 >= m->nx - 1) { i0 = m->nx - 1; tx = 0; }
    if (j0 >= m->ny - 1) { j0 = m->ny - 1; ty = 0; }
    int i1 = i0 + 1 < m->nx ? i0 + 1 : i0, j1 = j0 + 1 < m->ny ? j0 + 1 : j0;
#define AT(a, i, j) ((double)(a)[(j) * m->nx + (i)])
#define BIL(a) ((1 - tx) * (1 - ty) * AT(a, i0, j0) + tx * (1 - ty) * AT(a, i1, j0) + (1 - tx) * ty * AT(a, i0, j1) + tx * ty * AT(a, i1, j1))
    if (sig) *sig = BIL(m->sig);
    return BIL(m->bg);
#undef BIL
#undef AT
}

/* ------------------------------------------------------------------ detection */

typedef struct { double x, y, peak; int npix; } Cand;

static int cmp_flux(const void *a, const void *b) {
    double fa = ((const Star *)a)->flux, fb = ((const Star *)b)->flux;
    return (fa < fb) - (fa > fb);
}

int detect_stars(const Image *im, const DetectParams *p, BgMesh *mesh_out, Star **stars, int *nstars) {
    *stars = NULL; *nstars = 0;
    BgMesh m;
    if (bgmesh_build(im, p->mesh, &m)) return -1;
    int w = im->w, h = im->h;
    size_t n = (size_t)w * h;
    uint8_t *mask = calloc(n, 1);
    float *sm = NULL;
    size_t scap = 4096, *stack = malloc(scap * sizeof(size_t));
    int ccap = 1024, nc = 0;
    Cand *cand = malloc((size_t)ccap * sizeof(Cand));
    if (!mask || !stack || !cand) goto oom;

    /* threshold on the image smoothed with a Gaussian close to a typical star (sigma 1.2 px, 5x5):
     * a matched filter, so faint stars spread over many pixels still stand out of the noise */
    double ker[5][5], ksum = 0, k2 = 0;
    for (int j = -2; j <= 2; j++)
        for (int i = -2; i <= 2; i++) { ker[j + 2][i + 2] = exp(-(i * i + j * j) / (2 * 1.44)); ksum += ker[j + 2][i + 2]; }
    for (int j = 0; j < 5; j++) for (int i = 0; i < 5; i++) { ker[j][i] /= ksum; k2 += ker[j][i] * ker[j][i]; }
    double knoise = sqrt(k2);   /* noise of the smoothed image, in units of the pixel noise */
    sm = malloc(n * sizeof(float));   /* smoothed, background-subtracted, in sigmas */
    if (!sm) goto oom;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double s, b = bgmesh_at(&m, x, y, &s), acc = 0, wk = 0;
            for (int j = -2; j <= 2; j++) {
                int yy = y + j;
                if (yy < 0 || yy >= h) continue;
                for (int i = -2; i <= 2; i++) {
                    int xx = x + i;
                    if (xx < 0 || xx >= w) continue;
                    float v = im->data[(size_t)yy * w + xx];
                    if (!isfinite(v)) continue;
                    acc += ker[j + 2][i + 2] * (v - b); wk += ker[j + 2][i + 2];
                }
            }
            float val = wk > 0.5 && s > 0 ? (float)(acc / wk / (s * knoise)) : 0;
            sm[(size_t)y * w + x] = val;
            if (val > p->kappa) mask[(size_t)y * w + x] = 1;
        }

    /* connected components, 8-neighbourhood */
    for (size_t i0 = 0; i0 < n; i0++) {
        if (mask[i0] != 1) continue;
        size_t sp = 0; stack[sp++] = i0; mask[i0] = 2;
        int np = 0; double peak = -INFINITY; int px = 0, py = 0;
        while (sp) {
            size_t i = stack[--sp];
            int x = (int)(i % w), y = (int)(i / w);
            double v = sm[i];
            np++;
            if (v > peak) { peak = v; px = x; py = y; }
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                    size_t k = (size_t)yy * w + xx;
                    if (mask[k] != 1) continue;
                    mask[k] = 2;
                    if (sp == scap) {
                        size_t *ns = realloc(stack, scap * 2 * sizeof(size_t));
                        if (!ns) goto oom;
                        stack = ns; scap *= 2;
                    }
                    stack[sp++] = k;
                }
        }
        if (np < p->minpix) continue;
        if (px < p->edge || py < p->edge || px >= w - p->edge || py >= h - p->edge) continue;
        if (nc == ccap) {
            Cand *nn = realloc(cand, (size_t)ccap * 2 * sizeof(Cand));
            if (!nn) goto oom;
            cand = nn; ccap *= 2;
        }
        /* start from the brightest pixel: the flux-weighted centre of a blend falls between the stars */
        cand[nc].x = px; cand[nc].y = py; cand[nc].peak = peak; cand[nc].npix = np;
        nc++;
    }
    free(mask); mask = NULL;
    free(sm); sm = NULL;
    free(stack); stack = NULL;

    Star *out = malloc((size_t)(nc ? nc : 1) * sizeof(Star));
    if (!out) goto oom;
    int ns = 0;
    for (int c = 0; c < nc; c++) {
        Star s;
        if (star_measure(im, &m, cand[c].x, cand[c].y, p, &s)) continue;
        if (s.flux <= 0 || s.fwhm < p->min_fwhm) continue;
        if (s.x < p->edge || s.y < p->edge || s.x > w - 1 - p->edge || s.y > h - 1 - p->edge) continue;
        s.npix = cand[c].npix;
        out[ns++] = s;
    }
    free(cand); cand = NULL;
    /* cosmic rays and hot pixels: much sharper than the stars of the image */
    double fw = stars_median_fwhm(out, ns);
    if (fw > 2.0) {
        int k2 = 0;
        for (int i = 0; i < ns; i++) if (out[i].fwhm >= 0.45 * fw || (out[i].flags & STAR_SATURATED)) out[k2++] = out[i];
        ns = k2;
    }
    qsort(out, (size_t)ns, sizeof(Star), cmp_flux);
    /* two candidates that converged on the same star: keep the first (brightest) */
    int k = 0;
    for (int i = 0; i < ns; i++) {
        int dup = 0;
        for (int j = 0; j < k && !dup; j++) {
            double dx = out[i].x - out[j].x, dy = out[i].y - out[j].y;
            double r = 0.5 * fmax(out[j].fwhm, 1.0);
            if (dx * dx + dy * dy < r * r) dup = 1;
        }
        if (!dup) out[k++] = out[i];
        if (k >= p->maxstars) break;
    }
    *stars = out; *nstars = k;
    if (mesh_out) *mesh_out = m; else bgmesh_free(&m);
    return 0;
oom:
    free(mask); free(sm); free(stack); free(cand);
    bgmesh_free(&m);
    return -1;
}

static int cmpd(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

double stars_median_fwhm(const Star *s, int n) {
    double *v = malloc((size_t)(n ? n : 1) * sizeof(double));
    int k = 0;
    if (!v) return NAN;
    for (int i = 0; i < n; i++) if (!(s[i].flags & (STAR_SATURATED | STAR_EDGE)) && s[i].snr > 10) v[k++] = s[i].fwhm;
    if (k == 0) for (int i = 0; i < n; i++) v[k++] = s[i].fwhm;
    double r = NAN;
    if (k) { qsort(v, (size_t)k, sizeof(double), cmpd); r = k % 2 ? v[k / 2] : 0.5 * (v[k / 2 - 1] + v[k / 2]); }
    free(v);
    return r;
}
