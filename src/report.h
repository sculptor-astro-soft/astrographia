/* Astrographia — measurements of moving objects and the report to the Minor Planet Center.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_REPORT_H
#define AG_REPORT_H

#include <stdio.h>
#include "config.h"

typedef struct {
    char   desig[24];      /* as typed: "596", "2010 AB12", or a temporary name */
    char   image[256];
    const void *frame;     /* the image it was measured on (identity only) */
    double jd;             /* UTC, middle of the exposure */
    double x, y;           /* FITS pixels */
    double ra, dec;        /* deg */
    double mag, snr, fwhm;
    double flux;           /* net flux (data units), to redo the magnitude when the plate changes */
    double ex, ey;         /* centroid error (px) */
    double sig_ra, sig_dec;/* arcsec: centroid error and plate rms combined */
    char   band[4];
    char   catalog[48];
} Meas;

/* MPC packed designation in 12 characters (cols 1-12 of the 80-column format).
 * Numbered asteroids go to cols 1-5, provisional ones (2010 AB12) to cols 6-12, anything else to cols 6-12 as is. */
void mpc_pack(const char *desig, char out[13]);

/* 80-column report (MPC1992) with its header lines. */
void report_mpc80(FILE *o, const Config *c, const Meas *m, int n, const char *net);

/* ADES PSV (version 2017). */
void report_ades(FILE *o, const Config *c, const Meas *m, int n, const char *astcat);

#endif
