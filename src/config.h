/* Astrographia — configuration: site, instrument, catalogue, detection, reduction, report.
 * Kept in ~/.config/astrographia/astrographia.ini. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#ifndef AG_CONFIG_H
#define AG_CONFIG_H

#include "../core/detect.h"
#include "../core/plate.h"

typedef struct {
    /* site */
    char   mpc_code[8];
    double lon, lat, alt;          /* deg (east positive), deg, m */
    char   observer[128], measurer[128], contact1[128], contact2[128], email[128], telescope[128];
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
    int    write_log, save_wcs;   /* astrographia.log next to the images; WCS into the header of each image */
    /* time */
    int    date_is_mid;
    double time_offset;            /* s, added to the times in the header */
    /* report */
    char   band[4];                /* band of the photometry forced for every image; empty = from the filter of each */
    char   clear_band[4];          /* band for images without filter (clear, luminance): "G", "R" or "V" */
    int    mag_decimals;
} Config;

void config_defaults(Config *c);
int  config_load(Config *c, const char *path);
int  config_save(const Config *c, const char *path);

/* Reads the [Settings] and [ObservingSite] of an Astrometrica .cfg file. Returns how many values were taken,
 * -1 if the file cannot be read; notes says what could not be carried over. */
int  config_import_astrometrica(Config *c, const char *path, char *notes, size_t len);

/* Scale from the instrument, arcsec/px (0 if unknown); the header (FOCALLEN, XPIXSZ) wins when present. */
double config_scale(const Config *c, const Header *h);

void config_solve_params(const Config *c, SolveParams *sp);

/* The band of the photometry of an image with this FILTER (the forced band, or the one of its filter). */
char config_photo_band(const Config *c, const char *filter);

#endif
