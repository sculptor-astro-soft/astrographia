/* Astrometria — configuration: site, instrument, catalogue, detection, reduction, report.
 * Kept in ~/.config/astrometria/astrometria.ini. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_CONFIG_H
#define AG_CONFIG_H

#include "../core/detect.h"
#include "../core/plate.h"

typedef struct {
    /* site */
    char   mpc_code[8];
    double lon, lat, alt;          /* deg (east positive), deg, m */
    char   observer[128], measurer[128], contact1[128], contact2[128], email[128], telescope[128];
    char   obs_name[128];          /* name of the observatory (ADES) */
    /* report to the MPC */
    double tel_aperture, tel_fratio;   /* m; focal ratio (0 = unknown) */
    char   tel_design[16];         /* "Reflector", "Refractor", "Schmidt" */
    char   detector[8];            /* "CCD" or "CMOS" */
    char   ack[128];               /* ACK line: subject of the MPC acknowledgement (empty = automatic) */
    char   comment[256];           /* COM lines */
    /* instrument */
    double focal_mm, pix_w_um, pix_h_um, saturation;
    int    flip_h, flip_v;
    double pa, var_pa, var_focal, pointing;   /* deg, deg, %, arcmin */
    /* catalogue */
    int    cat_kind;               /* CAT_VIZIER_GAIA, CAT_UAST, CAT_CSV */
    char   vizier[128], uast_dir[1024], csv_path[1024];
    double mag_bright, mag_faint;
    int    timeout;
    /* detection (aperture 0 = 1.5 FWHM) */
    DetectParams dp;
    double aperture;
    /* reduction */
    int    order;
    double max_resid, match_radius;
    int    write_log, save_wcs;   /* astrometria.log next to the images; WCS into the header of each image */
    /* time */
    int    date_is_mid;
    double time_offset;            /* s, added to the times in the header */
    /* report */
    char   band[4];                /* band of the photometry forced for every image; empty = from the filter of each */
    char   clear_band[4];          /* band for images without filter (clear, luminance): "G", "R" or "V" */
    int    mag_decimals;
    /* known asteroids */
    int    ast_source;             /* 0 MPCORB (all), 1 only NEAs (NEA.txt), 2 astorb of Lowell */
    int    ast_ask_days;           /* at start, offer to update the orbits when older than this (0 = never ask) */
    double ast_mag;                /* magnitude limit of the overlay */
    int    ast_arrow_min;          /* length of the motion arrow, minutes (0 = the span of the series) */
    int    ell_show;               /* uncertainty ellipses shown: 1 U (MPCORB), 2 CEU (astorb), 4 covariance (JPL) */
    int    ell_sigma;              /* 1 or 3 */
    char   own_orbits[4096];       /* own orbits shown on the images, paths separated by '\n' */
} Config;

/* Where the converted orbits are kept: ~/.local/share/astrometria/asteroids.bin */
const char *config_ast_path(void);
const char *config_unc_path(void);     /* the uncertainties of the other catalogue */
const char *config_jpl_dir(void);      /* the covariances downloaded from JPL */
/* Address of the orbit file of a source (MPCORB.DAT.gz, NEA.txt, astorb.dat.gz) and a short name for it. */
const char *config_ast_url(int source);
const char *config_ast_name(int source);

void config_defaults(Config *c);
int  config_load(Config *c, const char *path);
int  config_save(const Config *c, const char *path);

/* Reads the [Settings] and [ObservingSite] of an Astrometrica .cfg file. Returns how many values were taken,
 * -1 if the file cannot be read; notes says what could not be carried over. */
int  config_import_astrometrica(Config *c, const char *path, char *notes, size_t len);

/* Scale from the instrument, arcsec/px (0 if unknown); the header (FOCALLEN, XPIXSZ) wins when present. */
double config_scale(const Config *c, const Header *h);

void config_solve_params(const Config *c, SolveParams *sp);

/* Aperture, focal ratio, design and detector read from a TEL text such as "0.35-m f/3.0 Reflector + CCD". */
void config_parse_tel(Config *c);
/* What the header sanitization may take from the Preferences. */
#include "../core/hdrfix.h"
void config_hfconfig(const Config *c, HfConfig *h);
/* The TEL line: the text of the settings, or one built from aperture, focal ratio, design and detector. */
void config_tel_line(const Config *c, char *out, size_t len);

/* The band of the photometry of an image with this FILTER (the forced band, or the one of its filter). */
char config_photo_band(const Config *c, const char *filter);

/* The first run after the rename from Astrographia: moves ~/.config, ~/.local/share and ~/.cache. */
void config_migrate_old_name(void);

#endif
