/* Astrographia — tests of the MPC report formats. GPL v3 or later. */
#include "../src/report.h"
#include "../src/obsparse.h"
#include "../core/timeconv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, ...) do { if (cond) printf("  ok    "); else { printf("  FALLA "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

int main(void) {
    printf("Designaciones empaquetadas\n");
    struct { const char *in, *out; } T[] = {
        { "596", "00596       " }, { "100596", "A0596       " }, { "620000", "~0000       " },
        { "2010 AB12", "     K10A12B" }, { "1995 XA", "     J95X00A" }, { "2008 TC325", "     K08TW5C" }, { "ASTRO1", "     ASTRO1 " }, { "objeto#1", "     objeto1" },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        char p[13]; mpc_pack(T[i].in, p);
        CHECK(!strcmp(p, T[i].out), "%-10s -> [%s]", T[i].in, p);
    }
    printf("Renglón de 80 columnas\n");
    Config c; config_defaults(&c);
    snprintf(c.mpc_code, sizeof c.mpc_code, "844");
    Meas m; memset(&m, 0, sizeof m);
    snprintf(m.desig, sizeof m.desig, "596");
    m.jd = jd_from_cal(2010, 12, 14, 7, 2, 28);
    m.ra = 149.724333; m.dec = 28.359889; m.mag = 14.2; snprintf(m.band, sizeof m.band, "R");
    char *buf = NULL; size_t len = 0;
    FILE *o = open_memstream(&buf, &len);
    report_mpc80(o, &c, &m, 1, "Gaia-DR3");
    fclose(o);
    char *line = strstr(buf, "00596");
    char *nl = line ? strchr(line, '\n') : NULL;
    int L = line && nl ? (int)(nl - line) : -1;
    CHECK(L == 80, "largo %d", L);
    if (L == 80) {
        printf("        %.80s\n", line);
        CHECK(line[14] == 'C', "columna 15: C (CCD)");
        CHECK(!strncmp(line + 15, "2010 12 14.29338", 16), "columnas 16-31: fecha [%.16s]", line + 15);
        CHECK(!strncmp(line + 32, "09 58 53.84", 11), "columnas 33-43: AR [%.11s]", line + 32);
        CHECK(!strncmp(line + 44, "+28 21 35.6", 11), "columnas 45-55: Dec [%.11s]", line + 44);
        CHECK(!strncmp(line + 65, "14.2 R", 6), "columnas 66-71: magnitud y banda [%.6s]", line + 65);
        CHECK(!strncmp(line + 77, "844", 3), "columnas 78-80: código");
    }
    free(buf);

    printf("Designaciones desempaquetadas\n");
    struct { const char *in, *out; } U[] = {
        { "00596       ", "596" }, { "A0596       ", "100596" }, { "~0000       ", "620000" }, { "     K10A12B", "2010 AB12" },
        { "     J95X00A", "1995 XA" }, { "     K08TW5C", "2008 TC325" }, { "0001P       ", "1P" }, { "    CJ95O010", "C/1995 O1" },
        { "    PK19B01a", "P/2019 B1-A" }, { "     PLS2040", "2040 P-L" }, { "     T1S3138", "3138 T-1" }, { "     objeto1", "objeto1" },
    };
    for (size_t i = 0; i < sizeof U / sizeof U[0]; i++) {
        char d[32]; mpc_unpack(U[i].in, d, sizeof d);
        CHECK(!strcmp(d, U[i].out), "[%s] -> %s", U[i].in, d);
    }
    for (size_t i = 0; i < 7; i++) {
        char p[13], d[32]; mpc_pack(T[i].in, p); mpc_unpack(p, d, sizeof d);
        CHECK(!strcmp(d, T[i].in), "ida y vuelta %s", T[i].in);
    }

    printf("Lectura de reportes\n");
    Meas mm[3];
    for (int i = 0; i < 3; i++) {
        mm[i] = m;
        snprintf(mm[i].desig, sizeof mm[i].desig, i == 2 ? "2010 AB12" : "596");
        mm[i].jd = m.jd + i * 0.01; mm[i].ra = 149.724333 + i * 0.001; mm[i].dec = -28.359889 - i * 0.002;
        mm[i].sig_ra = 0.2; mm[i].sig_dec = 0.3; mm[i].snr = 40;
    }
    const char *f80 = "/tmp/ag_rt80.txt", *fad = "/tmp/ag_rtades.psv";
    o = fopen(f80, "w"); report_mpc80(o, &c, mm, 3, "Gaia-DR3");
    fputs("00433         S2010 12 14.29338 09 58 53.84 +28 21 35.6          14.2 R      C51\n", o);
    fclose(o);
    o = fopen(fad, "w"); report_ades(o, &c, mm, 3, "Gaia3"); fclose(o);
    for (int k = 0; k < 2; k++) {
        Obs *ob = NULL; int n = 0, cap = 0, sk = 0; char err[256] = "";
        int r = obs_read_file(k ? fad : f80, &ob, &n, &cap, &sk, err, sizeof err);
        CHECK(r == 3, "%s: %d observaciones %s", k ? "ADES" : "80 columnas", r, err);
        if (r == 3) {
            CHECK(!strcmp(ob[0].desig, "596") && !strcmp(ob[2].desig, "2010 AB12"), "designaciones %s, %s", ob[0].desig, ob[2].desig);
            double tol = k ? 1e-6 : 0.01 / 3600 * 15;
            CHECK(fabs(ob[1].ra - mm[1].ra) < tol && fabs(ob[1].dec - mm[1].dec) < 0.06 / 3600, "posición %.7f %.7f", ob[1].ra, ob[1].dec);
            CHECK(fabs(ob[1].jd_utc - mm[1].jd) < (k ? 1e-6 : 1e-5), "fecha");
            CHECK(!strcmp(ob[1].code, "844") && ob[1].band == 'R' && fabs(ob[1].mag - 14.2) < 0.01, "código, banda y magnitud");
            const char **names; int no = obs_objects(ob, n, &names);
            CHECK(no == 2, "%d objetos", no);
            free(names);
        }
        if (!k) CHECK(sk == 1, "renglón de satélite salteado");
        free(ob);
    }
    printf("\n%s (%d fallas)\n", fails ? "HAY FALLAS" : "Todo bien", fails);
    return fails ? 1 : 0;
}
