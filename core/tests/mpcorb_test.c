/* Known asteroids: parsing of MPCORB / astorb, conversion, search, against JPL Horizons. */
#include "../mpcorb.h"
#include "../orbit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>
#include <time.h>

static int fails = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok    "); } else { printf("  FALLA "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static double hms(int h, int m, double s) { return (h + m / 60.0 + s / 3600.0) * 15; }
static double dms(int sg, int d, int m, double s) { return sg * (d + m / 60.0 + s / 3600.0); }
static double sep_arcsec(double r1, double d1, double r2, double d2) {
    double dr = (r1 - r2) * cos(d1 * M_PI / 180), dd = d1 - d2;
    return hypot(dr, dd) * 3600;
}

/* an MPCORB line with the columns of the MPC */
static void mpcorb_line(char *L, const char *packed, double H, double G, const char *epoch, double M, double w, double node,
                        double inc, double e, double a, const char *flags, const char *name) {
    double n = 0.9856076686 / (a * sqrt(a));
    char buf[300];
    /* columns of the MPC: U in 106, reference 108-116, obs. 118-122, opp. 124-126, arc 128-136, rms 138-141,
     * perturbers 143-149, computer 151-160, flags 162-165, name 167-194, last observation 195-202 */
    snprintf(buf, sizeof buf, "%-7s %5.2f %5.2f %-5s %9.5f  %9.5f  %9.5f  %9.5f  %9.7f %11.8f %11.7f  0 MPO000000  1234  20 1900-2026 0.50 M-v 38h MPCLINUX   %4s %-28s20261201",
             packed, H, G, epoch, M, w, node, inc, e, n, a, flags, name);
    strcpy(L, buf);
}

static MpcRec rec_from(double epoch, double a, double e, double inc, double node, double peri, double M, double H, double G, const char *name) {
    MpcRec r;
    memset(&r, 0, sizeof r);
    r.epoch = epoch; r.a = a; r.e = (float)e; r.inc = (float)inc; r.node = (float)node; r.peri = (float)peri; r.M = M;
    r.H = (float)H; r.G = (float)G;
    snprintf(r.name, sizeof r.name, "%s", name);
    return r;
}

int main(void) {
    printf("Asteroides conocidos (MPCORB)\n");

    /* --- parsing */
    char L[400];
    mpcorb_line(L, "00596", 8.92, 0.15, "K2669", 286.85286, 177.94629, 70.44457, 14.62497, 0.1595019, 2.9331653, "0000", "(596) Scheila");
    MpcRec r;
    int ok = mpcorb_parse_line(L, &r);
    CHECK(ok && r.number == 596 && !strcmp(r.name, "(596) Scheila") && fabs(r.a - 2.9331653) < 1e-7 && fabs(r.epoch - 2461200.5) < 1e-9,
          "línea MPCORB: %s, número %u, a = %.7f, época %.1f", r.name, r.number, r.a, r.epoch);
    CHECK(L[105] == '0' && !strncmp(L + 161, "0000", 4) && !strncmp(L + 166, "(596) Scheila", 13) && !strncmp(L + 194, "20261201", 8),
          "la línea de prueba tiene las columnas del MPC");
    CHECK(r.u == 0 && fabs(r.rms - 0.50) < 1e-6 && fabs(r.last_dt - (2461375.5 - 2461200.5)) < 1e-6,
          "U %d, rms %.2f\", última observación %.1f días después de la época", r.u, r.rms, r.last_dt);
    CHECK(fabs(mpc_unpack_epoch("K2671") - 2461222.5) < 1e-9 && fabs(mpc_unpack_epoch("J9611") - 2450083.5) < 1e-9, "época empaquetada (K2671, J9611)");
    mpcorb_line(L, "K10A12B", 18.3, 0.15, "K2669", 10, 20, 30, 5, 0.6, 1.4, "0803", "2010 AB12");
    ok = mpcorb_parse_line(L, &r);
    CHECK(ok && r.number == 0 && mpc_family(&r) == FAM_NEA && (r.flags & MPC_FLAG_NEO), "provisorio y NEO por las banderas (%s, flags %04x)", r.name, r.flags);
    /* astorb: number, name, … the elements from column 106 */
    char A[300];
    memset(A, ' ', sizeof A);
    memcpy(A, "   596 Scheila", 14);
    memcpy(A + 26, "E. Bowell", 9);
    memcpy(A + 42, " 8.92  0.15", 11);
    snprintf(A + 105, sizeof A - 105, " 20260609 286.852864 177.946295  70.444572 14.624969 0.15950193   2.93316534 20260601    0.04     0.00 20261201    0.05 20270301    0.07 20300101    0.07 20300101");
    ok = astorb_parse_line(A, &r);
    CHECK(ok && r.number == 596 && !strcmp(r.packed, "00596") && !strcmp(r.name, "(596) Scheila") && fabs(r.epoch - 2461200.5) < 1e-9 && fabs(r.a - 2.93316534) < 1e-8,
          "línea astorb: %s (%s), a = %.8f", r.name, r.packed, r.a);
    CHECK(fabs(r.ceu - 0.04) < 1e-6 && fabs(r.ceu_rate) < 1e-6 && fabs(r.ceu_dt - (2461375.5 - 2461200.5)) < 1e-6 && r.u == -1,
          "CEU del astorb: %.2f\" + %.2f\"/día desde %.1f días después de la época", r.ceu, r.ceu_rate, r.ceu_dt);

    /* --- conversion and opening, with a file of three orbits */
    FILE *f = fopen("/tmp/ag_mpcorb_test.dat", "w");
    fprintf(f, "MINOR PLANET CENTER ORBIT DATABASE (MPCORB)\nheader text\n----------------------------------------------------\n");
    mpcorb_line(L, "00596", 8.92, 0.15, "K2669", 286.85286, 177.94629, 70.44457, 14.62497, 0.1595019, 2.9331653, "0000", "(596) Scheila");
    fprintf(f, "%s\n", L);
    mpcorb_line(L, "00433", 10.40, 0.46, "K2669", 62.51146, 178.91813, 304.26797, 10.82854, 0.2228780, 1.4582437, "0804", "(433) Eros");
    fprintf(f, "%s\n\n", L);
    mpcorb_line(L, "K10A12B", 18.3, 0.15, "K2669", 10, 20, 30, 5, 0.6, 1.4, "0803", "2010 AB12");
    fprintf(f, "%s\n", L);
    fclose(f);
    char msg[256];
    long n = mpcorb_convert("/tmp/ag_mpcorb_test.dat", "/tmp/ag_mpcorb_test.bin", NULL, NULL, msg, sizeof msg);
    MpcDb db;
    int op = n == 3 ? mpcorb_open(&db, "/tmp/ag_mpcorb_test.bin", msg, sizeof msg) : -1;
    CHECK(n == 3 && op == 0 && db.n == 3 && !strcmp(db.source, "MPCORB") && fabs(db.epoch - 2461200.5) < 1e-9, "conversión: %ld órbitas, fuente %s %s", n, op ? "-" : db.source, msg);
    if (op == 0) mpcorb_close(&db);
    /* el .gz lo arma el comando gzip; donde no está (Windows) esta comprobación se saltea */
    if (system("gzip -kf /tmp/ag_mpcorb_test.dat") == 0) {
        n = mpcorb_convert("/tmp/ag_mpcorb_test.dat.gz", "/tmp/ag_mpcorb_test2.bin", NULL, NULL, msg, sizeof msg);
        CHECK(n == 3, "conversión desde .gz: %ld órbitas %s", n, msg);
    } else printf("  (sin el comando gzip: no se prueba la conversión desde .gz)\n");

    /* --- places against JPL Horizons (geocentric, astrometric). Elements of JPL at 2026-06-30. */
    MpcRec R[3];
    R[0] = rec_from(2461200.5, 2.933165339758264, .1595019297252386, 14.62496924781335, 70.44457181902852, 177.9462948059539, 286.8528643791634, 8.92, 0.15, "(596) Scheila");
    R[1] = rec_from(2461200.5, 1.458243716760167, .2228779627700761, 10.82854410314273, 304.2679713350896, 178.9181319135911, 62.51145501986792, 10.40, 0.46, "(433) Eros");
    R[2] = R[0];
    MpcDb fake;
    memset(&fake, 0, sizeof fake);
    fake.rec = R; fake.n = 2;
    Site geo;
    memset(&geo, 0, sizeof geo);
    /* rate and position angle from the places one hour later in Horizons */
    struct { const char *what; int obj; int y, mo, d, h, mi, s; double ra, dec, mag, tol, ra2, dec2; } T[] = {
        { "Scheila 2026-12-06 (5 meses de la época)", 0, 2026, 12, 6, 0, 0, 0, hms(14, 15, 24.41), dms(-1, 3, 44, 46.4), 14.372, 1.0,
          hms(14, 15, 28.39), dms(-1, 3, 45, 8.7) },
        { "Scheila 2010-12-14 (16 años antes)", 0, 2010, 12, 14, 7, 2, 28, hms(9, 58, 53.78), dms(1, 28, 21, 32.8), 14.246, 120,
          hms(9, 58, 54.33), dms(1, 28, 21, 47.1) },
        { "Eros 2012-01-31, 0,18 ua de la Tierra (14 años antes)", 1, 2012, 1, 31, 0, 0, 0, hms(10, 33, 19.00), dms(-1, 4, 48, 23.0), 7.799, 600,
          hms(10, 33, 16.38), dms(-1, 4, 51, 4.1) },
    };
    for (int k = 0; k < 3; k++) {
        int y = T[k].y, mo = T[k].mo;
        if (mo <= 2) { y--; mo += 12; }
        int a = y / 100, b = 2 - a + a / 4;
        double jd = floor(365.25 * (y + 4716)) + floor(30.6001 * (mo + 1)) + T[k].d + b - 1524.5 + (T[k].h + T[k].mi / 60.0 + T[k].s / 3600.0) / 24;
        MpcQuery q;
        memset(&q, 0, sizeof q);
        q.jd_utc = jd;
        observer_helio(&geo, jd, q.O, q.Ov);
        q.ra0 = T[k].ra; q.dec0 = T[k].dec; q.radius = 0.5; q.mag_lim = 99;
        MpcHit *h = NULL;
        int nh = mpcorb_search(&fake, &q, &h, NULL, NULL);
        const MpcHit *x = NULL;
        for (int i = 0; i < nh; i++) if (h[i].rec == &R[T[k].obj]) x = &h[i];
        double d = x ? sep_arcsec(x->ra, x->dec, T[k].ra, T[k].dec) : 1e9;
        double dx = (T[k].ra2 - T[k].ra) * cos(T[k].dec * M_PI / 180), dy = T[k].dec2 - T[k].dec;
        double rate = hypot(dx, dy) * 60, pa = fmod(atan2(dx, dy) * 180 / M_PI + 360, 360);
        CHECK(x && d < T[k].tol && fabs(x->mag - T[k].mag) < 0.15 && fabs(x->rate - rate) < 0.03 * rate + 0.01 && fabs(x->pa - pa) < 2,
              "%s: %.1f\" de Horizons, V %.2f (%.2f), %.2f\"/min (%.2f) AP %.0f° (%.0f°)",
              T[k].what, d, x ? x->mag : NAN, T[k].mag, x ? x->rate : NAN, rate, x ? x->pa : NAN, pa);
        free(h);
    }

    /* --- speed: a million and a half orbits of the main belt */
    size_t N = 1500000;
    MpcRec *big = malloc(N * sizeof *big);
    srand(7);
    for (size_t i = 0; i < N; i++) {
        double u = rand() / (double)RAND_MAX;
        big[i] = rec_from(2461200.5, 2.1 + 1.2 * u, 0.25 * (double)rand() / (double)RAND_MAX, 20.0 * rand() / (double)RAND_MAX,
                          360.0 * rand() / (double)RAND_MAX, 360.0 * rand() / (double)RAND_MAX, 360.0 * rand() / (double)RAND_MAX,
                          10 + 9.0 * rand() / (double)RAND_MAX, 0.15, "x");
    }
    MpcDb bdb;
    memset(&bdb, 0, sizeof bdb);
    bdb.rec = big; bdb.n = N;
    MpcQuery q;
    memset(&q, 0, sizeof q);
    q.jd_utc = 2461380.5;
    observer_helio(&geo, q.jd_utc, q.O, q.Ov);
    q.ra0 = hms(14, 15, 24); q.dec0 = -3.7; q.radius = 0.3; q.mag_lim = 19;
    clock_t c0 = clock();
    MpcHit *h = NULL;
    int nh = mpcorb_search(&bdb, &q, &h, NULL, NULL);
    double sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
    CHECK(nh >= 0 && sec < 3, "1,5 millones de órbitas, campo de 0,3°, V < 19: %d en %.2f s (5 meses de la época)", nh, sec);
    free(h);
    q.jd_utc = 2459000.5;                     /* six years earlier: more margin, more integrations */
    observer_helio(&geo, q.jd_utc, q.O, q.Ov);
    c0 = clock();
    nh = mpcorb_search(&bdb, &q, &h, NULL, NULL);
    sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
    CHECK(nh >= 0, "lo mismo 6 años antes de la época: %d en %.2f s", nh, sec);
    free(h);
    free(big);

    printf("\n%s (%d fallas)\n", fails ? "HAY FALLAS" : "Todo bien", fails);
    return fails ? 1 : 0;
}
