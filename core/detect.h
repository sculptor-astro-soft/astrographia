/* Sculptor Astro Core — background, star detection and star measurement.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Coordinates: x and y from 0, with the centre of the first pixel at (0, 0).
 * Add 1 for the FITS convention (centre of the first pixel at (1, 1)). */
#ifndef AG_DETECT_H
#define AG_DETECT_H

#include "fits.h"
#include "star.h"

/* Background mesh: sigma-clipped median and noise per cell, interpolated between cell centres. */
typedef struct {
    int w, h, cell, nx, ny;
    float *bg, *sig;
} BgMesh;

int    bgmesh_build(const Image *im, int cell, BgMesh *m);
double bgmesh_at(const BgMesh *m, double x, double y, double *sig);
void   bgmesh_free(BgMesh *m);

enum { CENTROID_MOMENTS = 0, CENTROID_GAUSS = 1 };

typedef struct {
    double kappa;        /* detection threshold in background sigmas (default 5) */
    int    minpix;       /* minimum connected pixels above the threshold (default 5) */
    int    mesh;         /* background cell size in pixels (default 64) */
    int    edge;         /* ignore detections this close to the border (default 5) */
    int    maxstars;     /* keep the brightest N (default 5000) */
    int    method;       /* CENTROID_GAUSS (default) or CENTROID_MOMENTS */
    double gain;         /* e-/ADU, for the SNR (default 1, or EGAIN/GAIN from the header) */
    double satlevel;     /* pixels at or above this are saturated (0 = unknown) */
    double min_fwhm;     /* reject sharper detections: hot pixels and cosmic rays (default 0.8 px) */
    double aperture;     /* fixed aperture radius in px; 0 = 1.5 FWHM of each star (default) */
} DetectParams;

void detect_defaults(DetectParams *p);
void detect_params_from_header(DetectParams *p, const Image *im);   /* gain and saturation */

/* Measures a star near (x0, y0): centroid, FWHM, aperture flux and SNR.
 * Returns 0 if a star was measured, -1 if there is nothing there. */
int star_measure(const Image *im, const BgMesh *m, double x0, double y0, const DetectParams *p, Star *s);

/* Finds and measures the stars of an image, brightest first.
 * mesh may be NULL; if not, the background mesh is kept there (caller frees it). */
int detect_stars(const Image *im, const DetectParams *p, BgMesh *mesh, Star **stars, int *nstars);

double stars_median_fwhm(const Star *s, int n);

#endif
