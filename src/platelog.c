/* Astrometria — plate reduction log and WCS in the images. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "platelog.h"
#include "../core/photband.h"
#include "version.h"
#include "../core/gettext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "../core/sas_compat.h"

void platelog_path_for(const Frame *f, char *out, size_t len) {
    const char *slash = sas_last_sep(f->path);
    if (slash) snprintf(out, len, "%.*s/astrometria.log", (int)(slash - f->path), f->path);
    else snprintf(out, len, "astrometria.log");
}

static const char *TERM[] = { "1", "u", "v", "u²", "u·v", "v²", "u³", "u²·v", "u·v²", "v³" };

int platelog_append(const char *path, const Frame *f, const Catalog *cat, const Config *c) {
    if (!f->solved) return -1;
    FILE *o = fopen(path, "a");
    if (!o) return -1;
    const Plate *pl = &f->plate;
    char now[64], tm[48], a[32], d[32];
    time_t t = time(NULL);
    strftime(now, sizeof now, "%Y-%m-%d %H:%M:%S UTC", gmtime(&t));
    fprintf(o, "================================================================================\n");
    fprintf(o, _("Astrometria %s — reducción de placa — %s\n\n"), AG_VERSION, now);
    fprintf(o, _("Imagen          %s\n"), f->path);
    if (f->have_time) {
        fmt_iso(f->et.jd_mid, tm, sizeof tm, 2);
        fprintf(o, _("Fecha (UTC)     %s  (mitad de %.2f s)   JD %.6f\n"), tm, f->et.exptime, f->et.jd_mid);
    }
    if (f->object[0] || f->filter[0]) fprintf(o, _("Objeto, filtro  %s  %s\n"), f->object, f->filter);
    fprintf(o, _("Sitio           %s  (lon %.4f°, lat %.4f°, %.0f m)\n"), c->mpc_code, c->lon, c->lat, c->alt);
    fprintf(o, _("Tamaño          %d × %d px   escala %.4f\"/px   ángulo %.2f°%s\n"), f->w, f->h, pl->scale, pl->rotation,
            pl->flipped ? _("   espejada") : "");
    double ra, dec;
    plate_pix2sky(pl, (f->w - 1) / 2.0, (f->h - 1) / 2.0, &ra, &dec);
    fmt_ra(ra, a, sizeof a, 3); fmt_dec(dec, d, sizeof d, 2);
    fprintf(o, _("Centro          %s  %s\n"), a, d);
    if (cat) fprintf(o, _("Catálogo        %s, banda %s, %d estrellas cargadas (mag %.1f a %.1f)\n"), cat->name, cat->mag_band,
                     cat->n, c->mag_bright, c->mag_faint);
    fprintf(o, _("Detección       %d estrellas, umbral %.1fσ, mín. %d px, FWHM mediana %.2f px (%.2f\")\n"),
            f->nstars, c->dp.kappa, c->dp.minpix, f->fwhm, f->fwhm * pl->scale);
    fprintf(o, _("Ajuste          orden %d (%d constantes), residuo máximo %.2f\", %d de %d estrellas de referencia usadas\n"),
            pl->order, 2 * pl->nterms, c->max_resid, pl->nused, pl->nref);
    fprintf(o, _("rms             AR %.3f\"   Dec %.3f\"   total %.3f\"\n"), pl->rms_ra, pl->rms_dec, hypot(pl->rms_ra, pl->rms_dec));
    if (pl->nzp) {
        fprintf(o, _("Fotometría      banda %s%s%s%s, punto cero %.3f ± %.3f (%d estrellas"), pl->band[0] ? pl->band : "?",
                f->filter[0] ? _(" (filtro ") : "", f->filter, f->filter[0] ? ")" : "", pl->zp, pl->zp_sig, pl->nzp);
        if (pl->nsolar) fprintf(o, _(" de color solar, %.2f ≤ BP−RP ≤ %.2f"), SOLAR_BPRP_MIN, SOLAR_BPRP_MAX);
        fprintf(o, _(")   mag = PC − 2.5 log10(flujo)\n"));
        if (pl->band[0] && cat && strcmp(pl->band, cat->mag_band)) fprintf(o, _("                %s del catálogo convertida a %s con BP−RP (Gaia DR3, doc. 5.5.1)\n"), cat->mag_band, pl->band);
        if (f->phot_note[0]) fprintf(o, _("                atención: %s\n"), f->phot_note);
    }
    fmt_ra(pl->ra0, a, sizeof a, 3); fmt_dec(pl->dec0, d, sizeof d, 2);
    fprintf(o, _("\nConstantes de placa: proyección gnomónica alrededor de AR0 %s  Dec0 %s (%.7f°, %+.7f°)\n"), a, d, pl->ra0, pl->dec0);
    fprintf(o, _("  ξ, η en segundos de arco;  u = (x − %.2f) / %.1f,  v = (y − %.2f) / %.1f  (x, y en píxeles FITS − 1)\n"),
            pl->xc, pl->norm, pl->yc, pl->norm);
    fprintf(o, _("  término              ξ (\")                η (\")\n"));
    for (int k = 0; k < pl->nterms; k++)
        fprintf(o, "  %-8s %20.10f %20.10f\n", TERM[k], pl->a[k] * 206264.80624709636, pl->b[k] * 206264.80624709636);
    fprintf(o, _("\n  Marcas: R = de referencia, usada en el ajuste; X = de referencia, rechazada; S = saturada\n"));
    fprintf(o, _("   n         x          y   AR (ajuste)    Dec (ajuste)    mag      SNR  FWHM  ref  AR catálogo    Dec catálogo   mag cat  dAR\"   dDec\"   BP−RP  mag %s  dmag\n"),
            pl->band[0] ? pl->band : "");
    /* which detection is which reference star */
    int *ref = malloc((size_t)(f->nstars ? f->nstars : 1) * sizeof(int));
    for (int i = 0; ref && i < f->nstars; i++) ref[i] = -1;
    for (int k = 0; ref && k < f->nrefs; k++) if (f->refs[k].star >= 0 && f->refs[k].star < f->nstars) ref[f->refs[k].star] = k;
    for (int i = 0; i < f->nstars; i++) {
        const Star *s = &f->stars[i];
        plate_pix2sky(pl, s->x, s->y, &ra, &dec);
        fmt_ra(ra, a, sizeof a, 3); fmt_dec(dec, d, sizeof d, 2);
        double mag = plate_mag(pl, s->flux);
        int k = ref ? ref[i] : -1;
        char mk[4] = "   ";
        if (k >= 0) mk[0] = f->refs[k].used ? 'R' : 'X';
        if (s->flags & STAR_SATURATED) mk[1] = 'S';
        fprintf(o, "%4d %9.3f %9.3f  %s  %s  %6.2f %8.1f %5.2f  %s", i + 1, s->x + 1, s->y + 1, a, d, isfinite(mag) ? mag : 99.99, s->snr, s->fwhm, mk);
        if (k >= 0) {
            const RefStar *r = &f->refs[k];
            char ca[32], cd[32];
            fmt_ra(r->ra, ca, sizeof ca, 3); fmt_dec(r->dec, cd, sizeof cd, 2);
            fprintf(o, "  %s  %s  %6.2f  %+6.3f %+6.3f", ca, cd, r->mag, r->dra, r->ddec);
            if (r->has_color) fprintf(o, "  %+5.2f", r->bprp); else fprintf(o, "     --");
            if (isfinite(r->pmag) && isfinite(mag)) fprintf(o, "  %6.2f  %+5.2f", r->pmag, mag - r->pmag);
        }
        fputc('\n', o);
    }
    free(ref);
    fputc('\n', o);
    return fclose(o) ? -1 : 0;
}

int frame_save_wcs(Frame *f, const char *catname, const char *band_unused, char *err, size_t errlen) {
    const char *band = f->plate.band[0] ? f->plate.band : band_unused;
    static const char *const drop[] = { "CTYPE1", "CTYPE2", "CRVAL1", "CRVAL2", "CRPIX1", "CRPIX2", "CD1_*", "CD2_*",
        "CDELT1", "CDELT2", "CROTA1", "CROTA2", "PC1_*", "PC2_*", "PV1_*", "PV2_*", "A_*", "B_*", "AP_*", "BP_*",
        "RADESYS", "RADECSYS", "EQUINOX", "LONPOLE", "LATPOLE", "WCSAXES", "CUNIT1", "CUNIT2", "PLTSOLVD", "ASTG*", NULL };
    if (!f->solved) { snprintf(err, errlen, _("la imagen no está reducida")); return -1; }
    Wcs w;
    if (plate_to_sip(&f->plate, f->w, f->h, &w)) { snprintf(err, errlen, _("no se pudo convertir la placa en WCS")); return -1; }
    Header add; hdr_init(&add);
    wcs_to_header(&w, &add);
    hdr_set_str(&add, "PLTSOLVD", "T", NULL);
    /* PLTSOLVD is logical in MaxIm: write it as such */
    {
        int i = hdr_find(&add, "PLTSOLVD");
        if (i >= 0) { char c[81]; snprintf(c, sizeof c, "%-8s= %20s / %-47s", "PLTSOLVD", "T", "plate solved by Astrometria"); memcpy(add.card[i], c, 80); }
    }
    hdr_set_int(&add, "ASTGORD", f->plate.order, "Astrometria: order of the plate fit");
    hdr_set_int(&add, "ASTGNREF", f->plate.nused, "Astrometria: reference stars used");
    hdr_set_double(&add, "ASTGRMSA", floor(f->plate.rms_ra * 1000 + 0.5) / 1000, "[arcsec] rms of the fit in RA");
    hdr_set_double(&add, "ASTGRMSD", floor(f->plate.rms_dec * 1000 + 0.5) / 1000, "[arcsec] rms of the fit in Dec");
    if (f->plate.nzp) {
        hdr_set_double(&add, "ASTGZP", floor(f->plate.zp * 1000 + 0.5) / 1000, "mag = ASTGZP - 2.5 log10(flux in ADU)");
        hdr_set_double(&add, "ASTGZPS", floor(f->plate.zp_sig * 1000 + 0.5) / 1000, "sigma of the zero point");
        if (band && *band) hdr_set_str(&add, "ASTGBAND", band, "band of the zero point");
    }
    if (catname && *catname) hdr_set_str(&add, "ASTGCAT", catname, "reference catalogue");
    char hist[160];
    snprintf(hist, sizeof hist, "Astrometria %s: plate order %d, %d ref. stars, rms %.2f/%.2f arcsec", AG_VERSION,
             f->plate.order, f->plate.nused, f->plate.rms_ra, f->plate.rms_dec);
    hdr_add_history(&add, hist);
    {   /* say it when it replaces a WCS that came without plate constants */
        long n0 = 0;
        if (f->wcs.valid && !(hdr_get_int(&f->im.hdr, "ASTGNREF", &n0) && n0 > 0))
            hdr_add_history(&add, "Astrometria: this WCS replaces the one in the header, which had no plate constants");
    }
    int r = fits_update_header(f->path, f->im.hdu, drop, &add, err, errlen);
    if (r == 0) {
        /* the same change in memory, so the header tab shows it */
        Header nh; hdr_init(&nh);
        for (int i = 0; i < f->im.hdr.n; i++) {
            char kw[9]; memcpy(kw, f->im.hdr.card[i], 8); kw[8] = 0;
            for (int k = 7; k >= 0 && kw[k] == ' '; k--) kw[k] = 0;
            int skip = 0;
            for (int dd = 0; drop[dd] && !skip; dd++) {
                size_t l = strlen(drop[dd]);
                skip = drop[dd][l - 1] == '*' ? !strncmp(kw, drop[dd], l - 1) : !strcmp(kw, drop[dd]);
            }
            if (!skip) hdr_append_raw(&nh, f->im.hdr.card[i]);
        }
        for (int i = 0; i < add.n; i++) hdr_append_raw(&nh, add.card[i]);
        hdr_free(&f->im.hdr);
        f->im.hdr = nh;
        f->wcs = w;
    }
    hdr_free(&add);
    return r;
}

static int hdr_text_has(const Header *h, const char *w) {
    size_t n = strlen(w);
    for (int i = 0; i < h->n; i++) {
        const char *c = h->card[i];
        if (strncmp(c, "HISTORY", 7) && strncmp(c, "COMMENT", 7) && strncmp(c, "        ", 8)) continue;
        for (const char *p = c + 8; p + n <= c + 80; p++) if (!strncasecmp(p, w, n)) return 1;
    }
    return 0;
}

const char *wcs_solver(const Header *h) {
    long n = 0;
    char v[72];
    if (hdr_get_int(h, "ASTGNREF", &n) && n > 0) return "Astrometria";
    /* the programs that solve the plate against a catalogue and say so in the header */
    static const struct { const char *text, *name; } T[] = {
        { "Astrometry.net", "astrometry.net" }, { "ASTAP", "ASTAP" }, { "PinPoint", "PinPoint" },
        { "ImageSolver", "PixInsight" }, { "Siril", "Siril" }, { "PlateSolve", "PlateSolve" }, { "SCAMP", "SCAMP" },
        { "Astrometrica", "Astrometrica" }, { "Astro Tortilla", "AstroTortilla" }, { "All Sky Plate Solver", "ASPS" },
        { NULL, NULL } };
    for (int i = 0; T[i].text; i++) if (hdr_text_has(h, T[i].text)) return T[i].name;
    if (hdr_text_has(h, "plate solved") || hdr_text_has(h, "plate-solved") || hdr_text_has(h, "platesolved")) return _("otro programa");
    if (hdr_find(h, "AN_JOBID") >= 0 || hdr_find(h, "AN_INDEX") >= 0) return "astrometry.net";
    if (hdr_get_str(h, "SWCREATE", v, sizeof v) && strstr(v, "ASTAP")) return "ASTAP";
    /* MaxIm, PinPoint, ASTAP, Siril and others mark a solved plate with PLTSOLVD = T */
    int k = hdr_find(h, "PLTSOLVD");
    if (k >= 0 && strchr(h->card[k] + 10, 'T') && !strstr(h->card[k] + 10, " F")) return _("otro programa (PLTSOLVD)");
    /* distortion terms are only fitted against a catalogue */
    if (hdr_find(h, "A_ORDER") >= 0 || hdr_find(h, "PV1_1") >= 0) return _("otro programa (con distorsión)");
    if (hdr_find(h, "AMDX1") >= 0) return _("constantes de placa del DSS");
    return NULL;
}

int frame_plate_from_header(Frame *f) {
    if (!f->wcs.valid) return 0;
    /* a plate solved against a catalogue counts, by Astrometria or by another program that says so; a bare WCS
     * (from the camera or the acquisition, with the pointing of the mount) only says where the image points, and is
     * the start of the reduction */
    const char *by = wcs_solver(&f->im.hdr);
    if (!by) {
        snprintf(f->solve_msg, sizeof f->solve_msg, "%s", _("WCS de la cabecera sin constantes de placa: hay que reducir"));
        return 0;
    }
    if (f->wcs.distorted) {
        snprintf(f->solve_msg, sizeof f->solve_msg, _("placa de %s con una distorsión que Astrometria no lee (TPV o SIP de orden > 3): hay que reducir"), by);
        return 0;
    }
    snprintf(f->plate_by, sizeof f->plate_by, "%s", by);
    Plate pl;
    if (plate_from_wcs(&f->wcs, f->w, f->h, &pl)) return 0;
    double v; long n;
    if (hdr_get_double(&f->im.hdr, "ASTGRMSA", &v)) pl.rms_ra = v;
    if (hdr_get_double(&f->im.hdr, "ASTGRMSD", &v)) pl.rms_dec = v;
    if (hdr_get_int(&f->im.hdr, "ASTGNREF", &n)) pl.nused = pl.nref = (int)n;
    if (hdr_get_double(&f->im.hdr, "ASTGZP", &v)) {
        pl.zp = v; pl.nzp = pl.nused > 0 ? pl.nused : 1;
        if (hdr_get_double(&f->im.hdr, "ASTGZPS", &v)) pl.zp_sig = v;
        char b[16];
        if (hdr_get_str(&f->im.hdr, "ASTGBAND", b, sizeof b)) snprintf(pl.band, sizeof pl.band, "%.3s", b);
    }
    f->plate = pl;
    f->solved = 1;
    f->plate_from_header = 1;
    free(f->refs); f->refs = NULL; f->nrefs = 0;
    snprintf(f->solve_msg, sizeof f->solve_msg, _("placa de la cabecera, de %s (orden %d)"), by, pl.order);
    return 1;
}
