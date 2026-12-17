/* Uncertainty ellipses of the known asteroids: U of the MPCORB, CEU of the astorb, covariance of JPL. */
#include "../mpcorb.h"
#include "../sbdb.h"
#include "../timeconv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>

static int fails = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok    "); } else { printf("  FALLA "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static double gauss(void) {
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

/* an MPCORB line, columns of the MPC, with U */
static void mpcorb_line(char *L, const char *packed, char U, const char *name) {
    sprintf(L, "%-7s %5.2f %5.2f %-5s %9.5f  %9.5f  %9.5f  %9.5f  %9.7f %11.8f %11.7f  %c MPO000000  1234  20 1900-2026 0.50 M-v 38h MPCLINUX   %4s %-28s20261201",
            packed, 8.92, 0.15, "K2669", 286.85286, 177.94629, 70.44457, 14.62497, 0.1595019, 0.19620, 2.9331653, U, "0000", name);
}

int main(void) {
    printf("Elipses de incertidumbre\n");
    srand(5);

    /* --- the other catalogue: only the uncertainties, sorted, found by designation */
    FILE *f = fopen("/tmp/ag_unc_test.dat", "w");
    char L[400];
    mpcorb_line(L, "K10A12B", '7', "2010 AB12"); fprintf(f, "%s\n", L);
    mpcorb_line(L, "00596", '0', "(596) Scheila"); fprintf(f, "%s\n", L);
    mpcorb_line(L, "00433", 'E', "(433) Eros"); fprintf(f, "%s\n", L);
    fclose(f);
    char msg[256];
    long n = mpcorb_convert_unc("/tmp/ag_unc_test.dat", "/tmp/ag_unc_test.bin", NULL, NULL, msg, sizeof msg);
    MpcDb db; memset(&db, 0, sizeof db);
    int op = mpcorb_open_unc(&db, "/tmp/ag_unc_test.bin", msg, sizeof msg);
    const MpcUnc *a = mpcorb_unc_find(&db, "00596"), *b = mpcorb_unc_find(&db, "K10A12B"), *c = mpcorb_unc_find(&db, "00433"),
                 *z = mpcorb_unc_find(&db, "00001");
    CHECK(n == 3 && op == 0 && db.nunc == 3 && a && a->u == 0 && b && b->u == 7 && c && c->u == 9 && !z &&
          fabs(a->last_jd - 2461375.5) < 1e-6 && fabs(a->rms - 0.5) < 1e-6,
          "archivo de incertidumbres: %ld, Scheila U %d, 2010 AB12 U %d, Eros (E) U %d, Ceres no está", n, a ? a->u : -9, b ? b->u : -9, c ? c->u : -9);
    mpcorb_close(&db);
    remove("/tmp/ag_unc_test.dat"); remove("/tmp/ag_unc_test.bin");

    /* --- a main-belt asteroid seen from the Earth: the ellipse lies along the orbit and grows with U */
    Elements el = { .epoch = 2461200.5, .a = 2.9331653, .e = 0.1595019, .i = 14.62497, .node = 70.44457, .peri = 177.94629, .M = 286.85286 };
    State st; state_from_elements(&el, &st);
    double t = 2461380.5, O[3], Ov[3];
    Site geo; site_from_geodetic(&geo, "500", 0, 0, 0); geo.rcos = geo.rsin = 0;
    observer_helio(&geo, t, O, Ov);
    State s1; propagate(&st, t, &s1);
    MpcEll e0, e5, e7;
    mpc_ell_from_u(&s1, O, t, 0, 0.5, t - 30, &e0);
    mpc_ell_from_u(&s1, O, t, 5, 0.5, t - 30, &e5);
    mpc_ell_from_u(&s1, O, t, 7, 0.5, t - 3650, &e7);
    CHECK(e0.ok && e5.ok && e7.ok && e0.a < e5.a && e5.a < e7.a && e7.a > 10 * e7.b, "U 0: %.2f\", U 5 a un mes: %.1f\", U 7 a diez años: %.0f\" × %.0f\"",
          e0.a, e5.a, e7.a, e7.b);
    /* the major axis follows the direction of the orbit on the sky (the motion seen without the Earth's) */
    {
        double ra0, de0, ra1, de1;
        predict(&s1, O, t, &ra0, &de0, NULL, NULL);
        State s2 = s1; for (int k = 0; k < 3; k++) s2.r[k] += s1.v[k] * 0.01;
        predict(&s2, O, t, &ra1, &de1, NULL, NULL);
        double pa = fmod(atan2((ra1 - ra0) * cos(de0 * M_PI / 180), de1 - de0) * 180 / M_PI + 360, 180);
        double d = fabs(pa - e7.pa); if (d > 90) d = 180 - d;
        CHECK(d < 1, "eje mayor en la dirección de la órbita: AP %.1f° (%.1f°)", e7.pa, pa);
    }
    /* the runoff of U: the class of U 7 is 3364"..14799" per decade; ten years from the last observation, at
     * about 2 au from the Earth and 2.8 from the Sun, the sky gives roughly that times r/Δ */
    CHECK(e7.a > 1500 && e7.a < 20000, "U 7 diez años después: %.0f\" en el cielo", e7.a);

    MpcEll c0, c1;
    mpc_ell_from_ceu(&s1, O, t, 0.04, 0.0, t - 5, &c0);
    mpc_ell_from_ceu(&s1, O, t, 0.40, 0.02, t - 100, &c1);
    MpcEll c2; mpc_ell_from_ceu(&s1, O, t, 0.40, 0.02, t + 100, &c2);
    CHECK(c0.ok && fabs(c0.a - 0.04) < 1e-9 && fabs(c0.b - 0.04) < 1e-9 && fabs(c0.pa - c1.pa) < 1e-9 && c1.ok && fabs(c1.a - 2.4) < 1e-9 && c2.ok && fabs(c2.a - 2.4) < 1e-9,
          "CEU: %.2f\" (círculo, en la dirección de la órbita), 0,40 + 0,02 × 100 días = %.2f\", y lo mismo 100 días antes: %.2f\"", c0.a, c1.a, c2.a);

    /* --- from a covariance: axes and angle */
    double C[3] = { 4, 1, 0 };
    MpcEll ce; mpc_ell_from_cov(C, &ce);
    CHECK(ce.ok && fabs(ce.a - 2) < 1e-9 && fabs(ce.b - 1) < 1e-9 && fabs(ce.pa - 90) < 1e-9, "covarianza este 2\", norte 1\": %.1f × %.1f AP %.0f°", ce.a, ce.b, ce.pa);
    double C2[3] = { 2.5, 2.5, 1.5 };            /* 2" along NE, 1" along NW */
    mpc_ell_from_cov(C2, &ce);
    CHECK(ce.ok && fabs(ce.a - 2) < 1e-9 && fabs(ce.b - 1) < 1e-9 && fabs(ce.pa - 45) < 1e-9, "inclinada: %.1f × %.1f AP %.0f°", ce.a, ce.b, ce.pa);

    /* --- JPL: the JSON of sbdb.api with cov=mat, with numbers as strings as JPL writes them */
    double ep = t - 40;
    Elements e1; State se; propagate(&st, ep, &se); se.pert = 0; elements_from_state(&se, &e1);
    double P[6][6] = { { 0 } };
    double sg[6] = { 2e-7, 5e-7, 2e-2, 3e-5, 4e-5, 1e-5 };      /* e, q, tp, node, peri, i */
    for (int k = 0; k < 6; k++) P[k][k] = sg[k] * sg[k];
    P[1][2] = P[2][1] = 0.6 * sg[1] * sg[2];
    char js[8000];
    int p = snprintf(js, sizeof js,
        "{\"signature\":{\"version\":\"1.3\"},\"object\":{\"des\":\"596\",\"fullname\":\"596 Scheila (A906 DL)\",\"kind\":\"an\"},"
        "\"orbit\":{\"epoch\":\"2461200.5\",\"elements\":[{\"name\":\"e\",\"value\":\"0.15\"}],"
        "\"covariance\":{\"epoch\":\"%.1f\",\"labels\":[\"e\",\"q\",\"tp\",\"node\",\"peri\",\"i\"],\"data\":[", ep);
    for (int r = 0; r < 6; r++) {
        p += snprintf(js + p, sizeof js - p, "%s[", r ? "," : "");
        for (int k = 0; k < 6; k++) p += snprintf(js + p, sizeof js - p, "%s\"%.17g\"", k ? "," : "", P[r][k]);
        p += snprintf(js + p, sizeof js - p, "]");
    }
    p += snprintf(js + p, sizeof js - p,
        "],\"elements\":[{\"name\":\"e\",\"label\":\"e\",\"value\":\"%.17g\"},{\"name\":\"q\",\"value\":\"%.17g\"},{\"name\":\"tp\",\"value\":\"%.17g\"},"
        "{\"name\":\"om\",\"label\":\"node\",\"value\":\"%.17g\"},{\"name\":\"w\",\"label\":\"peri\",\"value\":\"%.17g\"},{\"name\":\"i\",\"value\":\"%.17g\"}]}}}",
        e1.e, e1.q, e1.T, e1.node, e1.peri, e1.i);
    SbdbOrbit so;
    int pr = sbdb_parse(js, &so, msg, sizeof msg);
    CHECK(pr == 0 && !strcmp(so.des, "596") && fabs(so.epoch - ep) < 1e-6 && fabs(so.el[1] - e1.q) < 1e-12 && fabs(so.P[1][2] - P[1][2]) < 1e-20,
          "JSON de JPL leído: %s, época %.1f %s", so.des, so.epoch, msg);
    double ra, dec, Cs[3];
    double O2[3]; observer_helio(&geo, t, O2, NULL);
    int sr = sbdb_sky(&so, O2, utc_to_tdb(t), &ra, &dec, Cs);
    double ran, den; State sp = se; sp.pert = 1; predict(&sp, O2, utc_to_tdb(t), &ran, &den, NULL, NULL);
    double dnom = hypot((ra - ran) * cos(dec * M_PI / 180), dec - den) * 3600;
    CHECK(sr == 0 && dnom < 0.01, "posición nominal desde los elementos de JPL: a %.4f\" de la misma órbita integrada", dnom);
    /* Monte Carlo: clones from the covariance, two-body over 40 days, against the linear ellipse */
    {
        double Lc[6][6] = { { 0 } };            /* Cholesky */
        for (int i = 0; i < 6; i++) for (int j = 0; j <= i; j++) {
            double s = P[i][j];
            for (int k = 0; k < j; k++) s -= Lc[i][k] * Lc[j][k];
            Lc[i][j] = i == j ? sqrt(s) : s / Lc[j][j];
        }
        double mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0; int N = 400;
        for (int s = 0; s < N; s++) {
            double z[6], q[6];
            for (int k = 0; k < 6; k++) z[k] = gauss();
            for (int i = 0; i < 6; i++) { q[i] = so.el[i]; for (int k = 0; k <= i; k++) q[i] += Lc[i][k] * z[k]; }
            Elements ec = { .epoch = ep, .a = q[1] / (1 - q[0]), .e = q[0], .i = q[5], .node = q[3], .peri = q[4] };
            double nn = 0.01720209895 / (ec.a * sqrt(ec.a)) * 180 / M_PI;
            ec.M = fmod(nn * (ep - q[2]) + 720, 360);
            State sc; state_from_elements(&ec, &sc); sc.pert = 1;
            double r2, d2; predict(&sc, O2, utc_to_tdb(t), &r2, &d2, NULL, NULL);
            double x = (r2 - ra) * cos(dec * M_PI / 180) * 3600, y = (d2 - dec) * 3600;
            mx += x; my += y; sxx += x * x; syy += y * y; sxy += x * y;
        }
        mx /= N; my /= N;
        double vx = sxx / N - mx * mx, vy = syy / N - my * my, cxy = sxy / N - mx * my;
        MpcEll lin, mc; mpc_ell_from_cov(Cs, &lin); double Cm[3] = { vx, vy, cxy }; mpc_ell_from_cov(Cm, &mc);
        double dpa = fabs(lin.pa - mc.pa); if (dpa > 90) dpa = 180 - dpa;
        CHECK(fabs(lin.a / mc.a - 1) < 0.12 && fabs(lin.b / mc.b - 1) < 0.25 && dpa < 3,
              "covarianza lineal contra 400 clones: %.2f\" × %.2f\" AP %.1f° (clones %.2f\" × %.2f\" AP %.1f°)", lin.a, lin.b, lin.pa, mc.a, mc.b, mc.pa);
    }
    {   /* a cut answer, at every length: never a crash, never a covariance */
        size_t L = strlen(js); int bad = 0;
        char *cut = malloc(L + 1);
        for (size_t k = 0; k < L; k += 7) { memcpy(cut, js, k); cut[k] = 0; SbdbOrbit x; if (!sbdb_parse(cut, &x, msg, sizeof msg)) bad++; }
        free(cut);
        CHECK(bad == 0, "respuestas cortadas en %zu lugares: ninguna se toma por buena", L / 7);
    }
    pr = sbdb_parse("{\"message\":\"specified object was not found\"}", &so, msg, sizeof msg);
    CHECK(pr != 0 && strstr(msg, "not found"), "objeto que JPL no conoce: «%s»", msg);
    pr = sbdb_parse("{\"object\":{\"des\":\"1P\",\"kind\":\"cn\"},\"orbit\":{\"covariance\":null}}", &so, msg, sizeof msg);
    CHECK(pr != 0, "un cometa no se usa: «%s»", msg);

    if (fails) { printf("\n%d fallas\n", fails); return 1; }
    printf("\nTodo bien (0 fallas)\n");
    return 0;
}
