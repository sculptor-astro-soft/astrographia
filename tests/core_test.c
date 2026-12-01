/* Astrographia — tests of the core with synthetic images of known content.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 * Run with: make check */
#include "../core/fits.h"
#include "../core/stats.h"
#include "../core/detect.h"
#include "../core/wcs.h"
#include "../core/timeconv.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
    hdr_add_history(&a.hdr, "Prueba de Astrographia");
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

    printf("\n%s (%d fallas)\n", fails ? "HAY FALLAS" : "Todo bien", fails);
    return fails ? 1 : 0;
}
