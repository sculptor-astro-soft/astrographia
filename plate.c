/* Sculptor Astro Core — plate reduction. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "plate.h"
#include "photband.h"
#include "gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define D2R (M_PI / 180.0)
#define R2D (180.0 / M_PI)
#define AS2R (M_PI / 648000.0)

int plate_terms(int order) { return order <= 1 ? 3 : order == 2 ? 6 : 10; }

static void basis(int nt, double u, double v, double *f) {
    f[0] = 1; f[1] = u; f[2] = v;
    if (nt > 3) { f[3] = u * u; f[4] = u * v; f[5] = v * v; }
    if (nt > 6) { f[6] = u * u * u; f[7] = u * u * v; f[8] = u * v * v; f[9] = v * v * v; }
}

/* derivatives of the basis with respect to u and v */
static void dbasis(int nt, double u, double v, double *fu, double *fv) {
    fu[0] = 0; fu[1] = 1; fu[2] = 0; fv[0] = 0; fv[1] = 0; fv[2] = 1;
    if (nt > 3) { fu[3] = 2 * u; fu[4] = v; fu[5] = 0; fv[3] = 0; fv[4] = u; fv[5] = 2 * v; }
    if (nt > 6) {
        fu[6] = 3 * u * u; fu[7] = 2 * u * v; fu[8] = v * v; fu[9] = 0;
        fv[6] = 0; fv[7] = u * u; fv[8] = 2 * u * v; fv[9] = 3 * v * v;
    }
}

static int solve_n(int n, double A[10][10], double b[10], double x[10]) {
    for (int c = 0; c < n; c++) {
        int piv = c;
        for (int r = c + 1; r < n; r++) if (fabs(A[r][c]) > fabs(A[piv][c])) piv = r;
        if (fabs(A[piv][c]) < 1e-300) return -1;
        if (piv != c) {
            for (int k = 0; k < n; k++) { double t = A[c][k]; A[c][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[c]; b[c] = b[piv]; b[piv] = t;
        }
        for (int r = c + 1; r < n; r++) {
            double f = A[r][c] / A[c][c];
            for (int k = c; k < n; k++) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    for (int r = n - 1; r >= 0; r--) {
        double s = b[r];
        for (int k = r + 1; k < n; k++) s -= A[r][k] * x[k];
        x[r] = s / A[r][r];
    }
    return 0;
}

static void model(const Plate *pl, double x, double y, double *xi, double *eta) {
    double f[10], u = (x - pl->xc) / pl->norm, v = (y - pl->yc) / pl->norm;
    basis(pl->nterms, u, v, f);
    double s = 0, t = 0;
    for (int k = 0; k < pl->nterms; k++) { s += pl->a[k] * f[k]; t += pl->b[k] * f[k]; }
    *xi = s; *eta = t;
}

void plate_pix2sky(const Plate *pl, double x, double y, double *ra, double *dec) {
    double xi, eta;
    model(pl, x, y, &xi, &eta);
    tan_deproject(pl->ra0, pl->dec0, xi, eta, ra, dec);
}

int plate_sky2pix(const Plate *pl, double ra, double dec, double *x, double *y) {
    double a = (ra - pl->ra0) * D2R, d = dec * D2R, d0 = pl->dec0 * D2R;
    if (sin(d) * sin(d0) + cos(d) * cos(d0) * cos(a) <= 0) return 0;
    double xi, eta;
    tan_project(pl->ra0, pl->dec0, ra, dec, &xi, &eta);
    /* start from the linear terms, then Newton */
    double det = pl->a[1] * pl->b[2] - pl->a[2] * pl->b[1];
    if (fabs(det) < 1e-30) return 0;
    double u = ((xi - pl->a[0]) * pl->b[2] - (eta - pl->b[0]) * pl->a[2]) / det;
    double v = ((eta - pl->b[0]) * pl->a[1] - (xi - pl->a[0]) * pl->b[1]) / det;
    for (int it = 0; it < 20 && pl->nterms > 3; it++) {
        double f[10], fu[10], fv[10];
        basis(pl->nterms, u, v, f); dbasis(pl->nterms, u, v, fu, fv);
        double mx = 0, my = 0, j11 = 0, j12 = 0, j21 = 0, j22 = 0;
        for (int k = 0; k < pl->nterms; k++) {
            mx += pl->a[k] * f[k]; my += pl->b[k] * f[k];
            j11 += pl->a[k] * fu[k]; j12 += pl->a[k] * fv[k]; j21 += pl->b[k] * fu[k]; j22 += pl->b[k] * fv[k];
        }
        double dt = j11 * j22 - j12 * j21;
        if (fabs(dt) < 1e-30) break;
        double ex = xi - mx, ey = eta - my;
        double du = (ex * j22 - ey * j12) / dt, dv = (ey * j11 - ex * j21) / dt;
        u += du; v += dv;
        if (fabs(du) + fabs(dv) < 1e-12) break;
    }
    *x = pl->xc + u * pl->norm;
    *y = pl->yc + v * pl->norm;
    return 1;
}

void plate_to_wcs(const Plate *pl, Wcs *w) {
    double ra, dec, cd[2][2];
    plate_pix2sky(pl, pl->xc, pl->yc, &ra, &dec);
    /* derivatives at the centre, in deg/px; the tangent point moves to the centre */
    double f[10], fu[10], fv[10];
    basis(pl->nterms, 0, 0, f); dbasis(pl->nterms, 0, 0, fu, fv);
    double j11 = 0, j12 = 0, j21 = 0, j22 = 0;
    for (int k = 0; k < pl->nterms; k++) { j11 += pl->a[k] * fu[k]; j12 += pl->a[k] * fv[k]; j21 += pl->b[k] * fu[k]; j22 += pl->b[k] * fv[k]; }
    cd[0][0] = j11 / pl->norm * R2D; cd[0][1] = j12 / pl->norm * R2D;
    cd[1][0] = j21 / pl->norm * R2D; cd[1][1] = j22 / pl->norm * R2D;
    wcs_set(w, ra, dec, pl->xc + 1, pl->yc + 1, cd);
}

double plate_mag(const Plate *pl, double flux) {
    if (pl->nzp <= 0 || flux <= 0) return NAN;
    return pl->zp - 2.5 * log10(flux);
}

static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static double median_mad(double *z, int n, double *mad) {
    qsort(z, (size_t)n, sizeof(double), cmpd);
    double m = n % 2 ? z[n / 2] : 0.5 * (z[n / 2 - 1] + z[n / 2]);
    for (int i = 0; i < n; i++) z[i] = fabs(z[i] - m);
    qsort(z, (size_t)n, sizeof(double), cmpd);
    *mad = 1.4826 * (n % 2 ? z[n / 2] : 0.5 * (z[n / 2 - 1] + z[n / 2]));
    return m;
}

int plate_photometry(Plate *pl, RefStar *r, int n, char band, const Catalog *cat, char *note, size_t notelen) {
    if (note && notelen) note[0] = 0;
    if (n < 0) n = 0;
    char cb = cat->mag_band[0] && cat->mag_band[1] == 0 && cat->mag_band[0] != '?' ? cat->mag_band[0] : 0;
    int derive = 0;
    if (!band || band == cb) band = cb;
    else if (cb == 'G' && cat->has_color && gaia_band_ok(band)) derive = 1;
    else {
        if (note) {
            if (cb == 'G' && !cat->has_color) snprintf(note, notelen, _("el catálogo no trae BP−RP: magnitudes en G, no en %c"), band);
            else snprintf(note, notelen, _("con %s no se puede reducir en %c: magnitudes en %s"), cat->name, band, cb ? cat->mag_band : _("la banda del catálogo"));
        }
        band = cb;
    }
    for (int i = 0; i < n; i++) {
        r[i].pmag = NAN;
        if (r[i].mag >= 90) continue;
        if (!derive) r[i].pmag = r[i].mag;
        else if (r[i].has_color) { double m; if (gaia_to_band(band, r[i].mag, r[i].bprp, &m) == 0) r[i].pmag = m; }
    }
    double *z = malloc((size_t)(n > 0 ? n : 1) * sizeof(double));
    if (!z) return -1;
    int nz = 0, ns = 0;
    for (int i = 0; i < n; i++)
        if (r[i].used && !r[i].saturated && r[i].flux > 0 && isfinite(r[i].pmag) && r[i].has_color &&
            r[i].bprp >= SOLAR_BPRP_MIN && r[i].bprp <= SOLAR_BPRP_MAX) z[ns++] = r[i].pmag + 2.5 * log10(r[i].flux);
    if (ns >= 5) nz = ns;
    else {
        ns = 0;
        for (int i = 0; i < n; i++)
            if (r[i].used && !r[i].saturated && r[i].flux > 0 && isfinite(r[i].pmag)) z[nz++] = r[i].pmag + 2.5 * log10(r[i].flux);
    }
    pl->nzp = nz; pl->nsolar = ns; pl->zp = 0; pl->zp_sig = 0;
    if (band) snprintf(pl->band, sizeof pl->band, "%c", band); else pl->band[0] = 0;
    if (nz) pl->zp = median_mad(z, nz, &pl->zp_sig);
    free(z);
    return nz ? 0 : -1;
}

static void residuals(Plate *pl, RefStar *r, int n) {
    double s1 = 0, s2 = 0; int k = 0;
    for (int i = 0; i < n; i++) {
        double ra, dec;
        plate_pix2sky(pl, r[i].x, r[i].y, &ra, &dec);
        double dra = ra - r[i].ra;
        if (dra > 180) dra -= 360;
        if (dra < -180) dra += 360;
        r[i].dra = dra * cos(r[i].dec * D2R) * 3600;
        r[i].ddec = (dec - r[i].dec) * 3600;
        if (r[i].used) { s1 += r[i].dra * r[i].dra; s2 += r[i].ddec * r[i].ddec; k++; }
    }
    pl->nused = k;
    pl->rms_ra = k ? sqrt(s1 / k) : 0;
    pl->rms_dec = k ? sqrt(s2 / k) : 0;
}

static int fit_once(Plate *pl, const RefStar *r, int n, const double *xi, const double *eta) {
    double A[10][10] = { { 0 } }, bx[10] = { 0 }, by[10] = { 0 }, f[10];
    int nt = pl->nterms;
    for (int i = 0; i < n; i++) {
        if (!r[i].used) continue;
        basis(nt, (r[i].x - pl->xc) / pl->norm, (r[i].y - pl->yc) / pl->norm, f);
        for (int j = 0; j < nt; j++) {
            bx[j] += f[j] * xi[i]; by[j] += f[j] * eta[i];
            for (int k = 0; k < nt; k++) A[j][k] += f[j] * f[k];
        }
    }
    double A2[10][10];
    memcpy(A2, A, sizeof A);
    if (solve_n(nt, A, bx, pl->a) || solve_n(nt, A2, by, pl->b)) return -1;
    return 0;
}

int plate_fit(Plate *pl, RefStar *r, int n, int order, double max_resid) {
    int navail = n;
    /* the order must leave at least two spare stars */
    while (order > 1 && navail < plate_terms(order) + 3) order--;
    if (navail < plate_terms(order) + 1) { pl->valid = 0; return -1; }
    pl->order = order; pl->nterms = plate_terms(order); pl->nref = n;
    double *xi = malloc((size_t)n * 2 * sizeof(double)), *eta;
    if (!xi) return -1;
    eta = xi + n;
    for (int it = 0; it < 4; it++) {
        for (int i = 0; i < n; i++) { r[i].used = 1; tan_project(pl->ra0, pl->dec0, r[i].ra, r[i].dec, &xi[i], &eta[i]); }
        for (;;) {
            if (fit_once(pl, r, n, xi, eta)) { free(xi); pl->valid = 0; return -1; }
            residuals(pl, r, n);
            int worst = -1; double wr = 0;
            for (int i = 0; i < n; i++) if (r[i].used) { double d = hypot(r[i].dra, r[i].ddec); if (d > wr) { wr = d; worst = i; } }
            double lim = max_resid > 0 ? max_resid : 3 * hypot(pl->rms_ra, pl->rms_dec);
            if (worst < 0 || wr <= lim || pl->nused <= pl->nterms + 2) break;
            r[worst].used = 0;
        }
        /* move the tangent point to the centre of the image and fit again */
        double ra, dec;
        plate_pix2sky(pl, pl->xc, pl->yc, &ra, &dec);
        double moved = ang_sep_deg(ra, dec, pl->ra0, pl->dec0);
        pl->ra0 = ra; pl->dec0 = dec;
        if (moved < 1e-7) break;
    }
    free(xi);
    residuals(pl, r, n);
    /* magnitude zero point in the band of the catalogue (plate_photometry can redo it in another band) */
    double *z = malloc((size_t)(n ? n : 1) * sizeof(double));
    int nz = 0;
    for (int i = 0; z && i < n; i++)
        if (r[i].used && !r[i].saturated && r[i].flux > 0 && r[i].mag < 90) z[nz++] = r[i].mag + 2.5 * log10(r[i].flux);
    pl->nzp = nz; pl->nsolar = 0; pl->band[0] = 0;
    if (nz) pl->zp = median_mad(z, nz, &pl->zp_sig);
    free(z);
    Wcs w; plate_to_wcs(pl, &w);
    pl->scale = wcs_scale(&w); pl->rotation = wcs_rotation(&w); pl->flipped = wcs_flipped(&w);
    pl->valid = 1;
    return 0;
}

void solve_defaults(SolveParams *p) {
    memset(p, 0, sizeof *p);
    p->scale_tol = 0.05;
    p->pointing = 5;
    p->order = 2;
    p->max_resid = 0.5;
    p->match_radius = 2.0;
    p->allow_flip = 1;
}

typedef struct { double mag; int i; } MagIdx;
static int cmp_mag(const void *a, const void *b) { double x = ((const MagIdx *)a)->mag, y = ((const MagIdx *)b)->mag; return (x > y) - (x < y); }

/* pairs every catalogue star that falls on the image with the nearest free detection */
static int pair_catalogue(const Plate *pl, const Star *st, int nst, int w, int h, const Catalog *cat, const MagIdx *order,
                          int ncat, double radius, RefStar *out) {
    char *taken = calloc((size_t)(nst ? nst : 1), 1);
    int n = 0;
    if (!taken) return 0;
    for (int q = 0; q < ncat; q++) {
        const CatStar *c = &cat->s[order[q].i];
        double x, y;
        if (!plate_sky2pix(pl, c->ra, c->dec, &x, &y)) continue;
        if (x < -radius || y < -radius || x > w - 1 + radius || y > h - 1 + radius) continue;
        int best = -1; double bd = radius * radius;
        for (int i = 0; i < nst; i++) {
            if (taken[i]) continue;
            double dx = st[i].x - x, dy = st[i].y - y, d = dx * dx + dy * dy;
            if (d < bd) { bd = d; best = i; }
        }
        if (best < 0) continue;
        taken[best] = 1;
        RefStar *r = &out[n++];
        memset(r, 0, sizeof *r);
        r->star = best; r->cat = order[q].i;
        r->x = st[best].x; r->y = st[best].y; r->flux = st[best].flux;
        r->ra = c->ra; r->dec = c->dec; r->mag = c->mag;
        r->bprp = c->bprp; r->has_color = c->has_color; r->pmag = c->mag < 90 ? c->mag : NAN;
        r->saturated = (st[best].flags & STAR_SATURATED) != 0;
        r->used = 1;
    }
    free(taken);
    return n;
}

int plate_solve(const Star *st, int nst, int w, int h, const Catalog *cat, const SolveParams *sp,
                Plate *pl, RefStar **refs, int *nrefs, char *msg, size_t msglen) {
    memset(pl, 0, sizeof *pl);
    *refs = NULL; *nrefs = 0;
    if (sp->scale <= 0) { snprintf(msg, msglen, _("falta la escala aproximada (focal y tamaño del píxel)")); return -1; }
    if (nst < 4) { snprintf(msg, msglen, _("hay pocas estrellas detectadas (%d)"), nst); return -1; }
    double r = 0.5 * hypot(w, h) * sp->scale / 3600 + sp->pointing / 60;
    MagIdx *ord = malloc((size_t)(cat->n ? cat->n : 1) * sizeof(MagIdx));
    double *ax = malloc((size_t)(cat->n ? cat->n : 1) * 2 * sizeof(double));
    double *bx = malloc((size_t)nst * 2 * sizeof(double));
    int *pa = malloc((size_t)(nst + cat->n + 1) * sizeof(int)), *pb = malloc((size_t)(nst + cat->n + 1) * sizeof(int));
    RefStar *rs = malloc((size_t)(cat->n ? cat->n : 1) * sizeof(RefStar));
    int ret = -1, nc = 0, nb = 0;
    if (!ord || !ax || !bx || !pa || !pb || !rs) { snprintf(msg, msglen, _("sin memoria")); goto out; }
    for (int i = 0; i < cat->n; i++)
        if (ang_sep_deg(cat->s[i].ra, cat->s[i].dec, sp->ra, sp->dec) <= r) { ord[nc].mag = cat->s[i].mag; ord[nc].i = i; nc++; }
    if (nc < 4) { snprintf(msg, msglen, _("el catálogo tiene %d estrellas en el campo"), nc); goto out; }
    qsort(ord, (size_t)nc, sizeof(MagIdx), cmp_mag);
    /* catalogue in predicted pixels: tangent plane / scale */
    double *ay = ax + nc;
    for (int q = 0; q < nc; q++) {
        double xi, eta;
        tan_project(sp->ra, sp->dec, cat->s[ord[q].i].ra, cat->s[ord[q].i].dec, &xi, &eta);
        ax[q] = xi / AS2R / sp->scale; ay[q] = eta / AS2R / sp->scale;
    }
    /* detections: brightest first, without those cut by the border */
    int *bi = malloc((size_t)nst * sizeof(int));
    if (!bi) { snprintf(msg, msglen, _("sin memoria")); goto out; }
    double *by = bx + nst;
    for (int i = 0; i < nst; i++) if (!(st[i].flags & STAR_EDGE)) { bx[nb] = st[i].x; by[nb] = st[i].y; bi[nb] = i; nb++; }
    MatchParams mp; match_defaults(&mp);
    mp.nbright = 45;
    mp.scale_min = 1 / (1 + sp->scale_tol * 2); mp.scale_max = 1 + sp->scale_tol * 2;
    mp.allow_flip = sp->allow_flip;
    mp.min_side = fmin(w, h) * 0.08;
    mp.tol = fmax(3, sp->match_radius * 2);
    Affine T;
    int nm = match_points(ax, ay, nc, bx, by, nb, &mp, &T, pa, pb);
    if (nm < 4) {
        /* the field may be much larger than the image: try with more catalogue stars */
        mp.nbright = 70;
        nm = match_points(ax, ay, nc, bx, by, nb, &mp, &T, pa, pb);
    }
    free(bi);
    if (nm < 4) { snprintf(msg, msglen, _("no se pudo identificar el campo: revisar el centro, la escala y el catálogo")); goto out; }
    /* first linear plate from the match: pixel -> predicted pixels -> tangent plane */
    Affine inv;
    if (affine_invert(&T, &inv)) { snprintf(msg, msglen, _("transformación degenerada")); goto out; }
    pl->ra0 = sp->ra; pl->dec0 = sp->dec;
    pl->xc = (w - 1) / 2.0; pl->yc = (h - 1) / 2.0; pl->norm = 0.5 * (w > h ? w : h);
    pl->order = 1; pl->nterms = 3;
    double k = sp->scale * AS2R;
    pl->a[0] = k * (inv.a + inv.b * pl->xc + inv.c * pl->yc); pl->a[1] = k * inv.b * pl->norm; pl->a[2] = k * inv.c * pl->norm;
    pl->b[0] = k * (inv.d + inv.e * pl->xc + inv.f * pl->yc); pl->b[1] = k * inv.e * pl->norm; pl->b[2] = k * inv.f * pl->norm;
    pl->valid = 1;
    /* pair the whole catalogue and reduce: first linear with a wide radius, then the requested order */
    int n = 0;
    double rad[3] = { fmax(sp->match_radius * 3, 4), sp->match_radius * 1.5, sp->match_radius };
    for (int pass = 0; pass < 3; pass++) {
        n = pair_catalogue(pl, st, nst, w, h, cat, ord, nc, rad[pass], rs);
        if (plate_fit(pl, rs, n, pass == 0 ? 1 : sp->order, pass == 0 ? 0 : sp->max_resid)) {
            snprintf(msg, msglen, _("la reducción no convergió (%d estrellas de referencia)"), n);
            goto out;
        }
    }
    *refs = rs; rs = NULL; *nrefs = n;
    snprintf(msg, msglen, _("orden %d, %d de %d estrellas de referencia, rms %.2f\" en AR y %.2f\" en Dec"),
             pl->order, pl->nused, pl->nref, pl->rms_ra, pl->rms_dec);
    ret = 0;
out:
    free(ord); free(ax); free(bx); free(pa); free(pb); free(rs);
    return ret;
}

/* ------------------------------------------------------------------ plate <-> WCS with SIP distortion */

/* least squares with up to 16 unknowns; A is n x n, overwritten */
static int solve_big(int n, double A[16][16], double *b, double *x) {
    for (int c = 0; c < n; c++) {
        int piv = c;
        for (int r = c + 1; r < n; r++) if (fabs(A[r][c]) > fabs(A[piv][c])) piv = r;
        if (fabs(A[piv][c]) < 1e-300) return -1;
        if (piv != c) {
            for (int k = 0; k < n; k++) { double t = A[c][k]; A[c][k] = A[piv][k]; A[piv][k] = t; }
            double t = b[c]; b[c] = b[piv]; b[piv] = t;
        }
        for (int r = c + 1; r < n; r++) {
            double f = A[r][c] / A[c][c];
            for (int k = c; k < n; k++) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    for (int r = n - 1; r >= 0; r--) {
        double s = b[r];
        for (int k = r + 1; k < n; k++) s -= A[r][k] * x[k];
        x[r] = s / A[r][r];
    }
    return 0;
}

/* fits z = sum c_pq u^p v^q over the terms minp <= p + q <= order; terms listed in tp[], tq[] */
static int poly_fit(const double *u, const double *v, const double *z, int n, int minp, int order,
                    int *tp, int *tq, double *coef) {
    int nt = 0;
    for (int d = minp; d <= order; d++) for (int p = d; p >= 0; p--) { tp[nt] = p; tq[nt] = d - p; nt++; }
    double A[16][16] = { { 0 } }, b[16] = { 0 };
    for (int i = 0; i < n; i++) {
        double f[16];
        for (int k = 0; k < nt; k++) f[k] = pow(u[i], tp[k]) * pow(v[i], tq[k]);
        for (int j = 0; j < nt; j++) { b[j] += f[j] * z[i]; for (int k = 0; k < nt; k++) A[j][k] += f[j] * f[k]; }
    }
    if (solve_big(nt, A, b, coef)) return -1;
    return nt;
}

int plate_to_sip(const Plate *pl, int w, int h, Wcs *out) {
    memset(out, 0, sizeof *out);
    double x0, y0;
    if (!plate_sky2pix(pl, pl->ra0, pl->dec0, &x0, &y0)) return -1;
    enum { G = 21 };
    double u[G * G], v[G * G], xi[G * G], eta[G * G];
    double s = 0.5 * (w > h ? w : h);
    int n = 0;
    for (int j = 0; j < G; j++)
        for (int i = 0; i < G; i++) {
            double x = (w - 1) * i / (G - 1.0), y = (h - 1) * j / (G - 1.0), a, b;
            model(pl, x, y, &a, &b);
            u[n] = (x - x0) / s; v[n] = (y - y0) / s; xi[n] = a * R2D; eta[n] = b * R2D; n++;
        }
    int order = pl->order < 1 ? 1 : pl->order;
    int tp[16], tq[16];
    double cx[16], cy[16];
    int nt = poly_fit(u, v, xi, n, 0, order, tp, tq, cx);
    if (nt < 0 || poly_fit(u, v, eta, n, 0, order, tp, tq, cy) < 0) return -1;
    double cd[2][2] = { { 0 } };
    for (int k = 0; k < nt; k++) {
        double sc = pow(s, tp[k] + tq[k]);
        cx[k] /= sc; cy[k] /= sc;          /* back to raw pixels */
        if (tp[k] == 1 && tq[k] == 0) { cd[0][0] = cx[k]; cd[1][0] = cy[k]; }
        if (tp[k] == 0 && tq[k] == 1) { cd[0][1] = cx[k]; cd[1][1] = cy[k]; }
    }
    wcs_set(out, pl->ra0, pl->dec0, x0 + 1, y0 + 1, cd);
    if (order < 2) return 0;
    out->sip_order = order;
    for (int k = 0; k < nt; k++) {
        if (tp[k] + tq[k] < 2) continue;
        out->A[tp[k]][tq[k]] = out->icd[0][0] * cx[k] + out->icd[0][1] * cy[k];
        out->B[tp[k]][tq[k]] = out->icd[1][0] * cx[k] + out->icd[1][1] * cy[k];
    }
    /* inverse polynomial, one order more, for programs that want AP and BP */
    int io = order + 1 > 4 ? 4 : order + 1;
    double U[G * G], V[G * G], du[G * G], dv[G * G];
    for (int k = 0; k < n; k++) {
        double uu = u[k] * s, vv = v[k] * s, fu = uu, fv = vv, up = 1;
        for (int p = 0; p <= order; p++) {
            double vq = 1;
            for (int q = 0; p + q <= order; q++) { fu += out->A[p][q] * up * vq; fv += out->B[p][q] * up * vq; vq *= vv; }
            up *= uu;
        }
        U[k] = fu / s; V[k] = fv / s; du[k] = (uu - fu); dv[k] = (vv - fv);
    }
    double ca[16], cb[16];
    int ni = poly_fit(U, V, du, n, 1, io, tp, tq, ca);
    if (ni < 0 || poly_fit(U, V, dv, n, 1, io, tp, tq, cb) < 0) return 0;
    out->sip_inv_order = io;
    for (int k = 0; k < ni; k++) {
        double sc = pow(s, tp[k] + tq[k]);
        out->AP[tp[k]][tq[k]] = ca[k] / sc; out->BP[tp[k]][tq[k]] = cb[k] / sc;
    }
    return 0;
}

int plate_from_wcs(const Wcs *wc, int w, int h, Plate *pl) {
    enum { G = 15 };
    RefStar r[G * G];
    int n = 0;
    for (int j = 0; j < G; j++)
        for (int i = 0; i < G; i++) {
            RefStar *q = &r[n++];
            memset(q, 0, sizeof *q);
            q->x = (w - 1) * i / (G - 1.0); q->y = (h - 1) * j / (G - 1.0);
            wcs_pix2sky(wc, q->x, q->y, &q->ra, &q->dec);
            q->mag = 99; q->used = 1;
        }
    memset(pl, 0, sizeof *pl);
    pl->ra0 = wc->crval[0]; pl->dec0 = wc->crval[1];
    pl->xc = (w - 1) / 2.0; pl->yc = (h - 1) / 2.0; pl->norm = 0.5 * (w > h ? w : h);
    int order = wc->sip_order >= 2 ? wc->sip_order : 1;
    if (plate_fit(pl, r, n, order, 0)) return -1;
    pl->nref = pl->nused = 0;
    pl->nzp = 0;
    return 0;
}
