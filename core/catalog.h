/* Astrographia — reference catalogues: Gaia DR3 from VizieR, the Gaia packs of Uranographia, or a CSV file.
 * Part of the core shared with Photometria. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_CATALOG_H
#define AG_CATALOG_H

#include <stddef.h>

typedef struct {
    double ra, dec;      /* deg, at the catalogue epoch (or at the observation, after cat_propagate) */
    double pmra, pmdec;  /* mas/yr; pmra already includes cos(dec). 0 if unknown */
    double mag;
    double epoch;        /* Julian year of the positions (Gaia DR3: 2016.0) */
    double bprp;         /* Gaia BP - RP, when has_color */
    int    has_color;
} CatStar;

typedef struct {
    CatStar *s;
    int n, cap;
    char name[64];       /* "Gaia DR3", "Gaia DR3 (paquetes de Uranographia)", the CSV file name... */
    char mag_band[8];    /* "G", "V", ... */
    int has_pm;
    int has_color;       /* the stars carry Gaia BP - RP: magnitudes in other bands can be derived from G */
} Catalog;

enum { CAT_VIZIER_GAIA = 0, CAT_UAST = 1, CAT_CSV = 2 };

void cat_init(Catalog *c);
void cat_free(Catalog *c);
int  cat_add(Catalog *c, const CatStar *s);

/* Moves every star to the epoch of the observation (Julian date). Without proper motions only the epoch changes. */
void cat_propagate(Catalog *c, double jd);

/* Gaia packs of Uranographia (*.uast, Gaia DR3 V from G and BP-RP, positions quantised to ~0.1"). */
int  cat_load_uast(Catalog *c, const char *dir, double ra, double dec, double radius_deg, double mag_bright, double mag_faint);

/* A text table with RA and Dec in degrees and a magnitude: CSV, TSV or spaces, with or without header.
 * Columns named ra/dec/mag (or RA_ICRS, DE_ICRS, Gmag...) are recognised; otherwise the first three columns. */
int  cat_load_table(Catalog *c, const char *path, double ra, double dec, double radius_deg, double mag_bright, double mag_faint);

/* VizieR ASU-TSV answer (also used to read a file downloaded by hand from VizieR). */
int  cat_parse_vizier_tsv(Catalog *c, const char *text, double mag_bright, double mag_faint);

/* Downloads Gaia DR3 from VizieR with curl or wget, keeping a copy in cachedir.
 * server: "vizier.cds.unistra.fr" or a mirror. err gets the reason on failure. */
int  cat_fetch_gaia(Catalog *c, const char *server, const char *cachedir, double ra, double dec, double radius_deg,
                    double mag_bright, double mag_faint, int timeout_s, char *err, size_t errlen);

double ang_sep_deg(double ra1, double dec1, double ra2, double dec2);

#endif
