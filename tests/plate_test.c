/* What counts as a plate solution, and what as calibrated (no files, no GTK). */
#include "../src/frame.h"
#include "../src/platelog.h"
#include "../core/wcs.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c, ...) do { if (c) printf("  ok    "); else { printf("  FALLA "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static void wcs_header(Header *h) {
    hdr_init(h);
    hdr_set_str(h, "CTYPE1", "RA---TAN", NULL); hdr_set_str(h, "CTYPE2", "DEC--TAN", NULL);
    hdr_set_double(h, "CRVAL1", 149.72, NULL); hdr_set_double(h, "CRVAL2", 28.36, NULL);
    hdr_set_double(h, "CRPIX1", 765.5, NULL); hdr_set_double(h, "CRPIX2", 510.5, NULL);
    hdr_set_double(h, "CD1_1", -2.9e-4, NULL); hdr_set_double(h, "CD1_2", 0, NULL);
    hdr_set_double(h, "CD2_1", 0, NULL); hdr_set_double(h, "CD2_2", 2.9e-4, NULL);
}

int main(void) {
    printf("Solución de placa y calibración\n");
    Frame f; memset(&f, 0, sizeof f);
    f.w = 1530; f.h = 1020;
    wcs_header(&f.im.hdr);
    wcs_from_header(&f.im.hdr, &f.wcs);
    CHECK(f.wcs.valid && !frame_plate_from_header(&f) && !f.solved, "un WCS solo (de la cámara o del apuntado), sin señal de haberse resuelto, no cuenta como placa: %s", f.solve_msg);
    hdr_set_int(&f.im.hdr, "ASTGNREF", 0, NULL);
    CHECK(!frame_plate_from_header(&f) && !f.solved, "ni con ASTGNREF = 0");
    /* the solutions of other programs, as they leave their mark */
    {
        static const char *const mark[][2] = {
            { "HISTORY", "Created by the Astrometry.net suite." }, { "HISTORY", "Solved by ASTAP." },
            { "HISTORY", "PinPoint plate solution" }, { "HISTORY", "ImageSolver: plate solved" }, { NULL, NULL } };
        for (int i = 0; mark[i][0]; i++) {
            Frame g; memset(&g, 0, sizeof g); g.w = 1530; g.h = 1020;
            wcs_header(&g.im.hdr);
            char c[81]; snprintf(c, sizeof c, "%-8s%-72s", mark[i][0], mark[i][1]);
            hdr_append_raw(&g.im.hdr, c);
            wcs_from_header(&g.im.hdr, &g.wcs);
            CHECK(frame_plate_from_header(&g) && g.solved, "placa de otro programa («%s»): de %s", mark[i][1], g.plate_by);
            hdr_free(&g.im.hdr);
        }
        Frame g; memset(&g, 0, sizeof g); g.w = 1530; g.h = 1020;
        wcs_header(&g.im.hdr);
        char c[81]; snprintf(c, sizeof c, "%-8s= %20s / %-47s", "PLTSOLVD", "T", "plate solved");
        hdr_append_raw(&g.im.hdr, c);
        wcs_from_header(&g.im.hdr, &g.wcs);
        CHECK(frame_plate_from_header(&g) && g.solved, "PLTSOLVD = T (MaxIm, ASTAP, Siril): de %s", g.plate_by);
        hdr_free(&g.im.hdr);
        memset(&g, 0, sizeof g); g.w = 1530; g.h = 1020;
        wcs_header(&g.im.hdr);
        snprintf(c, sizeof c, "%-8s= %20s / %-47s", "PLTSOLVD", "F", "");
        hdr_append_raw(&g.im.hdr, c);
        wcs_from_header(&g.im.hdr, &g.wcs);
        CHECK(!frame_plate_from_header(&g) && !g.solved, "PLTSOLVD = F: no");
        hdr_free(&g.im.hdr);
    }
    hdr_set_int(&f.im.hdr, "ASTGNREF", 41, NULL); hdr_set_double(&f.im.hdr, "ASTGRMSA", 0.09, NULL); hdr_set_double(&f.im.hdr, "ASTGRMSD", 0.13, NULL);
    CHECK(frame_plate_from_header(&f) && f.solved && f.plate.nref == 41, "la placa reducida por Astrographia sí: %d estrellas, rms %.2f\"", f.plate.nref, f.plate.rms_ra);
    hdr_free(&f.im.hdr);

    Header h; hdr_init(&h);
    CHECK(frame_uncalibrated(frame_calibration(&h)), "sin nada en la cabecera: sin calibrar");
    hdr_set_str(&h, "OVERSCAN", "[1025:1056,1:1024] with mean=402.1", NULL);
    hdr_set_str(&h, "FLATCOR", "flat_R.fits", NULL);
    CHECK(!frame_uncalibrated(frame_calibration(&h)), "overscan + flat (IRAF ccdproc): calibrada");
    hdr_free(&h); hdr_init(&h);
    hdr_set_str(&h, "CALSTAT", "DF", NULL);
    CHECK(!frame_uncalibrated(frame_calibration(&h)), "MaxIm: dark y flat: calibrada");
    hdr_set_str(&h, "CALSTAT", "D", NULL);
    CHECK(frame_uncalibrated(frame_calibration(&h)), "MaxIm: solo dark: sin calibrar (falta el flat)");
    hdr_free(&h);

    if (fails) { printf("\n%d fallas\n", fails); return 1; }
    printf("\nTodo bien (0 fallas)\n");
    return 0;
}
