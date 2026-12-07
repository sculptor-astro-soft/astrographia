/* Sculptor Astro Core — orbits of minor planets. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Two-body motion with universal variables (Vallado, Fundamentals of Astrodynamics, alg. 8);
 * Gauss's method with the refinement of Curtis (Orbital Mechanics for Engineering Students, alg. 5.5-5.6);
 * Väisälä's method: the object at perihelion or aphelion at the middle of the arc, with an assumed
 * eccentricity (e = 0 is the classical circular orbit for a newly found main-belt object);
 * differential correction of the six elements by Levenberg-Marquardt with numerical partials. */
#include "orbit.h"
#include "erfa/erfa_epv00.h"
#include "timeconv.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)
#define AS2R (M_PI / 648000.0)
#define AU_KM 149597870.7
#define RE_KM 6378.137

static double dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static double norm(const double a[3]) { return sqrt(dot(a, a)); }
static void cross(const double a[3], const double b[3], double c[3]) {
    double x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    c[0] = x; c[1] = y; c[2] = z;
}

/* ------------------------------------------------------------------ time */

double tt_minus_utc(double jd_utc) {
    static const int L[][3] = {
        { 1972, 1, 10 }, { 1972, 7, 11 }, { 1973, 1, 12 }, { 1974, 1, 13 }, { 1975, 1, 14 }, { 1976, 1, 15 }, { 1977, 1, 16 },
        { 1978, 1, 17 }, { 1979, 1, 18 }, { 1980, 1, 19 }, { 1981, 7, 20 }, { 1982, 7, 21 }, { 1983, 7, 22 }, { 1985, 7, 23 },
        { 1988, 1, 24 }, { 1990, 1, 25 }, { 1991, 1, 26 }, { 1992, 7, 27 }, { 1993, 7, 28 }, { 1994, 7, 29 }, { 1996, 1, 30 },
        { 1997, 7, 31 }, { 1999, 1, 32 }, { 2006, 1, 33 }, { 2009, 1, 34 }, { 2012, 7, 35 }, { 2015, 7, 36 }, { 2017, 1, 37 } };
    int dat = 10;
    for (size_t i = 0; i < sizeof L / sizeof L[0]; i++)
        if (jd_utc >= jd_from_cal(L[i][0], L[i][1], 1, 0, 0, 0)) dat = L[i][2];
    return dat + 32.184;
}

double utc_to_tdb(double jd_utc) { return jd_utc + tt_minus_utc(jd_utc) / 86400.0; }

void earth_helio(double jd_tdb, double r[3], double v[3]) {
    double pvh[2][3], pvb[2][3];
    eraEpv00(jd_tdb, 0.0, pvh, pvb);
    for (int k = 0; k < 3; k++) { r[k] = pvh[0][k]; if (v) v[k] = pvh[1][k]; }
}

/* ------------------------------------------------------------------ sites */

void site_from_geodetic(Site *s, const char *code, double lon, double lat, double alt_m) {
    memset(s, 0, sizeof *s);
    snprintf(s->code, sizeof s->code, "%.3s", code ? code : "");
    const double f = 1 / 298.257223563, e2 = f * (2 - f);
    double phi = lat * D2R, N = 1 / sqrt(1 - e2 * sin(phi) * sin(phi));     /* in Earth radii */
    double h = alt_m / 1000.0 / RE_KM;
    s->lon = lon;
    s->rcos = (N + h) * cos(phi);
    s->rsin = (N * (1 - e2) + h) * sin(phi);
}

/* rotation from the equator of date to J2000 (IAU 1976 precession) */
static void precess_to_j2000(double jd_tt, const double in[3], double out[3]) {
    double T = (jd_tt - 2451545.0) / 36525.0;
    double zeta = (2306.2181 * T + 0.30188 * T * T + 0.017998 * T * T * T) * AS2R;
    double z = (2306.2181 * T + 1.09468 * T * T + 0.018203 * T * T * T) * AS2R;
    double th = (2004.3109 * T - 0.42665 * T * T - 0.041833 * T * T * T) * AS2R;
    double cz = cos(zeta), sz = sin(zeta), cZ = cos(z), sZ = sin(z), ct = cos(th), st = sin(th);
    /* P = Rz(-z) Ry(th) Rz(-zeta): J2000 -> date */
    double P[3][3] = {
        { cZ * ct * cz - sZ * sz, -cZ * ct * sz - sZ * cz, -cZ * st },
        { sZ * ct * cz + cZ * sz, -sZ * ct * sz + cZ * cz, -sZ * st },
        { st * cz, -st * sz, ct } };
    for (int i = 0; i < 3; i++) out[i] = P[0][i] * in[0] + P[1][i] * in[1] + P[2][i] * in[2];   /* P^T */
}

void observer_helio(const Site *s, double jd_utc, double r[3], double v[3]) {
    double t = utc_to_tdb(jd_utc), er[3], ev[3];
    earth_helio(t, er, ev);
    double T = (jd_utc - 2451545.0) / 36525.0;                   /* UT1 ~ UTC */
    double gmst = fmod(67310.54841 + (876600.0 * 3600 + 8640184.812866) * T + 0.093104 * T * T - 6.2e-6 * T * T * T, 86400.0);
    double th = gmst / 86400.0 * 2 * M_PI + s->lon * D2R;
    double k = RE_KM / AU_KM, w = 6.300387486749;                 /* rad/day */
    double pd[3] = { k * s->rcos * cos(th), k * s->rcos * sin(th), k * s->rsin };
    double vd[3] = { -w * pd[1], w * pd[0], 0 };
    double p[3], vv[3];
    precess_to_j2000(t, pd, p);
    precess_to_j2000(t, vd, vv);
    for (int i = 0; i < 3; i++) { r[i] = er[i] + p[i]; if (v) v[i] = ev[i] + vv[i]; }
}

int sites_load(SiteList *l, const char *path) {
    l->s = NULL; l->n = 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        /* "XXX LLL.LLLLcos.....+sin......Name" ; lines of the HTML page look the same */
        size_t len = strlen(line);
        if (len < 31 || line[3] != ' ') continue;
        int ok = 1;
        for (int i = 0; i < 3; i++) if (!((line[i] >= '0' && line[i] <= '9') || (line[i] >= 'A' && line[i] <= 'Z'))) ok = 0;
        if (!ok) continue;
        char a[16], b[16], c[16];
        memcpy(a, line + 4, 9); a[9] = 0; memcpy(b, line + 13, 8); b[8] = 0; memcpy(c, line + 21, 9); c[9] = 0;
        Site s; memset(&s, 0, sizeof s);
        memcpy(s.code, line, 3); s.code[3] = 0;
        char *e1, *e2, *e3;
        s.lon = strtod(a, &e1); s.rcos = strtod(b, &e2); s.rsin = strtod(c, &e3);
        if (e1 == a || e2 == b || e3 == c) continue;            /* space observatories: no fixed place */
        snprintf(s.name, sizeof s.name, "%.40s", line + 30);
        for (char *q = s.name; *q; q++) if (*q == '\n' || *q == '\r') *q = 0;
        if (l->n == cap) { cap = cap ? cap * 2 : 512; Site *ns = realloc(l->s, (size_t)cap * sizeof(Site)); if (!ns) break; l->s = ns; }
        l->s[l->n++] = s;
    }
    fclose(f);
    return l->n;
}

const Site *sites_find(const SiteList *l, const char *code) {
    for (int i = 0; l && i < l->n; i++) if (!strncmp(l->s[i].code, code, 3)) return &l->s[i];
    return NULL;
}

void sites_free(SiteList *l) { free(l->s); l->s = NULL; l->n = 0; }

/* ------------------------------------------------------------------ two-body */

static void stumpff(double psi, double *c2, double *c3) {
    if (psi > 1e-6) { double s = sqrt(psi); *c2 = (1 - cos(s)) / psi; *c3 = (s - sin(s)) / (s * psi); }
    else if (psi < -1e-6) { double s = sqrt(-psi); *c2 = (1 - cosh(s)) / psi; *c3 = (sinh(s) - s) / (s * -psi); }
    else { *c2 = 0.5 - psi / 24 + psi * psi / 720; *c3 = 1.0 / 6 - psi / 120 + psi * psi / 5040; }
}

/* universal variable chi for a time dt; also r */
static int universal(const double r0[3], const double v0[3], double dt, double *chi_out, double *r_out, double *alpha_out) {
    double mu = GM_SUN, sm = sqrt(mu);
    double r0n = norm(r0), v0n2 = dot(v0, v0), rv = dot(r0, v0) / sm;
    double alpha = 2 / r0n - v0n2 / mu;
    double chi;
    if (alpha > 1e-9) chi = sm * dt * alpha;
    else if (fabs(alpha) <= 1e-9) {
        double h[3]; cross(r0, v0, h);
        double p = dot(h, h) / mu, s = 0.5 * atan(1 / (3 * sqrt(mu / (p * p * p)) * dt)), w = atan(cbrt(tan(s)));
        chi = sqrt(p) * 2 / tan(2 * w);
    } else {
        double a = 1 / alpha, sgn = dt >= 0 ? 1 : -1;
        chi = sgn * sqrt(-a) * log((-2 * mu * alpha * dt) / (dot(r0, v0) + sgn * sqrt(-mu * a) * (1 - r0n * alpha)));
        if (!isfinite(chi)) chi = sm * dt / r0n;
    }
    if (dt == 0) chi = 0;
    double r = r0n;
    for (int it = 0; it < 60; it++) {
        double psi = chi * chi * alpha, c2, c3;
        stumpff(psi, &c2, &c3);
        r = chi * chi * c2 + rv * chi * (1 - psi * c3) + r0n * (1 - psi * c2);
        if (r <= 0) return -1;
        double F = sm * dt - chi * chi * chi * c3 - rv * chi * chi * c2 - r0n * chi * (1 - psi * c3);
        double d = F / r;
        chi += d;
        if (fabs(d) < 1e-13 * (1 + fabs(chi))) {
            psi = chi * chi * alpha; stumpff(psi, &c2, &c3);
            r = chi * chi * c2 + rv * chi * (1 - psi * c3) + r0n * (1 - psi * c2);
            *chi_out = chi; *r_out = r; *alpha_out = alpha;
            return 0;
        }
    }
    return -1;
}

int kepler(const State *s0, double t, State *s1) {
    double dt = t - s0->t, chi, r, alpha, mu = GM_SUN, sm = sqrt(mu);
    if (universal(s0->r, s0->v, dt, &chi, &r, &alpha)) return -1;
    double r0n = norm(s0->r), psi = chi * chi * alpha, c2, c3;
    stumpff(psi, &c2, &c3);
    double f = 1 - chi * chi / r0n * c2, g = dt - chi * chi * chi / sm * c3;
    double gd = 1 - chi * chi / r * c2, fd = sm / (r * r0n) * chi * (psi * c3 - 1);
    for (int k = 0; k < 3; k++) {
        double x = f * s0->r[k] + g * s0->v[k], v = fd * s0->r[k] + gd * s0->v[k];
        s1->r[k] = x; s1->v[k] = v;
    }
    s1->t = t;
    s1->pert = 0;
    return 0;
}

int kepler_fg(const double r0[3], const double v0[3], double dt, double *f, double *g) {
    double chi, r, alpha;
    if (universal(r0, v0, dt, &chi, &r, &alpha)) return -1;
    double c2, c3, psi = chi * chi * alpha;
    stumpff(psi, &c2, &c3);
    *f = 1 - chi * chi / norm(r0) * c2;
    *g = dt - chi * chi * chi / sqrt(GM_SUN) * c3;
    return 0;
}

/* ------------------------------------------------------------------ planets and numerical integration */

/* GM of the planets in units of GM_SUN (DE430); Earth includes the Moon (its barycentre) */
static const double PL_MU[8] = { 1 / 6023600.0, 1 / 408523.71, 1 / 328900.56, 1 / 3098708.0,
                                 1 / 1047.3486, 1 / 3497.898, 1 / 22902.98, 1 / 19412.24 };

/* positions of the planets every day, interpolated (cubic Hermite with the velocities) */
#define PL_STEP 1.0
static struct { double t0; int n; double (*pv)[8][6]; } plc = { 0, 0, NULL };

static int planets_cover(double ta, double tb) {
    if (plc.pv && ta >= plc.t0 + PL_STEP && tb <= plc.t0 + (plc.n - 2) * PL_STEP) return 0;
    double a = floor(ta) - 30, b = ceil(tb) + 30;
    if (plc.pv) { a = fmin(a, plc.t0); b = fmax(b, plc.t0 + (plc.n - 1) * PL_STEP); }
    int n = (int)((b - a) / PL_STEP) + 1;
    if (n > 400000) return -1;
    double (*pv)[8][6] = malloc((size_t)n * sizeof *pv);
    if (!pv) return -1;
    for (int i = 0; i < n; i++) {
        double t = a + i * PL_STEP, p[2][3];
        for (int j = 0; j < 8; j++) {
            eraPlan94(t, 0, j + 1, p);
            for (int k = 0; k < 3; k++) { pv[i][j][k] = p[0][k]; pv[i][j][3 + k] = p[1][k]; }
        }
    }
    free(plc.pv);
    plc.pv = pv; plc.t0 = a; plc.n = n;
    return 0;
}

static void planet_at(double t, int j, double r[3]) {
    double x = (t - plc.t0) / PL_STEP;
    int i = (int)floor(x);
    if (i < 0) i = 0;
    if (i > plc.n - 2) i = plc.n - 2;
    double u = x - i, h = PL_STEP;
    double h00 = (1 + 2 * u) * (1 - u) * (1 - u), h10 = u * (1 - u) * (1 - u), h01 = u * u * (3 - 2 * u), h11 = u * u * (u - 1);
    const double *a = plc.pv[i][j], *b = plc.pv[i + 1][j];
    for (int k = 0; k < 3; k++) r[k] = h00 * a[k] + h10 * h * a[3 + k] + h01 * b[k] + h11 * h * b[3 + k];
}

static void accel(double t, const double r[3], double a[3]) {
    double rn = norm(r), f = -GM_SUN / (rn * rn * rn);
    for (int k = 0; k < 3; k++) a[k] = f * r[k];
    for (int j = 0; j < 8; j++) {
        double p[3], d[3];
        planet_at(t, j, p);
        for (int k = 0; k < 3; k++) d[k] = p[k] - r[k];
        double dn = norm(d), pn = norm(p), m = GM_SUN * PL_MU[j];
        double fd = m / (dn * dn * dn), fp = m / (pn * pn * pn);
        for (int k = 0; k < 3; k++) a[k] += fd * d[k] - fp * p[k];      /* direct and indirect terms */
    }
}

/* one Dormand-Prince 5(4) step; returns the error estimate (au) */
static double dopri_step(double t, const double y[6], double h, double yo[6]) {
    static const double c2 = 1. / 5, c3 = 3. / 10, c4 = 4. / 5, c5 = 8. / 9;
    static const double a21 = 1. / 5, a31 = 3. / 40, a32 = 9. / 40, a41 = 44. / 45, a42 = -56. / 15, a43 = 32. / 9,
        a51 = 19372. / 6561, a52 = -25360. / 2187, a53 = 64448. / 6561, a54 = -212. / 729,
        a61 = 9017. / 3168, a62 = -355. / 33, a63 = 46732. / 5247, a64 = 49. / 176, a65 = -5103. / 18656,
        b1 = 35. / 384, b3 = 500. / 1113, b4 = 125. / 192, b5 = -2187. / 6784, b6 = 11. / 84,
        e1 = 71. / 57600, e3 = -71. / 16695, e4 = 71. / 1920, e5 = -17253. / 339200, e6 = 22. / 525, e7 = -1. / 40;
    double k[7][6], z[6];
#define DERIV(tt, yy, kk) do { kk[0] = yy[3]; kk[1] = yy[4]; kk[2] = yy[5]; accel(tt, yy, kk + 3); } while (0)
    DERIV(t, y, k[0]);
    for (int i = 0; i < 6; i++) z[i] = y[i] + h * a21 * k[0][i];
    DERIV(t + c2 * h, z, k[1]);
    for (int i = 0; i < 6; i++) z[i] = y[i] + h * (a31 * k[0][i] + a32 * k[1][i]);
    DERIV(t + c3 * h, z, k[2]);
    for (int i = 0; i < 6; i++) z[i] = y[i] + h * (a41 * k[0][i] + a42 * k[1][i] + a43 * k[2][i]);
    DERIV(t + c4 * h, z, k[3]);
    for (int i = 0; i < 6; i++) z[i] = y[i] + h * (a51 * k[0][i] + a52 * k[1][i] + a53 * k[2][i] + a54 * k[3][i]);
    DERIV(t + c5 * h, z, k[4]);
    for (int i = 0; i < 6; i++) z[i] = y[i] + h * (a61 * k[0][i] + a62 * k[1][i] + a63 * k[2][i] + a64 * k[3][i] + a65 * k[4][i]);
    DERIV(t + h, z, k[5]);
    for (int i = 0; i < 6; i++) yo[i] = y[i] + h * (b1 * k[0][i] + b3 * k[2][i] + b4 * k[3][i] + b5 * k[4][i] + b6 * k[5][i]);
    DERIV(t + h, yo, k[6]);
#undef DERIV
    double err = 0;
    for (int i = 0; i < 3; i++) {
        double e = h * (e1 * k[0][i] + e3 * k[2][i] + e4 * k[3][i] + e5 * k[4][i] + e6 * k[5][i] + e7 * k[6][i]);
        err = fmax(err, fabs(e));
    }
    return err;
}

static int cmp_idx_t;   /* unused, keeps qsort-free ordering simple */

/* integrate from s0 to every requested time (forward ones in increasing order, backward ones in decreasing) */
static int nbody_many(const State *s0, const double *t, int n, State *out) {
    double ta = s0->t, tb = s0->t;
    for (int i = 0; i < n; i++) { ta = fmin(ta, t[i]); tb = fmax(tb, t[i]); }
    if (planets_cover(ta, tb)) return -1;
    int *ord = malloc((size_t)(n ? n : 1) * sizeof(int));
    if (!ord) return -1;
    for (int dir = 1; dir >= -1; dir -= 2) {
        int m = 0;
        for (int i = 0; i < n; i++) if (dir > 0 ? t[i] >= s0->t : t[i] < s0->t) ord[m++] = i;
        /* order by distance from the epoch */
        for (int i = 1; i < m; i++) for (int j = i; j > 0 && fabs(t[ord[j]] - s0->t) < fabs(t[ord[j - 1]] - s0->t); j--) { int x = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = x; }
        double y[6], tc = s0->t, h = dir * 1.0;
        for (int k = 0; k < 3; k++) { y[k] = s0->r[k]; y[3 + k] = s0->v[k]; }
        const double tol = 1e-12;
        int steps = 0;
        for (int q = 0; q < m; q++) {
            double tt = t[ord[q]];
            for (;;) {
                double left = tt - tc;
                if (fabs(left) < 1e-12) break;
                double hh = fabs(h) < fabs(left) ? h : left;
                double yn[6];
                double err = dopri_step(tc, y, hh, yn);
                if (++steps > 2000000) { free(ord); return -1; }
                double sc = tol * fmax(1.0, norm(y));
                if (err <= sc || fabs(hh) < 1e-6) {
                    tc += hh;
                    memcpy(y, yn, sizeof y);
                    double fac = err > 0 ? 0.9 * pow(sc / err, 0.2) : 5;
                    if (fabs(hh) == fabs(h)) h *= fmin(5, fmax(0.2, fac));
                } else h = hh * fmax(0.1, 0.9 * pow(sc / err, 0.2));
                if (fabs(h) > 20) h = dir * 20.0;
            }
            State *o = &out[ord[q]];
            for (int k = 0; k < 3; k++) { o->r[k] = y[k]; o->v[k] = y[3 + k]; }
            o->t = tt; o->pert = 1;
        }
    }
    free(ord);
    (void)cmp_idx_t;
    return 0;
}

int propagate_many(const State *s0, const double *t, int n, State *out) {
    if (s0->pert) return nbody_many(s0, t, n, out);
    for (int i = 0; i < n; i++) if (kepler(s0, t[i], &out[i])) return -1;
    return 0;
}

int propagate(const State *s0, double t, State *s1) { return propagate_many(s0, &t, 1, s1); }

static void eq2ecl(const double a[3], double b[3]) {
    double e = OBLIQ_J2000 * D2R, c = cos(e), s = sin(e);
    double y = c * a[1] + s * a[2], z = -s * a[1] + c * a[2];
    b[0] = a[0]; b[1] = y; b[2] = z;
}
static void ecl2eq(const double a[3], double b[3]) {
    double e = OBLIQ_J2000 * D2R, c = cos(e), s = sin(e);
    double y = c * a[1] - s * a[2], z = s * a[1] + c * a[2];
    b[0] = a[0]; b[1] = y; b[2] = z;
}

static double wrap360(double x) { x = fmod(x, 360.0); return x < 0 ? x + 360 : x; }

void elements_from_state(const State *s, Elements *el) {
    double mu = GM_SUN, r[3], v[3], h[3], ev[3], vh[3];
    eq2ecl(s->r, r); eq2ecl(s->v, v);
    memset(el, 0, sizeof *el);
    el->epoch = s->t;
    double rn = norm(r), v2 = dot(v, v);
    cross(r, v, h);
    double hn = norm(h);
    cross(v, h, vh);
    for (int k = 0; k < 3; k++) ev[k] = vh[k] / mu - r[k] / rn;
    double e = norm(ev);
    el->e = e;
    el->i = acos(fmax(-1, fmin(1, h[2] / hn))) * R2D;
    el->node = wrap360(atan2(h[0], -h[1]) * R2D);
    double si = sin(el->i * D2R), Om = el->node * D2R;
    double u = si > 1e-9 ? atan2(r[2] / si, r[0] * cos(Om) + r[1] * sin(Om)) : atan2(r[1], r[0]);
    double nu;
    if (e > 1e-10) {
        double c[3]; cross(ev, r, c);
        nu = atan2(dot(h, c) / hn, dot(ev, r));
    } else nu = u;
    el->peri = wrap360((u - nu) * R2D);
    el->a = 1 / (2 / rn - v2 / mu);
    el->q = hn * hn / (mu * (1 + e));
    if (e < 1) {
        double E = 2 * atan(sqrt((1 - e) / (1 + e)) * tan(nu / 2));
        double M = E - e * sin(E);
        double n = sqrt(mu / (el->a * el->a * el->a));
        el->M = wrap360(M * R2D);
        el->n = n * R2D;
        el->P = 2 * M_PI / n / 365.25;
        el->Q = el->a * (1 + e);
        double Mr = M; if (Mr > M_PI) Mr -= 2 * M_PI;
        el->T = s->t - Mr / n;
    } else {
        double F = 2 * atanh(sqrt((e - 1) / (e + 1)) * tan(nu / 2));
        double M = e * sinh(F) - F, n = sqrt(mu / fabs(el->a * el->a * el->a));
        el->M = M * R2D; el->n = n * R2D; el->P = INFINITY; el->Q = INFINITY;
        el->T = s->t - M / n;
    }
}

static void el_vec(const State *s, double v[6]) {
    Elements e; elements_from_state(s, &e);
    v[0] = e.a; v[1] = e.e; v[2] = e.i; v[3] = e.node; v[4] = e.peri; v[5] = e.M;
}

int elements_sigma(const State *s, const double cov[6][6], double sig[6]) {
    double J[6][6], v0[6];
    el_vec(s, v0);
    for (int k = 0; k < 6; k++) {
        State p = *s, m = *s;
        double h = k < 3 ? 1e-8 : 1e-10;
        if (k < 3) { p.r[k] += h; m.r[k] -= h; } else { p.v[k - 3] += h; m.v[k - 3] -= h; }
        double vp[6], vm[6];
        el_vec(&p, vp); el_vec(&m, vm);
        for (int j = 0; j < 6; j++) {
            double d = vp[j] - vm[j];
            if (j >= 3) { if (d > 180) d -= 360; if (d < -180) d += 360; }
            J[j][k] = d / (2 * h);
        }
    }
    for (int j = 0; j < 6; j++) {
        double v = 0;
        for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) v += J[j][a] * cov[a][b] * J[j][b];
        sig[j] = sqrt(fmax(v, 0));
        if (!isfinite(sig[j])) return -1;
    }
    return 0;
}

void state_from_elements(const Elements *el, State *s) {
    double mu = GM_SUN, a = el->a, e = el->e, M = el->M * D2R;
    double E = M;
    for (int k = 0; k < 50; k++) { double d = (E - e * sin(E) - M) / (1 - e * cos(E)); E -= d; if (fabs(d) < 1e-15) break; }
    double n = sqrt(mu / (a * a * a)), b = a * sqrt(1 - e * e), den = 1 - e * cos(E);
    double xp = a * (cos(E) - e), yp = b * sin(E), vxp = -a * n * sin(E) / den, vyp = b * n * cos(E) / den;
    double O = el->node * D2R, w = el->peri * D2R, i = el->i * D2R;
    double cO = cos(O), sO = sin(O), cw = cos(w), sw = sin(w), ci = cos(i), si = sin(i);
    double P[3] = { cO * cw - sO * sw * ci, sO * cw + cO * sw * ci, sw * si };
    double Q[3] = { -cO * sw - sO * cw * ci, -sO * sw + cO * cw * ci, cw * si };
    double r[3], v[3];
    for (int k = 0; k < 3; k++) { r[k] = xp * P[k] + yp * Q[k]; v[k] = vxp * P[k] + vyp * Q[k]; }
    ecl2eq(r, s->r); ecl2eq(v, s->v);
    s->t = el->epoch;
    s->pert = 0;
}

/* ------------------------------------------------------------------ observations and prediction */

void obs_prepare(Obs *o, int n, const SiteList *sites, const Site *own) {
    for (int i = 0; i < n; i++) {
        const Site *s = NULL;
        if (own && !strncmp(own->code, o[i].code, 3)) s = own;
        if (!s) s = sites_find(sites, o[i].code);
        Site geo; memset(&geo, 0, sizeof geo); snprintf(geo.code, sizeof geo.code, "%.3s", o[i].code);
        o[i].known_site = s != NULL || !strncmp(o[i].code, "500", 3);
        o[i].site = s ? *s : geo;
        o[i].jd_tdb = utc_to_tdb(o[i].jd_utc);
        observer_helio(&o[i].site, o[i].jd_utc, o[i].O, o[i].Od);
        if (!(o[i].sig > 0)) o[i].sig = 0.5;
    }
}

/* place seen from O when the object is at st (state at the time of observation): light time by a Taylor step back */
static void place_from(const State *st, const double O[3], double *ra, double *dec, double *delta, double *r_sun) {
    double r[3], X[3], tau = 0, rn = norm(st->r), f = -GM_SUN / (rn * rn * rn);
    for (int it = 0; it < 3; it++) {
        for (int k = 0; k < 3; k++) { r[k] = st->r[k] - tau * st->v[k] + 0.5 * tau * tau * f * st->r[k]; X[k] = r[k] - O[k]; }
        tau = norm(X) / C_AU_DAY;
    }
    double d = norm(X);
    *ra = wrap360(atan2(X[1], X[0]) * R2D);
    *dec = asin(X[2] / d) * R2D;
    if (delta) *delta = d;
    if (r_sun) *r_sun = norm(r);
}

void predict(const State *s, const double O[3], double t, double *ra, double *dec, double *delta, double *r_sun) {
    State p;
    if (propagate(s, t, &p)) { *ra = *dec = NAN; return; }
    place_from(&p, O, ra, dec, delta, r_sun);
}

/* O - C of every observation (used or not) for one state: one propagation for all */
static int resid_all(const State *s, const Obs *o, int n, double *dra, double *ddec) {
    double *t = malloc((size_t)(n ? n : 1) * sizeof(double));
    State *p = malloc((size_t)(n ? n : 1) * sizeof(State));
    int rc = -1;
    if (!t || !p) goto out;
    for (int i = 0; i < n; i++) t[i] = o[i].jd_tdb;
    if (propagate_many(s, t, n, p)) { for (int i = 0; i < n; i++) dra[i] = ddec[i] = NAN; goto out; }
    for (int i = 0; i < n; i++) {
        double ra, dec;
        place_from(&p[i], o[i].O, &ra, &dec, NULL, NULL);
        double d = o[i].ra - ra;
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        dra[i] = d * cos(o[i].dec * D2R) * 3600;
        ddec[i] = (o[i].dec - dec) * 3600;
    }
    rc = 0;
out:
    free(t); free(p);
    return rc;
}

double orbit_residuals(const Orbit *orb, Obs *o, int n) {
    double *a = malloc((size_t)(n ? n : 1) * 2 * sizeof(double));
    if (!a) return NAN;
    resid_all(&orb->st, o, n, a, a + n);
    double s = 0; int k = 0;
    for (int i = 0; i < n; i++) {
        o[i].res_ra = a[i]; o[i].res_dec = a[n + i];
        if (o[i].use && isfinite(o[i].res_ra)) { s += o[i].res_ra * o[i].res_ra + o[i].res_dec * o[i].res_dec; k++; }
    }
    free(a);
    return k ? sqrt(s / (2 * k)) : NAN;
}

/* ------------------------------------------------------------------ Väisälä */

static int vaisala_state(const double O[3], const double Od[3], const double u[3], const double ud[3], double rho,
                         State *s, double t0) {
    double den = dot(O, u) + rho;
    if (fabs(den) < 1e-12) return -1;
    double rhod = -(dot(O, Od) + rho * (dot(O, ud) + dot(u, Od))) / den;
    for (int k = 0; k < 3; k++) {
        s->r[k] = O[k] + rho * u[k];
        s->v[k] = Od[k] + rhod * u[k] + rho * ud[k];
    }
    s->t = t0 - rho / C_AU_DAY;          /* light time: the object was there a little earlier */
    s->pert = 0;
    return 0;
}

static double vaisala_F(const double O[3], const double Od[3], const double u[3], const double ud[3], double rho, int aph, double ecc) {
    State s;
    if (vaisala_state(O, Od, u, ud, rho, &s, 0)) return NAN;
    double r = norm(s.r), v2 = dot(s.v, s.v);
    return v2 - GM_SUN * (aph ? 1 - ecc : 1 + ecc) / r;
}

typedef struct { double rho, rms, r; State st; } VRoot;

static int cmp_vroot(const void *a, const void *b) {
    const VRoot *x = a, *y = b;
    /* similar fits: prefer a heliocentric distance in the main belt (the most common case) */
    if (fabs(x->rms - y->rms) > 0.1 * fmin(x->rms, y->rms) + 0.05) return x->rms < y->rms ? -1 : 1;
    double dx = fabs(x->r - 2.7), dy = fabs(y->r - 2.7);
    return (dx > dy) - (dx < dy);
}

static int arc_motion(const Obs *o, int n, double *t0, double *ra0, double *dec0, double *rad, double *decd, int *near) {
    double st = 0; int m = 0;
    for (int i = 0; i < n; i++) if (o[i].use) { st += o[i].jd_tdb; m++; }
    if (m < 2) return -1;
    *t0 = st / m;
    /* least squares lines in RA (unwrapped) and Dec */
    double ref = -1, s1 = 0, s2 = 0, sx = 0, sy = 0, sxy = 0, sxx = 0, sdy = 0, sxdy = 0;
    int best = -1; double bd = 1e30;
    for (int i = 0; i < n; i++) {
        if (!o[i].use) continue;
        if (ref < 0) ref = o[i].ra;
        double ra = o[i].ra - ref;
        if (ra > 180) ra -= 360;
        if (ra < -180) ra += 360;
        double x = o[i].jd_tdb - *t0;
        s1 += 1; sx += x; sxx += x * x; sy += ra; sxy += x * ra; sdy += o[i].dec; sxdy += x * o[i].dec;
        if (fabs(x) < bd) { bd = fabs(x); best = i; }
    }
    (void)s2;
    double D = s1 * sxx - sx * sx;
    if (D <= 0) return -1;
    double b1 = (s1 * sxy - sx * sy) / D, a1 = (sy - b1 * sx) / s1;
    double b2 = (s1 * sxdy - sx * sdy) / D, a2 = (sdy - b2 * sx) / s1;
    *ra0 = wrap360(ref + a1); *rad = b1; *dec0 = a2; *decd = b2;
    *near = best;
    return 0;
}

int orbit_vaisala(Obs *o, int n, int aph, double ecc, Orbit *out, Orbit *alt, int nalt, int *nfound) {
    if (nfound) *nfound = 0;
    double t0, a0, d0, ad, dd;
    int near;
    if (arc_motion(o, n, &t0, &a0, &d0, &ad, &dd, &near)) return -1;
    double a = a0 * D2R, d = d0 * D2R, adr = ad * D2R, ddr = dd * D2R;
    double u[3] = { cos(d) * cos(a), cos(d) * sin(a), sin(d) };
    double ud[3] = { -adr * cos(d) * sin(a) - ddr * sin(d) * cos(a), adr * cos(d) * cos(a) - ddr * sin(d) * sin(a), ddr * cos(d) };
    double O[3], Od[3];
    double t0_utc = t0 - tt_minus_utc(t0) / 86400.0;
    observer_helio(&o[near].site, t0_utc, O, Od);
    /* scan the geocentric distance for the roots of F */
    VRoot roots[16]; int nr = 0;
    double prev = NAN, prho = 0;
    for (int k = 0; k <= 800 && nr < 16; k++) {
        double rho = 0.001 * pow(10, k * 5.0 / 800);        /* 0.001 .. 100 au */
        double F = vaisala_F(O, Od, u, ud, rho, aph, ecc);
        if (isfinite(F) && isfinite(prev) && (F > 0) != (prev > 0)) {
            double lo = prho, hi = rho, flo = prev;
            for (int it = 0; it < 80; it++) {
                double m = 0.5 * (lo + hi), fm = vaisala_F(O, Od, u, ud, m, aph, ecc);
                if ((fm > 0) == (flo > 0)) { lo = m; flo = fm; } else hi = m;
            }
            VRoot *R = &roots[nr];
            R->rho = 0.5 * (lo + hi);
            if (vaisala_state(O, Od, u, ud, R->rho, &R->st, t0) == 0) {
                R->r = norm(R->st.r);
                if (R->r > 0.05) nr++;
            }
        }
        prev = F; prho = rho;
    }
    if (!nr) return -1;
    for (int i = 0; i < nr; i++) {
        Orbit tmp; memset(&tmp, 0, sizeof tmp);
        tmp.st = roots[i].st;
        roots[i].rms = orbit_residuals(&tmp, o, n);
        if (!isfinite(roots[i].rms)) roots[i].rms = 1e9;
    }
    qsort(roots, (size_t)nr, sizeof(VRoot), cmp_vroot);
    double tmin = 1e30, tmax = -1e30; int nu = 0;
    for (int i = 0; i < n; i++) if (o[i].use) { tmin = fmin(tmin, o[i].jd_tdb); tmax = fmax(tmax, o[i].jd_tdb); nu++; }
    for (int i = 0; i < nr; i++) {
        Orbit *dst = i == 0 ? out : (alt && i - 1 < nalt ? &alt[i - 1] : NULL);
        if (!dst) continue;
        memset(dst, 0, sizeof *dst);
        dst->st = roots[i].st;
        dst->rms = roots[i].rms;
        dst->nobs = n; dst->nused = nu; dst->arc = tmax - tmin;
        dst->method = ORB_VAISALA;
        dst->H = NAN;
        snprintf(dst->note, sizeof dst->note, _("Väisälä: en %s con e = %.2f, a %.3f au de la Tierra y %.3f au del Sol"),
                 aph ? "afelio" : "perihelio", ecc, roots[i].rho, roots[i].r);
    }
    orbit_residuals(out, o, n);
    if (nfound) *nfound = nr;
    return 0;
}

/* ------------------------------------------------------------------ Gauss */

static void unit_radec(double ra, double dec, double u[3]) {
    double a = ra * D2R, d = dec * D2R;
    u[0] = cos(d) * cos(a); u[1] = cos(d) * sin(a); u[2] = sin(d);
}

/* positive real roots of x^8 + a x^6 + b x^3 + c */
static int gauss_roots(double a, double b, double c, double *roots, int max) {
    int n = 0;
    double prev = NAN, px = 0;
    for (int k = 0; k <= 4000 && n < max; k++) {
        double x = 0.05 * pow(10, k * 3.0 / 4000);      /* 0.05 .. 50 au */
        double F = pow(x, 8) + a * pow(x, 6) + b * x * x * x + c;
        if (isfinite(prev) && (F > 0) != (prev > 0)) {
            double lo = px, hi = x, flo = prev;
            for (int it = 0; it < 100; it++) {
                double m = 0.5 * (lo + hi), fm = pow(m, 8) + a * pow(m, 6) + b * m * m * m + c;
                if ((fm > 0) == (flo > 0)) { lo = m; flo = fm; } else hi = m;
            }
            roots[n++] = 0.5 * (lo + hi);
        }
        prev = F; px = x;
    }
    return n;
}

static int gauss_from_root(const double R[3][3], const double rh[3][3], const double tt[3], double r2g, State *out) {
    double mu = GM_SUN;
    double t1 = tt[0] - tt[1], t3 = tt[2] - tt[1], t = t3 - t1;
    double p1[3], p2[3], p3[3];
    cross(rh[1], rh[2], p1); cross(rh[0], rh[2], p2); cross(rh[0], rh[1], p3);
    double D0 = dot(rh[0], p1), D[3][3];
    if (fabs(D0) < 1e-14) return -1;
    for (int i = 0; i < 3; i++) { D[i][0] = dot(R[i], p1); D[i][1] = dot(R[i], p2); D[i][2] = dot(R[i], p3); }
    double r2 = r2g, r23 = r2 * r2 * r2;
    double A = (-D[0][1] * t3 / t + D[1][1] + D[2][1] * t1 / t) / D0;
    double B = (D[0][1] * (t3 * t3 - t * t) * t3 / t + D[2][1] * (t * t - t1 * t1) * t1 / t) / (6 * D0);
    double rho1 = ((6 * (D[2][0] * t1 / t3 + D[1][0] * t / t3) * r23 + mu * D[2][0] * (t * t - t1 * t1) * t1 / t3) /
                   (6 * r23 + mu * (t * t - t3 * t3)) - D[0][0]) / D0;
    double rho2 = A + mu * B / r23;
    double rho3 = ((6 * (D[0][2] * t3 / t1 - D[1][2] * t / t1) * r23 + mu * D[0][2] * (t * t - t3 * t3) * t3 / t1) /
                   (6 * r23 + mu * (t * t - t1 * t1)) - D[2][2]) / D0;
    double r1v[3], r2v[3], r3v[3], v2[3];
    for (int k = 0; k < 3; k++) { r1v[k] = R[0][k] + rho1 * rh[0][k]; r2v[k] = R[1][k] + rho2 * rh[1][k]; r3v[k] = R[2][k] + rho3 * rh[2][k]; }
    double f1 = 1 - mu * t1 * t1 / (2 * r23), f3 = 1 - mu * t3 * t3 / (2 * r23);
    double g1 = t1 - mu * t1 * t1 * t1 / (6 * r23), g3 = t3 - mu * t3 * t3 * t3 / (6 * r23);
    for (int k = 0; k < 3; k++) v2[k] = (-f3 * r1v[k] + f1 * r3v[k]) / (f1 * g3 - f3 * g1);
    /* refinement with exact f and g (Curtis 5.6) */
    double old1 = rho1, old2 = rho2, old3 = rho3;
    for (int it = 0; it < 100; it++) {
        double ff1, gg1, ff3, gg3;
        if (kepler_fg(r2v, v2, t1, &ff1, &gg1) || kepler_fg(r2v, v2, t3, &ff3, &gg3)) break;
        f1 = 0.5 * (f1 + ff1); g1 = 0.5 * (g1 + gg1); f3 = 0.5 * (f3 + ff3); g3 = 0.5 * (g3 + gg3);
        double c1 = g3 / (f1 * g3 - f3 * g1), c3 = -g1 / (f1 * g3 - f3 * g1);
        rho1 = (-D[0][0] + D[1][0] / c1 - D[2][0] * c3 / c1) / D0;
        rho2 = (-c1 * D[0][1] + D[1][1] - c3 * D[2][1]) / D0;
        rho3 = (-D[0][2] * c1 / c3 + D[1][2] / c3 - D[2][2]) / D0;
        for (int k = 0; k < 3; k++) { r1v[k] = R[0][k] + rho1 * rh[0][k]; r2v[k] = R[1][k] + rho2 * rh[1][k]; r3v[k] = R[2][k] + rho3 * rh[2][k]; }
        for (int k = 0; k < 3; k++) v2[k] = (-f3 * r1v[k] + f1 * r3v[k]) / (f1 * g3 - f3 * g1);
        if (fabs(rho1 - old1) + fabs(rho2 - old2) + fabs(rho3 - old3) < 1e-12) break;
        old1 = rho1; old2 = rho2; old3 = rho3;
    }
    if (!(rho1 > 0 && rho2 > 0 && rho3 > 0)) return -1;
    for (int k = 0; k < 3; k++) { out->r[k] = r2v[k]; out->v[k] = v2[k]; }
    out->t = tt[1] - rho2 / C_AU_DAY;
    out->pert = 0;
    return 0;
}

int orbit_gauss(const Obs *o, int i1, int i2, int i3, State *out) {
    double R[3][3], rh[3][3], tt[3];
    int id[3] = { i1, i2, i3 };
    for (int k = 0; k < 3; k++) {
        memcpy(R[k], o[id[k]].O, sizeof R[k]);
        unit_radec(o[id[k]].ra, o[id[k]].dec, rh[k]);
        tt[k] = o[id[k]].jd_tdb;
    }
    double t1 = tt[0] - tt[1], t3 = tt[2] - tt[1], t = t3 - t1, mu = GM_SUN;
    double p1[3], p2[3], p3[3];
    cross(rh[1], rh[2], p1); cross(rh[0], rh[2], p2); cross(rh[0], rh[1], p3);
    double D0 = dot(rh[0], p1);
    if (fabs(D0) < 1e-14 || t <= 0) return -1;
    double D12 = dot(R[0], p2), D22 = dot(R[1], p2), D32 = dot(R[2], p2);
    double A = (-D12 * t3 / t + D22 + D32 * t1 / t) / D0;
    double B = (D12 * (t3 * t3 - t * t) * t3 / t + D32 * (t * t - t1 * t1) * t1 / t) / (6 * D0);
    double E = dot(R[1], rh[1]), R22 = dot(R[1], R[1]);
    double a = -(A * A + 2 * A * E + R22), b = -2 * mu * B * (A + E), c = -mu * mu * B * B;
    double roots[8];
    int nr = gauss_roots(a, b, c, roots, 8);
    /* the best root: the one whose orbit reproduces the three observations */
    double best = 1e30; int ok = -1;
    for (int i = 0; i < nr; i++) {
        State s;
        if (gauss_from_root(R, rh, tt, roots[i], &s)) continue;
        double err = 0;
        for (int k = 0; k < 3; k++) {
            double ra, dec;
            predict(&s, R[k], tt[k], &ra, &dec, NULL, NULL);
            double da = (ra - o[id[k]].ra); if (da > 180) da -= 360; if (da < -180) da += 360;
            err += hypot(da * cos(dec * D2R), dec - o[id[k]].dec);
        }
        if (isfinite(err) && err < best) { best = err; *out = s; ok = 0; }
    }
    return ok;
}

/* ------------------------------------------------------------------ differential correction */

static int solve6(double A[6][6], double b[6], double x[6]) {
    double M[6][7];
    for (int i = 0; i < 6; i++) { for (int j = 0; j < 6; j++) M[i][j] = A[i][j]; M[i][6] = b[i]; }
    for (int c = 0; c < 6; c++) {
        int p = c;
        for (int r = c + 1; r < 6; r++) if (fabs(M[r][c]) > fabs(M[p][c])) p = r;
        if (fabs(M[p][c]) < 1e-300) return -1;
        if (p != c) for (int k = 0; k < 7; k++) { double t = M[c][k]; M[c][k] = M[p][k]; M[p][k] = t; }
        for (int r = c + 1; r < 6; r++) { double f = M[r][c] / M[c][c]; for (int k = c; k < 7; k++) M[r][k] -= f * M[c][k]; }
    }
    for (int r = 5; r >= 0; r--) { double s = M[r][6]; for (int k = r + 1; k < 6; k++) s -= M[r][k] * x[k]; x[r] = s / M[r][r]; }
    return 0;
}

static void st_to_x(const State *s, double x[6]) { for (int k = 0; k < 3; k++) { x[k] = s->r[k]; x[3 + k] = s->v[k]; } }
static void x_to_st(const double x[6], double t, int pert, State *s) { for (int k = 0; k < 3; k++) { s->r[k] = x[k]; s->v[k] = x[3 + k]; } s->t = t; s->pert = pert; }

static double chi2_of(const double x[6], double t, int pert, const Obs *o, int n, double *buf) {
    State s; x_to_st(x, t, pert, &s);
    if (resid_all(&s, o, n, buf, buf + n)) return INFINITY;
    double c = 0;
    for (int i = 0; i < n; i++) {
        if (!o[i].use) continue;
        if (!isfinite(buf[i]) || !isfinite(buf[n + i])) return INFINITY;
        c += (buf[i] * buf[i] + buf[n + i] * buf[n + i]) / (o[i].sig * o[i].sig);
    }
    return c;
}

static int lm(Obs *o, int n, double x[6], double t, int pert, double N_out[6][6]) {
    double *r0 = malloc((size_t)n * 2 * sizeof(double)), *rp = malloc((size_t)n * 2 * sizeof(double)),
           *rm = malloc((size_t)n * 2 * sizeof(double)), *J = malloc((size_t)n * 12 * sizeof(double));
    int rc = -1;
    if (!r0 || !rp || !rm || !J) goto out;
    double lambda = 1e-3, c0 = chi2_of(x, t, pert, o, n, r0);
    if (!isfinite(c0)) goto out;
    double h[6];
    for (int k = 0; k < 3; k++) { h[k] = 1e-7 * fmax(norm(x), 0.1); h[3 + k] = 1e-7 * fmax(sqrt(x[3] * x[3] + x[4] * x[4] + x[5] * x[5]), 1e-4); }
    rc = 0;
    for (int it = 0; it < 80; it++) {
        /* Jacobian of the model (minus that of the residuals), central differences */
        for (int k = 0; k < 6; k++) {
            double xp[6], xm[6];
            memcpy(xp, x, sizeof xp); memcpy(xm, x, sizeof xm);
            xp[k] += h[k]; xm[k] -= h[k];
            State sp, sm; x_to_st(xp, t, pert, &sp); x_to_st(xm, t, pert, &sm);
            if (resid_all(&sp, o, n, rp, rp + n) || resid_all(&sm, o, n, rm, rm + n)) { rc = -1; goto out; }
            for (int i = 0; i < n; i++) {
                J[i * 12 + k] = -(rp[i] - rm[i]) / (2 * h[k]);
                J[i * 12 + 6 + k] = -(rp[n + i] - rm[n + i]) / (2 * h[k]);
            }
        }
        double N[6][6] = { { 0 } }, g[6] = { 0 };
        for (int i = 0; i < n; i++) {
            if (!o[i].use) continue;
            const double *Ja = J + i * 12, *Jd = J + i * 12 + 6;
            double w = 1 / (o[i].sig * o[i].sig);
            for (int j = 0; j < 6; j++) {
                g[j] += w * (Ja[j] * r0[i] + Jd[j] * r0[n + i]);
                for (int k = 0; k < 6; k++) N[j][k] += w * (Ja[j] * Ja[k] + Jd[j] * Jd[k]);
            }
        }
        if (N_out) memcpy(N_out, N, sizeof N);
        int improved = 0, done = 0;
        for (int tries = 0; tries < 12; tries++) {
            double M[6][6], dx[6];
            memcpy(M, N, sizeof M);
            for (int k = 0; k < 6; k++) M[k][k] *= 1 + lambda;
            if (solve6(M, g, dx)) { lambda *= 10; continue; }
            double xn[6];
            for (int k = 0; k < 6; k++) xn[k] = x[k] + dx[k];
            double c1 = chi2_of(xn, t, pert, o, n, rp);
            if (isfinite(c1) && c1 < c0) {
                double rel = (c0 - c1) / c0;
                memcpy(x, xn, sizeof xn);
                memcpy(r0, rp, (size_t)n * 2 * sizeof(double));
                c0 = c1;
                lambda = fmax(lambda / 10, 1e-12);
                improved = 1;
                if (rel < 1e-9) done = 1;
                break;
            }
            lambda *= 10;
        }
        if (!improved || done) break;          /* no step lowers chi2, or it no longer changes: at the minimum */
    }
out:
    free(r0); free(rp); free(rm); free(J);
    return rc;
}

static int fit_core(Obs *o, int n, const State *start, Orbit *out, char *msg, int msglen) {
    double x[6], t = start->t;
    int pert = start->pert;
    st_to_x(start, x);
    int nu = 0;
    for (int i = 0; i < n; i++) if (o[i].use) nu++;
    if (nu < 3) { snprintf(msg, (size_t)msglen, _("hacen falta al menos 3 observaciones")); return -1; }
    double N[6][6];
    for (int round = 0; round < 30; round++) {
        if (lm(o, n, x, t, pert, N)) { snprintf(msg, (size_t)msglen, _("el ajuste no convergió")); return -1; }
        /* reject the worst observation beyond 3 sigma, one at a time (a second pass can bring it back) */
        Orbit tmp; memset(&tmp, 0, sizeof tmp); x_to_st(x, t, pert, &tmp.st);
        orbit_residuals(&tmp, o, n);
        int worst = -1, back = -1; double wc = 3, bc = 2.5;
        for (int i = 0; i < n; i++) {
            double c = hypot(o[i].res_ra, o[i].res_dec) / (o[i].sig * M_SQRT2);
            if (!isfinite(c)) continue;
            if (o[i].use && c > wc) { wc = c; worst = i; }
            if (!o[i].use && c < bc && o[i].sig < 50) { bc = c; back = i; }
        }
        if (back >= 0 && worst < 0) { o[back].use = 1; nu++; continue; }
        if (worst < 0 || nu <= 4) break;
        o[worst].use = 0; nu--;
    }
    memset(out, 0, sizeof *out);
    x_to_st(x, t, pert, &out->st);
    out->rms = orbit_residuals(out, o, n);
    out->nobs = n; out->nused = nu;
    double tmin = 1e30, tmax = -1e30;
    for (int i = 0; i < n; i++) if (o[i].use) { tmin = fmin(tmin, o[i].jd_tdb); tmax = fmax(tmax, o[i].jd_tdb); }
    out->arc = tmax - tmin;
    out->H = NAN;
    /* covariance: N^-1 times the variance of unit weight */
    double s2 = 0; int m = 0;
    for (int i = 0; i < n; i++) if (o[i].use) { s2 += (o[i].res_ra * o[i].res_ra + o[i].res_dec * o[i].res_dec) / (o[i].sig * o[i].sig); m += 2; }
    s2 = m > 6 ? s2 / (m - 6) : 1;
    if (s2 < 1) s2 = 1;
    int okc = 1;
    for (int c = 0; c < 6 && okc; c++) {
        double e[6] = { 0 }, col[6], A[6][6];
        e[c] = 1;
        memcpy(A, N, sizeof A);
        if (solve6(A, e, col)) okc = 0;
        for (int r = 0; r < 6; r++) out->cov[r][c] = col[r] * s2;
    }
    out->have_cov = okc;
    Elements el; elements_from_state(&out->st, &el);
    if (!isfinite(out->rms) || !isfinite(el.e) || el.e > 3) { snprintf(msg, (size_t)msglen, _("el ajuste dio una órbita absurda")); return -1; }
    snprintf(msg, (size_t)msglen, _("mínimos cuadrados%s: %d de %d observaciones, rms %.2f\""), pert ? _(" con perturbaciones") : "", nu, n, out->rms);
    return 0;
}

/* epoch of the fit: the middle of the arc, at 0h TDB */
static double mid_epoch(const Obs *o, int n) {
    double a = 1e30, b = -1e30;
    for (int i = 0; i < n; i++) if (o[i].use) { a = fmin(a, o[i].jd_tdb); b = fmax(b, o[i].jd_tdb); }
    return floor(0.5 * (a + b) - 0.5) + 0.5;
}

int orbit_fit(Obs *o, int n, const State *start, Orbit *out, char *msg, int msglen) {
    State s0 = *start;
    double tmin = 1e30, tmax = -1e30;
    for (int i = 0; i < n; i++) if (o[i].use) { tmin = fmin(tmin, o[i].jd_tdb); tmax = fmax(tmax, o[i].jd_tdb); }
    /* two-body first, at the middle of the arc */
    s0.pert = 0;
    double te = tmax - tmin > 2 ? mid_epoch(o, n) : s0.t;
    if (fabs(te - s0.t) > 1e-9) { State m; if (kepler(&s0, te, &m) == 0) s0 = m; }
    if (fit_core(o, n, &s0, out, msg, msglen)) return -1;
    /* arcs of more than a couple of weeks: again with the planets */
    if (tmax - tmin > 15) {
        Orbit p; char m2[256];
        State s1 = out->st; s1.pert = 1;
        int *keep = malloc((size_t)n * sizeof(int));
        for (int i = 0; i < n; i++) keep[i] = o[i].use;
        if (fit_core(o, n, &s1, &p, m2, sizeof m2) == 0 && p.nused >= out->nused - 1) { *out = p; snprintf(msg, (size_t)msglen, "%s", m2); }
        else { for (int i = 0; i < n; i++) o[i].use = keep[i]; orbit_residuals(out, o, n); }
        free(keep);
    }
    return 0;
}

int orbit_auto(Obs *o, int n, Orbit *out, char *msg, int msglen) {
    int nu = 0;
    double tmin = 1e30, tmax = -1e30;
    for (int i = 0; i < n; i++) if (o[i].use) { nu++; tmin = fmin(tmin, o[i].jd_tdb); tmax = fmax(tmax, o[i].jd_tdb); }
    if (nu < 2) { snprintf(msg, (size_t)msglen, _("hacen falta al menos dos posiciones")); return -1; }
    double arc = tmax - tmin;
    Orbit best; memset(&best, 0, sizeof best); best.rms = INFINITY;
    int have = 0;
    char m[256];
    if (arc < 1.0 || nu < 4) {
        /* one night: only Väisälä makes sense (six elements cannot come out of a short arc).
         * The circular orbit first; if the motion is too fast for it, the object at perihelion with growing e */
        static const double E[] = { 0.0, 0.1, 0.2, 0.3, 0.5, 0.7, 0.9, 0.99 };
        for (size_t k = 0; k < sizeof E / sizeof E[0]; k++) {
            if (orbit_vaisala(o, n, 0, E[k], &best, NULL, 0, NULL)) continue;
            *out = best;
            snprintf(msg, (size_t)msglen, _("arco de %.2f días: órbita provisoria de Väisälä (%s)"), arc,
                     E[k] == 0 ? "circular" : _("la órbita circular no alcanza para ese movimiento"));
            return 0;
        }
        snprintf(msg, (size_t)msglen, _("ninguna órbita elíptica de Väisälä explica ese movimiento (¿demasiado rápido, o mediciones de objetos distintos?)"));
        return -1;
    }
    /* several nights: Gauss with spread triples, and Väisälä starts, each corrected by least squares */
    int idx[256], k = 0;
    for (int i = 0; i < n && k < 256; i++) if (o[i].use) idx[k++] = i;
    /* order by time */
    for (int i = 1; i < k; i++) for (int j = i; j > 0 && o[idx[j]].jd_tdb < o[idx[j - 1]].jd_tdb; j--) { int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t; }
    int mid = 0; double tm = 0.5 * (tmin + tmax), bd = 1e30;
    for (int i = 0; i < k; i++) if (fabs(o[idx[i]].jd_tdb - tm) < bd) { bd = fabs(o[idx[i]].jd_tdb - tm); mid = i; }
    int triples[4][3] = { { 0, mid, k - 1 }, { 0, k / 3, k - 1 }, { 0, 2 * k / 3, k - 1 }, { 1, mid, k - 2 } };
    int *use0 = malloc((size_t)n * sizeof(int));
    for (int i = 0; i < n; i++) use0[i] = o[i].use;
    for (int tr = 0; tr < 4 + 3; tr++) {
        State s;
        int got = 0;
        if (tr < 4) {
            int a = triples[tr][0], b = triples[tr][1], c = triples[tr][2];
            if (a < 0 || c >= k || a >= b || b >= c) continue;
            if (o[idx[b]].jd_tdb - o[idx[a]].jd_tdb < 0.2 || o[idx[c]].jd_tdb - o[idx[b]].jd_tdb < 0.2) continue;
            got = orbit_gauss(o, idx[a], idx[b], idx[c], &s) == 0;
        } else {
            Orbit v;
            double e = tr == 4 ? 0.0 : 0.15;
            got = orbit_vaisala(o, n, tr == 6, e, &v, NULL, 0, NULL) == 0;
            s = v.st;
        }
        if (!got) continue;
        for (int i = 0; i < n; i++) o[i].use = use0[i];
        Orbit f;
        if (orbit_fit(o, n, &s, &f, m, sizeof m)) continue;
        f.method = tr < 4 ? ORB_GAUSS_LSQ : ORB_VAISALA_LSQ;
        /* prefer more observations kept, then the lower rms */
        if (!have || f.nused > best.nused || (f.nused == best.nused && f.rms < best.rms - 1e-6)) {
            best = f; have = 1;
            snprintf(best.note, sizeof best.note, _("%s + mínimos cuadrados"), tr < 4 ? "Gauss" : "Väisälä");
        }
    }
    if (!have) {
        for (int i = 0; i < n; i++) o[i].use = use0[i];
        free(use0);
        snprintf(msg, (size_t)msglen, _("ningún arranque convergió (¿observaciones de objetos distintos?)"));
        return -1;
    }
    /* leave the flags of the chosen solution */
    for (int i = 0; i < n; i++) o[i].use = use0[i];
    Orbit again;
    if (orbit_fit(o, n, &best.st, &again, m, sizeof m) == 0) { again.method = best.method; memcpy(again.note, best.note, sizeof again.note); best = again; }
    free(use0);
    if (best.st.pert) { size_t l = strlen(best.note); snprintf(best.note + l, sizeof best.note - l, _(", con perturbaciones planetarias")); }
    *out = best;
    snprintf(msg, (size_t)msglen, _("arco de %.1f días, %s: %d de %d observaciones, rms %.2f\""), arc, best.note, best.nused, best.nobs, best.rms);
    return 0;
}

/* ------------------------------------------------------------------ magnitudes and ephemerides */

static double band_to_v(char b) {
    /* corrections to V used by the MPC (approximate) */
    switch (b) {
    case 'V': case ' ': return 0;
    case 'B': return -0.8; case 'R': return 0.4; case 'I': return 0.8; case 'C': return 0.4; case 'G': return 0.28;
    case 'g': return -0.35; case 'r': return 0.14; case 'i': return 0.32; case 'o': return 0.33; case 'c': return -0.05;
    case 'w': return -0.13; case 'U': return -1.3;
    default: return 0;
    }
}

static double hg_phase(double alpha_deg, double G) {
    double t = tan(alpha_deg * D2R / 2);
    double p1 = exp(-3.33 * pow(t, 0.63)), p2 = exp(-1.87 * pow(t, 1.22));
    return -2.5 * log10((1 - G) * p1 + G * p2);
}

static void geometry(const State *s, const double O[3], double t, double *ra, double *dec, double *delta, double *r, double *elong, double *phase) {
    predict(s, O, t, ra, dec, delta, r);
    double u[3]; unit_radec(*ra, *dec, u);
    double X[3] = { *delta * u[0], *delta * u[1], *delta * u[2] };
    double on = norm(O), P[3] = { O[0] + X[0], O[1] + X[1], O[2] + X[2] };
    *elong = acos(fmax(-1, fmin(1, -dot(O, X) / (on * *delta)))) * R2D;
    *phase = acos(fmax(-1, fmin(1, dot(P, X) / (norm(P) * *delta)))) * R2D;
}

void orbit_estimate_H(Orbit *orb, const Obs *o, int n) {
    double s = 0; int k = 0;
    for (int i = 0; i < n; i++) {
        if (!o[i].use || !isfinite(o[i].mag)) continue;
        double ra, dec, d, r, el, ph;
        geometry(&orb->st, o[i].O, o[i].jd_tdb, &ra, &dec, &d, &r, &el, &ph);
        double V = o[i].mag + band_to_v(o[i].band);
        s += V - 5 * log10(r * d) - hg_phase(ph, 0.15);
        k++;
    }
    orb->H = k ? s / k : NAN;
    orb->nH = k;
}

void ephemeris(const Orbit *orb, const Site *site, double jd_utc, Ephem *e) {
    memset(e, 0, sizeof *e);
    e->jd_utc = jd_utc;
    double O[3], t = utc_to_tdb(jd_utc);
    observer_helio(site, jd_utc, O, NULL);
    geometry(&orb->st, O, t, &e->ra, &e->dec, &e->delta, &e->r, &e->elong, &e->phase);
    e->mag = isfinite(orb->H) ? orb->H + 5 * log10(e->r * e->delta) + hg_phase(e->phase, 0.15) : NAN;
    /* motion over an hour */
    double O1[3], O2[3], ra1, de1, ra2, de2;
    observer_helio(site, jd_utc - 1.0 / 48, O1, NULL); observer_helio(site, jd_utc + 1.0 / 48, O2, NULL);
    predict(&orb->st, O1, t - 1.0 / 48, &ra1, &de1, NULL, NULL);
    predict(&orb->st, O2, t + 1.0 / 48, &ra2, &de2, NULL, NULL);
    double da = ra2 - ra1; if (da > 180) da -= 360; if (da < -180) da += 360;
    double dx = da * cos(e->dec * D2R) * 3600 / 60, dy = (de2 - de1) * 3600 / 60;     /* "/min */
    e->rate = hypot(dx, dy);
    e->pa = wrap360(atan2(dx, dy) * R2D);
    /* uncertainty from the covariance of the fit */
    if (orb->have_cov) {
        double x[6]; st_to_x(&orb->st, x);
        double J[2][6];
        for (int k = 0; k < 6; k++) {
            double h = k < 3 ? 1e-7 : 1e-9, xp[6], xm[6];
            memcpy(xp, x, sizeof xp); memcpy(xm, x, sizeof xm); xp[k] += h; xm[k] -= h;
            State sp, sm; x_to_st(xp, orb->st.t, orb->st.pert, &sp); x_to_st(xm, orb->st.t, orb->st.pert, &sm);
            double a1, b1, a2, b2;
            predict(&sp, O, t, &a1, &b1, NULL, NULL); predict(&sm, O, t, &a2, &b2, NULL, NULL);
            double dra = a1 - a2; if (dra > 180) dra -= 360; if (dra < -180) dra += 360;
            J[0][k] = dra * cos(e->dec * D2R) * 3600 / (2 * h); J[1][k] = (b1 - b2) * 3600 / (2 * h);
        }
        double va = 0, vd = 0, vad = 0;
        for (int i = 0; i < 6; i++) for (int j = 0; j < 6; j++) {
            va += J[0][i] * orb->cov[i][j] * J[0][j]; vd += J[1][i] * orb->cov[i][j] * J[1][j]; vad += J[0][i] * orb->cov[i][j] * J[1][j];
        }
        e->sig_ra = sqrt(fmax(va, 0)); e->sig_dec = sqrt(fmax(vd, 0)); e->cov_ad = vad;
    }
}

double vaisala_spread(Obs *o, int n, const Orbit *nominal, const Site *site, double jd_utc) {
    Ephem e0; ephemeris(nominal, site, jd_utc, &e0);
    double worst = 0;
    double ecc[] = { 0, 0.1, 0.2, 0.3 };
    for (int a = 0; a < 2; a++)
        for (int k = 0; k < 4; k++) {
            Orbit v, alt[8]; int nf;
            if (orbit_vaisala(o, n, a, ecc[k], &v, alt, 8, &nf)) continue;
            /* the solution of the same family: the closest in distance to the nominal one */
            const Orbit *pick = &v;
            double rn = norm(nominal->st.r), bd = fabs(norm(v.st.r) - rn);
            for (int i = 0; i + 1 < nf && i < 8; i++) if (fabs(norm(alt[i].st.r) - rn) < bd) { bd = fabs(norm(alt[i].st.r) - rn); pick = &alt[i]; }
            Ephem e; ephemeris(pick, site, jd_utc, &e);
            double da = e.ra - e0.ra; if (da > 180) da -= 360; if (da < -180) da += 360;
            double d = hypot(da * cos(e0.dec * D2R), e.dec - e0.dec) * 3600;
            if (isfinite(d) && d > worst) worst = d;
        }
    /* the measured motion is uncertain too: its error grows linearly with the time from the arc */
    double t0 = 0, sxx = 0, s2 = 0; int m = 0;
    for (int i = 0; i < n; i++) if (o[i].use) { t0 += o[i].jd_tdb; m++; }
    if (m >= 2) {
        t0 /= m;
        for (int i = 0; i < n; i++) if (o[i].use) { double x = o[i].jd_tdb - t0; sxx += x * x; s2 += o[i].sig * o[i].sig; }
        double rms = orbit_residuals(nominal, o, n), sig = sqrt(s2 / m);
        if (isfinite(rms) && rms > sig) sig = rms;
        double dt = fabs(utc_to_tdb(jd_utc) - t0);
        double sm = sxx > 0 ? 3 * sig * M_SQRT2 * sqrt(1.0 / m + dt * dt / sxx) : 0;     /* 3 sigma, both coordinates */
        worst = hypot(worst, sm);
    }
    orbit_residuals(nominal, o, n);
    return worst;
}

int vaisala_sky_cov(Obs *o, int n, const Orbit *nominal, const Site *site, double jd_utc, double C[3]) {
    C[0] = C[1] = C[2] = 0;
    Ephem e0; ephemeris(nominal, site, jd_utc, &e0);
    if (!isfinite(e0.ra)) return -1;
    double px[16], py[16]; int np = 0;
    double ecc[] = { 0, 0.1, 0.2, 0.3 };
    for (int a = 0; a < 2; a++)
        for (int k = 0; k < 4; k++) {
            Orbit v, alt[8]; int nf;
            if (orbit_vaisala(o, n, a, ecc[k], &v, alt, 8, &nf)) continue;
            const Orbit *pick = &v;
            double rn = norm(nominal->st.r), bd = fabs(norm(v.st.r) - rn);
            for (int i = 0; i + 1 < nf && i < 8; i++) if (fabs(norm(alt[i].st.r) - rn) < bd) { bd = fabs(norm(alt[i].st.r) - rn); pick = &alt[i]; }
            Ephem e; ephemeris(pick, site, jd_utc, &e);
            double da = e.ra - e0.ra; if (da > 180) da -= 360; if (da < -180) da += 360;
            double x = da * cos(e0.dec * D2R) * 3600, y = (e.dec - e0.dec) * 3600;
            if (isfinite(x) && isfinite(y) && np < 16) { px[np] = x; py[np] = y; np++; }
        }
    /* the error of the measured motion (as in vaisala_spread), round: per coordinate */
    double sm = 0, t0 = 0, sxx = 0, s2 = 0; int m = 0;
    for (int i = 0; i < n; i++) if (o[i].use) { t0 += o[i].jd_tdb; m++; }
    if (m >= 2) {
        t0 /= m;
        for (int i = 0; i < n; i++) if (o[i].use) { double x = o[i].jd_tdb - t0; sxx += x * x; s2 += o[i].sig * o[i].sig; }
        double rms = orbit_residuals(nominal, o, n), sig = sqrt(s2 / m);
        if (isfinite(rms) && rms > sig) sig = rms;
        double dt = fabs(utc_to_tdb(jd_utc) - t0);
        sm = sxx > 0 ? sig * sqrt(1.0 / m + dt * dt / sxx) : 0;            /* 1 sigma per coordinate */
    }
    orbit_residuals(nominal, o, n);
    double r2 = sm * sm + 0.01;
    /* second moments of the family about the nominal place; scaled so its 3-sigma ellipse holds every member */
    double mxx = 0, myy = 0, mxy = 0;
    for (int i = 0; i < np; i++) { mxx += px[i] * px[i]; myy += py[i] * py[i]; mxy += px[i] * py[i]; }
    if (np) { mxx /= np; myy /= np; mxy /= np; }
    double eps = 1e-6 * (mxx + myy) + 1e-6;
    mxx += eps; myy += eps;
    double det = mxx * myy - mxy * mxy, kmax = 0;
    if (np && det > 0)
        for (int i = 0; i < np; i++) {
            double q = (myy * px[i] * px[i] - 2 * mxy * px[i] * py[i] + mxx * py[i] * py[i]) / det;
            if (q > kmax) kmax = q;
        }
    double sc = kmax > 0 ? kmax / 9 : 0;
    C[0] = mxx * sc + r2; C[1] = myy * sc + r2; C[2] = mxy * sc;
    return 0;
}

int sky_cov_numeric(int (*place)(const double p[6], void *ud, double *ra, double *dec), void *ud,
                    const double p0[6], const double P[6][6], double C[3]) {
    C[0] = C[1] = C[2] = 0;
    double J[2][6], ra0, de0;
    if (place(p0, ud, &ra0, &de0)) return -1;
    for (int k = 0; k < 6; k++) {
        double sg = sqrt(fmax(P[k][k], 0));
        if (!(sg > 0)) { J[0][k] = J[1][k] = 0; continue; }
        double h = sg * 0.3, pp[6], pm[6], a1, b1, a2, b2;
        memcpy(pp, p0, sizeof pp); memcpy(pm, p0, sizeof pm); pp[k] += h; pm[k] -= h;
        if (place(pp, ud, &a1, &b1) || place(pm, ud, &a2, &b2)) return -1;
        double dra = a1 - a2; if (dra > 180) dra -= 360; if (dra < -180) dra += 360;
        J[0][k] = dra * cos(de0 * D2R) * 3600 / (2 * h); J[1][k] = (b1 - b2) * 3600 / (2 * h);
    }
    for (int i = 0; i < 6; i++) for (int j = 0; j < 6; j++) {
        C[0] += J[0][i] * P[i][j] * J[0][j]; C[1] += J[1][i] * P[i][j] * J[1][j]; C[2] += J[0][i] * P[i][j] * J[1][j];
    }
    return isfinite(C[0]) && isfinite(C[1]) && isfinite(C[2]) ? 0 : -1;
}
