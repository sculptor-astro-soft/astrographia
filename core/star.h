/* Sculptor Astro Core — a measured star: the result of detection, used by the plate reduction.
 * Coordinates from 0, the centre of the first pixel at (0, 0).
 * C99, no GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef SAC_STAR_H
#define SAC_STAR_H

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

#endif
