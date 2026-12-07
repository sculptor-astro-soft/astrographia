/* Astrographia — command line without a window.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "cli.h"
#include "frame.h"
#include "version.h"
#include "config.h"
#include "reduce.h"
#include "platelog.h"
#include "orbreport.h"
#include "astfield.h"
#include "obsparse.h"
#include "../core/timeconv.h"
#include "../core/wcs.h"
#include "i18n.h"

#include <glib.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *o) {
    fprintf(o,
        _("Astrographia %s — astrometría de imágenes CCD. Sculptor Astro Soft, GPL v3.\n\n"
        "Uso:\n"
        "  astrographia [IMAGEN.fits ...]          abre la ventana con esas imágenes\n"
        "  astrographia --info IMAGEN.fits ...     datos de cada imagen (sin ventana)\n"
        "  astrographia --detect IMAGEN.fits ...   detecta y mide las estrellas (sin ventana)\n"
        "  astrographia --solve IMAGEN.fits ...    reduce la placa contra el catálogo (sin ventana)\n"
        "  astrographia --import-cfg ARCHIVO.cfg   toma la configuración de Astrometrica\n"
        "  astrographia --fix-header IMAGEN.fits ...  lista lo que se puede completar o corregir en la cabecera\n"
        "  astrographia --asteroids IMAGEN.fits ...   los asteroides conocidos en el campo de cada imagen (hace falta WCS)\n"
        "  astrographia --update-asteroids          descarga y prepara las órbitas de los asteroides (MPCORB del MPC)\n\n"
        "Opciones de --asteroids: --mag M (magnitud límite V, 19 por omisión), --orbit F.agorb (también una órbita propia),\n"
        "  --ellipses (las elipses de incertidumbre: U, CEU y covarianza), --sigma 1|3, --jpl (pide la covarianza a JPL).\n"
        "Opciones de --update-asteroids: --source mpcorb|nea|astorb, --file F (un archivo ya descargado, también .gz),\n"
        "  --uncertainties (de ese archivo se guardan solo las incertidumbres, para las elipses de la otra fuente).\n\n"
        "Opciones de --fix-header (el sitio, el observador y el equipo salen de la configuración):\n"
        "  --apply         escribe los cambios en las cabeceras (los píxeles no se tocan)\n"
        "  --backup        antes guarda una copia de cada archivo (.bak)\n"
        "  --only K1,K2    solo esas palabras clave (\"AIRMASS,JD-HELIO\")\n\n"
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
        "  --refs          lista las estrellas de referencia con sus residuos\n"
        "  --log ARCHIVO   agrega la reducción al registro (como el .log de Astrometrica)\n"
        "  --wcs           guarda la placa como WCS (TAN-SIP) en la cabecera de cada imagen (si ya traía un WCS, se\n"
        "                  actualiza siempre)\n"
        "  --uncalibrated  reduce también las imágenes sin calibrar (mejor calibrarlas antes con Photometria)\n\n"
        "Opciones de --orbit:\n"
        "  --object D      el objeto (\"596\", \"2010 AB12\", una designación temporal); si no, el de más posiciones\n"
        "  --list          sólo lista los objetos de los reportes\n"
        "  --ephem FECHA   comienzo de las efemérides (\"2026-12-02 03:00\"); si no, la noche siguiente\n"
        "  --step H        paso en horas (24)       --n N   renglones (7)\n"
        "  --code XXX      código del lugar para las efemérides (si no, el propio de la configuración)\n"
        "  --obscodes      vuelve a bajar del MPC la lista de códigos de observatorio\n"
        "  --out ARCHIVO   escribe el informe en un archivo\n\n"
        "  --version, --help\n"), AG_VERSION);
}

static void info(const Frame *f) {
    char t[40];
    printf("%s\n", f->path);
    printf(_("  tamaño      %d × %d  (BITPIX %d%s)\n"), f->w, f->h, f->im.bitpix, f->im.nplanes > 1 ? _(", varios planos: se usa el primero") : "");
    printf(_("  valores     mín %.1f  máx %.1f  fondo %.2f ± %.2f\n"), f->min, f->max, f->bg, f->sigma);
    if (f->im.satlevel > 0) printf(_("  saturación  %.0f\n"), f->im.satlevel);
    if (f->object[0]) printf(_("  objeto      %s\n"), f->object);
    if (f->filter[0]) printf(_("  filtro      %s\n"), f->filter);
    { char ct[64]; frame_cal_text(f->cal, ct, sizeof ct); printf(_("  calibración %s%s\n"), ct, f->cal & CAL_KNOWN ? "" : _(" (la cabecera no lo dice)")); }
    if (f->have_time) {
        fmt_iso(f->et.jd_mid, t, sizeof t, 2);
        printf(_("  exposición  %.3f s\n  mitad (UTC) %s   JD %.6f\n"), f->et.exptime, t, f->et.jd_mid);
    } else printf(_("  fecha       (no está en la cabecera)\n"));
    if (f->wcs.valid) {
        double ra, dec; char a[32], d[32];
        wcs_pix2sky(&f->wcs, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec);
        fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, d, sizeof d, 1);
        printf(_("  centro      %s %s   escala %.3f\"/px   ángulo %.2f°%s%s\n"), a, d, wcs_scale(&f->wcs), wcs_rotation(&f->wcs),
               wcs_flipped(&f->wcs) ? _("   espejada") : "", f->wcs.distorted ? _("   (distorsión SIP/TPV ignorada)") : "");
    }
}

static int parse_when(const char *s, double *jd) {
    int y, mo, d, h = 0, mi = 0;
    double sec = 0;
    if (!strcmp(s, "now") || !strcmp(s, "ahora")) {
        GDateTime *n = g_date_time_new_now_utc();
        *jd = jd_from_cal(g_date_time_get_year(n), g_date_time_get_month(n), g_date_time_get_day_of_month(n),
                          g_date_time_get_hour(n), g_date_time_get_minute(n), g_date_time_get_seconds(n));
        g_date_time_unref(n);
        return 1;
    }
    int k = sscanf(s, "%d-%d-%d%*[ T]%d:%d:%lf", &y, &mo, &d, &h, &mi, &sec);
    if (k < 3) return 0;
    *jd = jd_from_cal(y, mo, d, h, mi, sec);
    return 1;
}

static int cli_orbit(int argc, char **argv, const Config *cfg) {
    const char *object = NULL, *when = NULL, *code = NULL, *out = NULL;
    double step = 24;
    int rows = 7, list = 0, refresh = 0, nfiles = 0;
    char **files = calloc((size_t)argc, sizeof *files);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "--orbit")) continue;
        else if (!strcmp(a, "--object") && more) object = argv[++i];
        else if (!strcmp(a, "--ephem") && more) when = argv[++i];
        else if (!strcmp(a, "--step") && more) step = atof(argv[++i]);
        else if (!strcmp(a, "--n") && more) rows = atoi(argv[++i]);
        else if (!strcmp(a, "--code") && more) code = argv[++i];
        else if (!strcmp(a, "--out") && more) out = argv[++i];
        else if (!strcmp(a, "--list")) list = 1;
        else if (!strcmp(a, "--obscodes")) refresh = 1;
        else if (a[0] == '-' && a[1] == '-') { fprintf(stderr, _("astrographia: opción desconocida %s\n\n"), a); usage(stderr); free(files); return 2; }
        else files[nfiles++] = argv[i];
    }
    if (!nfiles) { fprintf(stderr, _("astrographia: --orbit necesita uno o más reportes\n")); free(files); return 2; }
    Obs *o = NULL; int n = 0, cap = 0, skipped = 0;
    for (int i = 0; i < nfiles; i++) {
        char err[512] = "";
        int r = obs_read_file(files[i], &o, &n, &cap, &skipped, err, sizeof err);
        if (r <= 0) fprintf(stderr, "astrographia: %s\n", err);
    }
    free(files);
    if (!n) { free(o); return 1; }
    if (skipped) fprintf(stderr, _("astrographia: %d renglones de satélite, radar o estación móvil no se usan\n"), skipped);
    const char **names; int no = obs_objects(o, n, &names);
    if (list) {
        for (int k = 0; k < no; k++) {
            int c = 0; double a = 1e30, b = -1e30;
            for (int i = 0; i < n; i++) if (!strcmp(o[i].desig, names[k])) { c++; a = fmin(a, o[i].jd_utc); b = fmax(b, o[i].jd_utc); }
            char t1[40], t2[40]; fmt_iso(a, t1, sizeof t1, 0); fmt_iso(b, t2, sizeof t2, 0); t1[10] = t2[10] = 0;
            printf("%-14s %4d posiciones  %s a %s\n", names[k], c, t1, t2);
        }
        free(names); free(o);
        return 0;
    }
    free(names);
    SiteList sites = { 0 };
    char err[256] = "";
    Site own; int own_ok = site_from_config(cfg, &own);
    /* the list of observatories is needed only for codes other than the own one and the geocentre */
    int need = refresh || (code && !(own_ok && !strncmp(code, own.code, 3)));
    for (int i = 0; i < n && !need; i++)
        if (strncmp(o[i].code, "500", 3) && !(own_ok && !strncmp(o[i].code, own.code, 3))) need = 1;
    if (!need) ;
    else if (obscodes_load(&sites, refresh, err, sizeof err) < 0) fprintf(stderr, _("astrographia: %s; los códigos desconocidos se toman como geocéntricos\n"), err);
    else if (err[0]) fprintf(stderr, _("astrographia: %s (se usa la lista guardada)\n"), err);
    OrbitJob j;
    int rc = orbit_job_run(&j, o, n, object, &sites, &own, own_ok);
    free(o);
    if (code) {
        const Site *s = sites_find(&sites, code);
        if (s) j.eph_site = *s;
        else if (own_ok && !strncmp(own.code, code, 3)) j.eph_site = own;
        else fprintf(stderr, _("astrographia: no conozco el código %s; efemérides para %s\n"), code, j.eph_site.code);
    }
    double jd0 = orbit_job_default_start(&j);
    if (when && !parse_when(when, &jd0)) fprintf(stderr, _("astrographia: no entiendo la fecha \"%s\"\n"), when);
    FILE *f = out ? fopen(out, "w") : stdout;
    if (!f) { fprintf(stderr, _("astrographia: no se pudo escribir %s\n"), out); orbit_job_free(&j); sites_free(&sites); return 1; }
    orbit_job_report(f, &j, jd0, step / 24.0, rows);
    if (out) { fclose(f); printf("%s: %s\n", out, j.msg); }
    orbit_job_free(&j);
    sites_free(&sites);
    return rc ? 1 : 0;
}

static int hdrfix_file_backup(const char *path, char *err, size_t errlen) {
    char *bak = g_strconcat(path, ".bak", NULL);
    int rc = 0;
    if (!g_file_test(bak, G_FILE_TEST_EXISTS)) {
        gchar *buf = NULL; gsize len = 0; GError *e = NULL;
        if (!g_file_get_contents(path, &buf, &len, &e) || !g_file_set_contents(bak, buf, (gssize)len, &e)) {
            snprintf(err, errlen, "%s", e ? e->message : path);
            if (e) g_error_free(e);
            rc = -1;
        }
        g_free(buf);
    }
    g_free(bak);
    return rc;
}

/* --fix-header: the header sanitization without a window */
static int cli_fix_header(int argc, char **argv, const Config *cfg) {
    int apply = 0, backup = 0, bad = 0;
    const char *only = NULL;
    HfConfig hc;
    config_hfconfig(cfg, &hc);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--fix-header")) continue;
        if (!strcmp(a, "--apply")) { apply = 1; continue; }
        if (!strcmp(a, "--backup")) { backup = 1; continue; }
        if (!strcmp(a, "--only") && i + 1 < argc) { only = argv[++i]; continue; }
        if (a[0] == '-' && a[1] == '-') { fprintf(stderr, _("astrographia: opción desconocida %s\n\n"), a); usage(stderr); return 2; }
        char err[512], warn[512];
        Frame *f = frame_open(a, cfg->date_is_mid, err, sizeof err, warn, sizeof warn);
        if (!f) { fprintf(stderr, "astrographia: %s: %s\n", a, err); bad++; continue; }
        HfList l = {0};
        hf_analyze(&f->im.hdr, f->w, f->h, &hc, &l);
        int nchg = 0;
        printf("%s\n", f->path);
        for (int j = 0; j < l.n; j++) {
            HfItem *it = &l.it[j];
            if (only && it->kind != HF_NOTE) {
                char want[200]; snprintf(want, sizeof want, ",%s,", only);
                char k[16]; snprintf(k, sizeof k, ",%s,", it->key);
                if (!strstr(want, k)) it->on = 0;
            }
            if (it->kind == HF_NOTE) { printf("  !  %s\n", it->reason); continue; }
            if (!it->on) continue;
            char card[81]; hf_card(it, hc.software, card);
            for (int c = 79; c > 0 && card[c] == ' '; c--) card[c] = 0;
            printf("  %s  %s\n       %s\n", it->kind == HF_ADD ? "+" : "~", card, it->reason);
            nchg++;
        }
        if (!nchg) printf(_("  nada que agregar ni corregir\n"));
        else if (apply) {
            if (backup && hdrfix_file_backup(f->path, err, sizeof err)) { fprintf(stderr, "astrographia: %s: %s\n", f->name, err); bad++; }
            else if (frame_fix_header(f, &l, hc.software, cfg->date_is_mid, cfg->time_offset, err, sizeof err)) { fprintf(stderr, "astrographia: %s: %s\n", f->name, err); bad++; }
            else printf(_("  escritos %d cambios\n"), nchg);
        }
        hf_list_free(&l);
        frame_free(f);
    }
    if (!apply) printf(_("\n(con --apply se escriben)\n"));
    return bad ? 1 : 0;
}

/* --update-asteroids: download (curl or wget) and convert the orbits */
static int conv_tick(void *ud, long lines) { (void)ud; fprintf(stderr, "\r  %ld líneas", lines); return 0; }

static int cli_update_asteroids(int argc, char **argv, const Config *cfg) {
    int source = cfg->ast_source, unc = 0;
    const char *file = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--source") && i + 1 < argc) {
            const char *v = argv[++i];
            source = !strcmp(v, "nea") ? 1 : !strcmp(v, "astorb") ? 2 : 0;
        } else if (!strcmp(argv[i], "--file") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--uncertainties")) unc = 1;
    }
    char *dir = g_build_filename(g_get_user_data_dir(), "astrographia", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *dl = NULL;
    if (!file) {
        dl = g_build_filename(dir, config_ast_name(source), NULL);
        printf(_("Descargando %s\n"), config_ast_url(source));
        char *curl[] = { "curl", "-f", "-L", "--progress-bar", "-o", dl, (char *)config_ast_url(source), NULL };
        char *wget[] = { "wget", "-O", dl, (char *)config_ast_url(source), NULL };
        gint st = -1;
        GError *e = NULL;
        if (!g_spawn_sync(NULL, curl, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_CHILD_INHERITS_STDIN, NULL, NULL, NULL, NULL, &st, &e) || st != 0) {
            if (e) { g_error_free(e); e = NULL; }
            if (!g_spawn_sync(NULL, wget, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &st, &e) || st != 0) {
                fprintf(stderr, _("astrographia: no se pudo descargar %s\n"), config_ast_url(source));
                if (e) g_error_free(e);
                g_free(dl); g_free(dir);
                return 1;
            }
        }
        file = dl;
    }
    printf(_("Preparando %s\n"), file);
    char msg[512] = "";
    long n = unc ? mpcorb_convert_unc(file, config_unc_path(), conv_tick, NULL, msg, sizeof msg)
                 : mpcorb_convert(file, config_ast_path(), conv_tick, NULL, msg, sizeof msg);
    fprintf(stderr, "\n");
    if (dl) { unlink(dl); g_free(dl); }
    g_free(dir);
    if (n < 0) { fprintf(stderr, "astrographia: %s\n", msg); return 1; }
    printf(_("%ld órbitas en %s\n"), n, unc ? config_unc_path() : config_ast_path());
    return 0;
}

/* --asteroids: the known asteroids in the field of each image */
static int cli_asteroids(int argc, char **argv, const Config *cfg) {
    double mag = 19;
    int bad = 0, ell = 0, jpl = 0, ksig = 3;
    OrbitJob own[16]; int nown = 0;
    SiteList sites = { 0 };
    Site site; int site_ok = site_from_config(cfg, &site);
    char err[512];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mag") && i + 1 < argc) mag = atof(argv[++i]);
        else if (!strcmp(argv[i], "--ellipses")) ell = 1;
        else if (!strcmp(argv[i], "--jpl")) ell = jpl = 1;
        else if (!strcmp(argv[i], "--sigma") && i + 1 < argc) ksig = atoi(argv[++i]) == 1 ? 1 : 3;
        else if (!strcmp(argv[i], "--orbit") && i + 1 < argc && nown < 16) {
            if (orbit_job_load(argv[++i], &own[nown], &sites, &site, site_ok, err, sizeof err)) { fprintf(stderr, "astrographia: %s\n", err); return 1; }
            nown++;
        }
    }
    MpcDb db;
    int dbok = mpcorb_open(&db, config_ast_path(), err, sizeof err) == 0;
    if (dbok) mpcorb_open_unc(&db, config_unc_path(), err, sizeof err);
    if (!dbok && !nown) { fprintf(stderr, _("astrographia: no hay órbitas de asteroides (astrographia --update-asteroids)\n")); return 1; }
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--asteroids")) continue;
        if (!strcmp(a, "--mag") || !strcmp(a, "--orbit") || !strcmp(a, "--sigma")) { i++; continue; }
        if (!strcmp(a, "--ellipses") || !strcmp(a, "--jpl")) continue;
        if (a[0] == '-' && a[1] == '-') { fprintf(stderr, _("astrographia: opción desconocida %s\n\n"), a); usage(stderr); return 2; }
        char warn[512];
        Frame *f = frame_open(a, cfg->date_is_mid, err, sizeof err, warn, sizeof warn);
        if (!f) { fprintf(stderr, "astrographia: %s: %s\n", a, err); bad++; continue; }
        double ra0, dec0;
        /* only on a reduced image: the plate written by Astrographia (--solve --wcs), not just any WCS */
        frame_plate_from_header(f);
        if (!f->solved || !f->have_time || !frame_pix2sky(f, f->w / 2.0, f->h / 2.0, &ra0, &dec0)) {
            fprintf(stderr, _("astrographia: %s: sin solución de placa: reducirla antes (astrographia --solve --wcs) y que tenga la hora\n"), a);
            bad++; frame_free(f); continue;
        }
        double rad = 0;
        double cx[4] = { 0, f->w, 0, f->w }, cy[4] = { 0, 0, f->h, f->h };
        for (int k = 0; k < 4; k++) {
            double ra, dec; frame_pix2sky(f, cx[k], cy[k], &ra, &dec);
            double c = sin(dec * M_PI / 180) * sin(dec0 * M_PI / 180) + cos(dec * M_PI / 180) * cos(dec0 * M_PI / 180) * cos((ra - ra0) * M_PI / 180);
            rad = fmax(rad, acos(c > 1 ? 1 : c) * 180 / M_PI);
        }
        AstField af;
        int n = astfield_search(&af, dbok ? &db : NULL, own, nown, &site, site_ok, f->et.jd_mid, ra0, dec0, rad, mag, NULL, NULL);
        if (jpl) {   /* the covariance of JPL, object by object, into the cache */
            g_mkdir_with_parents(config_jpl_dir(), 0755);
            for (int k = 0; k < n; k++) {
                if (af.o[k].own >= 0) continue;
                char q[64], file[96];
                astfield_jpl_query(&af.o[k], q, sizeof q, file, sizeof file);
                char *path = g_build_filename(config_jpl_dir(), file, NULL), *esc = g_uri_escape_string(q, NULL, FALSE);
                char *url = g_strdup_printf("https://ssd-api.jpl.nasa.gov/sbdb.api?sstr=%s&cov=mat&full-prec=1", esc);
                char *argvc[] = { "curl", "-s", "-f", "-L", "-o", path, url, NULL };
                gint st = -1;
                if (!g_spawn_sync(NULL, argvc, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &st, NULL) || st != 0)
                    fprintf(stderr, _("astrographia: JPL no respondió para %s\n"), q);
                g_free(path); g_free(esc); g_free(url);
            }
        }
        if (ell) astfield_apply_jpl_cache(&af, config_jpl_dir(), 30);
        printf("%s\n", f->path);
        printf("  %-28s %6s %9s %9s %7s %6s %5s %s\n", _("objeto"), "V", "x", "y", "\"/min", _("AP"), _("tipo"), _("AR, Dec"));
        for (int k = 0; k < n; k++) {
            const AstObj *o = &af.o[k];
            double x = NAN, y = NAN;
            plate_sky2pix(&f->plate, o->ra, o->dec, &x, &y);
            char rs[24], ds[24]; fmt_ra(o->ra, rs, sizeof rs, 2); fmt_dec(o->dec, ds, sizeof ds, 1);
            printf("  %-28s %6.1f %9.1f %9.1f %7.2f %5.0f° %5s %s %s\n", o->name, o->mag, x + 1, y + 1, o->rate, o->pa,
                   o->fam == FAM_OWN ? _("propia") : mpc_family_name(o->fam), rs, ds);
        }
        if (ell && n) {
            printf(_("  elipses de incertidumbre de %dσ (ejes en \", ángulo de posición del eje mayor):\n"), ksig);
            printf("  %-28s %-24s %-24s %s\n", _("objeto"), "U (MPCORB)", "CEU (astorb)", _("covarianza (JPL / propia)"));
            for (int k = 0; k < n; k++) {
                const AstObj *o = &af.o[k];
                char c[ELL_N][40];
                for (int m = 0; m < ELL_N; m++) {
                    const MpcEll *e = &o->ell[m];
                    if (!e->ok) snprintf(c[m], sizeof c[m], "-");
                    else if (m == ELL_U) snprintf(c[m], sizeof c[m], "U%d %.1f×%.1f %3.0f°", o->u, ksig * e->a, ksig * e->b, e->pa);
                    else snprintf(c[m], sizeof c[m], "%.1f×%.1f %3.0f°", ksig * e->a, ksig * e->b, e->pa);
                }
                printf("  %-28s %-24s %-24s %s\n", o->name, c[ELL_U], c[ELL_CEU], c[ELL_COV]);
            }
        }
        if (!n) printf(_("  ninguno hasta V %.1f\n"), mag);
        if (af.db_epoch > 0 && fabs(af.jd_ref - af.db_epoch) > 730)
            printf(_("  (las órbitas son de otra época, %.0f años de diferencia: pueden faltar algunos; conviene un MPCORB más cercano a la fecha)\n"),
                   fabs(af.jd_ref - af.db_epoch) / 365.25);
        astfield_free(&af);
        frame_free(f);
    }
    if (dbok) mpcorb_close(&db);
    for (int k = 0; k < nown; k++) orbit_job_free(&own[k]);
    return bad ? 1 : 0;
}

int cli_main(int argc, char **argv) {
    int mode = 0;   /* 1 info, 2 detect */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        if (!strcmp(argv[i], "--version")) { printf(_("Astrographia %s\n"), AG_VERSION); return 0; }
        if (!strcmp(argv[i], "--info")) mode = 1;
        if (!strcmp(argv[i], "--detect")) mode = 2;
        if (!strcmp(argv[i], "--solve")) mode = 3;
        if (!strcmp(argv[i], "--import-cfg")) mode = 4;
        if (!strcmp(argv[i], "--orbit") && mode != 7) mode = 5;   /* with --asteroids, --orbit is an own orbit */
        if (!strcmp(argv[i], "--fix-header")) mode = 6;
        if (!strcmp(argv[i], "--asteroids")) mode = 7;
        if (!strcmp(argv[i], "--update-asteroids")) mode = 8;
    }
    if (!mode) return -1;   /* not a command line call: open the window */

    Config cfg; config_defaults(&cfg);
    char cfgpath[1024];
    snprintf(cfgpath, sizeof cfgpath, "%s/astrographia/astrographia.ini", g_get_user_config_dir());
    config_load(&cfg, cfgpath);
    if (mode == 5) return cli_orbit(argc, argv, &cfg);
    if (mode == 6) return cli_fix_header(argc, argv, &cfg);
    if (mode == 7) return cli_asteroids(argc, argv, &cfg);
    if (mode == 8) return cli_update_asteroids(argc, argv, &cfg);
    DetectParams dp;
    if (mode >= 3) config_detect_params(&cfg, &dp); else detect_defaults(&dp);
    const char *csv = NULL, *center = NULL, *logpath = NULL;
    int save_wcs = 0, uncal = 0;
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
        else if (!strcmp(a, "--log") && more) logpath = argv[++i];
        else if (!strcmp(a, "--wcs")) save_wcs = 1;
        else if (!strcmp(a, "--uncalibrated")) uncal = 1;
        else if (!strcmp(a, "--sigma") && more) dp.kappa = atof(argv[++i]);
        else if (!strcmp(a, "--minpix") && more) dp.minpix = atoi(argv[++i]);
        else if (!strcmp(a, "--gain") && more) dp.gain = atof(argv[++i]);
        else if (!strcmp(a, "--csv") && more) csv = argv[++i];
        else if (!strcmp(a, "--moments")) dp.method = CENTROID_MOMENTS;
        else if (!strcmp(a, "--mid")) mid = 1;
        else if (a[0] == '-' && a[1] == '-') { fprintf(stderr, _("astrographia: opción desconocida %s\n\n"), a); usage(stderr); free(files); return 2; }
        else files[nfiles++] = argv[i];
    }
    if (!nfiles) { usage(stderr); free(files); return 2; }
    if (mode == 4) {
        char notes[1024];
        int n = config_import_astrometrica(&cfg, files[0], notes, sizeof notes);
        if (n < 0) fprintf(stderr, _("astrographia: no se pudo leer %s\n"), files[0]);
        free(files);
        if (n < 0) return 1;
        if (config_save(&cfg, cfgpath)) { fprintf(stderr, _("astrographia: no se pudo escribir %s\n"), cfgpath); return 1; }
        printf(_("%d valores tomados de Astrometrica y guardados en %s\n%s"), n, cfgpath, notes);
        return 0;
    }
    if (cfg.order < 1 || cfg.order > 3) { fprintf(stderr, _("astrographia: --order debe ser 1, 2 o 3\n")); free(files); return 2; }
    double hint[2]; int have_hint = 0;
    if (center) {
        char *sp = strpbrk(center + 1, "+-");
        if (sp && parse_sexa(center, &hint[0]) && parse_sexa(sp, &hint[1])) {
            if (strchr(center, ' ') && strchr(center, ' ') < sp) hint[0] *= 15;   /* sexagesimal RA: hours */
            have_hint = 1;
        } else { fprintf(stderr, _("astrographia: no entiendo --center \"%s\"\n"), center); free(files); return 2; }
    }
    CatCache cc; catcache_init(&cc);
    if (dp.kappa <= 0 || dp.minpix < 1) { fprintf(stderr, _("astrographia: --sigma y --minpix deben ser positivos\n")); free(files); return 2; }

    for (int i = 0; i < nfiles; i++) {
        char err[512], warn[512];
        Frame *f = frame_open(files[i], mid, err, sizeof err, warn, sizeof warn);
        if (!f) { fprintf(stderr, "astrographia: %s: %s\n", files[i], err); bad++; continue; }
        if (warn[0]) fprintf(stderr, _("astrographia: %s: aviso: %s\n"), files[i], warn);
        if (mode == 1) info(f);
        else if (mode == 3) {
            frame_retime(f, mid, cfg.time_offset);
            char msg[400];
            /* uncalibrated: calibrate it with Photometria first; reduce it as it is only when asked */
            if (frame_uncalibrated(f->cal) && !uncal) {
                fprintf(stderr, _("astrographia: %s: sin calibrar (dark, bias u overscan, flat): calibrarla con Photometria, o --uncalibrated "
                                  "para reducirla igual\n"), f->name);
                bad++; frame_free(f); continue;
            }
            if (frame_uncalibrated(f->cal)) fprintf(stderr, _("astrographia: %s: aviso: se reduce sin calibrar\n"), f->name);
            int had_wcs = f->wcs.valid && !wcs_solver(&f->im.hdr);   /* a bare WCS, without plate constants */
            if (reduce_frame(f, &cfg, &cc, have_hint ? hint : NULL, msg, sizeof msg)) {
                fprintf(stderr, "astrographia: %s: %s\n", f->name, msg); bad++;
            } else {
                const Plate *pl = &f->plate;
                double ra, dec; char a[32], d[32], t[48];
                plate_pix2sky(pl, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec);
                fmt_ra(ra, a, sizeof a, 2); fmt_dec(dec, d, sizeof d, 1);
                fmt_iso(f->et.jd_mid, t, sizeof t, 1);
                printf(_("%s  %s UTC\n  %s\n  centro %s %s   escala %.4f\"/px   ángulo %.2f°%s   catálogo %s\n"),
                       f->name, t, msg, a, d, pl->scale, pl->rotation, pl->flipped ? _("   espejada") : "", cc.cat.name);
                if (pl->nzp) {
                    printf(_("  fotometría en %s%s%s%s: punto cero %.2f ± %.2f (%d estrellas%s)\n"), pl->band[0] ? pl->band : cc.cat.mag_band,
                           f->filter[0] ? _(" (filtro ") : "", f->filter, f->filter[0] ? ")" : "", pl->zp, pl->zp_sig, pl->nzp,
                           pl->nsolar ? _(" de color solar") : "");
                    if (f->phot_note[0]) printf(_("  atención: %s\n"), f->phot_note);
                }
                if (logpath && platelog_append(logpath, f, &cc.cat, &cfg)) { fprintf(stderr, _("astrographia: no se pudo escribir %s\n"), logpath); bad++; }
                /* a WCS that was in the header without plate constants is replaced by the reduced plate */
                if (save_wcs || had_wcs) {
                    char werr[300];
                    if (frame_save_wcs(f, cc.cat.name, cc.cat.mag_band, werr, sizeof werr)) { fprintf(stderr, "astrographia: %s: %s\n", f->name, werr); bad++; }
                    else printf(had_wcs && !save_wcs ? _("  WCS de la cabecera actualizado con la placa reducida\n") : _("  WCS guardado en la cabecera\n"));
                }
                if (show_refs) {
                    printf(_("     n        x        y    mag   dAR\"  dDec\"\n"));
                    for (int k = 0; k < f->nrefs; k++) {
                        const RefStar *r = &f->refs[k];
                        printf("%6d %8.2f %8.2f %6.2f %6.2f %6.2f  %s%s\n", k + 1, r->x + 1, r->y + 1, r->mag, r->dra, r->ddec,
                               r->used ? "" : "rechazada", r->saturated ? _(" saturada") : "");
                    }
                }
            }
        } else {
            if (frame_detect(f, &dp)) { fprintf(stderr, _("astrographia: %s: sin memoria para detectar\n"), files[i]); bad++; frame_free(f); continue; }
            if (csv) {
                char path[4096];
                if (nfiles > 1 && strcmp(csv, "-")) snprintf(path, sizeof path, "%s.%d", csv, i + 1);
                else snprintf(path, sizeof path, "%s", csv);
                if (frame_write_csv(f, path)) { fprintf(stderr, _("astrographia: no se pudo escribir %s\n"), path); bad++; }
            }
            if (!csv || strcmp(csv, "-")) {
                printf(_("%s: %d estrellas, FWHM mediana %.2f px\n"), f->name, f->nstars, f->fwhm);
                if (!csv) {
                    printf(_("     n          x          y        flujo   FWHM     SNR  marcas\n"));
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
