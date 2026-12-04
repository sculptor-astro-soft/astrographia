/* Astrographia — following a moving object through a series, and astrometry along the trail of a fast one.
 * Part of the core shared with Photometria. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Positions are in one common pixel frame for the whole series (the frame of the reference image), so a
 * uniform motion on the sky is a straight line at constant speed; times in days. */
#ifndef AG_TRACK_H
#define AG_TRACK_H

#include "fits.h"

typedef struct { double x, y; } TrackXY;

/* Straight line at constant speed through n points: position at t0 and velocity (px/day).
 * Returns the rms of the residuals (px), NAN if it cannot be fitted (n < 2 or all at the same time). */
double track_fit(const double *t, const double *x, const double *y, int n, double t0,
                 double *x0, double *y0, double *vx, double *vy);

/* With a single position known (t0, x0, y0): the velocity that best explains the candidates of the other
 * images. cand[i] are the detections of image i that do not stay put (not stars), at time tf[i]. A velocity
 * is proposed by every candidate within vmax (px/day) and scored by how many images have a candidate within
 * tol px of where it predicts; the best is refined by least squares on the images that agree.
 * Returns the number of images that agree (besides the marked one), 0 if none; vx, vy and the chosen
 * candidate of each image (index, or -1) in pick[]. */
int track_search(double t0, double x0, double y0, const double *tf, TrackXY *const *cand, const int *ncand, int nf,
                 double vmax, double tol, double *vx, double *vy, int *pick);

/* A trailed image of a point moving uniformly during the exposure: a segment convolved with a Gaussian. */
typedef struct {
    double xc, yc;        /* centre (px, from 0) */
    double len;           /* length of the segment (px): the motion during the exposure */
    double ang;           /* direction (rad) from end 1 to end 2, as given at the start */
    double sigma;         /* Gaussian width (px); FWHM = 2.3548 sigma */
    double amp, bg;       /* height above the sky (per px of the trail's axis) and sky */
    double flux;          /* total, data units */
    double cov[7][7];     /* covariance of xc, yc, len, ang, sigma, amp, bg (scaled by the residual variance) */
    double rms;           /* of the residuals, data units */
    double snr;
    int    npix, iter;
} Trail;

/* Fits a trail whose ends are about (x1, y1) and (x2, y2); sigma0 is the stellar width (px), 0 = unknown.
 * Returns 0 if it converged. The ends are kept in that order: end 1 = centre - len/2 along ang. */
int trail_fit(const Image *im, double x1, double y1, double x2, double y2, double sigma0, Trail *t);

void trail_ends(const Trail *t, double *x1, double *y1, double *x2, double *y2);

/* Points from end 1 to end 2, equally spaced, as close as possible to `spacing` px apart (at least 2 points:
 * the ends). frac[i] in [0, 1] is the fraction of the exposure at each one. Returns the number of points. */
int trail_points(const Trail *t, double spacing, int max, double *x, double *y, double *frac);

/* 1-sigma error (px) of a point at fraction f along the trail, along x and y, from the covariance. */
void trail_point_error(const Trail *t, double f, double *ex, double *ey);

#endif
