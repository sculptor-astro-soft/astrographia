/* Astrographia — one image of the series, with what has been measured on it.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_FRAME_H
#define AG_FRAME_H

#include "../core/fits.h"
#include "../core/detect.h"
#include "../core/wcs.h"
#include "../core/timeconv.h"
#include "../core/plate.h"
#include "../core/match.h"

typedef struct {
    char  *path, *name;
    Image  im;               /* im.data may be NULL when evicted to save memory; the header stays */
    int    w, h;
    /* statistics kept after the pixels are gone */
    double min, max, bg, sigma, p005, p9995, p01, p999;
    ExpTime et;
    int    have_time;
    char   filter[32], object[72];
    int    cal;                   /* calibration the header reports: CAL_BIAS | CAL_DARK | CAL_FLAT; CAL_KNOWN if it says anything */
    Wcs    wcs;
    /* detection */
    int    detected;
    Star  *stars;
    int    nstars;
    double fwhm;
    BgMesh mesh;
    /* plate reduction */
    int    solved;
    int    plate_from_header;   /* the plate was rebuilt from the WCS of the header, not reduced here */
    Plate  plate;
    RefStar *refs;
    int    nrefs;
    char   phot_note[160];        /* why the photometry is not in the band of the filter, if so */
    char   solve_msg[200];
    char   plate_by[48];          /* who solved the plate read from the header ("Astrographia", "ASTAP"…) */
    /* alignment with the reference image of the series: reference = to_ref(this) */
    int    aligned;
    Affine to_ref, from_ref;
    unsigned long last_use;
} Frame;

/* Opens a file and measures its statistics. NULL on failure, with the reason in err. */
Frame *frame_open(const char *path, int start_is_mid, char *err, size_t errlen, char *warn, size_t warnlen);
void   frame_free(Frame *f);

enum { CAL_BIAS = 1, CAL_DARK = 2, CAL_FLAT = 4, CAL_KNOWN = 8 };
/* What the header says about calibration: CALSTAT (MaxIm), ZEROCOR/DARKCOR/FLATCOR (IRAF), HISTORY of PixInsight,
 * Siril and others. */
int    frame_calibration(const Header *h);
/* "calibrada (bias, dark, flat)", "sin flat", "sin calibrar"... */
void   frame_cal_text(int cal, char *out, size_t len);
/* Whether it lacks dark (or bias) or flat. */
int    frame_uncalibrated(int cal);
size_t frame_bytes(const Frame *f);
int    frame_reload(Frame *f, char *err, size_t errlen);   /* reads the pixels again after eviction */
void   frame_evict(Frame *f);
int    frame_detect(Frame *f, const DetectParams *base);
void   frame_retime(Frame *f, int start_is_mid, double offset_s);   /* offset: clock correction */
/* Writes the chosen entries of the header sanitization into the file (header only) and into the header in memory,
 * then reads the times, filter and object again. 0 on success. */
#include "../core/hdrfix.h"
int    frame_fix_header(Frame *f, const HfList *l, const char *software, int start_is_mid, double offset_s, char *err, size_t errlen);
int    frame_write_csv(const Frame *f, const char *path);  /* "-" = stdout */

/* Approximate centre of the image: WCS, OBJCTRA/OBJCTDEC, RA/DEC or CRVAL. 1 if found. */
int    frame_guess_center(const Frame *f, double *ra, double *dec);
int    parse_sexa(const char *s, double *v);               /* "09 58 53", "+28:21:35", "149.72" */

/* RA/Dec of an image point: the plate reduction if there is one, else the WCS of the header. */
int    frame_pix2sky(const Frame *f, double x, double y, double *ra, double *dec);

#endif
