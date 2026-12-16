/* Sculptor Astro Core — triangle matching. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Each triangle of bright points is described by the ratios of its sides (a/c, b/c with a <= b <= c),
 * which do not change with shift, rotation or scale, and by its orientation (which a mirror reverses).
 * Triangles of the two lists with the same shape vote for the correspondence of their vertices;
 * pairs of the most voted correspondences give candidate transforms, and the one that brings the most
 * points of A onto points of B wins. A least-squares affine fit on those pairs finishes the job. */
#include "match.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void affine_identity(Affine *t) { t->a = 0; t->b = 1; t->c = 0; t->d = 0; t->e = 0; t->f = 1; }

void affine_apply(const Affine *t, double x, double y, double *X, double *Y) {
    *X = t->a + t->b * x + t->c * y;
    *Y = t->d + t->e * x + t->f * y;
}

int affine_invert(const Affine *t, Affine *r) {
    double det = t->b * t->f - t->c * t->e;
    if (fabs(det) < 1e-15) return -1;
    r->b = t->f / det; r->c = -t->c / det; r->e = -t->e / det; r->f = t->b / det;
    r->a = -(r->b * t->a + r->c * t->d);
    r->d = -(r->e * t->a + r->f * t->d);
    return 0;
}

double affine_scale(const Affine *t) { return sqrt(fabs(t->b * t->f - t->c * t->e)); }
double affine_rotation(const Affine *t) { return atan2(t->e - t->c, t->b + t->f) * 180 / M_PI; }
int affine_flipped(const Affine *t) { return t->b * t->f - t->c * t->e < 0; }

/* 3x3 normal equations for one coordinate */
static int solve3(double A[3][3], double r[3], double x[3]) {
    double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0])
               + A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (fabs(det) < 1e-12) return -1;
    for (int k = 0; k < 3; k++) {
        double M[3][3];
        memcpy(M, A, sizeof M);
        for (int i = 0; i < 3; i++) M[i][k] = r[i];
        x[k] = (M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
              + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det;
    }
    return 0;
}

int affine_fit(const double *x, const double *y, const double *X, const double *Y, int n, Affine *t) {
    if (n < 3) return -1;
    /* centre the coordinates for a well-conditioned system */
    double mx = 0, my = 0;
    for (int i = 0; i < n; i++) { mx += x[i]; my += y[i]; }
    mx /= n; my /= n;
    double A[3][3] = { { 0 } }, rx[3] = { 0 }, ry[3] = { 0 };
    for (int i = 0; i < n; i++) {
        double v[3] = { 1, x[i] - mx, y[i] - my };
        for (int j = 0; j < 3; j++) {
            rx[j] += v[j] * X[i]; ry[j] += v[j] * Y[i];
            for (int k = 0; k < 3; k++) A[j][k] += v[j] * v[k];
        }
    }
    double px[3], py[3];
    if (solve3(A, rx, px) || solve3(A, ry, py)) return -1;
    t->b = px[1]; t->c = px[2]; t->a = px[0] - px[1] * mx - px[2] * my;
    t->e = py[1]; t->f = py[2]; t->d = py[0] - py[1] * mx - py[2] * my;
    return 0;
}

void match_defaults(MatchParams *p) {
    p->nbright = 40;
    p->scale_min = 0.9; p->scale_max = 1.1;
    p->tol = 3.0;
    p->allow_flip = 1;
    p->min_side = 20;
    p->eps = 0.01;
}

typedef struct { float u, v, c; int i[3]; signed char parity; } Tri;

static int cmp_tri(const void *a, const void *b) {
    float x = ((const Tri *)a)->u, y = ((const Tri *)b)->u;
    return (x > y) - (x < y);
}

static int make_tris(const double *x, const double *y, int n, double min_side, Tri **out) {
    int cap = n * (n - 1) * (n - 2) / 6 + 1, k = 0;
    Tri *t = malloc((size_t)cap * sizeof(Tri));
    if (!t) return -1;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            for (int l = j + 1; l < n; l++) {
                int v[3] = { i, j, l };
                /* side opposite to each vertex */
                double s[3] = { hypot(x[j] - x[l], y[j] - y[l]), hypot(x[i] - x[l], y[i] - y[l]), hypot(x[i] - x[j], y[i] - y[j]) };
                int o[3] = { 0, 1, 2 };
                for (int p = 0; p < 2; p++) for (int q = 0; q < 2 - p; q++) if (s[o[q]] > s[o[q + 1]]) { int z = o[q]; o[q] = o[q + 1]; o[q + 1] = z; }
                double a = s[o[0]], b = s[o[1]], c = s[o[2]];
                if (c < min_side || a < 0.1 * c) continue;
                if (b - a < 0.02 * c || c - b < 0.02 * c) continue;   /* nearly isosceles: vertex labels would be ambiguous */
                Tri *T = &t[k++];
                T->u = (float)(a / c); T->v = (float)(b / c); T->c = (float)c;
                T->i[0] = v[o[0]]; T->i[1] = v[o[1]]; T->i[2] = v[o[2]];
                double cr = (x[T->i[1]] - x[T->i[0]]) * (y[T->i[2]] - y[T->i[0]]) - (y[T->i[1]] - y[T->i[0]]) * (x[T->i[2]] - x[T->i[0]]);
                T->parity = cr > 0 ? 1 : -1;
            }
    qsort(t, (size_t)k, sizeof(Tri), cmp_tri);
    *out = t;
    return k;
}

/* Similarity transform from two pairs; flip mirrors A first (x -> -x). */
static int similarity(double ax1, double ay1, double ax2, double ay2, double bx1, double by1, double bx2, double by2, int flip, Affine *t) {
    if (flip) { ax1 = -ax1; ax2 = -ax2; }
    double dax = ax2 - ax1, day = ay2 - ay1, dbx = bx2 - bx1, dby = by2 - by1;
    double d2 = dax * dax + day * day;
    if (d2 < 1e-9) return -1;
    /* (dbx + i dby) / (dax + i day) = p + i q */
    double p = (dbx * dax + dby * day) / d2, q = (dby * dax - dbx * day) / d2;
    /* B = B1 + [p -q; q p] (A' - A1') with A' = (±x, y) */
    double s = flip ? -1 : 1;
    t->b = p * s; t->c = -q; t->e = q * s; t->f = p;
    t->a = bx1 - (p * ax1 - q * ay1);
    t->d = by1 - (q * ax1 + p * ay1);
    return 0;
}

/* one-to-one nearest neighbours within tol; returns the number of pairs */
static int pair_up(const double *ax, const double *ay, int na, const double *bx, const double *by, int nb,
                   const Affine *t, double tol, int *pa, int *pb, double *rms) {
    int *best = malloc((size_t)na * sizeof(int));
    double *bd = malloc((size_t)na * sizeof(double));
    int *owner = malloc((size_t)nb * sizeof(int));
    if (!best || !bd || !owner) { free(best); free(bd); free(owner); return 0; }
    for (int j = 0; j < nb; j++) owner[j] = -1;
    for (int i = 0; i < na; i++) {
        double X, Y; affine_apply(t, ax[i], ay[i], &X, &Y);
        best[i] = -1; bd[i] = tol * tol;
        for (int j = 0; j < nb; j++) {
            double dx = bx[j] - X, dy = by[j] - Y, d = dx * dx + dy * dy;
            if (d < bd[i]) { bd[i] = d; best[i] = j; }
        }
        int j = best[i];
        if (j < 0) continue;
        if (owner[j] < 0 || bd[owner[j]] > bd[i]) { if (owner[j] >= 0) best[owner[j]] = -1; owner[j] = i; }
        else best[i] = -1;
    }
    int n = 0; double s = 0;
    for (int i = 0; i < na; i++) if (best[i] >= 0 && owner[best[i]] == i) {
        if (pa) { pa[n] = i; pb[n] = best[i]; }
        s += bd[i]; n++;
    }
    if (rms) *rms = n ? sqrt(s / n) : 0;
    free(best); free(bd); free(owner);
    return n;
}

int match_points(const double *ax, const double *ay, int na, const double *bx, const double *by, int nb,
                 const MatchParams *p, Affine *T, int *pa, int *pb) {
    int ka = na < p->nbright ? na : p->nbright, kb = nb < p->nbright ? nb : p->nbright;
    if (ka < 3 || kb < 3) return 0;
    Tri *ta = NULL, *tb = NULL;
    int nta = make_tris(ax, ay, ka, p->min_side, &ta);
    int ntb = make_tris(bx, by, kb, p->min_side * p->scale_min, &tb);
    int *votes = calloc((size_t)2 * ka * kb, sizeof(int));
    int found = 0;
    if (nta <= 0 || ntb <= 0 || !votes) goto done;
    for (int i = 0; i < nta; i++) {
        const Tri *A = &ta[i];
        /* first triangle of B with u >= A.u - eps */
        int lo = 0, hi = ntb;
        while (lo < hi) { int m = (lo + hi) / 2; if (tb[m].u < A->u - p->eps) lo = m + 1; else hi = m; }
        for (int j = lo; j < ntb && tb[j].u <= A->u + p->eps; j++) {
            const Tri *B = &tb[j];
            if (fabsf(B->v - A->v) > p->eps) continue;
            double sc = B->c / A->c;
            if (sc < p->scale_min || sc > p->scale_max) continue;
            int flip = B->parity != A->parity;
            if (flip && !p->allow_flip) continue;
            int *V = votes + (size_t)flip * ka * kb;
            for (int k = 0; k < 3; k++) V[A->i[k] * kb + B->i[k]]++;
        }
    }
    /* candidate correspondences: the most voted, per parity */
    int best_n = 0; Affine best_t; affine_identity(&best_t);
    double best_rms = 1e9;
    for (int flip = 0; flip <= (p->allow_flip ? 1 : 0); flip++) {
        int *V = votes + (size_t)flip * ka * kb;
        int (*cand)[3] = malloc((size_t)ka * sizeof *cand), nc = 0;
        if (!cand) continue;
        for (int a = 0; a < ka; a++) {
            int bj = -1, bv = 1;              /* at least two votes */
            for (int b = 0; b < kb; b++) if (V[a * kb + b] > bv) { bv = V[a * kb + b]; bj = b; }
            if (bj >= 0) { cand[nc][0] = a; cand[nc][1] = bj; cand[nc][2] = bv; nc++; }
        }
        /* most voted first (insertion sort: at most nbright entries) */
        for (int i = 1; i < nc; i++)
            for (int q = i; q > 0 && cand[q][2] > cand[q - 1][2]; q--)
                for (int z = 0; z < 3; z++) { int tmp = cand[q][z]; cand[q][z] = cand[q - 1][z]; cand[q - 1][z] = tmp; }
        int lim = nc < 25 ? nc : 25;
        for (int i = 0; i < lim; i++)
            for (int j = i + 1; j < lim; j++) {
                int a1 = cand[i][0], b1 = cand[i][1], a2 = cand[j][0], b2 = cand[j][1];
                if (a1 == a2 || b1 == b2) continue;
                Affine t;
                if (similarity(ax[a1], ay[a1], ax[a2], ay[a2], bx[b1], by[b1], bx[b2], by[b2], flip, &t)) continue;
                double s = affine_scale(&t);
                if (s < p->scale_min || s > p->scale_max) continue;
                double rms;
                int n = pair_up(ax, ay, na, bx, by, nb, &t, p->tol * 2, NULL, NULL, &rms);
                if (n > best_n || (n == best_n && rms < best_rms)) { best_n = n; best_t = t; best_rms = rms; }
            }
        free(cand);
    }
    if (best_n < 4) goto done;
    /* refine: affine fit on the pairs, then pair again with the final tolerance */
    {
        int m = na < nb ? na : nb;
        int *qa = malloc((size_t)m * sizeof(int)), *qb = malloc((size_t)m * sizeof(int));
        double *x = malloc((size_t)m * 4 * sizeof(double));
        if (!qa || !qb || !x) { free(qa); free(qb); free(x); goto done; }
        Affine t = best_t;
        double tol = p->tol * 2;
        int n = 0;
        for (int it = 0; it < 5; it++) {
            n = pair_up(ax, ay, na, bx, by, nb, &t, tol, qa, qb, NULL);
            if (n < 4) break;
            for (int k = 0; k < n; k++) { x[k] = ax[qa[k]]; x[m + k] = ay[qa[k]]; x[2 * m + k] = bx[qb[k]]; x[3 * m + k] = by[qb[k]]; }
            Affine nt;
            if (affine_fit(x, x + m, x + 2 * m, x + 3 * m, n, &nt)) break;
            t = nt;
            tol = p->tol;
        }
        n = pair_up(ax, ay, na, bx, by, nb, &t, p->tol, qa, qb, NULL);
        if (n >= 4) {
            *T = t;
            if (pa) { memcpy(pa, qa, (size_t)n * sizeof(int)); memcpy(pb, qb, (size_t)n * sizeof(int)); }
            found = n;
        }
        free(qa); free(qb); free(x);
    }
done:
    free(ta); free(tb); free(votes);
    return found;
}
