/* Astrographia — catalogue and plate reduction of a series. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "reduce.h"
#include "i18n.h"

#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void catcache_init(CatCache *cc) { memset(cc, 0, sizeof *cc); cat_init(&cc->cat); }
void catcache_free(CatCache *cc) { cat_free(&cc->cat); catcache_init(cc); }

void config_detect_params(const Config *c, DetectParams *dp) {
    *dp = c->dp;
    dp->aperture = c->aperture;
    if (c->saturation > 0) dp->satlevel = c->saturation;
}

/* the scale: from the instrument of Preferences or the header; else from the WCS the image brings */
static double frame_scale_any(const Config *c, const Frame *f) {
    double s = config_scale(c, &f->im.hdr);
    if (s <= 0 && f->wcs.valid) s = wcs_scale(&f->wcs);
    return s;
}

int reduce_catalog(CatCache *cc, const Config *c, const Frame *f, double ra, double dec, char *err, size_t errlen) {
    double scale = frame_scale_any(c, f);
    if (scale <= 0) { snprintf(err, errlen, _("falta la focal o el tamaño del píxel (Preferencias → Instrumento)")); return -1; }
    double r = 0.5 * hypot(f->w, f->h) * scale / 3600 + (c->pointing > 0 ? c->pointing : 5) / 60.0;
    /* reuse what is loaded if it covers this field with the same settings */
    if (cc->loaded && cc->kind == c->cat_kind && cc->mb == c->mag_bright && cc->mf == c->mag_faint &&
        ang_sep_deg(ra, dec, cc->ra, cc->dec) + r <= cc->radius) return 0;
    cat_free(&cc->cat);
    cc->loaded = 0;
    double R = r * 1.3;      /* some margin, so the next images of the series use the same */
    int n;
    if (c->cat_kind == CAT_UAST) {
        n = cat_load_uast(&cc->cat, c->uast_dir, ra, dec, R, c->mag_bright, c->mag_faint);
        if (n < 0) { snprintf(err, errlen, _("no hay paquetes de estrellas en %s"), c->uast_dir); return -1; }
    } else if (c->cat_kind == CAT_CSV) {
        n = cat_load_table(&cc->cat, c->csv_path, ra, dec, R, c->mag_bright, c->mag_faint);
        if (n < 0) { snprintf(err, errlen, _("no se pudo leer %s"), c->csv_path); return -1; }
    } else {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s/astrographia/vizier", g_get_user_cache_dir());
        n = cat_fetch_gaia(&cc->cat, c->vizier, dir, ra, dec, R, c->mag_bright, c->mag_faint, c->timeout, err, errlen);
        if (n < 0) return -1;
    }
    if (n < 5) { snprintf(err, errlen, _("el catálogo tiene solo %d estrellas en el campo"), n); return -1; }
    cc->loaded = 1; cc->ra = ra; cc->dec = dec; cc->radius = R;
    cc->kind = c->cat_kind; cc->mb = c->mag_bright; cc->mf = c->mag_faint;
    return 0;
}

int reduce_frame(Frame *f, const Config *c, CatCache *cc, const double *hint, char *msg, size_t len) {
    double ra, dec;
    int have = 0;
    /* a previous reduction of this image is the best guess; else the header; else a solved neighbour */
    if (f->solved) { plate_pix2sky(&f->plate, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec); have = 1; }
    if (!have) have = frame_guess_center(f, &ra, &dec);
    if (!have && hint) { ra = hint[0]; dec = hint[1]; have = 1; }
    if (!have) { snprintf(msg, len, _("la cabecera no trae el centro (OBJCTRA/OBJCTDEC): indicarlo a mano")); return -1; }
    if (!f->detected) {
        DetectParams dp; config_detect_params(c, &dp);
        if (frame_detect(f, &dp)) { snprintf(msg, len, _("sin memoria para detectar")); return -1; }
    }
    char err[300];
    if (reduce_catalog(cc, c, f, ra, dec, err, sizeof err)) { snprintf(msg, len, "%s", err); return -1; }
    if (f->have_time) cat_propagate(&cc->cat, f->et.jd_mid);
    SolveParams sp; config_solve_params(c, &sp);
    sp.ra = ra; sp.dec = dec; sp.scale = frame_scale_any(c, f);
    Plate pl; RefStar *refs; int nr;
    if (plate_solve(f->stars, f->nstars, f->w, f->h, &cc->cat, &sp, &pl, &refs, &nr, msg, len)) {
        /* the guess may be off by more than the pointing error: a solved neighbour may help */
        if (hint && (fabs(hint[0] - ra) > 1e-6 || fabs(hint[1] - dec) > 1e-6)) {
            sp.ra = hint[0]; sp.dec = hint[1];
            if (plate_solve(f->stars, f->nstars, f->w, f->h, &cc->cat, &sp, &pl, &refs, &nr, msg, len)) return -1;
        } else return -1;
    }
    /* the zero point in the band of the filter of this image */
    plate_photometry(&pl, refs, nr, config_photo_band(c, f->filter), &cc->cat, f->phot_note, sizeof f->phot_note);
    free(f->refs);
    f->plate = pl; f->refs = refs; f->nrefs = nr; f->solved = 1;
    snprintf(f->solve_msg, sizeof f->solve_msg, "%s", msg);
    return 0;
}

int align_frame(Frame *f, const Frame *ref, char *msg, size_t len) {
    if (f == ref) { affine_identity(&f->to_ref); affine_identity(&f->from_ref); f->aligned = 1; return 0; }
    int n = f->nstars < ref->nstars ? f->nstars : ref->nstars;
    if (n < 4) { snprintf(msg, len, _("%s: pocas estrellas para alinear"), f->name); return -1; }
    double *a = malloc((size_t)f->nstars * 2 * sizeof(double)), *b = malloc((size_t)ref->nstars * 2 * sizeof(double));
    int *pa = malloc((size_t)n * sizeof(int)), *pb = malloc((size_t)n * sizeof(int));
    int na = 0, nb = 0, ret = -1;
    if (!a || !b || !pa || !pb) goto out;
    for (int i = 0; i < f->nstars; i++) if (!(f->stars[i].flags & STAR_EDGE)) { a[na] = f->stars[i].x; a[f->nstars + na] = f->stars[i].y; na++; }
    for (int i = 0; i < ref->nstars; i++) if (!(ref->stars[i].flags & STAR_EDGE)) { b[nb] = ref->stars[i].x; b[ref->nstars + nb] = ref->stars[i].y; nb++; }
    MatchParams mp; match_defaults(&mp);
    mp.scale_min = 0.97; mp.scale_max = 1.03;
    mp.allow_flip = 0;
    mp.min_side = fmin(f->w, f->h) * 0.08;
    mp.tol = fmax(2, f->fwhm * 0.5);
    Affine T;
    int m = match_points(a, a + f->nstars, na, b, b + ref->nstars, nb, &mp, &T, pa, pb);
    if (m < 4) {
        snprintf(msg, len, _("%s: no se pudo alinear con %s"), f->name, ref->name);
        goto out;
    }
    f->to_ref = T;
    affine_invert(&T, &f->from_ref);
    f->aligned = 1;
    snprintf(msg, len, _("%s: %d estrellas en común"), f->name, m);
    ret = 0;
out:
    free(a); free(b); free(pa); free(pb);
    return ret;
}

int align_frame_by_plate(Frame *f, const Frame *ref) {
    if (!f->solved || !ref->solved) return -1;
    if (f == ref) { affine_identity(&f->to_ref); affine_identity(&f->from_ref); f->aligned = 1; return 0; }
    enum { G = 7 };
    double x[G * G], y[G * G], X[G * G], Y[G * G];
    int n = 0;
    for (int j = 0; j < G; j++)
        for (int i = 0; i < G; i++) {
            double rx = (ref->w - 1) * i / (G - 1.0), ry = (ref->h - 1) * j / (G - 1.0), ra, dec, fx, fy;
            plate_pix2sky(&ref->plate, rx, ry, &ra, &dec);
            if (!plate_sky2pix(&f->plate, ra, dec, &fx, &fy)) continue;
            x[n] = rx; y[n] = ry; X[n] = fx; Y[n] = fy; n++;
        }
    Affine from;
    if (n < 3 || affine_fit(x, y, X, Y, n, &from)) return -1;
    f->from_ref = from;
    if (affine_invert(&from, &f->to_ref)) return -1;
    f->aligned = 1;
    return 0;
}
