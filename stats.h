/* Sculptor Astro Core — robust statistics on float pixels (NaN aware).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_STATS_H
#define AG_STATS_H

#include <stddef.h>
#include "fits.h"

/* k-th smallest (0-based) of v[0..n-1]; reorders v. */
double stats_select(float *v, size_t n, size_t k);
double stats_median(float *v, size_t n);

/* Iterative kappa-sigma clipping around the median. Works in place (keeps the survivors at the front).
 * Returns how many values survive; med and sigma are the median and standard deviation of the survivors. */
size_t stats_clip(float *v, size_t n, double kappa, int iter, double *med, double *sigma);

/* Whole-image statistics from a regular sample of the finite pixels (at most ~250000). */
typedef struct {
    double min, max, mean;       /* exact, over every finite pixel */
    double median, bg, sigma;    /* from the sample; bg and sigma after 3-sigma clipping */
    size_t nfinite;
    float *sorted;               /* the sample, sorted, for percentiles */
    size_t nsorted;
} ImStats;

int    image_stats(const Image *im, ImStats *s);
double stats_percentile(const ImStats *s, double pct);     /* pct in 0..100 */
void   imstats_free(ImStats *s);

#endif
