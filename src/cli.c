/* Astrographia — command line without a window.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "cli.h"
#include "frame.h"
#include "version.h"
#include "config.h"
#include "reduce.h"

#include <glib.h>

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
        "  astrographia --detect IMAGEN.fits ...   detecta y mide las estrellas (sin ventana)\n"
        "  astrographia --solve IMAGEN.fits ...    reduce la placa contra el catálogo (sin ventana)\n"
        "  astrographia --import-cfg ARCHIVO.cfg   toma la configuración de Astrometrica\n\n"
        "Opciones de --detect:\n"
        "  --sigma K       umbral en sigmas del fondo (5)\n"
        "  --minpix N      píxeles conectados mínimos (5)\n"
        "  --moments       centroide por momentos en lugar de ajuste gaussiano\n"
        "  --gain G        ganancia en e-/ADU si la cabecera no la trae (1)\n"
        "  --csv ARCHIVO   tabla CSV (\"-\" = salida estándar); con varias imágenes se agrega .N\n"
        "  --mid           DATE-OBS es la mitad de la exposición (por defecto, el comienzo)\n\n"
        "Opciones de --solve (lo demás sale de ~/.config/astrographia/astrographia.ini):\n"
        "  --order N       orden del ajuste de placa: 1, 2 o 3\n"
        "  --uast DIR      catálogo: paquetes Gaia de Uranographia en DIR\n"
        "  --catalog F     catálogo: tabla CSV/TSV con AR y Dec en grados y magnitud\n"
        "  --center \"AR DEC\"  centro aproximado si la cabecera no lo trae (\"09 58 53 +28 21 35\")\n"
        "  --refs          lista las estrellas de referencia con sus residuos\n\n"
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
        if (!strcmp(argv[i], "--solve")) mode = 3;
        if (!strcmp(argv[i], "--import-cfg")) mode = 4;
    }
    if (!mode) return -1;   /* not a command line call: open the window */

    Config cfg; config_defaults(&cfg);
    char cfgpath[1024];
    snprintf(cfgpath, sizeof cfgpath, "%s/astrographia/astrographia.ini", g_get_user_config_dir());
    config_load(&cfg, cfgpath);
    DetectParams dp;
    if (mode >= 3) config_detect_params(&cfg, &dp); else detect_defaults(&dp);
    const char *csv = NULL, *center = NULL;
    int mid = mode >= 3 ? cfg.date_is_mid : 0, nfiles = 0, bad = 0, show_refs = 0;
    char **files = calloc((size_t)argc, sizeof *files);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "--info") || !strcmp(a, "--detect") || !strcmp(a, "--solve") || !strcmp(a, "--import-cfg")) continue;
        else if (!strcmp(a, "--order") && more) cfg.order = atoi(argv[++i]);
        else if (!strcmp(a, "--uast") && more) { cfg.cat_kind = CAT_UAST; snprintf(cfg.uast_dir, sizeof cfg.uast_dir, "%s", argv[++i]); }
        else if (!strcmp(a, "--catalog") && more) { cfg.cat_kind = CAT_CSV; snprintf(cfg.csv_path, sizeof cfg.csv_path, "%s", argv[++i]); }
        else if (!strcmp(a, "--center") && more) center = argv[++i];
        else if (!strcmp(a, "--refs")) show_refs = 1;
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
    if (mode == 4) {
        char notes[1024];
        int n = config_import_astrometrica(&cfg, files[0], notes, sizeof notes);
        if (n < 0) fprintf(stderr, "astrographia: no se pudo leer %s\n", files[0]);
        free(files);
        if (n < 0) return 1;
        if (config_save(&cfg, cfgpath)) { fprintf(stderr, "astrographia: no se pudo escribir %s\n", cfgpath); return 1; }
        printf("%d valores tomados de Astrometrica y guardados en %s\n%s", n, cfgpath, notes);
        return 0;
    }
    if (cfg.order < 1 || cfg.order > 3) { fprintf(stderr, "astrographia: --order debe ser 1, 2 o 3\n"); free(files); return 2; }
    double hint[2]; int have_hint = 0;
    if (center) {
        char *sp = strpbrk(center + 1, "+-");
        if (sp && parse_sexa(center, &hint[0]) && parse_sexa(sp, &hint[1])) {
            if (strchr(center, ' ') && strchr(center, ' ') < sp) hint[0] *= 15;   /* sexagesimal RA: hours */
            have_hint = 1;
        } else { fprintf(stderr, "astrographia: no entiendo --center \"%s\"\n", center); free(files); return 2; }
    }
    CatCache cc; catcache_init(&cc);
    if (dp.kappa <= 0 || dp.minpix < 1) { fprintf(stderr, "astrographia: --sigma y --minpix deben ser positivos\n"); free(files); return 2; }

    for (int i = 0; i < nfiles; i++) {
        char err[512], warn[512];
        Frame *f = frame_open(files[i], mid, err, sizeof err, warn, sizeof warn);
        if (!f) { fprintf(stderr, "astrographia: %s: %s\n", files[i], err); bad++; continue; }
        if (warn[0]) fprintf(stderr, "astrographia: %s: aviso: %s\n", files[i], warn);
        if (mode == 1) info(f);
        else if (mode == 3) {
            frame_retime(f, mid, cfg.time_offset);
            char msg[400];
            if (reduce_frame(f, &cfg, &cc, have_hint ? hint : NULL, msg, sizeof msg)) {
                fprintf(stderr, "astrographia: %s: %s\n", f->name, msg); bad++;
            } else {
                const Plate *pl = &f->plate;
                double ra, dec; char a[32], d[32], t[48];
                plate_pix2sky(pl, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec);
                fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, d, sizeof d, 1);
                fmt_iso(f->et.jd_mid, t, sizeof t, 1);
                printf("%s  %s UTC\n  %s\n  centro %s %s   escala %.4f\"/px   ángulo %.2f°%s   catálogo %s\n",
                       f->name, t, msg, a, d, pl->scale, pl->rotation, pl->flipped ? "   espejada" : "", cc.cat.name);
                if (pl->nzp) printf("  punto cero %.2f ± %.2f (%s, %d estrellas)\n", pl->zp, pl->zp_sig, cc.cat.mag_band, pl->nzp);
                if (show_refs) {
                    printf("     n        x        y    mag   dAR\"  dDec\"\n");
                    for (int k = 0; k < f->nrefs; k++) {
                        const RefStar *r = &f->refs[k];
                        printf("%6d %8.2f %8.2f %6.2f %6.2f %6.2f  %s%s\n", k + 1, r->x + 1, r->y + 1, r->mag, r->dra, r->ddec,
                               r->used ? "" : "rechazada", r->saturated ? " saturada" : "");
                    }
                }
            }
        } else {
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
    catcache_free(&cc);
    return bad ? 1 : 0;
}
