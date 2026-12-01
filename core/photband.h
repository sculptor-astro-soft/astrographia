/* Astrographia — photometric bands: what the filter of an image is, and catalogue magnitudes in that band.
 * Part of the core shared with Photometria. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Gaia G is turned into Johnson-Cousins V, R, I and SDSS g, r, i with the polynomials in BP - RP of the Gaia DR3
 * documentation (section 5.5.1, Tables 5.8 and 5.9; Riello et al. 2021, Table C.2), within their colour ranges. */
#ifndef AG_PHOTBAND_H
#define AG_PHOTBAND_H

typedef enum {
    FILT_CLEAR = 0,     /* no filter, clear, luminance: the band is chosen in the settings (G by default) */
    FILT_BROAD,         /* a photometric band: B V R I, g r i z */
    FILT_RGB,           /* red, green or blue of a colour set: taken as R, V, B, approximately */
    FILT_NARROW,        /* H-alpha, [O III], [S II]...: no broad-band photometry; reduced as clear */
    FILT_UNKNOWN        /* a name not understood: reduced as clear */
} FilterKind;

/* The band of a FILTER keyword. clear_band: the band for clear / no filter ('G', 'R' or 'V').
 * Returns the band letter ('G', 'V', 'R', 'B', 'I', 'g', 'r', 'i', 'z') and the kind of filter. */
char filter_band(const char *filter, char clear_band, FilterKind *kind);

/* A readable name of the filter, for messages: "Clear", "V", "R (rojo)", "Hα", or the keyword as it is. */
void filter_label(const char *filter, char *out, int len);

/* Magnitude in `band` of a star with Gaia G and BP - RP (0 = ok; -1 if there is no relation for that band or
 * the colour is outside its range). Band 'G' is G itself. */
int gaia_to_band(char band, double G, double bprp, double *m);

/* Whether a band can be derived from Gaia G and BP - RP. */
int gaia_band_ok(char band);

/* BP - RP range of the stars used for the zero point when there are enough of them: about the colour of the Sun
 * (0.82) and of the asteroids, so the colour of the object hardly matters in a clear image. */
#define SOLAR_BPRP_MIN 0.55
#define SOLAR_BPRP_MAX 1.20

#endif
