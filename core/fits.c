/* Sculptor Astro Core — FITS images. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#define _GNU_SOURCE
#include "fits.h"
#include "gettext.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_PIXELS 400000000LL   /* 1.6 GB of float32: far beyond any amateur sensor */
#define MAX_HDUS 64

/* ------------------------------------------------------------------ header */

void hdr_init(Header *h) { h->n = h->cap = 0; h->card = NULL; }

void hdr_free(Header *h) { free(h->card); hdr_init(h); }

static int hdr_grow(Header *h) {
    if (h->n < h->cap) return 0;
    int cap = h->cap ? h->cap * 2 : 64;
    void *p = realloc(h->card, (size_t)cap * sizeof *h->card);
    if (!p) return -1;
    h->card = p; h->cap = cap;
    return 0;
}

int hdr_append_raw(Header *h, const char *card80) {
    if (hdr_grow(h)) return -1;
    char *c = h->card[h->n++];
    size_t l = strnlen(card80, FITS_CARD);
    memcpy(c, card80, l);
    memset(c + l, ' ', FITS_CARD - l);
    c[FITS_CARD] = 0;
    return 0;
}

int hdr_copy(Header *dst, const Header *src) {
    hdr_init(dst);
    for (int i = 0; i < src->n; i++) if (hdr_append_raw(dst, src->card[i])) return -1;
    return 0;
}

/* Keyword of a card, trimmed, in kw[9]. */
static void card_key(const char *c, char kw[9]) {
    memcpy(kw, c, 8); kw[8] = 0;
    for (int i = 7; i >= 0 && kw[i] == ' '; i--) kw[i] = 0;
}

int fits_key_valid(const char *key) {
    size_t l = strlen(key);
    if (l == 0 || l > 8) return 0;
    for (size_t i = 0; i < l; i++) {
        char c = key[i];
        if (!(isupper((unsigned char)c) || isdigit((unsigned char)c) || c == '-' || c == '_')) return 0;
    }
    return 1;
}

int hdr_find(const Header *h, const char *key) {
    char kw[9];
    for (int i = 0; i < h->n; i++) {
        card_key(h->card[i], kw);
        if (strcmp(kw, key) == 0 && h->card[i][8] == '=') return i;
    }
    return -1;
}

/* Raw value field of a card (after "= "), with string unquoted. Returns 1 if string. */
static int card_value(const char *c, char *out, size_t len) {
    const char *p = c + 10, *end = c + FITS_CARD;
    while (p < end && *p == ' ') p++;
    size_t k = 0;
    if (p < end && *p == '\'') {
        p++;
        while (p < end) {
            if (*p == '\'') {
                if (p + 1 < end && p[1] == '\'') { if (k + 1 < len) out[k++] = '\''; p += 2; continue; }
                break;
            }
            if (k + 1 < len) out[k++] = *p;
            p++;
        }
        while (k > 0 && out[k - 1] == ' ') k--;   /* trailing blanks are not significant */
        out[k] = 0;
        return 1;
    }
    while (p < end && *p != '/' && k + 1 < len) out[k++] = *p++;
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = 0;
    return 0;
}

int hdr_get_str(const Header *h, const char *key, char *out, size_t len) {
    int i = hdr_find(h, key);
    if (i < 0 || len == 0) return 0;
    card_value(h->card[i], out, len);
    return 1;
}

int hdr_get_double(const Header *h, const char *key, double *v) {
    char buf[80];
    int i = hdr_find(h, key);
    if (i < 0) return 0;
    if (card_value(h->card[i], buf, sizeof buf)) {
        /* some programs quote numbers; accept them */
    }
    for (char *p = buf; *p; p++) if (*p == 'D' || *p == 'd') *p = 'E';
    if (!strcmp(buf, "T")) { *v = 1; return 1; }
    if (!strcmp(buf, "F")) { *v = 0; return 1; }
    char *e; errno = 0;
    double d = strtod(buf, &e);
    if (e == buf || errno) return 0;
    while (*e == ' ') e++;
    if (*e) return 0;
    *v = d;
    return 1;
}

int hdr_get_int(const Header *h, const char *key, long *v) {
    double d;
    if (!hdr_get_double(h, key, &d) || !isfinite(d)) return 0;
    *v = (long)llround(d);
    return 1;
}

/* FITS headers are printable ASCII: Spanish letters lose the accent, anything else becomes '?'. */
static void ascii_copy(char *dst, size_t len, const char *src) {
    static const char from[] = "\xa1\xa9\xad\xb3\xba\xb1\xbc\x81\x89\x8d\x93\x9a\x91\x9c\xa0\xa8\xac\xb2\xb9\xa7\x87";
    static const char to[]   = "aeiounuAEIOUNUaeiouc" "C";
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && k + 1 < len; p++) {
        if (*p >= 32 && *p <= 126) { dst[k++] = (char)*p; continue; }
        if (*p == 0xC3 && p[1]) {
            const char *f = strchr(from, (char)p[1]);
            dst[k++] = f ? to[f - from] : '?';
            p++;
            continue;
        }
        if ((*p & 0xC0) == 0x80) continue;          /* other continuation bytes */
        dst[k++] = '?';
    }
    dst[k] = 0;
}

static int hdr_put(Header *h, const char *key, const char *valfield, const char *comment) {
    if (!fits_key_valid(key)) return -1;
    char c[FITS_CARD + 1], com[FITS_CARD + 1] = "";
    if (comment) ascii_copy(com, sizeof com, comment);
    int n = snprintf(c, sizeof c, "%-8s= %s", key, valfield);
    if (*com && n < FITS_CARD - 3)
        snprintf(c + n, sizeof c - (size_t)n, " / %s", com);
    int i = hdr_find(h, key);
    if (i >= 0) {
        size_t l = strnlen(c, FITS_CARD);
        memcpy(h->card[i], c, l);
        memset(h->card[i] + l, ' ', FITS_CARD - l);
        h->card[i][FITS_CARD] = 0;
        return 0;
    }
    return hdr_append_raw(h, c);
}

int hdr_set_str(Header *h, const char *key, const char *val0, const char *comment) {
    char q[72], val[80]; size_t k = 0;
    ascii_copy(val, sizeof val, val0);
    q[k++] = '\'';
    for (const char *p = val; *p && k < 66; p++) {
        char ch = *p;
        q[k++] = ch;
        if (ch == '\'') q[k++] = '\'';
    }
    while (k < 9) q[k++] = ' ';          /* strings are at least 8 characters */
    q[k++] = '\''; q[k] = 0;
    return hdr_put(h, key, q, comment);
}

int hdr_set_double(Header *h, const char *key, double v, const char *comment) {
    char b[32];
    if (!isfinite(v)) return -1;
    snprintf(b, sizeof b, "%20.12G", v);
    if (!strpbrk(b, ".E")) { size_t l = strlen(b); if (l < 30) { b[l] = '.'; b[l + 1] = 0; } }
    return hdr_put(h, key, b, comment);
}

int hdr_set_int(Header *h, const char *key, long v, const char *comment) {
    char b[32]; snprintf(b, sizeof b, "%20ld", v);
    return hdr_put(h, key, b, comment);
}

int hdr_add_history(Header *h, const char *text0) {
    char c[FITS_CARD + 1], buf[1024];
    ascii_copy(buf, sizeof buf, text0);
    const char *text = buf;
    size_t l = strlen(text);
    do {
        snprintf(c, sizeof c, "HISTORY %.72s", text);
        if (hdr_append_raw(h, c)) return -1;
        text += l > 72 ? 72 : l;
        l = strlen(text);
    } while (l > 0);
    return 0;
}

/* ------------------------------------------------------------------ image */

void image_init(Image *im) { memset(im, 0, sizeof *im); hdr_init(&im->hdr); }

void image_free(Image *im) { free(im->data); hdr_free(&im->hdr); image_init(im); }

int image_alloc(Image *im, int w, int h) {
    if (w <= 0 || h <= 0 || (long long)w * h > MAX_PIXELS) return -1;
    float *d = malloc((size_t)w * (size_t)h * sizeof(float));
    if (!d) return -1;
    free(im->data);
    im->data = d; im->w = w; im->h = h;
    return 0;
}

/* ------------------------------------------------------------------ reading */

static int host_little(void) { const uint16_t one = 1; return *(const uint8_t *)&one == 1; }

#define ERR(...) do { if (err) snprintf(err, errlen, __VA_ARGS__); goto fail; } while (0)

static void addwarn(char *warn, size_t warnlen, const char *msg) {
    if (!warn || !warnlen) return;
    size_t l = strlen(warn);
    if (strstr(warn, msg)) return;
    snprintf(warn + l, warnlen - l, "%s%s", l ? "; " : "", msg);
}

/* Reads one header starting at *off. Leaves *off at the start of the data. */
static int read_hdu_header(FILE *f, long long fsize, long long *off, Header *h, char *err, size_t errlen,
                           char *warn, size_t warnlen) {
    char block[FITS_BLOCK];
    hdr_init(h);
    for (int nb = 0;; nb++) {
        if (*off + FITS_BLOCK > fsize) ERR(_("la cabecera termina antes de END (archivo truncado)"));
        if (nb > 2000) ERR(_("cabecera demasiado larga"));
        if (fseeko(f, *off, SEEK_SET) || fread(block, 1, FITS_BLOCK, f) != FITS_BLOCK) ERR(_("no se pudo leer la cabecera"));
        *off += FITS_BLOCK;
        for (int i = 0; i < FITS_BLOCK / FITS_CARD; i++) {
            char *c = block + i * FITS_CARD;
            for (int k = 0; k < FITS_CARD; k++)
                if ((unsigned char)c[k] < 32 || (unsigned char)c[k] > 126) { c[k] = ' '; addwarn(warn, warnlen, _("caracteres no válidos en la cabecera")); }
            char kw[9]; card_key(c, kw);
            if (!strcmp(kw, "END")) return 0;
            if (hdr_append_raw(h, c)) ERR(_("sin memoria"));
        }
    }
fail:
    hdr_free(h);
    return -1;
}

static void inherit_primary(Header *ext, const Header *prim) {
    static const char *skip[] = { "SIMPLE", "BITPIX", "NAXIS", "NAXIS1", "NAXIS2", "NAXIS3", "EXTEND", "BZERO",
                                  "BSCALE", "BLANK", "END", "PCOUNT", "GCOUNT", "CHECKSUM", "DATASUM", NULL };
    for (int i = 0; i < prim->n; i++) {
        char kw[9]; card_key(prim->card[i], kw);
        if (!kw[0] || !strcmp(kw, "COMMENT") || !strcmp(kw, "HISTORY")) continue;
        int bad = 0;
        for (int k = 0; skip[k]; k++) if (!strcmp(kw, skip[k])) bad = 1;
        if (bad || hdr_find(ext, kw) >= 0) continue;
        hdr_append_raw(ext, prim->card[i]);
    }
}

int fits_read_header(const char *path, Header *h, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { if (err) snprintf(err, errlen, "%s", strerror(errno)); hdr_init(h); return -1; }
    struct stat st; fstat(fileno(f), &st);
    long long off = 0;
    int r = read_hdu_header(f, (long long)st.st_size, &off, h, err, errlen, NULL, 0);
    fclose(f);
    return r;
}

int fits_read(const char *path, Image *im, char *err, size_t errlen, char *warn, size_t warnlen) {
    image_init(im);
    if (warn && warnlen) warn[0] = 0;
    Header prim, h;
    hdr_init(&prim); hdr_init(&h);
    unsigned char *row = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) { if (err) snprintf(err, errlen, "%s: %s", path, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fileno(f), &st)) ERR(_("no se pudo ver el tamaño del archivo"));
    long long fsize = (long long)st.st_size, off = 0;
    if (fsize < FITS_BLOCK) ERR(_("no es un archivo FITS (demasiado chico)"));

    int found = 0;
    for (int hdu = 0; hdu < MAX_HDUS && off < fsize; hdu++) {
        if (read_hdu_header(f, fsize, &off, &h, err, errlen, warn, warnlen)) goto fail;
        char kw[9]; card_key(h.card[0], kw);
        char xt[32] = "";
        if (hdu == 0) {
            if (h.n == 0 || strcmp(kw, "SIMPLE")) ERR(_("no es un archivo FITS (falta SIMPLE)"));
        } else {
            if (strcmp(kw, "XTENSION")) break;
            hdr_get_str(&h, "XTENSION", xt, sizeof xt);
        }
        long bitpix = 0, naxis = 0, pcount = 0, gcount = 1;
        if (!hdr_get_int(&h, "BITPIX", &bitpix)) ERR(_("falta BITPIX"));
        if (!hdr_get_int(&h, "NAXIS", &naxis) || naxis < 0 || naxis > 999) ERR(_("NAXIS ausente o inválido"));
        hdr_get_int(&h, "PCOUNT", &pcount); hdr_get_int(&h, "GCOUNT", &gcount);
        if (bitpix != 8 && bitpix != 16 && bitpix != 32 && bitpix != 64 && bitpix != -32 && bitpix != -64)
            ERR(_("BITPIX %ld no válido"), bitpix);
        long long npix = naxis > 0 ? 1 : 0;
        long ax[4] = { 0, 1, 1, 1 };
        for (int k = 1; k <= naxis; k++) {
            char key[16]; snprintf(key, sizeof key, "NAXIS%d", k);
            long v;
            if (!hdr_get_int(&h, key, &v) || v < 0) ERR(_("%s ausente o inválido"), key);
            if (k <= 3) ax[k] = v;
            if (v > 0 && npix > (1LL << 40) / v) ERR(_("dimensiones absurdas"));
            npix *= v;
        }
        long long bytes = (long long)(labs(bitpix) / 8) * gcount * (pcount + npix);
        long long data_off = off;
        off += (bytes + FITS_BLOCK - 1) / FITS_BLOCK * FITS_BLOCK;

        int is_image = (hdu == 0 || !strcmp(xt, "IMAGE")) && naxis >= 2 && ax[1] > 0 && ax[2] > 0;
        if (!is_image) {
            if (hdu == 0) { hdr_copy(&prim, &h); }
            hdr_free(&h);
            continue;
        }
        if (ax[1] > 1000000 || ax[2] > 1000000 || (long long)ax[1] * ax[2] > MAX_PIXELS) ERR(_("imagen demasiado grande (%ld × %ld)"), ax[1], ax[2]);
        int bpp = (int)(labs(bitpix) / 8);
        long long need = (long long)ax[1] * ax[2] * bpp;
        if (data_off + need > fsize) ERR(_("el archivo está truncado: faltan datos de la imagen"));
        if (data_off + bytes > fsize) addwarn(warn, warnlen, _("el archivo está truncado después del primer plano"));

        double bzero = 0, bscale = 1, blank = 0, satv;
        hdr_get_double(&h, "BZERO", &bzero);
        if (!hdr_get_double(&h, "BSCALE", &bscale) || bscale == 0) bscale = 1;
        int has_blank = bitpix > 0 && hdr_get_double(&h, "BLANK", &blank);
        if (naxis >= 3 && ax[3] > 1) addwarn(warn, warnlen, _("la imagen tiene varios planos; se usa el primero"));

        if (image_alloc(im, (int)ax[1], (int)ax[2])) ERR(_("sin memoria para %ld × %ld píxeles"), ax[1], ax[2]);
        im->bitpix = (int)bitpix;
        im->nplanes = naxis >= 3 ? (int)ax[3] : 1;
        size_t rowb = (size_t)im->w * bpp;
        row = malloc(rowb);
        if (!row) ERR(_("sin memoria"));
        if (fseeko(f, data_off, SEEK_SET)) ERR(_("no se pudo leer los datos"));
        int swap = host_little();
        for (int y = 0; y < im->h; y++) {
            if (fread(row, 1, rowb, f) != rowb) ERR(_("error al leer la fila %d"), y + 1);
            float *o = im->data + (size_t)y * im->w;
            for (int x = 0; x < im->w; x++) {
                unsigned char *p = row + (size_t)x * bpp, b[8];
                for (int k = 0; k < bpp; k++) b[k] = swap ? p[bpp - 1 - k] : p[k];
                double v;
                switch (bitpix) {
                case 8:   v = b[0]; break;
                case 16:  { int16_t t; memcpy(&t, b, 2); v = t; break; }
                case 32:  { int32_t t; memcpy(&t, b, 4); v = t; break; }
                case 64:  { int64_t t; memcpy(&t, b, 8); v = (double)t; break; }
                case -32: { float t; memcpy(&t, b, 4); v = t; break; }
                default:  { double t; memcpy(&t, b, 8); v = t; break; }
                }
                if (has_blank && v == blank) { o[x] = NAN; continue; }
                o[x] = (float)(bzero + bscale * v);
            }
        }
        /* saturation: explicit keyword, else the top of the integer range */
        if (hdr_get_double(&h, "SATURATE", &satv) && satv > 0) im->satlevel = satv;
        else if (bitpix == 8) im->satlevel = bzero + bscale * 255;
        else if (bitpix == 16) im->satlevel = bzero + bscale * 32767;
        else if (bitpix == 32) im->satlevel = bzero + bscale * 2147483647.0;
        if (hdu > 0) inherit_primary(&h, &prim);
        /* bytes after the image that are not another HDU: the file was probably damaged in a transfer */
        if (off < fsize) {
            char nx[9] = "";
            if (fseeko(f, off, SEEK_SET) == 0 && fread(nx, 1, 8, f) == 8 && strncmp(nx, "XTENSION", 8))
                addwarn(warn, warnlen, _("hay datos de más después de la imagen: el archivo puede estar dañado (¿se copió como texto?)"));
        } else if (off > fsize) addwarn(warn, warnlen, _("falta el relleno final del archivo"));
        im->hdr = h; hdr_init(&h);
        im->hdu = hdu;
        found = 1;
        break;
    }
    if (!found) ERR(_("el archivo no tiene ninguna imagen"));
    free(row); hdr_free(&prim); fclose(f);
    return 0;
fail:
    free(row); hdr_free(&prim); hdr_free(&h); fclose(f);
    image_free(im);
    return -1;
}

/* ------------------------------------------------------------------ writing */

static int put_card(FILE *f, const char *c, long *count) {
    char b[FITS_CARD];
    size_t l = strnlen(c, FITS_CARD);
    memcpy(b, c, l); memset(b + l, ' ', FITS_CARD - l);
    (*count)++;
    return fwrite(b, 1, FITS_CARD, f) == FITS_CARD ? 0 : -1;
}

int fits_write(const char *path, const Image *im, char *err, size_t errlen) {
    static const char *structural[] = { "SIMPLE", "BITPIX", "NAXIS", "NAXIS1", "NAXIS2", "NAXIS3", "EXTEND", "BZERO",
                                        "BSCALE", "BLANK", "XTENSION", "PCOUNT", "GCOUNT", "CHECKSUM", "DATASUM", NULL };
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmpXXXXXX", path) >= (int)sizeof tmp) { if (err) snprintf(err, errlen, _("ruta demasiado larga")); return -1; }
    int fd = mkstemp(tmp);
    if (fd < 0) { if (err) snprintf(err, errlen, "%s", strerror(errno)); return -1; }
    mode_t um = umask(0); umask(um);
    fchmod(fd, 0666 & ~um);                 /* mkstemp creates 0600; give the usual permissions */
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); unlink(tmp); if (err) snprintf(err, errlen, "%s", strerror(errno)); return -1; }
    long cards = 0;
    char c[FITS_CARD + 1];
    int bad = 0;
    bad |= put_card(f, "SIMPLE  =                    T / file conforms to FITS standard", &cards);
    bad |= put_card(f, "BITPIX  =                  -32 / 32-bit IEEE floating point", &cards);
    bad |= put_card(f, "NAXIS   =                    2", &cards);
    snprintf(c, sizeof c, "NAXIS1  = %20d", im->w); bad |= put_card(f, c, &cards);
    snprintf(c, sizeof c, "NAXIS2  = %20d", im->h); bad |= put_card(f, c, &cards);
    for (int i = 0; i < im->hdr.n; i++) {
        char kw[9]; card_key(im->hdr.card[i], kw);
        int skip = !strcmp(kw, "END");
        for (int k = 0; structural[k]; k++) if (!strcmp(kw, structural[k])) skip = 1;
        if (!skip) bad |= put_card(f, im->hdr.card[i], &cards);
    }
    bad |= put_card(f, "END", &cards);
    while (cards % (FITS_BLOCK / FITS_CARD)) bad |= put_card(f, "", &cards);
    int swap = host_little();
    size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n && !bad; i++) {
        unsigned char b[4], o[4];
        memcpy(b, &im->data[i], 4);
        for (int k = 0; k < 4; k++) o[k] = swap ? b[3 - k] : b[k];
        if (fwrite(o, 1, 4, f) != 4) bad = 1;
    }
    size_t rem = (n * 4) % FITS_BLOCK;
    if (rem && !bad) {
        static const char zero[FITS_BLOCK];
        if (fwrite(zero, 1, FITS_BLOCK - rem, f) != FITS_BLOCK - rem) bad = 1;
    }
    if (fflush(f) || fsync(fileno(f))) bad = 1;
    if (fclose(f)) bad = 1;
    if (bad || rename(tmp, path)) {
        if (err) snprintf(err, errlen, _("no se pudo escribir %s: %s"), path, strerror(errno));
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ header update in place */

static int key_matches(const char *kw, const char *pat) {
    size_t l = strlen(pat);
    if (l && pat[l - 1] == '*') return strncmp(kw, pat, l - 1) == 0;
    return strcmp(kw, pat) == 0;
}

int fits_update_header(const char *path, int hdu, const char *const *drop, const Header *add, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { if (err) snprintf(err, errlen, "%s: %s", path, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fileno(f), &st)) { fclose(f); if (err) snprintf(err, errlen, _("no se pudo leer %s"), path); return -1; }
    long long fsize = (long long)st.st_size, off = 0, hdr_off = 0, data_off = 0;
    Header h; hdr_init(&h);
    for (int k = 0; k <= hdu; k++) {
        hdr_off = off;
        if (read_hdu_header(f, fsize, &off, &h, err, errlen, NULL, 0)) { fclose(f); return -1; }
        data_off = off;
        if (k == hdu) break;
        long bitpix = 8, naxis = 0, pcount = 0, gcount = 1;
        hdr_get_int(&h, "BITPIX", &bitpix); hdr_get_int(&h, "NAXIS", &naxis);
        hdr_get_int(&h, "PCOUNT", &pcount); hdr_get_int(&h, "GCOUNT", &gcount);
        long long npix = naxis > 0 ? 1 : 0;
        for (int a = 1; a <= naxis; a++) { char key[16]; long v = 0; snprintf(key, sizeof key, "NAXIS%d", a); hdr_get_int(&h, key, &v); npix *= v; }
        long long bytes = (long long)(labs(bitpix) / 8) * gcount * (pcount + npix);
        off += (bytes + FITS_BLOCK - 1) / FITS_BLOCK * FITS_BLOCK;
        hdr_free(&h);
    }
    /* new header: the old cards minus the dropped ones, plus the new ones */
    Header nh; hdr_init(&nh);
    for (int i = 0; i < h.n; i++) {
        char kw[9]; card_key(h.card[i], kw);
        int skip = 0;
        for (int d = 0; drop && drop[d] && !skip; d++) if (key_matches(kw, drop[d])) skip = 1;
        if (!skip) hdr_append_raw(&nh, h.card[i]);
    }
    for (int i = 0; add && i < add->n; i++) hdr_append_raw(&nh, add->card[i]);
    hdr_free(&h);

    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmpXXXXXX", path) >= (int)sizeof tmp) { fclose(f); hdr_free(&nh); return -1; }
    int fd = mkstemp(tmp);
    if (fd < 0) { fclose(f); hdr_free(&nh); if (err) snprintf(err, errlen, "%s", strerror(errno)); return -1; }
    fchmod(fd, st.st_mode & 07777);
    FILE *o = fdopen(fd, "wb");
    int bad = !o;
    char buf[65536];
    /* everything before this header */
    if (!bad && fseeko(f, 0, SEEK_SET)) bad = 1;
    for (long long left = hdr_off; left > 0 && !bad;) {
        size_t n = (size_t)(left < (long long)sizeof buf ? left : (long long)sizeof buf);
        if (fread(buf, 1, n, f) != n || fwrite(buf, 1, n, o) != n) bad = 1;
        left -= (long long)n;
    }
    long cards = 0;
    for (int i = 0; i < nh.n && !bad; i++) bad |= put_card(o, nh.card[i], &cards);
    if (!bad) bad |= put_card(o, "END", &cards);
    while (!bad && cards % (FITS_BLOCK / FITS_CARD)) bad |= put_card(o, "", &cards);
    /* the data and whatever follows, unchanged */
    if (!bad && fseeko(f, data_off, SEEK_SET)) bad = 1;
    for (size_t n; !bad && (n = fread(buf, 1, sizeof buf, f)) > 0;) if (fwrite(buf, 1, n, o) != n) bad = 1;
    fclose(f);
    hdr_free(&nh);
    if (o) { if (fflush(o) || fsync(fileno(o))) bad = 1; if (fclose(o)) bad = 1; } else close(fd);
    if (bad || rename(tmp, path)) {
        if (err) snprintf(err, errlen, _("no se pudo escribir %s: %s"), path, strerror(errno));
        unlink(tmp);
        return -1;
    }
    return 0;
}
