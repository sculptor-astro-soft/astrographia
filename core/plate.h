/* Sculptor Astro Core — plate reduction: standard coordinates as a polynomial of order 1, 2 or 3 in x and y.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 *   xi  = a0 + a1 u + a2 v [+ a3 u^2 + a4 uv + a5 v^2 [+ a6 u^3 + a7 u^2 v + a8 u v^2 + a9 v^3]]
 *   eta = b0 + b1 u + ...                     with u = (x - xc) / norm, v = (y - yc) / norm
 * xi and eta are the gnomonic (tangent-plane) coordinates of the star around (ra0, dec0).
 * Order 1 is the classical six-constant reduction; order 2 and 3 absorb the field distortion. */
#ifndef AG_PLATE_H
#define AG_PLATE_H

#include <stddef.h>
#include "catalog.h"
#include "star.h"
#include "match.h"
#include "wcs.h"

typedef struct {
    int    valid, order, nterms;
    double ra0, dec0;
    double xc, yc, norm;
    double a[10], b[10];
    int    nref, nused;
    double rms_ra, rms_dec;       /* arcsec, over the stars used */
    double zp, zp_sig;            /* catalogue magnitude = zp - 2.5 log10(flux); 0 if unknown */
    int    nzp;
    char   band[4];               /* band of the zero point ("G", "R"...); "" = that of the catalogue */
    int    nsolar;                /* how many of the nzp stars have about the colour of the Sun (0 = colour not used) */
    double scale, rotation;       /* arcsec/px and position angle of +y (deg), for display */
    int    flipped;
} Plate;

typedef struct {
    int    star, cat;             /* indices in the detection list and in the catalogue */
    double x, y, flux;
    double ra, dec, mag;          /* catalogue, at the epoch of the image */
    double bprp; int has_color;   /* Gaia colour, when the catalogue has it */
    double pmag;                  /* magnitude in the band of the photometry (NAN: not usable for the zero point) */
    double dra, ddec;             /* fit - catalogue, arcsec (dra already times cos dec) */
    int    used, saturated;
} RefStar;

int  plate_terms(int order);
int  plate_fit(Plate *pl, RefStar *r, int n, int order, double max_resid);
void plate_pix2sky(const Plate *pl, double x, double y, double *ra, double *dec);
int  plate_sky2pix(const Plate *pl, double ra, double dec, double *x, double *y);
void plate_to_wcs(const Plate *pl, Wcs *w);       /* linear approximation at the centre */
/* Exact conversion to a FITS WCS: TAN for order 1, TAN-SIP (with the inverse AP, BP) for orders 2 and 3. */
int  plate_to_sip(const Plate *pl, int w, int h, Wcs *out);
/* The other way: a plate (without reference stars) that reproduces a WCS read from a header. */
int  plate_from_wcs(const Wcs *wc, int w, int h, Plate *pl);
double plate_mag(const Plate *pl, double flux);   /* NAN without zero point */

/* The zero point in `band` ('G', 'V', 'R'...): from the catalogue magnitudes if they are in that band, else from
 * Gaia G and BP - RP (photband.h). With colours, only stars of about the solar colour are used when there are at
 * least 5. If the band cannot be had from this catalogue, the catalogue's band is used and note says so.
 * Returns 0 when there is a zero point. */
int plate_photometry(Plate *pl, RefStar *r, int n, char band, const Catalog *cat, char *note, size_t notelen);

typedef struct {
    double ra, dec;          /* approximate centre of the image, deg */
    double scale;            /* approximate arcsec/px (from focal length and pixel size) */
    double scale_tol;        /* accepted error of the scale, fraction (0.05) */
    double pointing;         /* error of the centre, arcmin (search radius beyond the field) */
    int    order;            /* 1, 2 or 3 */
    double max_resid;        /* reject reference stars with larger residuals, arcsec (0 = 3 sigma) */
    double match_radius;     /* px, to pair catalogue and image stars after the first solution */
    int    allow_flip;
} SolveParams;

void solve_defaults(SolveParams *p);

/* Identifies the catalogue stars among the detected ones and reduces the plate.
 * The catalogue must already be at the epoch of the image (cat_propagate).
 * On success returns 0, fills pl and *refs (caller frees). msg explains a failure or summarises. */
int plate_solve(const Star *st, int nst, int w, int h, const Catalog *cat, const SolveParams *sp,
                Plate *pl, RefStar **refs, int *nrefs, char *msg, size_t msglen);

#endif
