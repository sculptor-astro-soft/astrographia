/* Sculptor Astro Core — dates and times of an exposure.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_TIMECONV_H
#define AG_TIMECONV_H

#include "fitshdr.h"

double jd_from_cal(int y, int mo, int d, int h, int mi, double s);       /* JD (UTC scale) */
void   cal_from_jd(double jd, int *y, int *mo, int *d, int *h, int *mi, double *s);

/* "2026-12-01T01:12:30.5", "2026-12-01" + TIME-OBS, or the old "01/12/26". 1 on success. */
int    parse_fits_date(const char *date, const char *time, double *jd);

typedef struct {
    double jd_start;      /* UTC */
    double jd_mid;        /* UTC, mid-exposure */
    double exptime;       /* s (0 if unknown) */
    int    source;        /* 0 none, 1 DATE-OBS (+ exp/2), 2 DATE-AVG / MJD-AVG, 3 JD or MJD-OBS */
} ExpTime;

/* Reads the exposure time and its start and middle from the header.
 * start_is_mid: the camera software writes DATE-OBS at the middle of the exposure. */
int    exposure_times(const Header *h, int start_is_mid, ExpTime *t);

void   fmt_iso(double jd, char *out, int len, int decimals);        /* "2026-12-01 01:12:30.5" */

#endif
