/* Astrographia — checks on the measurements before they go to the MPC.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Each object is checked night by night: at least two positions (better three), no repeated times, a uniform
 * motion (straight line in the plane of the sky; a parabola for long arcs of a fast object) with residuals at
 * the level of the errors, no jumps in the speed, a magnitude that does not change too much, and a report
 * header complete enough for the MPC to process it. */
#ifndef AG_REPCHECK_H
#define AG_REPCHECK_H

#include "report.h"

typedef enum { RC_INFO = 0, RC_WARN = 1, RC_ERROR = 2 } RcLevel;

typedef struct {
    int     obs;           /* index of the measurement, -1 for the object or the report as a whole */
    RcLevel level;
    int     leave_out;     /* the measurement is better left out of the report (a jump, a repeated time) */
    char    text[200];
} RcIssue;

typedef struct {
    double res_ra, res_dec;    /* O - C of the uniform motion, arcsec (res_ra already times cos dec) */
    double speed;              /* "/min of the segment that ends here (NAN for the first of a night) */
    int    night;              /* index of the object-night group */
    int    level;              /* worst RcLevel of the issues about this measurement */
} RcObs;

typedef struct {
    RcIssue *issues; int nissues;
    RcObs   *obs;              /* one per measurement */
    int      nerror, nwarn;
} RcResult;

/* use[i] = 0 leaves measurement i out (NULL: all in). */
void report_check(const Config *c, const Meas *m, int n, const int *use, RcResult *r);
void report_check_free(RcResult *r);

#endif
