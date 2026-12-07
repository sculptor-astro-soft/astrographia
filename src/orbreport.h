/* Astrographia — orbit of one object from a set of observations, and its written report.
 * Shared by the window and the command line. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_ORBREPORT_H
#define AG_ORBREPORT_H

#include <stdio.h>
#include "obsparse.h"

typedef struct {
    Obs    *o;              /* the observations of the object (owned) */
    int     n;
    Orbit   orb;
    int     ok;
    char    msg[320];
    int     unknown_sites;  /* observations whose code is not in the list (taken as geocentric) */
    Site    eph_site;       /* where the ephemeris is computed for */
    double  epoch_out;      /* epoch of the elements shown (TDB JD) */
} OrbitJob;

/* Selects the observations of `desig` (NULL or "" = the object with most observations), prepares the
 * observer positions and fits the orbit. */
int  orbit_job_run(OrbitJob *j, const Obs *all, int n, const char *desig, const SiteList *sites, const Site *own, int own_ok);
void orbit_job_free(OrbitJob *j);

/* The whole text: elements, residuals, ephemeris (from jd0 every step days, nrows rows). */
void orbit_job_report(FILE *f, OrbitJob *j, double jd0, double step, int nrows);

/* Pieces of it, for the window. */
void orbit_job_elements(FILE *f, OrbitJob *j);
void orbit_job_residuals(FILE *f, const OrbitJob *j);
void orbit_job_ephemeris(FILE *f, OrbitJob *j, double jd0, double step, int nrows);

/* A sensible start for the ephemeris: one day after the last observation, at the same time of day. */
double orbit_job_default_start(const OrbitJob *j);

/* The orbit in a form Astrographia reads again: a block at the end of the saved text, from the line
 * "#AGORB 1" to "#AGORB END", with the state, its covariance and the observations. The text above it (elements,
 * residuals, ephemeris) is for people and is not read. */
void orbit_job_save_block(FILE *f, const OrbitJob *j);
/* Reads the block of a saved file. The observer positions are prepared again with sites and own. 0 if it worked. */
int  orbit_job_load(const char *path, OrbitJob *j, const SiteList *sites, const Site *own, int own_ok, char *err, size_t errlen);

#endif
