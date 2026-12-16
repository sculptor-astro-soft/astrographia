/* Astrographia — the asteroids of a field: the known ones (MPCORB / astorb) and the own orbits (saved from the
 * Orbit window), their places at the time of each image, and the identification of a measured object.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_ASTFIELD_H
#define AG_ASTFIELD_H

#include "../core/mpcorb.h"
#include "../core/sbdb.h"
#include "orbreport.h"

#define FAM_OWN FAM_N          /* an own orbit */

/* the three ways of seeing how well an orbit is known, as an ellipse on the sky */
enum { ELL_U, ELL_CEU, ELL_COV, ELL_N };   /* U of the MPCORB, CEU of the astorb, a covariance (JPL, or the own fit) */

typedef struct {
    char   name[40];           /* "(596) Scheila", "objeto#1" */
    char   desig[24];          /* for the report: "596", "2010 AB12", "objeto#1" */
    char   packed[8];
    int    fam;                /* FAM_* or FAM_OWN */
    uint32_t flags;
    int    own;                /* index of the own orbit, -1 for a known asteroid */
    double H, G;
    double ra, dec, mag, rate, pa, sep;   /* at the reference instant */
    double unc;                /* uncertainty of the place, arcsec (own orbits: search radius; known: by its quality) */
    int    refined;
    State  st;                 /* heliocentric; for the known ones at the reference instant */
    MpcEll ell[ELL_N];         /* 1-sigma ellipses at the reference instant (ok = 0 when there is none) */
    double cov_de, cov_dn;     /* centre of the covariance ellipse from the place (east, north; arcsec): JPL's own orbit */
    int    u;                  /* U, -1 if unknown */
    double ceu;                /* CEU at the reference instant (arcsec), 0 if unknown */
} AstObj;

typedef struct {
    double  jd_ref;            /* UTC */
    Site    site;
    int     site_ok;           /* 0: geocentric (no own site in Preferences) */
    double  ra0, dec0, radius, mag_lim;
    AstObj *o;
    int     n;
    char    source[16];
    double  db_epoch;          /* epoch of the catalogue (TT JD), 0 if none */
} AstField;

/* Fills the field: the known asteroids of db (may be NULL) and the own orbits that fall in the circle.
 * progress as in mpcorb_search. Returns the number of objects, -1 if cancelled. */
int  astfield_search(AstField *f, const MpcDb *db, const OrbitJob *own, int nown, const Site *site, int site_ok,
                     double jd_utc, double ra0, double dec0, double radius, double mag_lim,
                     int (*progress)(void *ud, double frac), void *ud);
void astfield_free(AstField *f);

/* The covariance of JPL for one object of the field: its ellipse and the centre of JPL's orbit (0 = ok). */
int  astfield_apply_jpl(AstField *f, int idx, const SbdbOrbit *so);
/* The same from the JSON files already downloaded in dir (named by astfield_jpl_query): how many applied. */
int  astfield_apply_jpl_cache(AstField *f, const char *dir, double max_age_days);
/* The query of JPL for an object, and the name of its file in the cache ("596", "2010_AB12.json"). */
void astfield_jpl_query(const AstObj *a, char *q, size_t qlen, char *file, size_t flen);

/* Place (and V, NAN if unknown) of an object at another instant, from the site of the field. */
void astfield_place(const AstField *f, const AstObj *a, const OrbitJob *own, double jd_utc, double *ra, double *dec, double *mag);

/* ---- own orbits */
/* How many days after its last observation an own orbit keeps the object within max_arcsec of the predicted place
 * (the search radius of Väisälä, or 3 sigma of a fitted orbit). 0 if not even one day; 365 at most. */
double astfield_own_validity(const OrbitJob *j, const Site *site, double max_arcsec);
/* Arc (days) and the times of the first and last observation. */
void   astfield_own_arc(const OrbitJob *j, double *first, double *last);
/* A file name that says what the orbit is: "objeto1_2026-12-05_7obs_arco2.3h_vaisala.agorb" */
void   astfield_own_filename(const OrbitJob *j, char *out, size_t len);

/* ---- identification of a measured object */
typedef struct { double jd_utc, ra, dec, mag, sig; } AstMeas;

enum { ID_NO = 0, ID_MAYBE = 1, ID_MATCH = 2 };
typedef struct {
    int    obj;                /* index in the field */
    double dpos;               /* mean offset measured − predicted, arcsec */
    double drate, dpa, dmag;   /* "/min, deg, mag (NAN when it cannot be compared) */
    double rate, pa;           /* measured motion ("/min, deg; NAN with one position) */
    double score;
    int    verdict;            /* ID_* */
} AstMatch;

/* Compares the positions of one object with every object of the field. out gets the best first (at most max).
 * Returns how many. */
int  astfield_identify(const AstField *f, const OrbitJob *own, const AstMeas *m, int nm, AstMatch *out, int max);

#endif
