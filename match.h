/* Astrographia — matching two star lists by similar triangles, and affine transforms.
 * Used to identify catalogue stars in an image and to align the images of a series (shared with Photometria).
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_MATCH_H
#define AG_MATCH_H

/* X = a + b x + c y,  Y = d + e x + f y */
typedef struct { double a, b, c, d, e, f; } Affine;

void   affine_identity(Affine *t);
void   affine_apply(const Affine *t, double x, double y, double *X, double *Y);
int    affine_invert(const Affine *t, Affine *inv);
int    affine_fit(const double *x, const double *y, const double *X, const double *Y, int n, Affine *t);
double affine_scale(const Affine *t);       /* mean linear scale */
double affine_rotation(const Affine *t);    /* deg */
int    affine_flipped(const Affine *t);

typedef struct {
    int    nbright;      /* brightest points of each list used for triangles (default 40) */
    double scale_min, scale_max;   /* accepted scale of B relative to A */
    double tol;          /* final match radius, in units of B (pixels) */
    int    allow_flip;   /* also try the mirror image */
    double min_side;     /* ignore triangles with a longest side shorter than this (units of A) */
    double eps;          /* tolerance of the triangle shape (default 0.01) */
} MatchParams;

void match_defaults(MatchParams *p);

/* Finds T with B ≈ T(A). The lists should be ordered brightest first.
 * Returns the number of matched pairs (>= 4) and their indices in pa[] and pb[] (room for min(na, nb)),
 * or 0 when no consistent match was found. */
int match_points(const double *ax, const double *ay, int na, const double *bx, const double *by, int nb,
                 const MatchParams *p, Affine *T, int *pa, int *pb);

#endif
