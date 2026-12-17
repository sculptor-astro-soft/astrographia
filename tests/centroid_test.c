/* Sculptor Astro Core — are the formal centroid errors honest?
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Monte Carlo: one star per stamp, at a random sub-pixel position, with Poisson + read noise,
 * measured with star_measure. For each brightness and PSF shape we compare the real scatter of
 * the centroid with the error the fit reports: (x_meas - x_true) / ex must have rms ~ 1.
 * The Gaussian fit is used on Gaussian and on Moffat stars (real stars have Moffat wings).
 * From SNR ~5 (the detection threshold) up; below it the fit is not meaningful.
 */
#include "../detect.h"
#include "../fits.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>

static int fails;
#define CHECK(c, ...) do { int ok_ = (c); printf("  %s ", ok_ ? "ok " : "MAL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) fails++; } while (0)

static unsigned long long rs = 0x2545F4914F6CDD1DULL;
static double urand(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (rs >> 11) * (1.0 / 9007199254740992.0); }
static double grand(void) { double u = urand(), v = urand(); return sqrt(-2 * log(u + 1e-300)) * cos(2 * M_PI * v); }
/* Poisson for small means, Gaussian approximation above */
static double prand(double m) {
    if (m <= 0) return 0;
    if (m > 50) return floor(m + sqrt(m) * grand() + 0.5);
    double L = exp(-m), p = 1; int k = 0;
    do { k++; p *= urand(); } while (p > L);
    return k - 1;
}

#define SZ 41
#define SKY 800.0      /* ADU */
#define RN 9.0         /* e- */
#define GAIN 1.6       /* e-/ADU */
#define FWHM 3.4       /* px */

/* PSF integrated over the pixel by 4x4 sub-sampling; moffat beta 0 = Gaussian */
static double psf(double dx, double dy, double beta) {
    double s = 0;
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) {
            double x = dx + (i - 1.5) / 4, y = dy + (j - 1.5) / 4, r2 = x * x + y * y;
            if (beta <= 0) {
                double sg = FWHM / 2.3548200450309493;
                s += exp(-r2 / (2 * sg * sg)) / (2 * M_PI * sg * sg);
            } else {
                double a = FWHM / (2 * sqrt(pow(2, 1 / beta) - 1));
                s += (beta - 1) / (M_PI * a * a) * pow(1 + r2 / (a * a), -beta);
            }
        }
    return s / 16;
}

static void stamp(Image *im, double x0, double y0, double flux, double beta) {
    for (int y = 0; y < SZ; y++)
        for (int x = 0; x < SZ; x++) {
            double adu = SKY + flux * psf(x - x0, y - y0, beta);
            double e = prand(adu * GAIN) + RN * grand();
            im->data[y * SZ + x] = (float)floor(e / GAIN + 0.5);
        }
}

typedef struct { double pull, scat, err, snr; int n; } Res;

static Res run(double flux, double beta, int trials) {
    Image im;
    memset(&im, 0, sizeof im);
    image_alloc(&im, SZ, SZ);
    DetectParams p;
    detect_defaults(&p);
    p.gain = GAIN;
    p.method = CENTROID_GAUSS;
    double sp = 0, ss = 0, se = 0, sn = 0;
    int n = 0;
    for (int t = 0; t < trials; t++) {
        double x0 = SZ / 2 + urand() - 0.5, y0 = SZ / 2 + urand() - 0.5;
        stamp(&im, x0, y0, flux, beta);
        Star s;
        if (star_measure(&im, NULL, x0 + 0.3 * grand(), y0 + 0.3 * grand(), &p, &s) || s.ex <= 0 || (s.flags & STAR_NOFIT)) continue;
        double dx = s.x - x0, dy = s.y - y0;
        sp += dx * dx / (s.ex * s.ex) + dy * dy / (s.ey * s.ey);
        ss += dx * dx + dy * dy;
        se += s.ex * s.ex + s.ey * s.ey;
        sn += s.snr;
        n++;
    }
    image_free(&im);
    Res r = { n ? sqrt(sp / (2 * n)) : 0, n ? sqrt(ss / (2 * n)) : 0, n ? sqrt(se / (2 * n)) : 0, n ? sn / n : 0, n };
    return r;
}

int main(void) {
    static const double flux[] = { 1500, 4000, 12000, 40000, 150000 };
    static const double beta[] = { 0, 4.0, 2.5 };
    static const char *name[] = { "gaussiana", "Moffat β=4", "Moffat β=2.5" };
    printf("Errores formales del centroide (Monte Carlo, 400 por caso; rms de error/σ debe ser ~1)\n");
    printf("  %-13s %8s %6s %10s %10s %8s\n", "PSF", "flujo", "SNR", "disp. px", "σ ajuste", "err/σ");
    double worst_lo = 9, worst_hi = 0;
    for (int b = 0; b < 3; b++)
        for (int f = 0; f < 5; f++) {
            Res r = run(flux[f], beta[b], 400);
            printf("  %-13s %8.0f %6.1f %10.4f %10.4f %8.2f\n", name[b], flux[f], r.snr, r.scat, r.err, r.pull);
            if (r.n < 300) { CHECK(0, "%s flujo %.0f: solo %d de 400 medidas", name[b], flux[f], r.n); continue; }
            if (r.pull < worst_lo) worst_lo = r.pull;
            if (r.pull > worst_hi) worst_hi = r.pull;
        }
    CHECK(worst_lo > 0.8, "ningún caso con errores pesimistas de más (mínimo err/σ = %.2f)", worst_lo);
    CHECK(worst_hi < 1.2, "ningún caso con errores optimistas (máximo err/σ = %.2f; a SNR ~5 el ajuste ya no es lineal)", worst_hi);
    if (fails) printf("%d MAL\n", fails); else printf("todo bien\n");
    return fails != 0;
}
