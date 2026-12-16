/* Sculptor Astro Core — the orbit and its covariance from the Small-Body DataBase of JPL (sbdb.api with cov=mat), and the
 * uncertainty ellipse it gives on the sky at another date: the covariance of the elements (e, q, tp, node, peri, i)
 * carried to the place by numerical differences through the integration with the planets.
 * C99 + libm; the download is done by whoever calls (curl). Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_SBDB_H
#define AG_SBDB_H

#include <stddef.h>
#include "orbit.h"

typedef struct {
    char   des[32];             /* designation as JPL gives it ("596", "2010 AB12") */
    char   fullname[64];
    double epoch;               /* of the covariance, TDB JD */
    double el[6];               /* e, q (au), tp (TDB JD), node, peri, i (deg), ecliptic J2000, at that epoch */
    double P[6][6];             /* their covariance (au, d, deg) */
} SbdbOrbit;

/* Reads the JSON of sbdb.api?sstr=…&cov=mat. 0 = ok; -1 with msg (no covariance, an error of the API, a comet…). */
int sbdb_parse(const char *json, SbdbOrbit *o, char *msg, size_t msglen);

/* The nominal place (deg) and the sky covariance (east, north; arcsec²: vx, vy, cxy) at jd_tdb seen from O
 * (heliocentric, au). Integrates with the eight planets: 13 propagations from the epoch of the covariance. 0 = ok. */
int sbdb_sky(const SbdbOrbit *o, const double O[3], double jd_tdb, double *ra, double *dec, double C[3]);

/* The query for an object: the designation as the MPC writes it ("(596) Scheila" → "596"; "2010 AB12"). */
void sbdb_query_name(const char *readable, unsigned number, char *out, size_t outlen);

#endif
