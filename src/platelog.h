/* Astrographia — plate reduction log (like the Astrometrica .log) and the WCS written into the images.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_PLATELOG_H
#define AG_PLATELOG_H

#include "config.h"
#include "frame.h"

/* Appends to path the reduction of f: plate constants, and every detected star with its position, whether it
 * is a reference star and its residuals. 0 on success. */
int platelog_append(const char *path, const Frame *f, const Catalog *cat, const Config *c);

/* The log of an image goes to astrographia.log in the folder of the image. */
void platelog_path_for(const Frame *f, char *out, size_t len);

/* Writes the plate as a TAN-SIP WCS into the header of the image file (the data are not touched),
 * with the rms, the number of reference stars and the photometric zero point. Also updates f->im.hdr. */
int frame_save_wcs(Frame *f, const char *catname, const char *band, char *err, size_t errlen);

/* If the header holds a WCS, the image counts as solved: its plate is rebuilt from it. 1 if so. */
/* Which program solved the plate written in the header (NULL: a bare WCS, only the pointing). */
const char *wcs_solver(const Header *h);
int frame_plate_from_header(Frame *f);

#endif
