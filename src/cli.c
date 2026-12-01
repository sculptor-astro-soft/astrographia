/* Astrographia — command line without a window.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "cli.h"
#include "frame.h"
#include "version.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *o) {
    fprintf(o,
        "Astrographia %s — astrometría de imágenes CCD. Sculptor Astro Soft, GPL v3.\n\n"
        "Uso:\n"
        "  astrographia [IMAGEN.fits ...]          abre la ventana con esas imágenes\n"
        "  astrographia --info IMAGEN.fits ...     datos de cada imagen (sin ventana)\n"
        "  astrographia --detect IMAGEN.fits ...   detecta y mide las estrellas (sin ventana)\n\n"
        "Opciones de --detect:\n"
        "  --sigma K       umbral en sigmas del fondo (5)\n"
        "  --minpix N      píxeles conectados mínimos (5)\n"
        "  --moments       centroide por momentos en lugar de ajuste gaussiano\n"
        "  --gain G        ganancia en e-/ADU si la cabecera no la trae (1)\n"
        "  --csv ARCHIVO   tabla CSV (\"-\" = salida estándar); con varias imágenes se agrega .N\n"
        "  --mid           DATE-OBS es la mitad de la exposición (por defecto, el comienzo)\n\n"
        "  --version, --help\n", AG_VERSION);
}

static void info(const Frame *f) {
    char t[40];
    printf("%s\n", f->path);
    printf("  tamaño      %d × %d  (BITPIX %d%s)\n", f->w, f->h, f->im.bitpix, f->im.nplanes > 1 ? ", varios planos: se usa el primero" : "");
    printf("  valores     mín %.1f  máx %.1f  fondo %.2f ± %.2f\n", f->min, f->max, f->bg, f->sigma);
    if (f->im.satlevel > 0) printf("  saturación  %.0f\n", f->im.satlevel);
    if (f->object[0]) printf("  objeto      %s\n", f->object);
    if (f->filter[0]) printf("  filtro      %s\n", f->filter);
    if (f->have_time) {
        fmt_iso(f->et.jd_mid, t, sizeof t, 2);
        printf("  exposición  %.3f s\n  mitad (UTC) %s   JD %.6f\n", f->et.exptime, t, f->et.jd_mid);
    } else printf("  fecha       (no está en la cabecera)\n");
    if (f->wcs.valid) {
        double ra, dec; char a[32], d[32];
        wcs_pix2sky(&f->wcs, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec);
        fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, d, sizeof d, 1);
        printf("  centro      %s %s   escala %.3f\"/px   ángulo %.2f°%s%s\n", a, d, wcs_scale(&f->wcs), wcs_rotation(&f->wcs),
               wcs_flipped(&f->wcs) ? "   espejada" : "", f->wcs.distorted ? "   (distorsión SIP/TPV ignorada)" : "");
    }
}

int cli_main(int argc, char **argv) {
    int mode = 0;   /* 1 info, 2 detect */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        if (!strcmp(argv[i], "--version")) { printf("Astrographia %s\n", AG_VERSION); return 0; }
        if (!strcmp(argv[i], "--info")) mode = 1;
        if (!strcmp(argv[i], "--detect")) mode = 2;
    }
    if (!mode) return -1;   /* not a command line call: open the window */

    DetectParams dp; detect_defaults(&dp);
    const char *csv = NULL;
    int mid = 0, nfiles = 0, bad = 0;
    char **files = calloc((size_t)argc, sizeof *files);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "--info") || !strcmp(a, "--detect")) continue;
        else if (!strcmp(a, "--sigma") && more) dp.kappa = atof(argv[++i]);
        else if (!strcmp(a, "--minpix") && more) dp.minpix = atoi(argv[++i]);
        else if (!strcmp(a, "--gain") && more) dp.gain = atof(argv[++i]);
        else if (!strcmp(a, "--csv") && more) csv = argv[++i];
        else if (!strcmp(a, "--moments")) dp.method = CENTROID_MOMENTS;
        else if (!strcmp(a, "--mid")) mid = 1;
        else if (a[0] == '-' && a[1] == '-') { fprintf(stderr, "astrographia: opción desconocida %s\n\n", a); usage(stderr); free(files); return 2; }
        else files[nfiles++] = argv[i];
    }
    if (!nfiles) { usage(stderr); free(files); return 2; }
    if (dp.kappa <= 0 || dp.minpix < 1) { fprintf(stderr, "astrographia: --sigma y --minpix deben ser positivos\n"); free(files); return 2; }

    for (int i = 0; i < nfiles; i++) {
        char err[512], warn[512];
        Frame *f = frame_open(files[i], mid, err, sizeof err, warn, sizeof warn);
        if (!f) { fprintf(stderr, "astrographia: %s: %s\n", files[i], err); bad++; continue; }
        if (warn[0]) fprintf(stderr, "astrographia: %s: aviso: %s\n", files[i], warn);
        if (mode == 1) info(f);
        else {
            if (frame_detect(f, &dp)) { fprintf(stderr, "astrographia: %s: sin memoria para detectar\n", files[i]); bad++; frame_free(f); continue; }
            if (csv) {
                char path[4096];
                if (nfiles > 1 && strcmp(csv, "-")) snprintf(path, sizeof path, "%s.%d", csv, i + 1);
                else snprintf(path, sizeof path, "%s", csv);
                if (frame_write_csv(f, path)) { fprintf(stderr, "astrographia: no se pudo escribir %s\n", path); bad++; }
            }
            if (!csv || strcmp(csv, "-")) {
                printf("%s: %d estrellas, FWHM mediana %.2f px\n", f->name, f->nstars, f->fwhm);
                if (!csv) {
                    printf("     n          x          y        flujo   FWHM     SNR  marcas\n");
                    for (int k = 0; k < f->nstars; k++) {
                        const Star *s = &f->stars[k];
                        printf("%6d %10.3f %10.3f %12.1f %6.2f %7.1f  %s%s%s%s\n", k + 1, s->x + 1, s->y + 1, s->flux, s->fwhm, s->snr,
                               s->flags & STAR_SATURATED ? "S" : "", s->flags & STAR_EDGE ? "B" : "",
                               s->flags & STAR_ELONGATED ? "E" : "", s->flags & STAR_NOFIT ? "G" : "");
                    }
                }
            }
        }
        frame_free(f);
    }
    free(files);
    return bad ? 1 : 0;
}
