/* Sculptor Astro Core — orbits of minor planets: two-body motion around the Sun, preliminary orbits
 * (Väisälä and Gauss), differential correction by least squares, ephemerides.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Frame: heliocentric, ICRS (equatorial J2000) axes; units au and days; times as TDB Julian dates.
 * The Earth comes from ERFA eraEpv00 (a few km), the planets from eraPlan94. Short arcs use two-body motion;
 * arcs of weeks or longer are fitted by numerical integration with the perturbations of the eight planets. */
#ifndef AG_ORBIT_H
#define AG_ORBIT_H

#define GM_SUN 2.9591220828559115e-4      /* k^2, au^3/day^2 */
#define C_AU_DAY 173.1446326846693        /* speed of light, au/day */
#define OBLIQ_J2000 (84381.448 / 3600.0)  /* deg, for the ecliptic elements (as the MPC) */

/* ---- time and places ---- */
double tt_minus_utc(double jd_utc);                      /* s, from the leap seconds (TAI-UTC + 32.184) */
double utc_to_tdb(double jd_utc);                        /* TDB ≈ TT here */
void   earth_helio(double jd_tdb, double r[3], double v[3]);

typedef struct {
    char   code[4];
    double lon;                 /* deg east */
    double rcos, rsin;          /* parallax constants (Earth radii); 0, 0 = geocentre */
    char   name[48];
} Site;

/* Site from geodetic coordinates (WGS84). */
void site_from_geodetic(Site *s, const char *code, double lon, double lat, double alt_m);
/* Heliocentric position and velocity of the observer at a UTC instant. */
void observer_helio(const Site *s, double jd_utc, double r[3], double v[3]);

/* MPC list of observatory codes (ObsCodes.html or .txt). Returns how many were read. */
typedef struct { Site *s; int n; } SiteList;
int    sites_load(SiteList *l, const char *path);
const Site *sites_find(const SiteList *l, const char *code);
void   sites_free(SiteList *l);

/* ---- two-body ---- */
typedef struct { double r[3], v[3], t; int pert; } State;   /* t: TDB JD; pert: with the planets (else two-body) */

int  kepler(const State *s0, double t, State *s1);       /* universal variables; 0 on success */
/* To another time: two-body, or numerical integration with the eight planets (ERFA plan94) when s0->pert. */
int  propagate(const State *s0, double t, State *s1);
/* Several times at once (one integration); out[i] at t[i], any order. */
int  propagate_many(const State *s0, const double *t, int n, State *out);
int  kepler_fg(const double r0[3], const double v0[3], double dt, double *f, double *g);

typedef struct {
    double epoch;               /* TDB JD */
    double a, e, i, node, peri, M;   /* au; deg, ecliptic and equinox J2000 */
    double q, Q, n, P, T;       /* perihelion, aphelion (au), mean motion (deg/day), period (years), time of perihelion (TDB JD) */
} Elements;

void elements_from_state(const State *s, Elements *el);
/* 1-sigma of a, e, i, node, peri, M from the covariance of a fitted orbit (0 = ok). */
int  elements_sigma(const State *s, const double cov[6][6], double sig[6]);
void state_from_elements(const Elements *el, State *s);  /* at el->epoch */

/* ---- observations ---- */
typedef struct {
    char   desig[24];
    double jd_utc, jd_tdb;
    double ra, dec;             /* deg, astrometric */
    double sig;                 /* arcsec (1 sigma per coordinate) */
    double mag;                 /* NAN if none */
    char   band;
    char   code[4];
    double O[3], Od[3];         /* observer, heliocentric (filled by obs_prepare) */
    Site   site;
    int    use, known_site;
    double res_ra, res_dec;     /* O - C, arcsec (res_ra already times cos dec) */
} Obs;

/* Fills the observer positions. Unknown codes are taken as geocentric (known_site = 0). */
void obs_prepare(Obs *o, int n, const SiteList *sites, const Site *own);

/* Astrometric place seen from O at time t (TDB), with light time. */
void predict(const State *s, const double O[3], double t, double *ra, double *dec, double *delta, double *r_sun);

/* ---- orbits ---- */
typedef struct {
    State  st;                  /* at the epoch */
    int    nobs, nused;
    double rms;                 /* arcsec */
    double arc;                 /* days */
    int    method;              /* ORB_VAISALA, ORB_GAUSS_LSQ, ORB_VAISALA_LSQ */
    double cov[6][6];           /* covariance of the state (au, au/day), when fitted */
    int    have_cov;
    double H;                   /* absolute magnitude (V, G = 0.15), NAN if no magnitudes */
    int    nH;
    char   note[256];
} Orbit;

enum { ORB_VAISALA = 0, ORB_GAUSS_LSQ = 1, ORB_VAISALA_LSQ = 2 };

/* Väisälä: the object at perihelion (aphelion = 0) or aphelion (= 1) at the middle of the arc, with the
 * given eccentricity (0: circular orbit). Uses the positions and motion fitted to the observations.
 * Several distances may satisfy it: they are returned in alt[] (up to nalt), best first. */
int  orbit_vaisala(Obs *o, int n, int aphelion, double ecc, Orbit *out, Orbit *alt, int nalt, int *nfound);

/* Gauss with three observations (indices), then nothing else. */
int  orbit_gauss(const Obs *o, int i1, int i2, int i3, State *out);

/* Least squares on the six elements, from a starting state; rejects observations beyond 3 sigma. */
int  orbit_fit(Obs *o, int n, const State *start, Orbit *out, char *msg, int msglen);

/* Everything: Väisälä for short arcs, Gauss + least squares (with Väisälä starts as well) for longer ones. */
int  orbit_auto(Obs *o, int n, Orbit *out, char *msg, int msglen);

/* Residuals of every observation against an orbit (fills res_ra, res_dec; returns the rms of the used ones). */
double orbit_residuals(const Orbit *orb, Obs *o, int n);

/* Absolute magnitude from the observed magnitudes (H, G system with G = 0.15; band corrections of the MPC). */
void orbit_estimate_H(Orbit *orb, const Obs *o, int n);

typedef struct {
    double jd_utc, ra, dec, delta, r, elong, phase, mag;
    double rate, pa;            /* "/min and position angle of the motion (deg) */
    double sig_ra, sig_dec;     /* 1-sigma uncertainty, arcsec (0 if unknown); in RA, times cos dec */
    double cov_ad;              /* their covariance, arcsec² (so the ellipse is complete) */
} Ephem;

void ephemeris(const Orbit *orb, const Site *site, double jd_utc, Ephem *e);

/* Search radius at a date (arcsec): spread of the Väisälä family (e = 0 .. 0.3, perihelion and aphelion)
 * combined with the 3-sigma error of the measured motion carried to that date. */
double vaisala_spread(Obs *o, int n, const Orbit *nominal, const Site *site, double jd_utc);

/* The same family as an ellipse on the sky: the covariance (east, north; arcsec²: vx, vy, cxy) whose 3-sigma ellipse
 * holds the places of every member of the family, plus the error of the measured motion. 0 = ok. */
int vaisala_sky_cov(Obs *o, int n, const Orbit *nominal, const Site *site, double jd_utc, double C[3]);

/* Sky covariance (east, north; arcsec²) of a place that depends on 6 parameters p with covariance P, by central
 * differences with steps of a fraction of each sigma. place() gives RA and Dec (deg) for a parameter vector. 0 = ok. */
int sky_cov_numeric(int (*place)(const double p[6], void *ud, double *ra, double *dec), void *ud,
                    const double p0[6], const double P[6][6], double C[3]);

#endif
