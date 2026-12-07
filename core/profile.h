/* Sculptor Astro Core — radial profiles and Moffat / Gaussian fits to them.
 * The fits come from Photometria (core/profile.c), to share them later in the common core.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_PROFILE_H
#define AG_PROFILE_H

#include "fits.h"

/* Every valid pixel closer than rmax to (cx, cy): distance and value. Pixel centres at integers. */
int radial_profile(const Image *im, double cx, double cy, double rmax, double *r, double *v, int maxn);

typedef struct {
    int    ok;
    double amp, sky;       /* A and B */
    double alpha, beta;    /* Moffat: I = B + A (1 + (r/alpha)^2)^-beta */
    double sigma;          /* Gauss:  I = B + A exp(-r^2 / 2 sigma^2) */
    double fwhm;           /* px */
    double rms;
} PsfFit;

/* Least squares (Levenberg-Marquardt); sky0 and fwhm0 are starting values (NaN if unknown). */
void psf_fit_moffat(const double *r, const double *v, int n, double sky0, double fwhm0, PsfFit *f);
void psf_fit_gauss(const double *r, const double *v, int n, double sky0, double fwhm0, PsfFit *f);
double psf_moffat_eval(const PsfFit *f, double r);
double psf_gauss_eval(const PsfFit *f, double r);

#endif
