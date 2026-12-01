/* Astrographia — catalogue and plate reduction of the images of a series.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_REDUCE_H
#define AG_REDUCE_H

#include "config.h"
#include "frame.h"

typedef struct {
    Catalog cat;
    int     loaded;
    double  ra, dec, radius;     /* the cone it covers */
    int     kind;
    double  mb, mf;
} CatCache;

void catcache_init(CatCache *cc);
void catcache_free(CatCache *cc);

/* Makes sure the catalogue covers the field of f (downloading or reading it if needed). */
int  reduce_catalog(CatCache *cc, const Config *c, const Frame *f, double ra, double dec, char *err, size_t errlen);

/* Detects (if needed), identifies the catalogue stars and reduces the plate of one image.
 * hint: centre to use when the header has none (a solved neighbour of the series), may be NULL. */
int  reduce_frame(Frame *f, const Config *c, CatCache *cc, const double *hint, char *msg, size_t len);

/* Aligns f with ref by its stars (both detected): fills f->to_ref and f->from_ref. */
int  align_frame(Frame *f, const Frame *ref, char *msg, size_t len);

/* Alignment from the two plates (or WCS), without matching stars. */
int  align_frame_by_plate(Frame *f, const Frame *ref);

void config_detect_params(const Config *c, DetectParams *dp);

#endif
