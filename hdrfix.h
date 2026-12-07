/* hdrfix — FITS header sanitization: what is missing, what is written in an odd way, and what can be worked
 * out from the rest of the header (or from the Preferences of the program).
 *
 * The list it gives has three kinds of entries: ADD (a keyword that is missing and can be deduced), FIX (a keyword
 * that is there but in an old or broken form) and NOTE (a problem that cannot be fixed by itself: the person
 * decides). Nothing is written until the program applies the chosen entries, and every keyword that goes in is
 * signed with a HISTORY card naming the program and where the value came from.
 *
 * Conventions followed (the ones amateur software reads):
 *   FITS 4.0 ......... DATE-OBS (start, ISO 8601, UTC), DATE-AVG (middle), MJD-OBS, TIMESYS, EQUINOX
 *   SBFITSEXT/MaxIm .. EXPTIME, XBINNING, XPIXSZ (after binning), EGAIN, CCD-TEMP, FOCALLEN, APTDIA, FILTER,
 *                      IMAGETYP, OBJCTRA 'HH MM SS', OBJCTDEC '+DD MM SS', SITELAT/SITELONG '+DD MM SS'
 *                      (longitude east positive), OBJCTALT, OBJCTAZ, OBJCTHA, AIRMASS, JD (start), JD-HELIO (middle)
 *   NOAO/IRAF ........ UT, RA/DEC, LST
 * Keywords of other programs that mean the same are read too (EXPOSURE, XPOSURE, ITIME, TIME-OBS, UTSTART, BINX,
 * CCDSUM, PIXSIZE1, CCDTEMP, FILTNAM, OBSTYPE, OBSGEO-B/L/H, LAT-OBS/LONG-OBS, LATITUDE/LONGITUD...).
 *
 * The same file lives in Astrographia (core/) and Photometria (core/ag/), on top of the Header of each one; it only
 * needs from fits.h: Header with its count n, HDR_CARD(h, i) (the 80 columns of card i), hdr_append_raw and
 * hdr_add_history. C99 + libm.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef HDRFIX_H
#define HDRFIX_H

#include <stddef.h>
#include "fitshdr.h"

enum { HF_ADD = 0, HF_FIX = 1, HF_NOTE = 2 };

typedef struct {
    int  kind;              /* HF_ADD, HF_FIX, HF_NOTE */
    char key[9];            /* empty for some notes */
    char value[72];         /* as it goes in the card; strings without the quotes */
    int  is_string;
    char comment[48];       /* comment of the card (English, like the rest of the header) */
    char old[72];           /* value it had (FIX) */
    char src[64];           /* where it comes from, for the HISTORY card (English): "DATE-OBS", "preferences" */
    char reason[200];       /* for the person, in the language of the program */
    int  on;                /* proposed: applied unless the person unticks it (always 0 for notes) */
} HfItem;

typedef struct {
    HfItem *it;
    int n, cap;
} HfList;

typedef struct {
    /* site of the Preferences: degrees, longitude east positive; NaN = not known */
    double lat, lon, elev;
    char   observer[72], telescope[72];
    double focal_mm, aperture_mm, pixel_um, gain;   /* 0 = not known; pixel after binning, gain e-/ADU */
    int    date_is_mid;     /* the program reads DATE-OBS as the middle of the exposure */
    char   software[40];    /* "Astrographia 0.9": signs the HISTORY cards */
} HfConfig;

void hf_config_init(HfConfig *c);        /* everything unknown */
void hf_list_free(HfList *l);

/* Looks at one header. w and h are the size of the image (for the centre of the WCS), 0 if not known.
 * The entries are added to out (which may already hold those of other images). */
void hf_analyze(const Header *hd, int w, int h, const HfConfig *cfg, HfList *out);

/* The card of an entry (80 columns, NUL at 80) and its HISTORY text. */
void hf_card(const HfItem *it, const char *software, char card[81]);
void hf_history(const HfItem *it, const char *software, char *out, size_t len);

/* Adds a HISTORY text, cut in cards of 72 columns between words. */
void hf_add_history(Header *hd, const char *text);

/* Applies to a header in memory the entries that are on (notes are skipped): replaces the card if the keyword is
 * there, appends it if not, and adds the HISTORY cards. Returns how many keywords changed. */
int  hf_apply(Header *hd, const HfItem *it, int n, const char *software);

/* Keywords that hf_apply would replace (for a header-only rewrite of the file): fills keys[] (NULL-terminated,
 * pointing into it[]), at most max-1. */
int  hf_keys(const HfItem *it, int n, const char **keys, int max);

/* Small pieces, public for the tests. */
double hf_gmst_deg(double jd_ut);
void   hf_altaz(double jd_ut, double ra_deg, double dec_deg, double equinox, double lat, double lon_east,
                double *alt, double *az, double *ha_hours, double *lst_hours);
double hf_airmass(double alt_deg);
double hf_helio_corr_days(double jd_ut, double ra_deg, double dec_deg);   /* HJD - JD */
int    hf_parse_angle(const char *s, int is_string, int hours_if_sexa, double *deg);

#endif
