/* Sculptor Astro Core — the FITS header: cards and keyword access.
 * C99, no GTK. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Everything in the core that only reads or writes header cards (wcs, timeconv, hdrfix) includes
 * this file and nothing else from fits.h, so an application with its own header type can use that
 * code as it is: compile with -DSAC_HOST_HEADER='"my_header.h"' and that file must give
 *     typedef ... Header;
 *     HDR_CARD(h, i)                              the 80 columns of card i
 *     hdr_find, hdr_get_str, hdr_get_double, hdr_get_int,
 *     hdr_set_str, hdr_set_double, hdr_set_int, hdr_add_history, hdr_append_raw
 * with the signatures below (macros or functions). Without it, this is the core's own Header,
 * implemented in fits.c. See README.md, "Usar el núcleo en una aplicación". */
#ifndef SAC_FITSHDR_H
#define SAC_FITSHDR_H

#include <stddef.h>

#ifndef FITS_CARD
#define FITS_CARD 80
#endif
#ifndef FITS_BLOCK
#define FITS_BLOCK 2880
#endif

#ifdef SAC_HOST_HEADER
#include SAC_HOST_HEADER
#else

/* Header: the cards exactly as they were read, in order, without END. */
typedef struct {
    int n, cap;
    char (*card)[FITS_CARD + 1];
} Header;

/* The 80 columns of card i. */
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

#endif /* SAC_HOST_HEADER */

#endif
