/* Astrographia — FITS images: defensive reader, atomic writer, header cards.
 * Part of the Sculptor Astro Soft core shared with Photometria. C99 + libm, no GTK.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_FITS_H
#define AG_FITS_H

#include <stddef.h>

#define FITS_CARD 80
#define FITS_BLOCK 2880

/* Header: the cards exactly as they were read, in order, without END. */
typedef struct {
    int n, cap;
    char (*card)[FITS_CARD + 1];
} Header;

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

/* The 80 columns of card i (the same macro exists over the Header of Photometria, for the shared code). */
#define HDR_CARD(h, i) ((h)->card[i])

/* Header */
void   hdr_init(Header *h);
void   hdr_free(Header *h);
int    hdr_copy(Header *dst, const Header *src);
int    hdr_find(const Header *h, const char *key);                  /* index or -1 */
int    hdr_get_str(const Header *h, const char *key, char *out, size_t len);   /* 1 if found */
int    hdr_get_double(const Header *h, const char *key, double *v);
int    hdr_get_int(const Header *h, const char *key, long *v);
int    hdr_set_str(Header *h, const char *key, const char *val, const char *comment);
int    hdr_set_double(Header *h, const char *key, double v, const char *comment);
int    hdr_set_int(Header *h, const char *key, long v, const char *comment);
int    hdr_add_history(Header *h, const char *text);
int    hdr_append_raw(Header *h, const char *card80);
int    fits_key_valid(const char *key);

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
