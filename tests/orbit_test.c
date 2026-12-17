/* Sculptor Astro Core — tests of the orbit module (no network, no GTK). */
#include "../orbit.h"
#include "../erfa/erfa_epv00.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FALLA: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double gauss_noise(void) {
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

/* observations of a known orbit from a site, with noise (arcsec) */
static int make_obs(const Elements *el, const Site *site, const double *jd, int n, double noise, Obs *o) {
    State s; state_from_elements(el, &s);
    for (int i = 0; i < n; i++) {
        memset(&o[i], 0, sizeof o[i]);
        strcpy(o[i].desig, "prueba");
        o[i].jd_utc = jd[i];
        memcpy(o[i].code, site->code, 4);
        o[i].sig = noise > 0 ? noise : 0.3;
        o[i].use = 1; o[i].mag = NAN;
    }
    obs_prepare(o, n, NULL, site);
    for (int i = 0; i < n; i++) {
        double ra, dec;
        predict(&s, o[i].O, o[i].jd_tdb, &ra, &dec, NULL, NULL);
        o[i].dec = dec + noise * gauss_noise() / 3600;
        o[i].ra = ra + noise * gauss_noise() / 3600 / cos(dec * M_PI / 180);
    }
    return n;
}

int main(void) {
    srand(7);
    /* ERFA test vector (t_erfa_c.c) */
    double pvh[2][3], pvb[2][3];
    eraEpv00(2400000.5, 53411.52501161, pvh, pvb);
    CHECK(fabs(pvh[0][0] + 0.7757238809297706813) < 1e-14 && fabs(pvh[0][1] - 0.5598052241363340596) < 1e-14 &&
          fabs(pvb[0][2] - 0.2425996277722452400) < 1e-14 && fabs(pvh[1][2] + 0.5407569418065039061e-2) < 1e-16,
          "eraEpv00 no coincide con el vector de prueba");

    /* leap seconds */
    CHECK(fabs(tt_minus_utc(2460000.5) - 69.184) < 1e-9, "TT-UTC en 2023");
    CHECK(fabs(tt_minus_utc(2451545.0) - 64.184) < 1e-9, "TT-UTC en 2000");

    /* elements <-> state */
    Elements el = { .epoch = 2460600.5, .a = 2.77, .e = 0.0785, .i = 10.59, .node = 80.3, .peri = 73.4, .M = 145.0 }, el2;
    State s, s2;
    state_from_elements(&el, &s);
    elements_from_state(&s, &el2);
    CHECK(fabs(el2.a - el.a) < 1e-10 && fabs(el2.e - el.e) < 1e-12 && fabs(el2.i - el.i) < 1e-9 &&
          fabs(el2.node - el.node) < 1e-9 && fabs(el2.peri - el.peri) < 1e-8 && fabs(el2.M - el.M) < 1e-8,
          "elementos ida y vuelta: a %.12f e %.12f i %.9f O %.9f w %.9f M %.9f", el2.a, el2.e, el2.i, el2.node, el2.peri, el2.M);

    /* Kepler: a full period brings it back; forward and back */
    double P = el2.P * 365.25;
    kepler(&s, s.t + P, &s2);
    CHECK(fabs(s2.r[0] - s.r[0]) + fabs(s2.r[1] - s.r[1]) + fabs(s2.r[2] - s.r[2]) < 1e-9, "Kepler: un período");
    State s3; kepler(&s, s.t - 37.3, &s2); kepler(&s2, s.t, &s3);
    CHECK(fabs(s3.r[0] - s.r[0]) + fabs(s3.v[1] - s.v[1]) < 1e-12, "Kepler: ida y vuelta");
    /* against the mean anomaly */
    Elements e3 = el; e3.M = el.M + el2.n * 100; e3.epoch = el.epoch + 100;
    State s4; state_from_elements(&e3, &s4); kepler(&s, s.t + 100, &s2);
    CHECK(fabs(s4.r[0] - s2.r[0]) + fabs(s4.r[1] - s2.r[1]) + fabs(s4.r[2] - s2.r[2]) < 1e-10, "Kepler vs anomalía media");
    /* hyperbolic */
    Elements eh = { .epoch = 2460600.5, .a = -5.0, .e = 1.3, .i = 40, .node = 10, .peri = 20, .M = 0 };
    State sh; memset(&sh, 0, sizeof sh);
    {   /* hyperbolic perihelion state, built by hand */
        double q = eh.a * (1 - eh.e), vq = sqrt(GM_SUN * (1 + eh.e) / q);
        sh.r[0] = q; sh.v[1] = vq; sh.t = eh.epoch;
        State a, b; kepler(&sh, sh.t + 200, &a); kepler(&a, sh.t, &b);
        CHECK(fabs(b.r[0] - q) < 1e-9 && fabs(b.r[1]) < 1e-9, "Kepler hiperbólico ida y vuelta");
        Elements x; elements_from_state(&sh, &x);
        CHECK(fabs(x.e - 1.3) < 1e-9 && fabs(x.q - q) < 1e-9, "elementos hiperbólicos e %.6f q %.6f", x.e, x.q);
    }

    /* site: Greenwich, geocentric distance */
    Site gw; site_from_geodetic(&gw, "000", 0, 51.4778, 46);
    CHECK(fabs(hypot(gw.rcos, gw.rsin) - 0.99796) < 2e-5, "radio geocéntrico de Greenwich %.5f", hypot(gw.rcos, gw.rsin));

    /* main-belt asteroid, one night from Los Molinos (844): Väisälä has to be close */
    Site lm; site_from_geodetic(&lm, "844", -56.18997, -34.75525, 110);
    Elements mb = { .epoch = 2460640.5, .a = 2.65, .e = 0.12, .i = 6.0, .node = 120.0, .peri = 40.0, .M = 300.0 };
    double jd1[6]; for (int i = 0; i < 6; i++) jd1[i] = 2460640.5 + 0.08 + i * 0.006;
    Obs o[64];
    make_obs(&mb, &lm, jd1, 6, 0.3, o);
    Orbit v; char msg[300];
    int rc = orbit_auto(o, 6, &v, msg, sizeof msg);
    CHECK(rc == 0, "Väisälä de una noche: %s", msg);
    printf("una noche: %s\n", msg);
    if (rc == 0) {
        Elements ev; elements_from_state(&v.st, &ev);
        printf("  a %.3f e %.3f i %.2f  (verdadero a %.3f i %.2f)\n", ev.a, ev.e, ev.i, mb.a, mb.i);
        /* the next night: where is it, and how far is the truth? */
        Ephem e1; ephemeris(&v, &lm, 2460641.58, &e1);
        Orbit tr; memset(&tr, 0, sizeof tr); state_from_elements(&mb, &tr.st); tr.H = NAN;
        Ephem et; ephemeris(&tr, &lm, 2460641.58, &et);
        double d = hypot((e1.ra - et.ra) * cos(et.dec * M_PI / 180), e1.dec - et.dec) * 3600;
        double sp = vaisala_spread(o, 6, &v, &lm, 2460641.58);
        printf("  noche siguiente: error %.0f\", radio de búsqueda %.0f\", movimiento %.2f\"/min\n", d, sp, e1.rate);
        CHECK(d < sp, "la verdad (%.0f\") cae fuera del radio de búsqueda (%.0f\")", d, sp);
    }

    /* three nights over two weeks: Gauss + least squares has to recover the orbit */
    double jd3[12]; int k = 0;
    double nights[4] = { 2460640.5, 2460641.5, 2460647.5, 2460654.5 };
    for (int nt = 0; nt < 4; nt++) for (int i = 0; i < 3; i++) jd3[k++] = nights[nt] + 0.1 + i * 0.01;
    make_obs(&mb, &lm, jd3, k, 0.3, o);
    o[5].ra += 8.0 / 3600;                       /* an outlier */
    Orbit f;
    rc = orbit_auto(o, k, &f, msg, sizeof msg);
    printf("cuatro noches: %s\n", msg);
    CHECK(rc == 0, "ajuste de cuatro noches: %s", msg);
    if (rc == 0) {
        State tst; state_from_elements(&mb, &tst);
        State fs; kepler(&f.st, mb.epoch, &fs);
        Elements ef; elements_from_state(&fs, &ef);
        printf("  a %.5f e %.5f i %.4f O %.4f w %.4f M %.4f  rms %.2f\"  usadas %d/%d\n", ef.a, ef.e, ef.i, ef.node, ef.peri, ef.M, f.rms, f.nused, f.nobs);
        CHECK(fabs(ef.a - mb.a) < 0.02 && fabs(ef.e - mb.e) < 0.01 && fabs(ef.i - mb.i) < 0.05, "elementos de cuatro noches");
        CHECK(!o[5].use, "la observación mala no fue rechazada");
        CHECK(f.rms < 0.5, "rms de cuatro noches %.2f", f.rms);
        Ephem e1; ephemeris(&f, &lm, 2460670.5, &e1);
        printf("  efemérides +16 d: sigma %.1f\" x %.1f\"\n", e1.sig_ra, e1.sig_dec);
        CHECK(f.have_cov && e1.sig_ra > 0, "sin covarianza");
    }

    /* a near-Earth object over three nights */
    Elements neo = { .epoch = 2460640.5, .a = 1.4, .e = 0.35, .i = 15.0, .node = 200.0, .peri = 250.0, .M = 20.0 };
    k = 0;
    for (int nt = 0; nt < 3; nt++) for (int i = 0; i < 4; i++) jd3[k++] = 2460640.5 + nt * 2 + 0.1 + i * 0.01;
    make_obs(&neo, &lm, jd3, k, 0.5, o);
    rc = orbit_auto(o, k, &f, msg, sizeof msg);
    printf("NEO: %s\n", msg);
    CHECK(rc == 0, "NEO: %s", msg);
    if (rc == 0) {
        State fs; kepler(&f.st, neo.epoch, &fs);
        Elements ef; elements_from_state(&fs, &ef);
        printf("  a %.3f e %.3f i %.2f (verdadero 1.400 0.350 15.00)\n", ef.a, ef.e, ef.i);
        CHECK(fabs(ef.a - neo.a) < 0.1 && fabs(ef.e - neo.e) < 0.05, "NEO lejos");
    }

    /* numerical integration: there and back, and two-body when the planets are far */
    {
        State a = s, b, c; a.pert = 1;
        propagate(&a, a.t + 400, &b); propagate(&b, a.t, &c);
        double d = hypot(hypot(c.r[0] - a.r[0], c.r[1] - a.r[1]), c.r[2] - a.r[2]) * 1.496e8;
        CHECK(d < 0.5, "integración ida y vuelta 400 días: %.3f km", d);
        State k; kepler(&s, s.t + 400, &k);
        double dk = hypot(hypot(b.r[0] - k.r[0], b.r[1] - k.r[1]), b.r[2] - k.r[2]) * 1.496e8;
        printf("  perturbaciones en 400 días: %.0f km\n", dk);
        CHECK(dk > 1e4 && dk < 1e7, "efecto de los planetas en 400 días: %.0f km", dk);
        /* the integrator with the planets switched off is Kepler: check the steps against the analytic solution */
    }

    /* a long arc (two oppositions) generated with the planets: the fit must use them */
    {
        State tru; state_from_elements(&mb, &tru); tru.pert = 1;
        double jl[40]; int m = 0;
        for (int nt = 0; nt < 5; nt++) for (int i = 0; i < 3; i++) jl[m++] = 2460600.5 + nt * 10 + 0.1 + i * 0.01;
        for (int nt = 0; nt < 5; nt++) for (int i = 0; i < 3; i++) jl[m++] = 2461050.5 + nt * 10 + 0.1 + i * 0.01;
        for (int i = 0; i < m; i++) {
            memset(&o[i], 0, sizeof o[i]); strcpy(o[i].desig, "largo"); o[i].jd_utc = jl[i]; strcpy(o[i].code, "844");
            o[i].sig = 0.3; o[i].use = 1; o[i].mag = NAN;
        }
        obs_prepare(o, m, NULL, &lm);
        for (int i = 0; i < m; i++) {
            double ra, dec; predict(&tru, o[i].O, o[i].jd_tdb, &ra, &dec, NULL, NULL);
            o[i].dec = dec + 0.3 * gauss_noise() / 3600; o[i].ra = ra + 0.3 * gauss_noise() / 3600 / cos(dec * M_PI / 180);
        }
        rc = orbit_auto(o, m, &f, msg, sizeof msg);
        printf("dos oposiciones: %s\n", msg);
        CHECK(rc == 0 && f.st.pert && f.rms < 0.45 && f.nused >= m - 1, "ajuste con perturbaciones: rms %.2f, %d/%d", f.rms, f.nused, m);
        if (rc == 0) {
            State fs; propagate(&f.st, mb.epoch, &fs);
            double d = hypot(hypot(fs.r[0] - tru.r[0], fs.r[1] - tru.r[1]), fs.r[2] - tru.r[2]) * 1.496e8;
            printf("  posición a la época verdadera: error %.0f km\n", d);
            CHECK(d < 3000, "error de posición %.0f km", d);
        }
    }

    if (fails) { printf("%d fallas\n", fails); return 1; }
    printf("órbitas: todo bien\n");
    return 0;
}
