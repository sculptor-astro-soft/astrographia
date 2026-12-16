/* Sculptor Astro Core — FITS images: defensive reader, atomic writer, header cards.
 * C99 + libm, no GTK.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_FITS_H
#define AG_FITS_H

#include <stddef.h>

#include "fitshdr.h"

/* Image: one plane of float32 pixels. data[y * w + x], x and y from 0.
 * In FITS convention pixel (x, y) here is (x + 1, y + 1), and row 0 is drawn at the bottom. */
typedef struct {
    int w, h;
    float *data;          /* NaN = blank / masked pixel */
    Header hdr;
    int bitpix;           /* BITPIX of the file it came from */
    double satlevel;      /* saturation in data units (from header or the data type), 0 = unknown */
    int nplanes;          /* NAXIS3 of the source; only the first plane is kept */
    int hdu;              /* which HDU of the file it came from (0 = primary) */
} Image;

/* Image */
void   image_init(Image *im);
void   image_free(Image *im);
int    image_alloc(Image *im, int w, int h);

/* Reads the primary HDU, or the first IMAGE extension when the primary has no data.
 * Returns 0 on success; on failure returns -1 and writes a message in err.
 * Non-fatal problems (non-standard cards, extra planes) go to warn (may be NULL). */
int    fits_read(const char *path, Image *im, char *err, size_t errlen, char *warn, size_t warnlen);

/* Header only, for quick listings. */
int    fits_read_header(const char *path, Header *h, char *err, size_t errlen);

/* Replaces, in the given HDU of an existing file, every card whose keyword is in drop[] (NULL-terminated; a
 * trailing '*' matches any ending, as "A_*") and then appends the cards of add. The data are copied byte for
 * byte, so BITPIX, BZERO and the pixels stay exactly as they were. Through a temporary file and rename(). */
int    fits_update_header(const char *path, int hdu, const char *const *drop, const Header *add, char *err, size_t errlen);

/* Writes BITPIX -32 through a temporary file and rename(). 0 on success. */
int    fits_write(const char *path, const Image *im, char *err, size_t errlen);

#endif
