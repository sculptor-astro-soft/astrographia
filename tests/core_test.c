/* Sculptor Astro Core — tests of the core with synthetic images of known content.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 * Run with: make check */
#include "../fits.h"
#include "../stats.h"
#include "../detect.h"
#include "../wcs.h"
#include "../timeconv.h"
#include "../catalog.h"
#include "../match.h"
#include "../plate.h"
#include "../photband.h"
#include "../track.h"
#include "../hdrfix.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(cond, ...) do { if (cond) printf("  ok    "); else { printf("  FALLA "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- reproducible random numbers ---- */
static uint64_t rs = 88172645463325252ULL;
static double urand(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (rs >> 11) * (1.0 / 9007199254740992.0); }
static double grand(void) { double u = urand(), v = urand(); return sqrt(-2 * log(u + 1e-300)) * cos(2 * M_PI * v); }

/* fraction of a Gaussian of sigma s, centred at c, that falls on the pixel [p-0.5, p+0.5] */
static double pixint(double p, double c, double s) {
    return 0.5 * (erf((p + 0.5 - c) / (s * M_SQRT2)) - erf((p - 0.5 - c) / (s * M_SQRT2)));
}

typedef struct { double x, y, flux; } True;

#define W 900
#define H 700
#define NSTAR 80
#define SIGMA 1.45
#define SKY 1000.0
#define RN 8.0
#define GAIN 1.0

static void make_field(Image *im, True *t, int *nt) {
    image_alloc(im, W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) im->data[y * W + x] = (float)(SKY + 0.05 * x + 0.03 * y);   /* sky with a gradient */
    int n = 0;
    while (n < NSTAR) {
        double x = 20 + urand() * (W - 40), y = 20 + urand() * (H - 40);
        int close = 0;
        for (int k = 0; k < n; k++) if (hypot(t[k].x - x, t[k].y - y) < 25) close = 1;
        if (close) continue;
        double f = n == 0 ? 2.0e6 : 1500 * pow(100.0, urand());   /* one saturated star, then 1 500 to 150 000 ADU */
        t[n].x = x; t[n].y = y; t[n].flux = f;
        for (int yy = (int)y - 12; yy <= (int)y + 12; yy++)
            for (int xx = (int)x - 12; xx <= (int)x + 12; xx++)
                im->data[yy * W + xx] += (float)(f * pixint(xx, x, SIGMA) * pixint(yy, y, SIGMA));
        n++;
    }
    for (int i = 0; i < W * H; i++) {
        double v = im->data[i];
        v += grand() * sqrt(v / GAIN + RN * RN);       /* Poisson (Gaussian approximation) + read noise */
        if (v > 65535) v = 65535;
        im->data[i] = (float)floor(v + 0.5);
    }
    /* hot pixels and a two-pixel cosmic ray, far from the stars */
    int hot = 0;
    while (hot < 6) {
        int x = 10 + (int)(urand() * (W - 20)), y = 10 + (int)(urand() * (H - 20)), close = 0;
        for (int k = 0; k < n; k++) if (hypot(t[k].x - x, t[k].y - y) < 15) close = 1;
        if (close) continue;
        im->data[y * W + x] = 30000;
        if (hot == 5) im->data[y * W + x + 1] = 18000;
        hot++;
    }
    *nt = n;
}

/* writes a 16-bit unsigned FITS (BZERO 32768) by hand, to test the integer reader */
static int write_u16(const char *path, const Image *im) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    char card[81]; int nc = 0;
    const char *cards[] = { "SIMPLE  =                    T", "BITPIX  =                   16", "NAXIS   =                    2", NULL };
    for (int i = 0; cards[i]; i++) { snprintf(card, sizeof card, "%-80s", cards[i]); fwrite(card, 1, 80, f); nc++; }
    snprintf(card, sizeof card, "NAXIS1  = %20d%-50s", im->w, ""); fwrite(card, 1, 80, f); nc++;
    snprintf(card, sizeof card, "NAXIS2  = %20d%-50s", im->h, ""); fwrite(card, 1, 80, f); nc++;
    const char *more[] = { "BZERO   =                32768", "BSCALE  =                    1",
                           "DATE-OBS= '2026-12-01T01:12:00.0'", "EXPTIME =                 60.0", "EGAIN   =                  1.0",
                           "FILTER  = 'V       '", "OBJECT  = 'Prueba sintetica'", "END", NULL };
    for (int i = 0; more[i]; i++) { snprintf(card, sizeof card, "%-80s", more[i]); fwrite(card, 1, 80, f); nc++; }
    while (nc % 36) { snprintf(card, sizeof card, "%-80s", ""); fwrite(card, 1, 80, f); nc++; }
    size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n; i++) {
        int v = (int)im->data[i] - 32768;
        int16_t s = (int16_t)v;
        unsigned char b[2] = { (unsigned char)((uint16_t)s >> 8), (unsigned char)((uint16_t)s & 0xff) };
        fwrite(b, 1, 2, f);
    }
    size_t rem = (n * 2) % 2880;
    for (size_t i = 0; rem && i < 2880 - rem; i++) fputc(0, f);
    return fclose(f);
}

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

/* ---- header sanitization */
static void mkhdr(Header *h, const char *const *lines) {
    hdr_init(h);
    for (int i = 0; lines[i]; i++) {
        char c[81];
        memset(c, ' ', 80); c[80] = 0;
        memcpy(c, lines[i], strlen(lines[i]) > 80 ? 80 : strlen(lines[i]));
        hdr_append_raw(h, c);
    }
}
static const HfItem *hf_get(const HfList *l, int kind, const char *key) {
    for (int i = 0; i < l->n; i++) if (l->it[i].kind == kind && !strcmp(l->it[i].key, key)) return &l->it[i];
    return NULL;
}
static int hf_count(const HfList *l, int kind) { int n = 0; for (int i = 0; i < l->n; i++) n += l->it[i].kind == kind; return n; }

int main(void) {
    char err[256], warn[256];

    printf("Estadística\n");
    {
        int bad = 0;
        for (int t = 0; t < 200; t++) {
            int n = 1 + (int)(urand() * 300);
            float *a = malloc(n * sizeof(float)), *b = malloc(n * sizeof(float));
            for (int i = 0; i < n; i++) a[i] = b[i] = (float)floor(urand() * 50);   /* many repeated values */
            qsort(b, n, sizeof(float), cmpf);
            double want = n % 2 ? b[n / 2] : 0.5 * (b[n / 2 - 1] + b[n / 2]);
            if (stats_median(a, n) != want) bad++;
            free(a); free(b);
        }
        CHECK(bad == 0, "mediana igual a la de qsort en 200 casos (%d diferencias)", bad);
    }

    printf("Fechas\n");
    {
        double jd;
        CHECK(parse_fits_date("2000-01-01T12:00:00", NULL, &jd) && fabs(jd - 2451545.0) < 1e-9, "J2000.0 = JD 2451545.0");
        CHECK(parse_fits_date("1987-04-10", "19:21:00", &jd) && fabs(jd - 2446896.30625) < 1e-8, "1987-04-10 19:21 = JD 2446896.30625 (Meeus 12.a)");
        CHECK(parse_fits_date("10/04/87", "19:21:00", &jd) && fabs(jd - 2446896.30625) < 1e-8, "formato viejo DD/MM/AA");
        char s[40]; fmt_iso(2451545.0 + 59.96 / 86400.0, s, sizeof s, 1);
        CHECK(!strcmp(s, "2000-01-01 12:01:00.0"), "redondeo de segundos: %s", s);
    }

    printf("Coordenadas (TAN)\n");
    {
        Wcs w; double cd[2][2] = { { -1.2e-3 * cos(0.3), 1.2e-3 * sin(0.3) }, { 1.2e-3 * sin(0.3), 1.2e-3 * cos(0.3) } };
        wcs_set(&w, 83.82, -5.39, 450.5, 350.5, cd);
        double maxe = 0;
        for (int i = 0; i < 100; i++) {
            double x = urand() * 900, y = urand() * 700, ra, dec, x2, y2;
            wcs_pix2sky(&w, x, y, &ra, &dec);
            wcs_sky2pix(&w, ra, dec, &x2, &y2);
            maxe = fmax(maxe, hypot(x2 - x, y2 - y));
        }
        CHECK(maxe < 1e-7, "píxel → cielo → píxel (error máximo %.1e px)", maxe);
        CHECK(fabs(wcs_scale(&w) - 4.32) < 1e-9, "escala %.4f\"/px", wcs_scale(&w));
        Header h; hdr_init(&h); wcs_to_header(&w, &h);
        Wcs w2; int ok = wcs_from_header(&h, &w2);
        double ra1, de1, ra2, de2; wcs_pix2sky(&w, 10, 20, &ra1, &de1); wcs_pix2sky(&w2, 10, 20, &ra2, &de2);
        CHECK(ok && fabs(ra1 - ra2) < 1e-9 && fabs(de1 - de2) < 1e-9, "WCS escrito y leído de la cabecera");
        hdr_free(&h);
        char a[32], d[32]; fmt_ra(83.8220833, a, sizeof a, 2); fmt_dec(-5.3911111, d, sizeof d, 1);
        CHECK(!strcmp(a, "05 35 17.30") && !strcmp(d, "-05 23 28.0"), "formato %s %s", a, d);
    }

    printf("FITS\n");
    Image im; image_init(&im);
    True t[NSTAR]; int nt;
    make_field(&im, t, &nt);
    char p16[] = "/tmp/ag-test16-XXXXXX", p32[] = "/tmp/ag-test32-XXXXXX";
    close(mkstemp(p16)); close(mkstemp(p32));
    CHECK(write_u16(p16, &im) == 0, "escribir FITS de 16 bits sin signo");
    Image a;
    int r = fits_read(p16, &a, err, sizeof err, warn, sizeof warn);
    CHECK(r == 0, "leer 16 bits (%s)", r ? err : "bien");
    if (r) return 1;
    int same = a.w == im.w && a.h == im.h;
    for (int i = 0; same && i < W * H; i++) if (a.data[i] != im.data[i]) same = 0;
    CHECK(same, "BZERO 32768: valores idénticos");
    CHECK(a.satlevel == 65535, "saturación desde el tipo de dato: %.0f", a.satlevel);
    char filt[72] = ""; hdr_get_str(&a.hdr, "FILTER", filt, sizeof filt);
    CHECK(!strcmp(filt, "V"), "cadena con relleno: FILTER = '%s'", filt);
    ExpTime et; exposure_times(&a.hdr, 0, &et);
    char iso[40]; fmt_iso(et.jd_mid, iso, sizeof iso, 1);
    CHECK(et.exptime == 60 && !strcmp(iso, "2026-12-01 01:12:30.0"), "mitad de la exposición: %s", iso);
    hdr_add_history(&a.hdr, "Prueba de Astrometria");
    hdr_set_double(&a.hdr, "PI", M_PI, "una constante");
    CHECK(fits_write(p32, &a, err, sizeof err) == 0, "escribir FITS -32");
    Image b; r = fits_read(p32, &b, err, sizeof err, warn, sizeof warn);
    same = r == 0 && b.w == a.w && b.h == a.h && b.bitpix == -32;
    for (int i = 0; same && i < W * H; i++) if (b.data[i] != a.data[i]) same = 0;
    double pi = 0; hdr_get_double(&b.hdr, "PI", &pi);
    CHECK(same && fabs(pi - M_PI) < 1e-10 && hdr_find(&b.hdr, "BZERO") < 0, "ida y vuelta -32 sin cambios, cabecera conservada");
    image_free(&b);
    /* truncated file must fail cleanly */
    if (truncate(p16, 2880 * 3) == 0) {
        r = fits_read(p16, &b, err, sizeof err, warn, sizeof warn);
        CHECK(r != 0, "archivo truncado rechazado: %s", err);
    }
    unlink(p16); unlink(p32);

    printf("Detección y medición\n");
    DetectParams dp; detect_defaults(&dp); detect_params_from_header(&dp, &a);
    Star *s; int ns;
    r = detect_stars(&a, &dp, NULL, &s, &ns);
    CHECK(r == 0, "detección (%d estrellas, %d verdaderas)", ns, nt);
    int found = 0, bright = 0, falsep = 0;
    double se2 = 0, fwsum = 0, ratio_sum = 0, pull2 = 0; int nfw = 0, nratio = 0, npull = 0, missed_bright = 0;
    double fw_true = 2.3548200450309493 * sqrt(SIGMA * SIGMA + 1.0 / 12);
    for (int i = 0; i < ns; i++) {
        int best = -1; double bd = 2;
        for (int k = 0; k < nt; k++) { double d = hypot(s[i].x - t[k].x, s[i].y - t[k].y); if (d < bd) { bd = d; best = k; } }
        if (best < 0) { falsep++; continue; }
    }
    for (int k = 0; k < nt; k++) {
        int best = -1; double bd = 2;
        for (int i = 0; i < ns; i++) { double d = hypot(s[i].x - t[k].x, s[i].y - t[k].y); if (d < bd) { bd = d; best = i; } }
        if (best < 0) { if (getenv("AGDBG")) { Star q; int rr = star_measure(&a, NULL, t[k].x, t[k].y, &dp, &q); fprintf(stderr, "perdida %.1f %.1f flujo %.0f -> r=%d snr=%.1f fwhm=%.2f flux=%.0f fl=%d\n", t[k].x, t[k].y, t[k].flux, rr, q.snr, q.fwhm, q.flux, q.flags); } if (t[k].flux > 5000) missed_bright++; continue; }
        found++;
        Star *q = &s[best];
        if (q->flags & STAR_SATURATED) {
            CHECK(k == 0 && hypot(q->x - t[k].x, q->y - t[k].y) < 0.15, "estrella saturada marcada; centroide con las alas a %.3f px", hypot(q->x - t[k].x, q->y - t[k].y));
            continue;
        }
        if (t[k].flux > 20000) {
            bright++;
            se2 += (q->x - t[k].x) * (q->x - t[k].x) + (q->y - t[k].y) * (q->y - t[k].y);
            fwsum += q->fwhm; nfw++;
            ratio_sum += q->flux / t[k].flux; nratio++;
        }
        if (q->ex > 0) { double px = (q->x - t[k].x) / q->ex, py = (q->y - t[k].y) / q->ey; pull2 += px * px + py * py; npull += 2; }
    }
    double rms = bright ? sqrt(se2 / (2 * bright)) : 99;
    CHECK(missed_bright == 0, "encontradas %d de %d (ninguna perdida con más de 5000 ADU)", found, nt);
    CHECK(falsep == 0, "detecciones falsas (incluidos 6 píxeles calientes y un rayo cósmico): %d", falsep);
    CHECK(rms < 0.03, "centroide de estrellas brillantes: error rms %.4f px por eje (%d estrellas)", rms, bright);
    CHECK(nfw && fabs(fwsum / nfw / fw_true - 1) < 0.03, "FWHM %.3f px (verdadera %.3f)", nfw ? fwsum / nfw : 0, fw_true);
    CHECK(nratio && fabs(ratio_sum / nratio - 0.997) < 0.01, "flujo en la apertura / flujo total = %.4f (esperado ~0.997)", nratio ? ratio_sum / nratio : 0);
    double chi = npull ? sqrt(pull2 / npull) : 0;
    CHECK(chi > 0.7 && chi < 1.4, "errores formales del centroide realistas: (error / σ) rms = %.2f", chi);
    double mf = stars_median_fwhm(s, ns);
    CHECK(fabs(mf - fw_true) < 0.15, "FWHM mediana del campo %.2f px", mf);
    free(s);

    printf("Medición en un punto (mirilla)\n");
    {
        int k = 0; for (int i = 1; i < nt; i++) if (t[i].flux > t[k].flux && t[i].flux < 60000) k = i;
        Star q;
        r = star_measure(&a, NULL, t[k].x + 2.3, t[k].y - 1.7, &dp, &q);
        CHECK(r == 0 && hypot(q.x - t[k].x, q.y - t[k].y) < 0.05, "desde 2.9 px de distancia converge a %.3f px", r ? 99 : hypot(q.x - t[k].x, q.y - t[k].y));
        r = star_measure(&a, NULL, 3, 3, &dp, &q);
        double far = 1e9; for (int i = 0; i < nt; i++) far = fmin(far, hypot(t[i].x - 3, t[i].y - 3));
        CHECK(r != 0 || q.snr < 5, "en cielo vacío no inventa una estrella");
    }
    image_free(&a); image_free(&im);

    printf("Emparejado por triángulos y reducción de placa\n");
    {
        /* a sky with 300 stars, seen through a rotated, mirrored and slightly distorted plate */
        Catalog cat; cat_init(&cat);
        double ra0 = 149.7, dec0 = 28.36, scale = 1.044;          /* arcsec/px, like the 0.35-m of Los Molinos */
        int w = 1530, h = 1020;
        for (int i = 0; i < 300; i++) {
            CatStar c = { 0 };
            double xi = (urand() - 0.5) * 2400 / 206264.8, eta = (urand() - 0.5) * 1700 / 206264.8;
            tan_deproject(ra0, dec0, xi, eta, &c.ra, &c.dec);
            c.mag = 10 + 7 * pow(urand(), 0.6); c.epoch = 2016;
            cat_add(&cat, &c);
        }
        double rot = 357.75 * M_PI / 180, k = 0.002;             /* radial (cubic) distortion: 2.5 px at the corners */
        Star *st = calloc(400, sizeof(Star)); int ns = 0;
        double tx[300], ty[300];
        for (int i = 0; i < cat.n; i++) {
            double xi, eta;
            tan_project(ra0 + 0.02, dec0 - 0.01, cat.s[i].ra, cat.s[i].dec, &xi, &eta);
            double u = xi * 206264.8 / scale, v = eta * 206264.8 / scale;
            double x = -(u * cos(rot) - v * sin(rot)), y = u * sin(rot) + v * cos(rot);     /* east to the left */
            double r2 = (x * x + y * y) / (765.0 * 765.0);
            x *= 1 + k * r2; y *= 1 + k * r2;
            x += (w - 1) / 2.0; y += (h - 1) / 2.0;
            tx[i] = x; ty[i] = y;
            if (x < 5 || y < 5 || x > w - 6 || y > h - 6 || urand() < 0.25) continue;   /* a quarter is not detected */
            Star *q = &st[ns++];
            q->x = x + 0.08 * grand(); q->y = y + 0.08 * grand();
            q->flux = pow(10, -0.4 * (cat.s[i].mag - 25)); q->fwhm = 3; q->snr = 50;
        }
        for (int i = 0; i < 40; i++) { Star *q = &st[ns++]; q->x = urand() * w; q->y = urand() * h; q->flux = 3000 * urand(); q->fwhm = 3; }
        /* brightest first, as the detection gives them */
        for (int i = 1; i < ns; i++) for (int j = i; j > 0 && st[j].flux > st[j - 1].flux; j--) { Star t = st[j]; st[j] = st[j - 1]; st[j - 1] = t; }
        SolveParams sp; solve_defaults(&sp);
        sp.ra = ra0 + 0.04; sp.dec = dec0 - 0.03;                 /* pointing off by ~2.5' */
        sp.scale = scale * 1.03; sp.order = 3; sp.max_resid = 0.5;
        Plate pl; RefStar *refs; int nr; char msg[256];
        int r = plate_solve(st, ns, w, h, &cat, &sp, &pl, &refs, &nr, msg, sizeof msg);
        CHECK(r == 0, "campo identificado (%s)", msg);
        if (r == 0) {
            CHECK(!pl.flipped && fabs(pl.scale - scale) < 0.01, "escala %.4f\"/px, este a la izquierda", pl.scale);
            CHECK(hypot(pl.rms_ra, pl.rms_dec) < 0.15, "rms %.3f\" con orden 3 (ruido de 0,08 px = 0,08\")", hypot(pl.rms_ra, pl.rms_dec));
            /* the plate must give back the true position of a star that was not used */
            double maxe = 0;
            for (int i = 0; i < cat.n; i++) {
                if (tx[i] < 0 || ty[i] < 0 || tx[i] > w || ty[i] > h) continue;
                double ra, dec; plate_pix2sky(&pl, tx[i], ty[i], &ra, &dec);
                maxe = fmax(maxe, ang_sep_deg(ra, dec, cat.s[i].ra, cat.s[i].dec) * 3600);
            }
            CHECK(maxe < 0.12, "posición de todas las estrellas del campo: error máximo %.3f\"", maxe);
            double x, y; plate_sky2pix(&pl, cat.s[5].ra, cat.s[5].dec, &x, &y);
            double ra, dec; plate_pix2sky(&pl, x, y, &ra, &dec);
            CHECK(ang_sep_deg(ra, dec, cat.s[5].ra, cat.s[5].dec) * 3600 < 1e-6, "cielo → píxel → cielo exacto");
            Plate p1 = pl; RefStar *r1; int n1;
            sp.order = 1;
            plate_solve(st, ns, w, h, &cat, &sp, &p1, &r1, &n1, msg, sizeof msg);
            CHECK(hypot(p1.rms_ra, p1.rms_dec) > 1.5 * hypot(pl.rms_ra, pl.rms_dec) && p1.nused < pl.nused, "el orden 3 absorbe la distorsión que el lineal no (%.3f\" contra %.3f\")",
                  hypot(pl.rms_ra, pl.rms_dec), hypot(p1.rms_ra, p1.rms_dec));
            free(r1); free(refs);
        }
        /* alignment of two images: same stars shifted and rotated a little */
        double ax[60], ay[60], bx[60], by[60];
        for (int i = 0; i < 60; i++) {
            ax[i] = urand() * 1000; ay[i] = urand() * 800;
            double c = cos(0.01), sn = sin(0.01);
            bx[i] = ax[i] * c - ay[i] * sn + 12.3 + 0.05 * grand(); by[i] = ax[i] * sn + ay[i] * c - 7.8 + 0.05 * grand();
        }
        MatchParams mp; match_defaults(&mp); mp.scale_min = 0.97; mp.scale_max = 1.03; mp.allow_flip = 0;
        Affine T; int pa[60], pb[60];
        int m = match_points(ax, ay, 60, bx + 3, by + 3, 57, &mp, &T, pa, pb);   /* three missing in B */
        double X, Y; affine_apply(&T, 500, 400, &X, &Y);
        double Xt = 500 * cos(0.01) - 400 * sin(0.01) + 12.3, Yt = 500 * sin(0.01) + 400 * cos(0.01) - 7.8;
        CHECK(m >= 55 && hypot(X - Xt, Y - Yt) < 0.05, "alineado de dos imágenes: %d pares, error %.3f px", m, hypot(X - Xt, Y - Yt));
        free(st); cat_free(&cat);
    }

    printf("Tabla de VizieR\n");
    {
        const char *tsv =
            "#\n#   VizieR Astronomical Server\n#RESOURCE=yCat_1355\n#Name: I/355\n\n"
            "RA_ICRS\tDE_ICRS\tpmRA\tpmDE\tGmag\n"
            "deg\tdeg\tmas/yr\tmas/yr\tmag\n"
            "---------------\t---------------\t---------\t---------\t-------\n"
            "149.71947658917\t+28.36127311445\t-12.317\t-3.044\t14.252335\n"
            "149.73002110001\t+28.35000012345\t\t\t17.100000\n"
            "149.74000000000\t+28.34000000000\t1000.0\t0.0\t9.5\n\n";
        Catalog c; cat_init(&c);
        int n = cat_parse_vizier_tsv(&c, tsv, 10, 18);
        CHECK(n == 2 && fabs(c.s[0].ra - 149.71947658917) < 1e-9 && fabs(c.s[0].pmra + 12.317) < 1e-9 && c.s[1].pmra == 0,
              "lee posiciones, movimientos propios vacíos y el rango de magnitudes (%d estrellas)", n);
        double dec0 = c.s[0].dec;
        cat_propagate(&c, 2451545.0);                 /* back to J2000: 16 years */
        CHECK(fabs((c.s[0].dec - dec0) * 3.6e6 - 3.044 * 16) < 0.01, "movimiento propio aplicado (%.1f mas en Dec)", (c.s[0].dec - dec0) * 3.6e6);
        CHECK(!strcmp(c.mag_band, "G"), "banda %s", c.mag_band);
        cat_free(&c);
    }

    printf("Filtros y bandas\n");
    {
        struct { const char *f; char band; FilterKind k; } F[] = {
            { "Clear", 'G', FILT_CLEAR }, { "", 'G', FILT_CLEAR }, { "L", 'G', FILT_CLEAR }, { "Luminance", 'G', FILT_CLEAR },
            { "V", 'V', FILT_BROAD }, { "Johnson V", 'V', FILT_BROAD }, { "R", 'R', FILT_BROAD }, { "Rc", 'R', FILT_BROAD },
            { "I", 'I', FILT_BROAD }, { "B", 'B', FILT_BROAD }, { "r'", 'r', FILT_BROAD }, { "g", 'g', FILT_BROAD },
            { "Sloan i", 'i', FILT_BROAD }, { "Red", 'R', FILT_RGB }, { "Green", 'V', FILT_RGB }, { "G", 'V', FILT_RGB },
            { "Ha", 'G', FILT_NARROW }, { "OIII", 'G', FILT_NARROW }, { "Filtro 7", 'G', FILT_UNKNOWN },
        };
        int bad = 0;
        for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
            FilterKind k; char b = filter_band(F[i].f, 'G', &k);
            if (b != F[i].band || k != F[i].k) { bad++; printf("        «%s» -> %c (%d)\n", F[i].f, b, k); }
        }
        CHECK(bad == 0, "%d nombres de filtro reconocidos", (int)(sizeof F / sizeof F[0]) - bad);
        FilterKind k; CHECK(filter_band("clear", 'R', &k) == 'R', "sin filtro en la banda elegida (R)");
        double m;
        /* x = 0.82 (el Sol): G - V = -0.02704 + 0.01424 x - 0.2156 x^2 + 0.01426 x^3 */
        double x = 0.82, gv = -0.02704 + 0.01424 * x - 0.2156 * x * x + 0.01426 * x * x * x;
        CHECK(gaia_to_band('V', 12.0, x, &m) == 0 && fabs(m - (12.0 - gv)) < 1e-12 && fabs(m - 12.152) < 0.002, "G 12.000 → V %.3f para BP−RP 0.82", m);
        CHECK(gaia_to_band('R', 12.0, x, &m) == 0 && fabs(m - 11.75) < 0.05, "G 12.000 → R %.3f", m);
        CHECK(gaia_to_band('r', 12.0, x, &m) == 0 && gaia_to_band('i', 12.0, 3.5, &m) != 0, "SDSS r, e i fuera de rango");
        CHECK(gaia_to_band('B', 12.0, x, &m) != 0 && !gaia_band_ok('B'), "B no sale de Gaia");

        /* zero point in V from Gaia G and colours: stars of all colours, the solar ones chosen */
        Catalog cat; cat_init(&cat); snprintf(cat.mag_band, sizeof cat.mag_band, "G"); cat.has_color = 1;
        snprintf(cat.name, sizeof cat.name, "prueba");
        RefStar rs[40]; Plate pl; memset(&pl, 0, sizeof pl);
        double zpv = 23.5;
        for (int i = 0; i < 40; i++) {
            memset(&rs[i], 0, sizeof rs[i]);
            rs[i].used = 1; rs[i].has_color = 1; rs[i].bprp = 0.2 + 2.0 * i / 39.0; rs[i].mag = 11 + (i % 7) * 0.5;
            double V; gaia_to_band('V', rs[i].mag, rs[i].bprp, &V);
            /* the camera is not exactly V: a colour term makes the red stars brighter than V says */
            double inst = V - 0.15 * (rs[i].bprp - 0.82);
            rs[i].flux = pow(10, (zpv - inst) / 2.5);
        }
        char note[160];
        int ok = plate_photometry(&pl, rs, 40, 'V', &cat, note, sizeof note);
        CHECK(ok == 0 && !strcmp(pl.band, "V") && pl.nsolar >= 5 && fabs(pl.zp - zpv) < 0.03, "punto cero en V %.3f (verdadero %.3f) con %d estrellas de color solar", pl.zp, zpv, pl.nsolar);
        cat.has_color = 0;
        plate_photometry(&pl, rs, 40, 'R', &cat, note, sizeof note);
        CHECK(!strcmp(pl.band, "G") && note[0], "sin colores no hay R: queda en G (%s)", note);
        cat_free(&cat);
        FILE *t = fopen("/tmp/ag_cat_color.csv", "w");
        fprintf(t, "ra,dec,Gmag,BPmag,RPmag\n10.0,20.0,12.0,12.4,11.5\n10.01,20.01,13.0,,\n");
        fclose(t);
        cat_init(&cat);
        int nc = cat_load_table(&cat, "/tmp/ag_cat_color.csv", 10, 20, 1, 5, 20);
        CHECK(nc == 2 && cat.has_color && cat.s[0].has_color && fabs(cat.s[0].bprp - 0.9) < 1e-9 && !cat.s[1].has_color,
              "CSV con BPmag y RPmag: %d estrellas, color %.2f", nc, nc ? cat.s[0].bprp : 0);
        cat_free(&cat);
    }

    printf("Objetos en movimiento\n");
    {
        /* following: 6 images, the object moves (+40, -25) px per hour among 30 fixed stars and 3 other movers */
        srand(11);
        double tf[6]; TrackXY *cand[6]; int nc[6];
        double vx0 = 40 * 24, vy0 = -25 * 24, t0 = 2461000.5, x0 = 300, y0 = 400;
        for (int i = 0; i < 6; i++) {
            tf[i] = t0 + i * 0.25 / 24; cand[i] = malloc(8 * sizeof(TrackXY)); nc[i] = 0;
            double dt = tf[i] - t0;
            cand[i][nc[i]++] = (TrackXY){ x0 + vx0 * dt + 0.2 * ((rand() % 100) / 50.0 - 1), y0 + vy0 * dt + 0.2 * ((rand() % 100) / 50.0 - 1) };
            for (int k = 0; k < 4; k++) cand[i][nc[i]++] = (TrackXY){ 50 + rand() % 700, 50 + rand() % 700 };   /* noise, cosmic rays */
        }
        double vx, vy; int pick[6];
        int s = track_search(t0, x0, y0, tf, cand, nc, 6, 200 * 24, 3, &vx, &vy, pick);
        CHECK(s == 5 && fabs(vx - vx0) < 0.02 * fabs(vx0) && fabs(vy - vy0) < 0.03 * fabs(vy0) && pick[3] == 0,
              "seguimiento desde una marca: %d de 5 imágenes, %.1f %.1f px/h", s, vx / 24, vy / 24);
        double tt[3] = { t0, t0 + 0.01, t0 + 0.02 }, xx[3] = { 1, 2, 3 }, yy[3] = { 5, 3, 1 }, a, b2, u, v;
        double r = track_fit(tt, xx, yy, 3, t0, &a, &b2, &u, &v);
        CHECK(r < 1e-6 && fabs(u - 100) < 1e-4 && fabs(v + 200) < 1e-4, "recta por tres posiciones");
        for (int i = 0; i < 6; i++) free(cand[i]);

        /* a trail 60 px long at 30 degrees, sigma 1.5, on a noisy sky */
        Image im; memset(&im, 0, sizeof im);
        im.w = 160; im.h = 120; im.data = malloc((size_t)im.w * im.h * sizeof(float));
        double X1 = 50.3, Y1 = 40.7, ang = 30 * M_PI / 180, L = 60, sg = 1.5, A = 200;
        double X2 = X1 + L * cos(ang), Y2 = Y1 + L * sin(ang);
        Trail tr0 = { .xc = 0.5 * (X1 + X2), .yc = 0.5 * (Y1 + Y2), .len = L, .ang = ang, .sigma = sg, .amp = A, .bg = 1000 };
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                double c = cos(ang), sn = sin(ang), dx = x - tr0.xc, dy = y - tr0.yc, uu = dx * c + dy * sn, vv = -dx * sn + dy * c;
                double val = 1000 + A * 0.5 * (erf((uu + L / 2) / (M_SQRT2 * sg)) - erf((uu - L / 2) / (M_SQRT2 * sg))) * exp(-vv * vv / (2 * sg * sg));
                double n1 = (rand() + 1.0) / (RAND_MAX + 2.0), n2 = (rand() + 1.0) / (RAND_MAX + 2.0);
                im.data[y * im.w + x] = (float)(val + 10 * sqrt(-2 * log(n1)) * cos(2 * M_PI * n2));
            }
        Trail tr;
        /* drawn by hand: ends a few px off */
        int rc = trail_fit(&im, X1 - 3, Y1 + 2, X2 + 2.5, Y2 - 2, 1.2, &tr);
        double e1x, e1y, e2x, e2y; trail_ends(&tr, &e1x, &e1y, &e2x, &e2y);
        double ex, ey; trail_point_error(&tr, 0, &ex, &ey);
        CHECK(rc == 0 && hypot(e1x - X1, e1y - Y1) < 0.3 && hypot(e2x - X2, e2y - Y2) < 0.3 && fabs(tr.sigma - sg) < 0.1,
              "traza: extremos a %.2f y %.2f px, largo %.2f, sigma %.2f, error del extremo %.2f px",
              hypot(e1x - X1, e1y - Y1), hypot(e2x - X2, e2y - Y2), tr.len, tr.sigma, hypot(ex, ey));
        double px[40], py[40], fr[40];
        int np = trail_points(&tr, 3 * 2.3548 * tr.sigma, 40, px, py, fr);   /* 3 FWHM */
        CHECK(np == 7 && fabs(fr[np - 1] - 1) < 1e-12 && hypot(px[3] - tr0.xc, py[3] - tr0.yc) < 0.2,
              "puntos sobre la traza: %d (cada %.1f px)", np, tr.len / (np - 1));
        free(im.data);
    }

    printf("Cabeceras (saneamiento)\n");
    {
        HfConfig cf; hf_config_init(&cf);
        snprintf(cf.software, sizeof cf.software, "Astrometria 0.9");
        cf.lat = -34.7556; cf.lon = -56.1897; cf.elev = 130;
        snprintf(cf.observer, sizeof cf.observer, "R. Salvo");
        /* MaxIm DL 5 as written at Los Molinos (596 Scheila) */
        static const char *const maxim[] = {
            "DATE-OBS= '2010-12-14T07:01:58' /YYYY-MM-DDThh:mm:ss observation start, UT",
            "EXPTIME =   60.000000000000000 /Exposure time in seconds",
            "OBJCTRA = '09 58 53' /          Nominal Right Ascension of center of image",
            "OBJCTDEC= '+28 21 35' /         Nominal Declination of center of image",
            "OBJCTALT= ' 24.8101' /          Nominal altitude of center of image",
            "SITELAT = '-34 45 20' /         Latitude of the imaging location",
            "SITELONG= '-56 11 23' /         Longitude of the imaging location",
            "AIRMASS =   2.3735266948171319 /Relative optical path length through atmosphere",
            "FILTER  = 'Clear   ' /          Filter used when taking image",
            "OBSERVER= '        '",
            "OBJECT  = '596     '", NULL };
        Header h; mkhdr(&h, maxim);
        HfList L = {0};
        hf_analyze(&h, 1530, 1020, &cf, &L);
        const HfItem *ut = hf_get(&L, HF_ADD, "UT"), *jd = hf_get(&L, HF_ADD, "JD"), *X = hf_get(&L, HF_ADD, "AIRMASS");
        CHECK(ut && !strcmp(ut->value, "07:01:58") && jd && !strcmp(jd->value, "2455544.793032"), "MaxIm: UT %s y JD %s desde DATE-OBS", ut ? ut->value : "-", jd ? jd->value : "-");
        CHECK(!X && !hf_get(&L, HF_NOTE, "AIRMASS") && !hf_get(&L, HF_NOTE, "OBJCTALT"), "MaxIm: AIRMASS y OBJCTALT de la cabecera coinciden con el cálculo");
        const HfItem *az = hf_get(&L, HF_ADD, "OBJCTAZ"), *hj = hf_get(&L, HF_ADD, "JD-HELIO");
        CHECK(az && fabs(atof(az->value) - 17.3) < 0.3 && hj && fabs(atof(hj->value) - 2455544.796136) < 2e-6, "MaxIm: acimut %s°, JD-HELIO %s", az ? az->value : "-", hj ? hj->value : "-");
        CHECK(hf_get(&L, HF_FIX, "OBSERVER") && !hf_get(&L, HF_ADD, "SITELAT"), "MaxIm: OBSERVER vacío se completa; el sitio ya estaba");
        /* applying it leaves nothing more to do */
        int nchg = hf_apply(&h, L.it, L.n, cf.software);
        HfList L2 = {0};
        hf_analyze(&h, 1530, 1020, &cf, &L2);
        CHECK(nchg > 8 && hf_count(&L2, HF_ADD) == 0 && hf_count(&L2, HF_FIX) == 0, "aplicado (%d palabras): la segunda pasada no propone nada (%d, %d)", nchg, hf_count(&L2, HF_ADD), hf_count(&L2, HF_FIX));
        char v[80]; int hist = 0;
        for (int i = 0; i < h.n; i++) if (!strncmp(h.card[i], "HISTORY Astrometria 0.9", 23)) hist++;
        CHECK(hist == nchg && hdr_get_str(&h, "UT", v, sizeof v) && !strcmp(v, "07:01:58"), "una línea HISTORY por palabra agregada (%d)", hist);
        hf_list_free(&L); hf_list_free(&L2); hdr_free(&h);

        /* old style: date apart, exposure quoted, no site in the header */
        static const char *const old[] = {
            "DATE-OBS= '14/12/10'",
            "TIME-OBS= '07:01:58.25'",
            "EXPOSURE= '60,0    '",
            "RA      = '09:58:53.0'",
            "DEC     = '+28:21:35'",
            "EPOCH   =               2000.0",
            "BINX    =                    2",
            "CCD_TEMP=                -20.5",
            "GAIN    =                  1.4", NULL };
        mkhdr(&h, old);
        hf_analyze(&h, 765, 510, &cf, &L);
        const HfItem *d = hf_get(&L, HF_FIX, "DATE-OBS"), *e = hf_get(&L, HF_ADD, "EXPTIME"), *ex = hf_get(&L, HF_FIX, "EXPOSURE");
        CHECK(d && !strcmp(d->value, "2010-12-14T07:01:58.25") && !strcmp(d->old, "14/12/10"), "fecha vieja DD/MM/AA + TIME-OBS → %s", d ? d->value : "-");
        CHECK(e && !strcmp(e->value, "60") && ex && !strcmp(ex->value, "60"), "EXPOSURE '60,0' → número; EXPTIME agregado");
        const HfItem *sl = hf_get(&L, HF_ADD, "SITELONG"), *oa = hf_get(&L, HF_ADD, "OBJCTRA");
        CHECK(sl && !strcmp(sl->value, "-56 11 23") && !strcmp(sl->src, "preferences") && oa && !strcmp(oa->value, "09 58 53.00"),
              "sitio de Preferencias (%s) y OBJCTRA de RA en horas (%s)", sl ? sl->value : "-", oa ? oa->value : "-");
        CHECK(hf_get(&L, HF_ADD, "EQUINOX") && hf_get(&L, HF_ADD, "XBINNING") && hf_get(&L, HF_ADD, "CCD-TEMP") && hf_get(&L, HF_ADD, "EGAIN"),
              "EQUINOX de EPOCH, XBINNING de BINX, CCD-TEMP de CCD_TEMP, EGAIN de GAIN 1.4");
        hf_list_free(&L); hdr_free(&h);

        /* local time instead of UT: the field is under the horizon at 04 UT (01 local) ... at 16 UT */
        static const char *const local[] = {
            "DATE-OBS= '2010-12-14T16:01:58'", "EXPTIME =                   60",
            "OBJCTRA = '09 58 53'", "OBJCTDEC= '+28 21 35'", NULL };
        mkhdr(&h, local);
        hf_analyze(&h, 0, 0, &cf, &L);
        CHECK(hf_get(&L, HF_NOTE, "OBJCTALT") && !hf_get(&L, HF_ADD, "AIRMASS"), "campo bajo el horizonte: aviso de hora local, sin masa de aire");
        hf_list_free(&L); hdr_free(&h);

        /* MaxIm with the site not set (0, 0) and NOAO longitude west positive */
        static const char *const unset[] = {
            "DATE-OBS= '2010-12-14T07:01:58'", "EXPTIME = 60", "OBJCTRA = '09 58 53'", "OBJCTDEC= '+28 21 35'",
            "SITELAT = '0 00 00'", "SITELONG= '0 00 00'", "AIRMASS = 1.2", NULL };
        mkhdr(&h, unset);
        hf_analyze(&h, 0, 0, &cf, &L);
        const HfItem *am = hf_get(&L, HF_FIX, "AIRMASS");
        CHECK(hf_get(&L, HF_FIX, "SITELAT") && am && fabs(atof(am->value) - 2.37) < 0.02, "sitio en 0 → Preferencias; AIRMASS corregida a %s", am ? am->value : "-");
        hf_list_free(&L); hdr_free(&h);
        static const char *const noao[] = {
            "DATE-OBS= '2010-12-14'", "UT      = '07:01:58'", "EXPTIME = 60", "RA      = '09:58:53'", "DEC     = '+28:21:35'",
            "LATITUDE=             -34.7556", "LONGITUD=              56.1897", NULL };
        mkhdr(&h, noao);
        hf_analyze(&h, 0, 0, &cf, &L);
        sl = hf_get(&L, HF_ADD, "SITELONG");
        const HfItem *dob = hf_get(&L, HF_FIX, "DATE-OBS");
        CHECK(sl && !strcmp(sl->value, "-56 11 23") && dob && !strcmp(dob->value, "2010-12-14T07:01:58"), "IRAF: LONGITUD positiva al oeste → SITELONG %s; DATE-OBS %s", sl ? sl->value : "-", dob ? dob->value : "-");
        hf_list_free(&L); hdr_free(&h);

        /* WCS centre */
        static const char *const wcs[] = {
            "DATE-OBS= '2010-12-14T07:01:58'", "EXPTIME = 60", "CTYPE1  = 'RA---TAN'", "CTYPE2  = 'DEC--TAN'",
            "CRVAL1  =             149.7208", "CRVAL2  =              28.3597", "CRPIX1  = 100.5", "CRPIX2  = 200.5",
            "CD1_1   = -0.0003", "CD1_2 = 0", "CD2_1 = 0", "CD2_2   = 0.0003", NULL };
        mkhdr(&h, wcs);
        hf_analyze(&h, 1001, 801, &cf, &L);
        const HfItem *rr = hf_get(&L, HF_ADD, "RA"), *dd = hf_get(&L, HF_ADD, "DEC");
        /* centre is 400.5 px right and 200.5 up of CRPIX: 0.12° west and 0.06° north */
        CHECK(rr && dd && fabs(atof(rr->value) - (149.7208 - 0.12015 / cos(28.42 * M_PI / 180))) < 0.002 && fabs(atof(dd->value) - 28.4199) < 0.002,
              "centro por el WCS: RA %s DEC %s", rr ? rr->value : "-", dd ? dd->value : "-");
        hf_list_free(&L); hdr_free(&h);
    }

    printf("\n%s (%d fallas)\n", fails ? "HAY FALLAS" : "Todo bien", fails);
    return fails ? 1 : 0;
}
