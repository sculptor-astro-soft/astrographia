/* Astrometria — one image of the series. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#define _GNU_SOURCE
#include "frame.h"
#include "../core/stats.h"
#include "../core/gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "../core/sas_compat.h"

static char *dupstr(const char *s) { size_t l = strlen(s) + 1; char *d = malloc(l); if (d) memcpy(d, s, l); return d; }

static void measure(Frame *f) {
    ImStats st;
    if (image_stats(&f->im, &st) == 0) {
        f->min = st.min; f->max = st.max; f->bg = st.bg; f->sigma = st.sigma;
        f->p005 = stats_percentile(&st, 0.5); f->p9995 = stats_percentile(&st, 99.95);
        f->p01 = stats_percentile(&st, 1); f->p999 = stats_percentile(&st, 99.9);
        imstats_free(&st);
    }
    if (!(f->sigma > 0)) f->sigma = 1;
}

void frame_retime(Frame *f, int start_is_mid, double offset_s) {
    f->have_time = exposure_times(&f->im.hdr, start_is_mid, &f->et);
    if (f->have_time) { f->et.jd_start += offset_s / 86400.0; f->et.jd_mid += offset_s / 86400.0; }
}

Frame *frame_open(const char *path, int start_is_mid, char *err, size_t errlen, char *warn, size_t warnlen) {
    Frame *f = calloc(1, sizeof *f);
    if (!f) { snprintf(err, errlen, _("sin memoria")); return NULL; }
    if (fits_read(path, &f->im, err, errlen, warn, warnlen)) { free(f); return NULL; }
    f->path = dupstr(path);
    const char *b = sas_last_sep(path);
    f->name = dupstr(b ? b + 1 : path);
    f->w = f->im.w; f->h = f->im.h;
    measure(f);
    frame_retime(f, start_is_mid, 0);
    if (!hdr_get_str(&f->im.hdr, "FILTER", f->filter, sizeof f->filter)) f->filter[0] = 0;
    if (!hdr_get_str(&f->im.hdr, "OBJECT", f->object, sizeof f->object)) f->object[0] = 0;
    wcs_from_header(&f->im.hdr, &f->wcs);
    f->cal = frame_calibration(&f->im.hdr);
    return f;
}

static int ci_has(const char *s, const char *w) {
    size_t n = strlen(w);
    for (; *s; s++) if (!strncasecmp(s, w, n)) return 1;
    return 0;
}

int frame_calibration(const Header *h) {
    int cal = 0;
    char v[80];
    if (hdr_get_str(h, "CALSTAT", v, sizeof v)) {            /* MaxIm DL: letters B, D, F */
        cal |= CAL_KNOWN;
        if (strchr(v, 'B')) cal |= CAL_BIAS;
        if (strchr(v, 'D')) cal |= CAL_DARK;
        if (strchr(v, 'F')) cal |= CAL_FLAT;
    }
    static const struct { const char *key; int bit; } K[] = {
        { "ZEROCOR", CAL_BIAS }, { "BIASCOR", CAL_BIAS }, { "BIASCORR", CAL_BIAS }, { "BIASSUB", CAL_BIAS }, { "BIAS_SUB", CAL_BIAS },
        { "DARKCOR", CAL_DARK }, { "DARKCORR", CAL_DARK }, { "DARKSUB", CAL_DARK }, { "DARK_SUB", CAL_DARK },
        { "FLATCOR", CAL_FLAT }, { "FLATCORR", CAL_FLAT }, { "FLATFLD", CAL_FLAT }, { "FLAT_COR", CAL_FLAT },
        { "OVERSCAN", CAL_BIAS }, { "OVERSCN", CAL_BIAS },            /* the overscan takes the place of the bias */
        { NULL, 0 } };
    for (int i = 0; K[i].key; i++) {
        int k = hdr_find(h, K[i].key);
        if (k < 0) continue;
        cal |= CAL_KNOWN;
        /* a logical F says it was not done; anything else (T, a file name, a date) that it was */
        if (hdr_get_str(h, K[i].key, v, sizeof v)) { if (strcmp(v, "F") && strcasecmp(v, "no") && strcasecmp(v, "false")) cal |= K[i].bit; }
        else if (!strstr(h->card[k] + 10, " F") || strstr(h->card[k] + 10, "T")) cal |= K[i].bit;
    }
    /* free text: PixInsight (ImageCalibration), Siril, Photometria, AstroImageJ... */
    for (int i = 0; i < h->n; i++) {
        const char *c = h->card[i];
        if (strncmp(c, "HISTORY", 7) && strncmp(c, "COMMENT", 7)) continue;
        const char *t = c + 8;
        int about = ci_has(t, "calibrat") || ci_has(t, "subtract") || ci_has(t, "master") || ci_has(t, "divid") || ci_has(t, "correct");
        if (!about) continue;
        if (ci_has(t, "bias") || ci_has(t, "offset") || ci_has(t, "zero") || ci_has(t, "overscan")) cal |= CAL_BIAS | CAL_KNOWN;
        if (ci_has(t, "dark")) cal |= CAL_DARK | CAL_KNOWN;
        if (ci_has(t, "flat")) cal |= CAL_FLAT | CAL_KNOWN;
    }
    return cal;
}

int frame_uncalibrated(int cal) { return !(cal & (CAL_DARK | CAL_BIAS)) || !(cal & CAL_FLAT); }

void frame_cal_text(int cal, char *out, size_t len) {
    if (!(cal & (CAL_BIAS | CAL_DARK | CAL_FLAT))) { snprintf(out, len, _("sin calibrar")); return; }
    char d[48] = "";
    if (cal & CAL_BIAS) strcat(d, "bias");
    if (cal & CAL_DARK) strcat(d, d[0] ? ", dark" : "dark");
    if (cal & CAL_FLAT) strcat(d, d[0] ? ", flat" : "flat");
    if (!frame_uncalibrated(cal)) snprintf(out, len, _("calibrada (%s)"), d);
    else if (!(cal & CAL_FLAT)) snprintf(out, len, _("sin flat (%s)"), d);
    else snprintf(out, len, _("sin dark ni bias (%s)"), d);
}

void frame_free(Frame *f) {
    if (!f) return;
    free(f->refs);
    image_free(&f->im);
    free(f->stars);
    bgmesh_free(&f->mesh);
    free(f->path); free(f->name);
    free(f);
}

size_t frame_bytes(const Frame *f) { return f->im.data ? (size_t)f->w * f->h * sizeof(float) : 0; }

void frame_evict(Frame *f) { free(f->im.data); f->im.data = NULL; }

int frame_reload(Frame *f, char *err, size_t errlen) {
    if (f->im.data) return 0;
    Image im;
    char warn[256];
    if (fits_read(f->path, &im, err, errlen, warn, sizeof warn)) return -1;
    if (im.w != f->w || im.h != f->h) { image_free(&im); snprintf(err, errlen, _("%s cambió en el disco"), f->name); return -1; }
    f->im.data = im.data; im.data = NULL;   /* keep our header (it may have been edited) */
    image_free(&im);
    return 0;
}

int frame_detect(Frame *f, const DetectParams *base) {
    DetectParams p = *base;
    detect_params_from_header(&p, &f->im);
    if (base->satlevel > 0) p.satlevel = base->satlevel;   /* the configured saturation wins over the data type */
    free(f->stars); f->stars = NULL; f->nstars = 0;
    bgmesh_free(&f->mesh);
    if (detect_stars(&f->im, &p, &f->mesh, &f->stars, &f->nstars)) return -1;
    f->fwhm = stars_median_fwhm(f->stars, f->nstars);
    f->detected = 1;
    return 0;
}

int frame_write_csv(const Frame *f, const char *path) {
    FILE *o = strcmp(path, "-") ? fopen(path, "w") : stdout;
    if (!o) return -1;
    int wcs = f->wcs.valid;
    fprintf(o, "# Astrometria: %s, %d estrellas; x e y en convención FITS (centro del primer píxel = 1,1)\n", f->name, f->nstars);
    fprintf(o, "n,x,y,ex,ey,%sflujo,fwhm,fwhm_x,fwhm_y,pico,fondo,ruido_fondo,snr,radio_ap,marcas\n", wcs ? "ar_deg,dec_deg," : "");
    for (int i = 0; i < f->nstars; i++) {
        const Star *s = &f->stars[i];
        char fl[8] = ""; int k = 0;
        if (s->flags & STAR_SATURATED) fl[k++] = 'S';
        if (s->flags & STAR_EDGE) fl[k++] = 'B';
        if (s->flags & STAR_ELONGATED) fl[k++] = 'E';
        if (s->flags & STAR_NOFIT) fl[k++] = 'G';
        fl[k] = 0;
        fprintf(o, "%d,%.3f,%.3f,%.4f,%.4f,", i + 1, s->x + 1, s->y + 1, s->ex, s->ey);
        if (wcs) { double ra, dec; wcs_pix2sky(&f->wcs, s->x, s->y, &ra, &dec); fprintf(o, "%.7f,%.7f,", ra, dec); }
        fprintf(o, "%.2f,%.3f,%.3f,%.3f,%.2f,%.2f,%.3f,%.1f,%.2f,%s\n", s->flux, s->fwhm, s->fwhm_x, s->fwhm_y, s->peak, s->bg, s->bgsig, s->snr, s->rap, fl);
    }
    return o == stdout ? fflush(o) : fclose(o);
}

int parse_sexa(const char *s, double *v) {
    while (*s == ' ') s++;
    int neg = *s == '-';
    double p[3] = { 0, 0, 0 };
    int n = 0;
    const char *q = s;
    if (*q == '+' || *q == '-') q++;
    while (n < 3 && *q) {
        char *e;
        p[n] = strtod(q, &e);
        if (e == q) break;
        n++;
        q = e;
        while (*q == ' ' || *q == ':' || *q == 'h' || *q == 'd' || *q == 'm' || *q == '\'' || *q == 's') q++;
    }
    if (!n) return 0;
    *v = p[0] + p[1] / 60 + p[2] / 3600;
    if (neg) *v = -*v;
    return 1;
}

int frame_guess_center(const Frame *f, double *ra, double *dec) {
    if (f->solved) { plate_pix2sky(&f->plate, (f->w - 1) / 2.0, (f->h - 1) / 2.0, ra, dec); return 1; }
    if (f->wcs.valid) { wcs_pix2sky(&f->wcs, (f->w - 1) / 2.0, (f->h - 1) / 2.0, ra, dec); return 1; }
    char a[72], d[72];
    const Header *h = &f->im.hdr;
    if (hdr_get_str(h, "OBJCTRA", a, sizeof a) && hdr_get_str(h, "OBJCTDEC", d, sizeof d) &&
        parse_sexa(a, ra) && parse_sexa(d, dec)) { *ra *= 15; return 1; }
    /* RA/DEC: degrees if numeric, hours if sexagesimal text */
    double r, de;
    if (hdr_get_double(h, "RA", &r) && hdr_get_double(h, "DEC", &de)) { *ra = r; *dec = de; return 1; }
    if (hdr_get_str(h, "RA", a, sizeof a) && hdr_get_str(h, "DEC", d, sizeof d) && parse_sexa(a, ra) && parse_sexa(d, dec)) {
        *ra *= 15; return 1;
    }
    if (hdr_get_double(h, "CRVAL1", &r) && hdr_get_double(h, "CRVAL2", &de)) { *ra = r; *dec = de; return 1; }
    return 0;
}

int frame_pix2sky(const Frame *f, double x, double y, double *ra, double *dec) {
    if (f->solved) { plate_pix2sky(&f->plate, x, y, ra, dec); return 1; }
    if (f->wcs.valid) { wcs_pix2sky(&f->wcs, x, y, ra, dec); return 1; }
    return 0;
}

int frame_fix_header(Frame *f, const HfList *l, const char *software, int start_is_mid, double offset_s, char *err, size_t errlen) {
    const char *keys[128];
    if (hf_keys(l->it, l->n, keys, 128) == 0) return 0;
    if (access(f->path, W_OK)) { snprintf(err, errlen, _("el archivo es de solo lectura: no se toca")); return -1; }
    Header add; hdr_init(&add);
    for (int i = 0; i < l->n; i++) {
        const HfItem *it = &l->it[i];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char card[81];
        hf_card(it, software, card);
        hdr_append_raw(&add, card);
    }
    for (int i = 0; i < l->n; i++) {
        const HfItem *it = &l->it[i];
        if (it->kind == HF_NOTE || !it->on || !it->key[0]) continue;
        char h[200];
        hf_history(it, software, h, sizeof h);
        hf_add_history(&add, h);
    }
    int rc = fits_update_header(f->path, f->im.hdu, keys, &add, err, errlen);
    hdr_free(&add);
    if (rc) return rc;
    hf_apply(&f->im.hdr, l->it, l->n, software);
    frame_retime(f, start_is_mid, offset_s);
    if (!hdr_get_str(&f->im.hdr, "FILTER", f->filter, sizeof f->filter)) f->filter[0] = 0;
    if (!hdr_get_str(&f->im.hdr, "OBJECT", f->object, sizeof f->object)) f->object[0] = 0;
    return 0;
}
