/* Astrographia — one image of the series, with what has been measured on it.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_FRAME_H
#define AG_FRAME_H

#include "../core/fits.h"
#include "../core/detect.h"
#include "../core/wcs.h"
#include "../core/timeconv.h"

typedef struct {
    char  *path, *name;
    Image  im;               /* im.data may be NULL when evicted to save memory; the header stays */
    int    w, h;
    /* statistics kept after the pixels are gone */
    double min, max, bg, sigma, p005, p9995, p01, p999;
    ExpTime et;
    int    have_time;
    char   filter[32], object[72];
    Wcs    wcs;
    /* detection */
    int    detected;
    Star  *stars;
    int    nstars;
    double fwhm;
    BgMesh mesh;
    unsigned long last_use;
} Frame;

/* Opens a file and measures its statistics. NULL on failure, with the reason in err. */
Frame *frame_open(const char *path, int start_is_mid, char *err, size_t errlen, char *warn, size_t warnlen);
void   frame_free(Frame *f);
size_t frame_bytes(const Frame *f);
int    frame_reload(Frame *f, char *err, size_t errlen);   /* reads the pixels again after eviction */
void   frame_evict(Frame *f);
int    frame_detect(Frame *f, const DetectParams *base);
void   frame_retime(Frame *f, int start_is_mid);
int    frame_write_csv(const Frame *f, const char *path);  /* "-" = stdout */

#endif
