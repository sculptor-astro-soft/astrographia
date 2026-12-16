/* Sculptor Astro Core — world coordinates: gnomonic (TAN) projection with a CD matrix.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 * Pixel coordinates here are 0-based (see detect.h); CRPIX in the header is 1-based. */
#ifndef AG_WCS_H
#define AG_WCS_H

#include "fitshdr.h"

typedef struct {
    int valid;
    double crval[2];     /* RA, Dec of the reference point (deg) */
    double crpix[2];     /* reference pixel, FITS 1-based */
    double cd[2][2];     /* deg/pixel */
    double icd[2][2];
    int distorted;       /* TPV terms are present and are ignored */
    /* SIP distortion (Shupe et al. 2005): u' = u + sum A_pq u^p v^q, with u = x - CRPIX1 (FITS pixels) */
    int sip_order, sip_inv_order;
    double A[4][4], B[4][4];       /* forward, p + q <= 3 */
    double AP[5][5], BP[5][5];     /* inverse, p + q <= 4 */
} Wcs;

int  wcs_from_header(const Header *h, Wcs *w);           /* 1 if a usable TAN solution was found */
void wcs_set(Wcs *w, double ra0, double dec0, double crpix1, double crpix2, const double cd[2][2]);
void wcs_to_header(const Wcs *w, Header *h);       /* TAN, or TAN-SIP when sip_order >= 2 */
void wcs_pix2sky(const Wcs *w, double x, double y, double *ra, double *dec);
int  wcs_sky2pix(const Wcs *w, double ra, double dec, double *x, double *y);   /* 0 if behind the tangent plane */
double wcs_scale(const Wcs *w);                          /* arcsec/pixel */
double wcs_rotation(const Wcs *w);                       /* position angle of +y (north up = 0), deg */
int  wcs_flipped(const Wcs *w);                          /* 1 if the image is mirrored */

/* Tangent-plane (standard) coordinates, radians, as used in plate reduction. */
void tan_project(double ra0, double dec0, double ra, double dec, double *xi, double *eta);
void tan_deproject(double ra0, double dec0, double xi, double eta, double *ra, double *dec);

/* Text: "05 35 17.30", "-05 23 28.0" */
void fmt_ra(double ra_deg, char *out, int len, int decimals);
void fmt_dec(double dec_deg, char *out, int len, int decimals);

#endif
