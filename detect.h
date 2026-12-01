/* Astrographia — background, star detection and star measurement.
 * Part of the core shared with Photometria. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Coordinates: x and y from 0, with the centre of the first pixel at (0, 0).
 * Add 1 for the FITS convention (centre of the first pixel at (1, 1)). */
#ifndef AG_DETECT_H
#define AG_DETECT_H

#include "fits.h"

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

enum {
    STAR_SATURATED = 1,   /* a pixel in the aperture reaches the saturation level */
    STAR_EDGE      = 2,   /* the aperture or the sky annulus leaves the image */
    STAR_NOFIT     = 4,   /* the Gaussian fit failed; centroid from moments */
    STAR_ELONGATED = 8,   /* axis ratio above 1.5: blend, trail or bad tracking */
};

typedef struct {
    double x, y;          /* centroid */
    double ex, ey;        /* formal 1-sigma error of the centroid (px), 0 if unknown */
    double fwhm;          /* mean FWHM (px) */
    double fwhm_x, fwhm_y;/* along the axes, from the Gaussian fit (or both = fwhm) */
    double peak;          /* above the background */
    double flux;          /* net flux in the aperture (data units) */
    double bg, bgsig;     /* local sky per pixel and its noise */
    double snr;
    double rap;           /* aperture radius used (px) */
    int    npix;          /* pixels above the threshold (0 when measured by hand) */
    int    flags;
} Star;

/* Measures a star near (x0, y0): centroid, FWHM, aperture flux and SNR.
 * Returns 0 if a star was measured, -1 if there is nothing there. */
int star_measure(const Image *im, const BgMesh *m, double x0, double y0, const DetectParams *p, Star *s);

/* Finds and measures the stars of an image, brightest first.
 * mesh may be NULL; if not, the background mesh is kept there (caller frees it). */
int detect_stars(const Image *im, const DetectParams *p, BgMesh *mesh, Star **stars, int *nstars);

double stars_median_fwhm(const Star *s, int n);

#endif
