/* Sculptor Astro Core — the Earth and planet ephemerides of ERFA (eraEpv00, eraPlan94), kept as they are in liberfa.
 * ERFA is distributed under the 3-clause BSD license: see core/erfa/LICENSE. */
#ifndef AG_ERFA_EPV00_H
#define AG_ERFA_EPV00_H

#define ERFA_DJ00 (2451545.0)
#define ERFA_DJY (365.25)
#define ERFA_DJM (365250.0)
#define ERFA_DPI (3.141592653589793238462643)
#define ERFA_D2PI (6.283185307179586476925287)
#define ERFA_DAS2R (4.848136811095359935899141e-6)
#define ERFA_DSIGN(A,B) ((B)<0.0?-fabs(A):fabs(A))

/* Earth position and velocity, heliocentric and barycentric, BCRS axes (ICRS), au and au/day.
 * date1 + date2 = TDB Julian date. Returns 1 if the date is outside 1900-2100 (still usable), 0 otherwise. */
int eraEpv00(double date1, double date2, double pvh[2][3], double pvb[2][3]);

/* Approximate heliocentric position and velocity of a planet (1 Mercury .. 8 Neptune; 3 = Earth-Moon barycentre),
 * J2000 equatorial, au and au/day (Simon et al. 1994; Jupiter about 0.5" in 1800-2050). */
int eraPlan94(double date1, double date2, int np, double pv[2][3]);
double eraAnpm(double a);

#endif
