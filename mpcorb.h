/* Astrographia — the known asteroids: the MPCORB.DAT of the Minor Planet Center (or its NEA.txt, or the astorb.dat
 * of Lowell Observatory) turned into a compact binary file that is read by mmap, and the search of the asteroids
 * that fall in a field at a given instant.
 *
 * The search goes in two steps: two-body motion from the epoch of the elements for every orbit (about a million and
 * a half, well under a second), with a margin that grows with the time from the epoch; and, for the few that land
 * near the field, the numerical integration with the eight planets of core/orbit (propagate) and the astrometric
 * place with light time (predict). The magnitude is V from H, G.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_MPCORB_H
#define AG_MPCORB_H

#include <stddef.h>
#include <stdint.h>
#include "orbit.h"

/* One orbit: 88 bytes. Elements ecliptic and equinox J2000, as in the MPCORB. */
typedef struct {
    double   epoch;             /* TT Julian date */
    double   a, M;              /* au, deg */
    float    e, inc, node, peri;   /* deg */
    float    H, G;              /* H = 99 if unknown */
    uint32_t flags;             /* the hexadecimal flags of the MPCORB (orbit type, NEO, PHA, …); astorb: computed */
    uint32_t number;            /* 0 if not numbered */
    char     packed[8];         /* packed designation of the MPC, e.g. "00596", "K10A12B" */
    char     name[24];          /* readable: "(596) Scheila", "2010 AB12" */
} MpcRec;

/* Orbit classes (the low 6 bits of the MPCORB flags) */
enum {
    MPC_ATIRA = 1, MPC_ATEN = 2, MPC_APOLLO = 3, MPC_AMOR = 4, MPC_MARSCROSSER = 5, MPC_HUNGARIA = 6,
    MPC_PHOCAEA = 7, MPC_HILDA = 8, MPC_TROJAN = 9, MPC_CENTAUR = 10, MPC_PLUTINO = 14, MPC_RESONANT = 15,
    MPC_CUBEWANO = 16, MPC_SDO = 17
};
#define MPC_FLAG_NEO 0x0800
#define MPC_FLAG_KM_NEO 0x1000
#define MPC_FLAG_ONE_OPP 0x2000
#define MPC_FLAG_PHA 0x8000

/* Broad family for colours and the list: NEA, Mars-crosser, main belt, Hungaria, Hilda, Jupiter trojan, Centaur, TNO */
enum { FAM_NEA, FAM_MARS, FAM_MBA, FAM_HUNGARIA, FAM_HILDA, FAM_TROJAN, FAM_CENTAUR, FAM_TNO, FAM_OTHER, FAM_N };
int         mpc_family(const MpcRec *r);
const char *mpc_family_name(int fam);      /* short, untranslated key: "NEA", "MBA"… */

typedef struct {
    const MpcRec *rec;
    size_t        n;
    double        created;      /* unix time of the conversion */
    char          source[16];   /* "MPCORB", "NEA", "astorb" */
    double        epoch;        /* most common epoch (TT JD) */
    void         *map;          /* the mapping (or malloc copy) */
    size_t        maplen;
    int           mapped;
} MpcDb;

/* Converts a text file (MPCORB.DAT, NEA.txt, astorb.dat; also .gz, through «gzip -dc») to the binary file out.
 * progress (may be NULL) gets the lines read so far; returning nonzero cancels. Returns the orbits written, -1 on
 * error (msg says why). */
long mpcorb_convert(const char *in, const char *out, int (*progress)(void *ud, long lines), void *ud,
                    char *msg, size_t msglen);

/* Parses one line; 1 if it held an orbit. Public for the tests. */
int  mpcorb_parse_line(const char *line, MpcRec *r);
int  astorb_parse_line(const char *line, MpcRec *r);

int  mpcorb_open(MpcDb *db, const char *path, char *msg, size_t msglen);
void mpcorb_close(MpcDb *db);

/* What the search gives for every asteroid that falls in the circle. */
typedef struct {
    const MpcRec *rec;
    double ra, dec;             /* astrometric J2000, deg, with light time */
    double mag;                 /* V */
    double delta, r, phase;     /* au, au, deg */
    double rate, pa;            /* "/min and position angle of the motion (deg, from north through east) */
    double sep;                 /* from the centre of the circle, deg */
    State  st;                  /* heliocentric at the instant (for the places at nearby times) */
    int    fam;
    int    refined;             /* 1 if integrated with the planets (or near the epoch), 0 = two-body only */
} MpcHit;

typedef struct {
    double jd_utc;              /* instant */
    double O[3], Ov[3];         /* heliocentric observer at that instant and its velocity (observer_helio) */
    double ra0, dec0, radius;   /* circle, deg */
    double mag_lim;             /* V; 99 = all */
    int    max_refine;          /* integrations at most (0 = 4000) */
} MpcQuery;

/* Fills *hits (malloc, sorted by magnitude) with what falls in the circle. Returns how many, -1 on error.
 * progress gets a fraction 0..1; returning nonzero cancels (returns -1). */
int  mpcorb_search(const MpcDb *db, const MpcQuery *q, MpcHit **hits,
                   int (*progress)(void *ud, double frac), void *ud);

/* Place of a found asteroid at another (nearby) instant: two-body from hit->st, light time included. */
void mpcorb_place(const MpcHit *h, const double O[3], double jd_utc, double *ra, double *dec);

/* V from H, G and the geometry (IAU H, G system). */
double hg_mag(double H, double G, double r, double delta, double phase_deg);

/* The packed epoch of the MPC ("K2555") to a Julian date; NAN if malformed. */
double mpc_unpack_epoch(const char *s);

#endif
