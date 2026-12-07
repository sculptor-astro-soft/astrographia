/* Astrographia — the asteroids of a field. See astfield.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "astfield.h"
#include "../core/timeconv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) && __GNUC__ >= 7
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)

static double ang_sep(double ra1, double de1, double ra2, double de2) {
    double s = sin(de1 * D2R) * sin(de2 * D2R) + cos(de1 * D2R) * cos(de2 * D2R) * cos((ra1 - ra2) * D2R);
    return acos(s > 1 ? 1 : s < -1 ? -1 : s) * R2D;
}

void astfield_free(AstField *f) { free(f->o); f->o = NULL; f->n = 0; }

/* how well the MPC knows the orbit: one opposition, or only a few nights, is worse */
static double known_unc(const MpcHit *h) {
    double u = h->rec->number ? 2 : 10;
    if (h->rec->flags & MPC_FLAG_ONE_OPP) u = 60;
    if (!h->refined) u += 120;
    return u;
}

int astfield_search(AstField *f, const MpcDb *db, const OrbitJob *own, int nown, const Site *site, int site_ok,
                    double jd_utc, double ra0, double dec0, double radius, double mag_lim,
                    int (*progress)(void *ud, double frac), void *ud) {
    memset(f, 0, sizeof *f);
    f->jd_ref = jd_utc; f->ra0 = ra0; f->dec0 = dec0; f->radius = radius; f->mag_lim = mag_lim;
    if (site && site_ok) f->site = *site; else memset(&f->site, 0, sizeof f->site);
    f->site_ok = site_ok;
    MpcHit *h = NULL;
    int nh = 0;
    if (db && db->n) {
        MpcQuery q;
        memset(&q, 0, sizeof q);
        q.jd_utc = jd_utc; q.ra0 = ra0; q.dec0 = dec0; q.radius = radius; q.mag_lim = mag_lim; q.max_refine = 20000;
        observer_helio(&f->site, jd_utc, q.O, q.Ov);
        nh = mpcorb_search(db, &q, &h, progress, ud);
        if (nh < 0) return -1;
        snprintf(f->source, sizeof f->source, "%s", db->source);
        f->db_epoch = db->epoch;
    }
    f->o = calloc((size_t)(nh + nown + 1), sizeof(AstObj));
    if (!f->o) { free(h); return -1; }
    for (int i = 0; i < nh; i++) {
        AstObj *a = &f->o[f->n++];
        const MpcRec *r = h[i].rec;
        snprintf(a->name, sizeof a->name, "%s", r->name);
        if (r->number) snprintf(a->desig, sizeof a->desig, "%u", r->number);
        else snprintf(a->desig, sizeof a->desig, "%s", r->name);
        snprintf(a->packed, sizeof a->packed, "%s", r->packed);
        a->fam = h[i].fam; a->flags = r->flags; a->own = -1;
        a->H = r->H < 90 ? r->H : NAN; a->G = r->G;
        a->ra = h[i].ra; a->dec = h[i].dec; a->mag = h[i].mag < 90 ? h[i].mag : NAN;
        a->rate = h[i].rate; a->pa = h[i].pa; a->sep = h[i].sep;
        a->unc = known_unc(&h[i]);
        a->refined = h[i].refined;
        a->st = h[i].st;
    }
    free(h);
    /* the own orbits */
    for (int k = 0; k < nown; k++) {
        if (!own[k].ok) continue;
        Ephem e;
        ephemeris(&own[k].orb, &f->site, jd_utc, &e);
        if (!isfinite(e.ra)) continue;
        double sep = ang_sep(e.ra, e.dec, ra0, dec0);
        double unc;
        if (own[k].orb.method == ORB_VAISALA && own[k].n >= 2)
            unc = vaisala_spread((Obs *)own[k].o, own[k].n, &own[k].orb, &f->site, jd_utc);
        else unc = 3 * fmax(e.sig_ra, e.sig_dec);
        if (!(unc > 0)) unc = 60;
        if (sep > radius + unc / 3600) continue;
        AstObj *a = &f->o[f->n++];
        const char *d = own[k].n ? own[k].o[0].desig : "?";
        snprintf(a->name, sizeof a->name, "%s", d);
        snprintf(a->desig, sizeof a->desig, "%s", d);
        a->fam = FAM_OWN; a->own = k;
        a->H = own[k].orb.H; a->G = 0.15;
        a->ra = e.ra; a->dec = e.dec; a->mag = e.mag; a->rate = e.rate; a->pa = e.pa; a->sep = sep;
        a->unc = unc; a->refined = 1;
        a->st = own[k].orb.st;
    }
    return f->n;
}

void astfield_place(const AstField *f, const AstObj *a, const OrbitJob *own, double jd_utc, double *ra, double *dec, double *mag) {
    if (a->own >= 0) {
        Ephem e;
        ephemeris(&own[a->own].orb, &f->site, jd_utc, &e);
        *ra = e.ra; *dec = e.dec;
        if (mag) *mag = e.mag;
        return;
    }
    double O[3], V[3], delta, r;
    observer_helio(&f->site, jd_utc, O, V);
    predict(&a->st, O, utc_to_tdb(jd_utc), ra, dec, &delta, &r);
    if (mag) {
        if (!isfinite(a->H)) { *mag = NAN; return; }
        double R = sqrt(O[0] * O[0] + O[1] * O[1] + O[2] * O[2]);
        double c = (r * r + delta * delta - R * R) / (2 * r * delta);
        *mag = hg_mag(a->H, a->G, r, delta, acos(c > 1 ? 1 : c < -1 ? -1 : c) * R2D);
    }
}

/* ------------------------------------------------------------------ identification */

static int match_cmp(const void *x, const void *y) {
    const AstMatch *a = x, *b = y;
    if (a->verdict != b->verdict) return b->verdict - a->verdict;
    return (a->score > b->score) - (a->score < b->score);
}

int astfield_identify(const AstField *f, const OrbitJob *own, const AstMeas *m, int nm, AstMatch *out, int max) {
    if (nm < 1 || !f->n) return 0;
    /* the measured motion: a straight line in the tangent plane at the mean place */
    double t0 = 0, ra0 = m[0].ra, de0 = 0, sig = 0, mag = 0;
    int nmag = 0;
    for (int i = 0; i < nm; i++) {
        t0 += m[i].jd_utc; de0 += m[i].dec; sig += m[i].sig;
        if (isfinite(m[i].mag)) { mag += m[i].mag; nmag++; }
    }
    t0 /= nm; de0 /= nm; sig = fmax(sig / nm, 0.2);
    mag = nmag ? mag / nmag : NAN;
    double cd = cos(de0 * D2R);
    double rate = NAN, pa = NAN, sig_rate = NAN, span = 0;
    if (nm >= 2) {
        double st = 0, stt = 0, sx = 0, sy = 0, stx = 0, sty = 0;
        double tmin = m[0].jd_utc, tmax = m[0].jd_utc;
        for (int i = 0; i < nm; i++) {
            double dra = m[i].ra - ra0;
            if (dra > 180) dra -= 360;
            if (dra < -180) dra += 360;
            double x = dra * cd * 3600, y = (m[i].dec - de0) * 3600, t = (m[i].jd_utc - t0) * 1440;
            st += t; stt += t * t; sx += x; sy += y; stx += t * x; sty += t * y;
            if (m[i].jd_utc < tmin) tmin = m[i].jd_utc;
            if (m[i].jd_utc > tmax) tmax = m[i].jd_utc;
        }
        double den = nm * stt - st * st;
        span = (tmax - tmin) * 1440;
        if (den > 0 && span > 0.5) {
            double vx = (nm * stx - st * sx) / den, vy = (nm * sty - st * sy) / den;
            rate = hypot(vx, vy);
            pa = fmod(atan2(vx, vy) * R2D + 360, 360);
            sig_rate = sig * sqrt(2.0) / span * 2;
        }
    }
    AstMatch *all = malloc((size_t)f->n * sizeof *all);
    if (!all) return 0;
    int na = 0;
    for (int k = 0; k < f->n; k++) {
        const AstObj *a = &f->o[k];
        /* quick: too far at the mean time? */
        double ra, dec, pm;
        astfield_place(f, a, own, t0, &ra, &dec, &pm);
        if (!isfinite(ra)) continue;
        double far = ang_sep(ra, dec, m[0].ra, m[0].dec) * 3600;
        if (far > 1800 + a->unc) continue;
        AstMatch x;
        memset(&x, 0, sizeof x);
        x.obj = k;
        /* the mean offset over the measured times */
        double ox = 0, oy = 0;
        for (int i = 0; i < nm; i++) {
            double r2, d2;
            astfield_place(f, a, own, m[i].jd_utc, &r2, &d2, NULL);
            double dra = m[i].ra - r2;
            if (dra > 180) dra -= 360;
            if (dra < -180) dra += 360;
            ox += dra * cos(m[i].dec * D2R) * 3600; oy += (m[i].dec - d2) * 3600;
        }
        x.dpos = hypot(ox / nm, oy / nm);
        /* the predicted motion at the mean time */
        double r1, d1, r2, d2;
        astfield_place(f, a, own, t0 - 1.0 / 48, &r1, &d1, NULL);
        astfield_place(f, a, own, t0 + 1.0 / 48, &r2, &d2, NULL);
        double dx = r2 - r1;
        if (dx > 180) dx -= 360;
        if (dx < -180) dx += 360;
        dx *= cos(dec * D2R) * 3600; double dy = (d2 - d1) * 3600;
        double prate = hypot(dx, dy) / 60, ppa = fmod(atan2(dx, dy) * R2D + 360, 360);
        x.rate = rate; x.pa = pa;
        x.drate = isfinite(rate) ? rate - prate : NAN;
        if (isfinite(pa)) { double d = pa - ppa; while (d > 180) d -= 360; while (d < -180) d += 360; x.dpa = d; } else x.dpa = NAN;
        x.dmag = isfinite(mag) && isfinite(pm) ? mag - pm : NAN;
        /* tolerances: the error of the measurements and how well the orbit is known */
        double tpos = 3 * sig + a->unc + 1;
        double trate = isfinite(sig_rate) ? fmax(0.08 * prate, 3 * sig_rate) + 0.02 : 1;
        double tpa = isfinite(sig_rate) && prate > 0 ? 2 + atan2(3 * sig_rate, prate) * R2D : 180;
        double q[4] = { x.dpos / tpos, isfinite(x.drate) ? fabs(x.drate) / trate : 0, isfinite(x.dpa) ? fabs(x.dpa) / tpa : 0,
                        isfinite(x.dmag) ? fabs(x.dmag) / 1.5 : 0 };
        x.score = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
        if (q[0] <= 1 && q[1] <= 1 && q[2] <= 1 && q[3] <= 1) x.verdict = ID_MATCH;
        else if (q[0] <= 5 && q[1] <= 3 && q[2] <= 3 && q[3] <= 2) x.verdict = ID_MAYBE;
        else x.verdict = ID_NO;
        all[na++] = x;
    }
    qsort(all, (size_t)na, sizeof *all, match_cmp);
    int n = na < max ? na : max;
    memcpy(out, all, (size_t)n * sizeof *out);
    free(all);
    return n;
}

/* ------------------------------------------------------------------ own orbits */

void astfield_own_arc(const OrbitJob *j, double *first, double *last) {
    *first = 1e18; *last = -1e18;
    for (int i = 0; i < j->n; i++) { *first = fmin(*first, j->o[i].jd_utc); *last = fmax(*last, j->o[i].jd_utc); }
    if (!j->n) *first = *last = j->orb.st.t;
}

static double own_unc(const OrbitJob *j, const Site *site, double jd) {
    if (j->orb.method == ORB_VAISALA && j->n >= 2) return vaisala_spread((Obs *)j->o, j->n, &j->orb, site, jd);
    Ephem e;
    ephemeris(&j->orb, site, jd, &e);
    double u = 3 * fmax(e.sig_ra, e.sig_dec);
    return u > 0 ? u : NAN;
}

double astfield_own_validity(const OrbitJob *j, const Site *site, double max_arcsec) {
    double first, last;
    astfield_own_arc(j, &first, &last);
    static const double D[] = { 1, 2, 3, 4, 5, 7, 10, 14, 20, 30, 45, 60, 90, 120, 180, 270, 365 };
    double ok = 0;
    for (size_t k = 0; k < sizeof D / sizeof D[0]; k++) {
        double u = own_unc(j, site, last + D[k]);
        if (!isfinite(u) || u > max_arcsec) break;
        ok = D[k];
    }
    return ok;
}

void astfield_own_filename(const OrbitJob *j, char *out, size_t len) {
    double first, last;
    astfield_own_arc(j, &first, &last);
    char des[32];
    size_t k = 0;
    for (const char *p = j->n ? j->o[0].desig : "objeto"; *p && k + 1 < sizeof des; p++) {
        char c = *p;
        if (c == ' ') c = '_';
        if (c == '#' || c == '/' || c == '\\' || c == ':') continue;
        des[k++] = c;
    }
    des[k] = 0;
    int y1, m1, d1, y2, m2, d2, h, mi; double s;
    cal_from_jd(first, &y1, &m1, &d1, &h, &mi, &s);
    cal_from_jd(last, &y2, &m2, &d2, &h, &mi, &s);
    double arc = last - first;
    char a[24];
    if (arc < 1) snprintf(a, sizeof a, "arco%.1fh", arc * 24);
    else snprintf(a, sizeof a, "arco%.1fd", arc);
    const char *m = j->orb.method == ORB_VAISALA ? "vaisala" : "minimos-cuadrados";
    if (y1 == y2 && m1 == m2 && d1 == d2)
        snprintf(out, len, "%s_%04d-%02d-%02d_%dobs_%s_%s.agorb", des, y1, m1, d1, j->n, a, m);
    else
        snprintf(out, len, "%s_%04d-%02d-%02d_a_%04d-%02d-%02d_%dobs_%s_%s.agorb", des, y1, m1, d1, y2, m2, d2, j->n, a, m);
}
