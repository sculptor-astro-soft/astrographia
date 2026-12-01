/* Astrographia — tests of the MPC report formats. GPL v3 or later. */
#include "../src/report.h"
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
    printf("\n%s (%d fallas)\n", fails ? "HAY FALLAS" : "Todo bien", fails);
    return fails ? 1 : 0;
}
