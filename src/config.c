/* Astrometria — configuration. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "config.h"
#include "version.h"
#include "../core/photband.h"
#include "i18n.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

void config_defaults(Config *c) {
    memset(c, 0, sizeof *c);
    snprintf(c->mpc_code, sizeof c->mpc_code, "500");
    c->focal_mm = 0; c->pix_w_um = 0; c->pix_h_um = 0; c->saturation = 0;
    c->pa = 0; c->var_pa = 180; c->var_focal = 5; c->pointing = 5;
    c->cat_kind = CAT_VIZIER_GAIA;
    snprintf(c->vizier, sizeof c->vizier, "vizier.cds.unistra.fr");
    const char *xdg = g_get_user_data_dir();
    snprintf(c->uast_dir, sizeof c->uast_dir, "%s/uranographia/packs", xdg);
    c->mag_bright = 10; c->mag_faint = 18; c->timeout = 60;
    detect_defaults(&c->dp);
    c->aperture = 0;
    c->order = 2; c->max_resid = 0.5; c->match_radius = 2.0;
    c->write_log = 1; c->save_wcs = 1;
    c->date_is_mid = 0; c->time_offset = 0;
    c->band[0] = 0;              /* empty: from the FILTER of each image */
    snprintf(c->clear_band, sizeof c->clear_band, "G");
    c->mag_decimals = 1;
    snprintf(c->tel_design, sizeof c->tel_design, "Reflector");
    c->ast_source = 0; c->ast_ask_days = 30; c->ast_mag = 19; c->ast_arrow_min = 0;
    c->ell_show = 0; c->ell_sigma = 3;
    snprintf(c->detector, sizeof c->detector, "CCD");
}

#define GS(grp, key, dst) do { char *s_ = g_key_file_get_string(k, grp, key, NULL); if (s_) { snprintf(dst, sizeof dst, "%s", s_); g_free(s_); } } while (0)
#define GD(grp, key, dst) do { GError *e_ = NULL; double v_ = g_key_file_get_double(k, grp, key, &e_); if (!e_) dst = v_; else g_error_free(e_); } while (0)
#define GI(grp, key, dst) do { GError *e_ = NULL; int v_ = g_key_file_get_integer(k, grp, key, &e_); if (!e_) dst = v_; else g_error_free(e_); } while (0)

int config_load(Config *c, const char *path) {
    GKeyFile *k = g_key_file_new();
    if (!g_key_file_load_from_file(k, path, 0, NULL)) { g_key_file_free(k); return -1; }
    GS("site", "mpc_code", c->mpc_code);
    GD("site", "longitude", c->lon); GD("site", "latitude", c->lat); GD("site", "altitude", c->alt);
    GS("site", "observer", c->observer); GS("site", "measurer", c->measurer);
    GS("site", "contact1", c->contact1); GS("site", "contact2", c->contact2);
    GS("site", "email", c->email); GS("site", "telescope", c->telescope);
    GS("site", "name", c->obs_name);
    GD("report", "tel_aperture", c->tel_aperture); GD("report", "tel_fratio", c->tel_fratio);
    GS("report", "tel_design", c->tel_design); GS("report", "detector", c->detector);
    GS("report", "ack", c->ack); GS("report", "comment", c->comment);
    if (!(c->tel_aperture > 0) && c->telescope[0]) config_parse_tel(c);
    GD("instrument", "focal_mm", c->focal_mm); GD("instrument", "pixel_w_um", c->pix_w_um); GD("instrument", "pixel_h_um", c->pix_h_um);
    GD("instrument", "saturation", c->saturation); GI("instrument", "flip_h", c->flip_h); GI("instrument", "flip_v", c->flip_v);
    GD("instrument", "pa", c->pa); GD("instrument", "var_pa", c->var_pa); GD("instrument", "var_focal", c->var_focal);
    GD("instrument", "pointing", c->pointing);
    GI("catalog", "kind", c->cat_kind); GS("catalog", "vizier", c->vizier); GS("catalog", "uast_dir", c->uast_dir);
    GS("catalog", "csv", c->csv_path); GD("catalog", "mag_bright", c->mag_bright); GD("catalog", "mag_faint", c->mag_faint);
    GI("catalog", "timeout", c->timeout);
    GD("detect", "sigma", c->dp.kappa); GI("detect", "minpix", c->dp.minpix); GI("detect", "mesh", c->dp.mesh);
    GI("detect", "edge", c->dp.edge); GI("detect", "max_stars", c->dp.maxstars); GI("detect", "method", c->dp.method);
    GD("detect", "gain", c->dp.gain); GD("detect", "min_fwhm", c->dp.min_fwhm); GD("detect", "aperture", c->aperture);
    GI("reduction", "order", c->order); GD("reduction", "max_resid", c->max_resid); GD("reduction", "match_radius", c->match_radius);
    GI("reduction", "write_log", c->write_log); GI("reduction", "save_wcs", c->save_wcs);
    GI("time", "date_obs_is_mid", c->date_is_mid); GD("time", "offset", c->time_offset);
    GS("report", "band", c->band); GI("report", "mag_decimals", c->mag_decimals);
    GS("report", "clear_band", c->clear_band);
    GI("asteroids", "source", c->ast_source); GI("asteroids", "ask_days", c->ast_ask_days);
    GD("asteroids", "mag", c->ast_mag); GI("asteroids", "arrow_min", c->ast_arrow_min);
    GI("asteroids", "ellipses", c->ell_show); GI("asteroids", "ellipse_sigma", c->ell_sigma);
    c->ell_show &= 7; if (c->ell_sigma != 1) c->ell_sigma = 3;
    { char *s_ = g_key_file_get_string(k, "asteroids", "own_orbits", NULL);
      if (s_) { snprintf(c->own_orbits, sizeof c->own_orbits, "%s", s_); for (char *q = c->own_orbits; *q; q++) if (*q == ';') *q = '\n'; g_free(s_); } }
    if (c->ast_source < 0 || c->ast_source > 2) c->ast_source = 0;
    g_key_file_free(k);
    if (!strchr("GRV", c->clear_band[0]) || !c->clear_band[0]) snprintf(c->clear_band, sizeof c->clear_band, "G");
    if (c->order < 1 || c->order > 3) c->order = 2;
    if (c->cat_kind < 0 || c->cat_kind > 2) c->cat_kind = CAT_VIZIER_GAIA;
    if (c->dp.kappa <= 0) c->dp.kappa = 5;
    if (c->dp.minpix < 1) c->dp.minpix = 5;
    if (c->dp.mesh < 8) c->dp.mesh = 64;
    if (c->dp.method < 0 || c->dp.method > 1) c->dp.method = CENTROID_GAUSS;
    if (c->dp.gain <= 0) c->dp.gain = 1;
    if (c->timeout < 5) c->timeout = 60;
    return 0;
}

int config_save(const Config *c, const char *path) {
    GKeyFile *k = g_key_file_new();
    /* keep the other groups of the file (the window settings) */
    g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_string(k, "site", "mpc_code", c->mpc_code);
    g_key_file_set_double(k, "site", "longitude", c->lon); g_key_file_set_double(k, "site", "latitude", c->lat);
    g_key_file_set_double(k, "site", "altitude", c->alt);
    g_key_file_set_string(k, "site", "observer", c->observer); g_key_file_set_string(k, "site", "measurer", c->measurer);
    g_key_file_set_string(k, "site", "contact1", c->contact1); g_key_file_set_string(k, "site", "contact2", c->contact2);
    g_key_file_set_string(k, "site", "email", c->email); g_key_file_set_string(k, "site", "telescope", c->telescope);
    g_key_file_set_string(k, "site", "name", c->obs_name);
    g_key_file_set_double(k, "report", "tel_aperture", c->tel_aperture); g_key_file_set_double(k, "report", "tel_fratio", c->tel_fratio);
    g_key_file_set_string(k, "report", "tel_design", c->tel_design); g_key_file_set_string(k, "report", "detector", c->detector);
    g_key_file_set_string(k, "report", "ack", c->ack); g_key_file_set_string(k, "report", "comment", c->comment);
    g_key_file_set_double(k, "instrument", "focal_mm", c->focal_mm);
    g_key_file_set_double(k, "instrument", "pixel_w_um", c->pix_w_um); g_key_file_set_double(k, "instrument", "pixel_h_um", c->pix_h_um);
    g_key_file_set_double(k, "instrument", "saturation", c->saturation);
    g_key_file_set_integer(k, "instrument", "flip_h", c->flip_h); g_key_file_set_integer(k, "instrument", "flip_v", c->flip_v);
    g_key_file_set_double(k, "instrument", "pa", c->pa); g_key_file_set_double(k, "instrument", "var_pa", c->var_pa);
    g_key_file_set_double(k, "instrument", "var_focal", c->var_focal); g_key_file_set_double(k, "instrument", "pointing", c->pointing);
    g_key_file_set_integer(k, "catalog", "kind", c->cat_kind); g_key_file_set_string(k, "catalog", "vizier", c->vizier);
    g_key_file_set_string(k, "catalog", "uast_dir", c->uast_dir); g_key_file_set_string(k, "catalog", "csv", c->csv_path);
    g_key_file_set_double(k, "catalog", "mag_bright", c->mag_bright); g_key_file_set_double(k, "catalog", "mag_faint", c->mag_faint);
    g_key_file_set_integer(k, "catalog", "timeout", c->timeout);
    g_key_file_set_double(k, "detect", "sigma", c->dp.kappa); g_key_file_set_integer(k, "detect", "minpix", c->dp.minpix);
    g_key_file_set_integer(k, "detect", "mesh", c->dp.mesh); g_key_file_set_integer(k, "detect", "edge", c->dp.edge);
    g_key_file_set_integer(k, "detect", "max_stars", c->dp.maxstars); g_key_file_set_integer(k, "detect", "method", c->dp.method);
    g_key_file_set_double(k, "detect", "gain", c->dp.gain); g_key_file_set_double(k, "detect", "min_fwhm", c->dp.min_fwhm);
    g_key_file_set_double(k, "detect", "aperture", c->aperture);
    g_key_file_set_integer(k, "reduction", "order", c->order); g_key_file_set_double(k, "reduction", "max_resid", c->max_resid);
    g_key_file_set_double(k, "reduction", "match_radius", c->match_radius);
    g_key_file_set_integer(k, "reduction", "write_log", c->write_log);
    g_key_file_set_integer(k, "reduction", "save_wcs", c->save_wcs);
    g_key_file_set_integer(k, "time", "date_obs_is_mid", c->date_is_mid); g_key_file_set_double(k, "time", "offset", c->time_offset);
    g_key_file_set_string(k, "report", "band", c->band); g_key_file_set_string(k, "report", "clear_band", c->clear_band); g_key_file_set_integer(k, "report", "mag_decimals", c->mag_decimals);
    g_key_file_set_integer(k, "asteroids", "source", c->ast_source); g_key_file_set_integer(k, "asteroids", "ask_days", c->ast_ask_days);
    g_key_file_set_double(k, "asteroids", "mag", c->ast_mag); g_key_file_set_integer(k, "asteroids", "arrow_min", c->ast_arrow_min);
    g_key_file_set_integer(k, "asteroids", "ellipses", c->ell_show); g_key_file_set_integer(k, "asteroids", "ellipse_sigma", c->ell_sigma);
    { char tmp[sizeof c->own_orbits]; snprintf(tmp, sizeof tmp, "%s", c->own_orbits); for (char *q = tmp; *q; q++) if (*q == '\n') *q = ';';
      g_key_file_set_string(k, "asteroids", "own_orbits", tmp); }
    char *dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    gsize len; char *data = g_key_file_to_data(k, &len, NULL);
    int ok = g_file_set_contents(path, data, (gssize)len, NULL);
    g_free(data); g_key_file_free(k);
    return ok ? 0 : -1;
}

/* Astrometrica writes Windows INI files: values are taken raw (paths have backslashes) and trimmed. */
static int raw(GKeyFile *k, const char *grp, const char *key, char *out, size_t len) {
    char *v = g_key_file_get_value(k, grp, key, NULL);
    if (!v) return 0;
    g_strstrip(v);
    snprintf(out, len, "%s", v);
    g_free(v);
    return 1;
}

static int rawd(GKeyFile *k, const char *grp, const char *key, double *out) {
    char b[64];
    if (!raw(k, grp, key, b, sizeof b) || !*b) return 0;
    for (char *p = b; *p; p++) if (*p == ',') *p = '.';   /* Windows with a decimal comma */
    char *e; double v = g_ascii_strtod(b, &e);
    if (e == b) return 0;
    *out = v;
    return 1;
}

int config_import_astrometrica(Config *c, const char *path, char *notes, size_t len) {
    gchar *text = NULL; gsize tl = 0;
    if (!g_file_get_contents(path, &text, &tl, NULL)) return -1;
    /* Windows files may be Latin-1: make it valid UTF-8 for GKeyFile */
    if (!g_utf8_validate(text, (gssize)tl, NULL)) {
        gchar *u = g_convert(text, (gssize)tl, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
        g_free(text); text = u;
        if (!text) return -1;
        tl = strlen(text);
    }
    GKeyFile *k = g_key_file_new();
    if (!g_key_file_load_from_data(k, text, tl, 0, NULL)) { g_free(text); g_key_file_free(k); return -1; }
    g_free(text);
    int n = 0; double v; char s[256];
    GString *nt = g_string_new(NULL);
#define TAKE(cond) do { if (cond) n++; } while (0)
    TAKE(rawd(k, "Settings", "ApertureRadius", &c->aperture));
    if (rawd(k, "Settings", "SigmaLimit", &v) && v > 0) { c->dp.kappa = v; n++; }
    if (rawd(k, "Settings", "MinFWHM", &v)) { c->dp.min_fwhm = v; n++; }
    if (rawd(k, "Settings", "MinMag", &v)) { c->mag_faint = v; n++; }       /* Astrometrica: MinMag is the faint end */
    if (rawd(k, "Settings", "MaxMag", &v)) { c->mag_bright = v; n++; }
    TAKE(rawd(k, "Settings", "PosResidual", &c->max_resid));
    if (rawd(k, "Settings", "FitOrder", &v) && v >= 1 && v <= 3) { c->order = (int)v; n++; }
    TAKE(rawd(k, "Settings", "MatchRadius", &c->match_radius));
    if (rawd(k, "Settings", "SaveWCS", &v)) { c->save_wcs = v != 0; n++; }
    if (rawd(k, "Settings", "PixelWide", &v) && v > 0) { c->pix_w_um = v * 1000; n++; }   /* mm -> um */
    if (rawd(k, "Settings", "PixelHigh", &v) && v > 0) { c->pix_h_um = v * 1000; n++; }
    TAKE(rawd(k, "Settings", "Saturation", &c->saturation));
    TAKE(rawd(k, "Settings", "FocalLength", &c->focal_mm));
    TAKE(rawd(k, "Settings", "VarFocalLen", &c->var_focal));
    TAKE(rawd(k, "Settings", "PA", &c->pa));
    TAKE(rawd(k, "Settings", "VarPA", &c->var_pa));
    TAKE(rawd(k, "Settings", "Pointing", &c->pointing));
    if (rawd(k, "Settings", "FlipHoriz", &v)) { c->flip_h = v != 0; n++; }
    if (rawd(k, "Settings", "FlipVert", &v)) { c->flip_v = v != 0; n++; }
    if (rawd(k, "Settings", "TimeMode", &v)) { c->date_is_mid = v == 1; n++; }
    TAKE(rawd(k, "Settings", "TimeOffset", &c->time_offset));
    /* the band Astrometrica gave to the magnitudes of unfiltered images */
    if (raw(k, "Settings", "Color", s, sizeof s) && *s) {
        if (strchr("GRV", s[0]) && !s[1]) { snprintf(c->clear_band, sizeof c->clear_band, "%c", s[0]); n++; }
        else g_string_append_printf(nt, _("Astrometrica reducía en la banda %s; aquí las imágenes sin filtro van en %s.\n"), s, c->clear_band);
    }
    if (rawd(k, "Settings", "ExtraDigitMag", &v)) { c->mag_decimals = v != 0 ? 2 : 1; n++; }
    if (raw(k, "ObservingSite", "MPCCode", s, sizeof s) && *s) { snprintf(c->mpc_code, sizeof c->mpc_code, "%.3s", s); n++; }
    /* Astrometrica counts longitude positive to the west */
    if (rawd(k, "ObservingSite", "Longitude", &v)) { c->lon = -v; n++; }
    TAKE(rawd(k, "ObservingSite", "Latitude", &c->lat));
    TAKE(rawd(k, "ObservingSite", "Height", &c->alt));
    TAKE(raw(k, "ObservingSite", "Contact1", c->contact1, sizeof c->contact1));
    TAKE(raw(k, "ObservingSite", "Contact2", c->contact2, sizeof c->contact2));
    TAKE(raw(k, "ObservingSite", "eMail", c->email, sizeof c->email));
    TAKE(raw(k, "ObservingSite", "Observer", c->observer, sizeof c->observer));
    TAKE(raw(k, "ObservingSite", "Measurer", c->measurer, sizeof c->measurer));
    TAKE(raw(k, "ObservingSite", "Telescope", c->telescope, sizeof c->telescope));
    config_parse_tel(c);
    if (raw(k, "Internet", "VizierServer", s, sizeof s) && *s) {
        /* the old CfA mirror no longer answers: keep the CDS server */
        if (!strstr(s, "cfa.harvard.edu")) { snprintf(c->vizier, sizeof c->vizier, "%s", s); n++; }
        else g_string_append(nt, _("El espejo de VizieR del CfA ya no funciona: se usa vizier.cds.unistra.fr.\n"));
    }
    if (raw(k, "Settings", "Catalog", s, sizeof s))
        g_string_append(nt, _("El catálogo de Astrometrica (UCAC-4, USNO…) se reemplaza por Gaia DR3.\n"));
    g_string_append(nt, _("El umbral de detección se aplica sobre la imagen suavizada: con 3σ pueden aparecer más detecciones débiles que en Astrometrica.\n"));
    g_key_file_free(k);
    snprintf(notes, len, "%s", nt->str);
    g_string_free(nt, TRUE);
    return n;
}

double config_scale(const Config *c, const Header *h) {
    double f = c->focal_mm, p = c->pix_w_um, v, bx = 1;
    if (hdr_get_double(h, "FOCALLEN", &v) && v > 10) f = v;
    if (hdr_get_double(h, "XPIXSZ", &v) && v > 0.5 && v < 100) {
        p = v;   /* MaxIm: XPIXSZ already includes the binning */
    } else if (hdr_get_double(h, "XBINNING", &v) && v >= 1) bx = v;
    if (f <= 0 || p <= 0) return 0;
    return 206.264806 * p * bx / f;
}

void config_solve_params(const Config *c, SolveParams *sp) {
    solve_defaults(sp);
    sp->order = c->order;
    sp->max_resid = c->max_resid;
    sp->match_radius = c->match_radius > 0 ? c->match_radius : 2;
    sp->scale_tol = c->var_focal > 0 ? c->var_focal / 100 : 0.05;
    sp->pointing = c->pointing > 0 ? c->pointing : 5;
    sp->allow_flip = 1;
}

char config_photo_band(const Config *c, const char *filter) {
    if (c->band[0]) return c->band[0];
    return filter_band(filter, c->clear_band[0] ? c->clear_band[0] : 'G', NULL);
}

void config_parse_tel(Config *c) {
    char t[128];
    snprintf(t, sizeof t, "%s", c->telescope);
    for (char *p = t; *p; p++) *p = (char)tolower((unsigned char)*p);
    double ap = atof(t);
    if (ap > 0 && ap < 20) c->tel_aperture = ap;
    const char *f = strstr(t, "f/");
    if (f && atof(f + 2) > 0) c->tel_fratio = atof(f + 2);
    if (strstr(t, "refract")) snprintf(c->tel_design, sizeof c->tel_design, "Refractor");
    else if (strstr(t, "schmidt") && !strstr(t, "cassegrain")) snprintf(c->tel_design, sizeof c->tel_design, "Schmidt");
    else if (strstr(t, "reflect") || strstr(t, "cassegrain") || strstr(t, "newton")) snprintf(c->tel_design, sizeof c->tel_design, "Reflector");
    if (strstr(t, "cmos")) snprintf(c->detector, sizeof c->detector, "CMOS");
    else if (strstr(t, "ccd")) snprintf(c->detector, sizeof c->detector, "CCD");
}

void config_tel_line(const Config *c, char *out, size_t len) {
    if (c->telescope[0]) { snprintf(out, len, "%s", c->telescope); return; }
    if (!(c->tel_aperture > 0)) { out[0] = 0; return; }
    char fr[24] = "", d[16];
    if (c->tel_fratio > 0) snprintf(fr, sizeof fr, " f/%.1f", c->tel_fratio);
    snprintf(d, sizeof d, "%s", c->tel_design[0] ? c->tel_design : "Reflector");
    for (char *p = d; *p; p++) *p = (char)tolower((unsigned char)*p);
    snprintf(out, len, "%.2f-m%s %s + %s", c->tel_aperture, fr, d, c->detector[0] ? c->detector : "CCD");
}

void config_hfconfig(const Config *c, HfConfig *h) {
    hf_config_init(h);
    if (c->lat != 0 || c->lon != 0) { h->lat = c->lat; h->lon = c->lon; h->elev = c->alt; }
    snprintf(h->observer, sizeof h->observer, "%s", c->observer);
    char tel[200];
    config_tel_line(c, tel, sizeof tel);
    snprintf(h->telescope, sizeof h->telescope, "%s", tel);
    h->focal_mm = c->focal_mm;
    h->pixel_um = c->pix_w_um;
    h->gain = c->dp.gain > 0 && c->dp.gain != 1 ? c->dp.gain : 0;
    h->aperture_mm = c->tel_aperture * 1000;
    h->date_is_mid = c->date_is_mid;
    snprintf(h->software, sizeof h->software, "Astrometria %s", AG_VERSION);
}

const char *config_ast_path(void) {
    static char p[1024];
    if (!p[0]) snprintf(p, sizeof p, "%s/astrometria/asteroids.bin", g_get_user_data_dir());
    return p;
}

const char *config_unc_path(void) {
    static char p[1024];
    if (!p[0]) snprintf(p, sizeof p, "%s/astrometria/asteroids-unc.bin", g_get_user_data_dir());
    return p;
}

const char *config_jpl_dir(void) {
    static char p[1024];
    if (!p[0]) snprintf(p, sizeof p, "%s/astrometria/jpl", g_get_user_cache_dir());
    return p;
}

const char *config_ast_url(int source) {
    switch (source) {
    case 1: return "https://minorplanetcenter.net/iau/MPCORB/NEA.txt";
    case 2: return "https://ftp.lowell.edu/pub/elgb/astorb.dat.gz";
    default: return "https://minorplanetcenter.net/iau/MPCORB/MPCORB.DAT.gz";
    }
}

const char *config_ast_name(int source) {
    switch (source) { case 1: return "NEA.txt"; case 2: return "astorb.dat.gz"; default: return "MPCORB.DAT.gz"; }
}

/* Astrometria se llamaba Astrographia hasta la 0.10. La primera vez que arranca con el nombre nuevo se lleva la
 * configuración (~/.config), los datos (~/.local/share: órbitas de los asteroides, órbitas propias, ObsCodes) y el
 * caché (~/.cache: VizieR, JPL) a las carpetas nuevas, y deja en el lugar viejo un enlace a la nueva, así las rutas
 * guardadas en la configuración (órbitas propias, catálogo propio) siguen valiendo. Si ya existe la carpeta nueva no
 * toca nada. */
void config_migrate_old_name(void) {
    const char *base[3] = { g_get_user_config_dir(), g_get_user_data_dir(), g_get_user_cache_dir() };
    for (int i = 0; i < 3; i++) {
        char *old = g_build_filename(base[i], "astrographia", NULL), *neu = g_build_filename(base[i], "astrometria", NULL);
        if (g_file_test(old, G_FILE_TEST_IS_DIR) && !g_file_test(old, G_FILE_TEST_IS_SYMLINK) &&
            !g_file_test(neu, G_FILE_TEST_EXISTS) && g_rename(old, neu) == 0) {
#ifndef _WIN32                    /* en Windows no hubo Astrographia: no hay nada viejo que enlazar */
            if (symlink(neu, old) != 0) { /* sin el enlace igual anda: solo las rutas viejas guardadas dejan de valer */ }
#endif
            if (i == 0) {
                char *ini0 = g_build_filename(neu, "astrographia.ini", NULL), *ini1 = g_build_filename(neu, "astrometria.ini", NULL);
                if (g_file_test(ini0, G_FILE_TEST_EXISTS) && !g_file_test(ini1, G_FILE_TEST_EXISTS)) g_rename(ini0, ini1);
                g_free(ini0); g_free(ini1);
            }
        }
        g_free(old); g_free(neu);
    }
}
