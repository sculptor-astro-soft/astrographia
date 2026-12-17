/* Astrometria — writes a synthetic series of FITS images to try the program:
 * a star field with a WCS solution, a little tracking drift between frames and a moving asteroid.
 *     make demo        (images in demo/)
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "../core/fits.h"
#include "../core/wcs.h"
#include "../core/timeconv.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "../core/tests/test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>
#include <sys/stat.h>

static uint64_t rs = 0x9E3779B97F4A7C15ULL;
static double urand(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (rs >> 11) * (1.0 / 9007199254740992.0); }
static double grand(void) { double u = urand(), v = urand(); return sqrt(-2 * log(u + 1e-300)) * cos(2 * M_PI * v); }
static double pixint(double p, double c, double s) { return 0.5 * (erf((p + 0.5 - c) / (s * M_SQRT2)) - erf((p - 0.5 - c) / (s * M_SQRT2))); }

#define W 1280
#define H 960
#define NSTARS 400
#define NFRAMES 5

static void add_star(Image *im, double x, double y, double flux, double sig) {
    int r = (int)ceil(5 * sig);
    for (int yy = (int)y - r; yy <= (int)y + r; yy++)
        for (int xx = (int)x - r; xx <= (int)x + r; xx++)
            if (xx >= 0 && yy >= 0 && xx < W && yy < H) im->data[yy * W + xx] += (float)(flux * pixint(xx, x, sig) * pixint(yy, y, sig));
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "demo";
    mkdir(dir, 0755);
    /* the sky: stars at fixed RA/Dec around a field in Orion, 1.6"/px, north up, east left */
    double ra0 = 83.6331, dec0 = -5.0;                   /* deg */
    double scale = 1.6 / 3600, rot = 0.4 * M_PI / 180;
    double cd[2][2] = { { -scale * cos(rot), scale * sin(rot) }, { scale * sin(rot), scale * cos(rot) } };
    Wcs base; wcs_set(&base, ra0, dec0, W / 2.0 + 0.5, H / 2.0 + 0.5, cd);
    double sra[NSTARS], sdec[NSTARS], sflux[NSTARS];
    for (int i = 0; i < NSTARS; i++) {
        double x = urand() * (W + 60) - 30, y = urand() * (H + 60) - 30;
        wcs_pix2sky(&base, x, y, &sra[i], &sdec[i]);
        sflux[i] = 800 * pow(10, 2.2 * pow(urand(), 2.2));   /* many faint, few bright */
    }
    sflux[0] = 3e6;   /* one saturated star */
    /* the asteroid: about 1.8"/min towards the south-east, starting near the centre */
    double ara = ra0 + 0.02, adec = dec0 + 0.03, dra = -0.5 / 3600 / cos(dec0 * M_PI / 180), ddec = -0.25 / 3600;
    /* the catalogue of this sky, so the demo can be reduced: RA, Dec (deg) and magnitude (zero point 25) */
    char cpath[512];
    snprintf(cpath, sizeof cpath, "%s/catalogo.csv", dir);
    FILE *cf = fopen(cpath, "w");
    if (cf) {
        fprintf(cf, "ra,dec,mag\n");
        for (int i = 1; i < NSTARS; i++) fprintf(cf, "%.7f,%.7f,%.2f\n", sra[i], sdec[i], 25 - 2.5 * log10(sflux[i]));
        fclose(cf);
        printf("%s\n", cpath);
    }
    for (int f = 0; f < NFRAMES; f++) {
        Image im; image_init(&im); image_alloc(&im, W, H);
        double t_min = f * 6.0;                          /* one exposure every 6 minutes */
        /* tracking drift: the field moves a few pixels between exposures */
        Wcs w = base;
        w.crpix[0] += 2.3 * f; w.crpix[1] -= 1.1 * f;
        double sky = 900 + 40 * f;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) im.data[y * W + x] = (float)(sky + 0.04 * x - 0.02 * y);
        double sig = 1.25 + 0.08 * sin(f);
        for (int i = 0; i < NSTARS; i++) {
            double x, y;
            if (wcs_sky2pix(&w, sra[i], sdec[i], &x, &y)) add_star(&im, x, y, sflux[i], sig);
        }
        double ax, ay;
        wcs_sky2pix(&w, ara + dra * (t_min + 1), adec + ddec * (t_min + 1), &ax, &ay);
        if (getenv("AG_DEMO_TRUTH")) {
            char a[32], d[32]; fmt_ra(ara + dra * (t_min + 1), a, sizeof a, 2); fmt_dec(adec + ddec * (t_min + 1), d, sizeof d, 1);
            fprintf(stderr, "asteroide imagen %d: x %.2f y %.2f  AR %s Dec %s\n", f + 1, ax + 1, ay + 1, a, d);
        }
        add_star(&im, ax, ay, 9000, sig);
        for (int i = 0; i < W * H; i++) {
            double v = im.data[i] + grand() * sqrt(im.data[i] / 1.5 + 9 * 9);
            im.data[i] = (float)fmin(fmax(floor(v + 0.5), 0), 65535);
        }
        for (int k = 0; k < 8; k++) im.data[(int)(urand() * H) * W + (int)(urand() * W)] = 40000;   /* hot pixels */
        hdr_set_str(&im.hdr, "OBJECT", "Campo de prueba", NULL);
        hdr_set_str(&im.hdr, "TELESCOP", "Refractor 80 mm f/15", NULL);
        hdr_set_str(&im.hdr, "INSTRUME", "Simulada", NULL);
        hdr_set_str(&im.hdr, "IMAGETYP", "Light Frame", NULL);
        hdr_set_str(&im.hdr, "FILTER", "Clear", NULL);
        hdr_set_double(&im.hdr, "EXPTIME", 120.0, "[s] exposure time");
        double jd = jd_from_cal(2026, 12, 1, 2, 10, 0) + t_min / 1440.0;
        int y_, mo, d, h, mi; double s; cal_from_jd(jd, &y_, &mo, &d, &h, &mi, &s);
        char date[40]; snprintf(date, sizeof date, "%04d-%02d-%02dT%02d:%02d:%06.3f", y_, mo, d, h, mi, s);
        hdr_set_str(&im.hdr, "DATE-OBS", date, "UTC start of exposure");
        hdr_set_double(&im.hdr, "EGAIN", 1.5, "[e-/ADU]");
        hdr_set_double(&im.hdr, "SATURATE", 65535, NULL);
        hdr_set_double(&im.hdr, "XPIXSZ", 3.75, "[um]");
        hdr_set_double(&im.hdr, "FOCALLEN", 483.4, "[mm]");
        hdr_set_double(&im.hdr, "SITELAT", -34.80, NULL);
        hdr_set_double(&im.hdr, "SITELONG", -55.95, NULL);
        if (f % 2 == 0) wcs_to_header(&w, &im.hdr);       /* some frames already solved, some not */
        {
            /* approximate pointing, as the telescope control writes it: a couple of arcminutes off */
            char a[32], d[32];
            fmt_ra(ra0 + 0.03, a, sizeof a, 0); fmt_dec(dec0 - 0.02, d, sizeof d, 0);
            a[8] = 0; d[9] = 0;
            hdr_set_str(&im.hdr, "OBJCTRA", a, "nominal RA of the centre");
            hdr_set_str(&im.hdr, "OBJCTDEC", d, "nominal Dec of the centre");
        }
        hdr_add_history(&im.hdr, "Imagen sintética de Astrometria (tests/make_series.c)");
        char path[512], err[256];
        snprintf(path, sizeof path, "%s/campo-%03d.fits", dir, f + 1);
        if (fits_write(path, &im, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
        printf("%s\n", path);
        image_free(&im);
    }
    return 0;
}
