/* Sculptor Astro Core — robust statistics. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

double stats_select(float *v, size_t n, size_t k) {
    if (n == 0) return NAN;
    if (k >= n) k = n - 1;
    /* Wirth's selection; signed indices so nothing wraps around */
    long long l = 0, m = (long long)n - 1, kk = (long long)k;
    while (l < m) {
        float x = v[kk];
        long long i = l, j = m;
        do {
            while (v[i] < x) i++;
            while (x < v[j]) j--;
            if (i <= j) { float t = v[i]; v[i] = v[j]; v[j] = t; i++; j--; }
        } while (i <= j);
        if (j < kk) l = i;
        if (kk < i) m = j;
    }
    return v[k];
}

double stats_median(float *v, size_t n) {
    if (n == 0) return NAN;
    double m = stats_select(v, n, n / 2);
    if (n % 2 == 0) {
        /* lower middle value: largest of the lower half */
        float lo = v[0];
        for (size_t i = 1; i < n / 2; i++) if (v[i] > lo) lo = v[i];
        m = 0.5 * (m + lo);
    }
    return m;
}

size_t stats_clip(float *v, size_t n, double kappa, int iter, double *med, double *sigma) {
    double m = NAN, s = NAN;
    for (int it = 0; it <= iter && n > 0; it++) {
        m = stats_median(v, n);
        double sum = 0, sum2 = 0;
        for (size_t i = 0; i < n; i++) { double d = v[i] - m; sum += d; sum2 += d * d; }
        double mean = sum / n;
        s = n > 1 ? sqrt(fmax(sum2 / n - mean * mean, 0) * n / (n - 1)) : 0;
        if (it == iter || s <= 0) break;
        size_t k = 0;
        for (size_t i = 0; i < n; i++) if (fabs(v[i] - m) <= kappa * s) v[k++] = v[i];
        if (k == n) break;
        n = k;
    }
    if (med) *med = m;
    if (sigma) *sigma = s;
    return n;
}

static int cmpf(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

int image_stats(const Image *im, ImStats *s) {
    memset(s, 0, sizeof *s);
    size_t n = (size_t)im->w * im->h;
    size_t step = n / 250000 + 1;
    float *smp = malloc((n / step + 1) * sizeof(float));
    float *tmp = malloc((n / step + 1) * sizeof(float));
    if (!smp || !tmp) { free(smp); free(tmp); return -1; }
    double mn = INFINITY, mx = -INFINITY, sum = 0;
    size_t nf = 0, ns = 0;
    for (size_t i = 0; i < n; i++) {
        float v = im->data[i];
        if (!isfinite(v)) continue;
        nf++; sum += v;
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    /* sample a regular grid of positions (odd step avoids beating with Bayer patterns and rows) */
    if (step > 1 && step % 2 == 0) step++;
    for (size_t i = 0; i < n; i += step) if (isfinite(im->data[i])) smp[ns++] = im->data[i];
    s->nfinite = nf;
    if (nf == 0) { free(smp); free(tmp); s->min = s->max = s->mean = s->median = s->bg = s->sigma = NAN; return 0; }
    s->min = mn; s->max = mx; s->mean = sum / nf;
    memcpy(tmp, smp, ns * sizeof(float));
    s->median = stats_median(tmp, ns);
    memcpy(tmp, smp, ns * sizeof(float));
    stats_clip(tmp, ns, 3.0, 5, &s->bg, &s->sigma);
    free(tmp);
    qsort(smp, ns, sizeof(float), cmpf);
    s->sorted = smp; s->nsorted = ns;
    return 0;
}

double stats_percentile(const ImStats *s, double pct) {
    if (!s->nsorted) return NAN;
    double r = pct / 100.0 * (s->nsorted - 1);
    if (r <= 0) return s->sorted[0];
    if (r >= s->nsorted - 1) return s->sorted[s->nsorted - 1];
    size_t i = (size_t)r;
    double f = r - i;
    return s->sorted[i] * (1 - f) + s->sorted[i + 1] * f;
}

void imstats_free(ImStats *s) { free(s->sorted); s->sorted = NULL; s->nsorted = 0; }
