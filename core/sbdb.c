/* Sculptor Astro Core — orbit and covariance from JPL SBDB. See sbdb.h.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "sbdb.h"
#include "timeconv.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define D2R (M_PI / 180.0)

/* ------------------------------------------------------------------ a small JSON reader */

enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };
typedef struct JVal JVal;
struct JVal {
    int    type;
    double num;
    char  *str;                 /* J_STR; also the text of a number */
    char  *key;                 /* when a member of an object */
    JVal  *kids;                /* arrays and objects */
    int    nkids;
};

typedef struct { const char *p; int depth; int err; } JP;

static void jskip(JP *j) { while (*j->p && isspace((unsigned char)*j->p)) j->p++; }

static char *jstring(JP *j) {
    if (*j->p != '"') { j->err = 1; return NULL; }
    j->p++;
    size_t cap = 32, n = 0;
    char *s = malloc(cap);
    if (!s) { j->err = 1; return NULL; }
    while (*j->p && *j->p != '"') {
        char c = *j->p++;
        if (c == '\\') {
            char e = *j->p++;
            switch (e) {
            case 'n': c = '\n'; break; case 't': c = '\t'; break; case 'r': c = '\r'; break;
            case 'b': c = '\b'; break; case 'f': c = '\f'; break;
            case 'u': c = '?'; for (int k = 0; k < 4 && *j->p; k++) j->p++; break;   /* not needed here */
            case 0: j->err = 1; free(s); return NULL;
            default: c = e;
            }
        }
        if (n + 2 > cap) { cap *= 2; char *t = realloc(s, cap); if (!t) { free(s); j->err = 1; return NULL; } s = t; }
        s[n++] = c;
    }
    if (*j->p != '"') { free(s); j->err = 1; return NULL; }
    j->p++;
    s[n] = 0;
    return s;
}

static void jfree(JVal *v) {
    if (!v) return;
    for (int i = 0; i < v->nkids; i++) jfree(&v->kids[i]);
    free(v->kids); free(v->str); free(v->key);
    v->kids = NULL; v->str = NULL; v->key = NULL; v->nkids = 0;
}

static int jvalue(JP *j, JVal *v);

static int jadd(JVal *v, JVal *k) {
    JVal *t = realloc(v->kids, (size_t)(v->nkids + 1) * sizeof *t);
    if (!t) return -1;
    v->kids = t; v->kids[v->nkids++] = *k;
    return 0;
}

static int jvalue(JP *j, JVal *v) {
    memset(v, 0, sizeof *v);
    if (++j->depth > 64) { j->err = 1; return -1; }
    jskip(j);
    char c = *j->p;
    if (c == '{' || c == '[') {
        v->type = c == '{' ? J_OBJ : J_ARR;
        char close = c == '{' ? '}' : ']';
        j->p++; jskip(j);
        if (*j->p == close) { j->p++; j->depth--; return 0; }
        for (;;) {
            JVal k; char *key = NULL;
            jskip(j);
            if (v->type == J_OBJ) {
                key = jstring(j);
                if (!key) return -1;
                jskip(j);
                if (*j->p != ':') { free(key); j->err = 1; return -1; }
                j->p++;
            }
            if (jvalue(j, &k)) { free(key); jfree(&k); return -1; }   /* what it had built goes too */
            k.key = key;
            if (jadd(v, &k)) { jfree(&k); j->err = 1; return -1; }
            jskip(j);
            if (*j->p == ',') { j->p++; continue; }
            if (*j->p == close) { j->p++; break; }
            j->err = 1; return -1;
        }
    } else if (c == '"') {
        v->type = J_STR; v->str = jstring(j);
        if (!v->str) return -1;
        char *e; double x = strtod(v->str, &e);
        v->num = (e != v->str && !*e) ? x : NAN;     /* SBDB writes most numbers as strings */
    } else if (!strncmp(j->p, "null", 4)) { v->type = J_NULL; j->p += 4; v->num = NAN; }
    else if (!strncmp(j->p, "true", 4)) { v->type = J_BOOL; v->num = 1; j->p += 4; }
    else if (!strncmp(j->p, "false", 5)) { v->type = J_BOOL; v->num = 0; j->p += 5; }
    else {
        char *e; v->num = strtod(j->p, &e);
        if (e == j->p) { j->err = 1; return -1; }
        v->type = J_NUM; j->p = e;
    }
    j->depth--;
    return 0;
}

static const JVal *jget(const JVal *v, const char *key) {
    if (!v || v->type != J_OBJ) return NULL;
    for (int i = 0; i < v->nkids; i++) if (v->kids[i].key && !strcmp(v->kids[i].key, key)) return &v->kids[i];
    return NULL;
}
static double jnum(const JVal *v) { return v && (v->type == J_NUM || v->type == J_STR) ? v->num : NAN; }

/* ------------------------------------------------------------------ the orbit */

/* the index (in our order e, q, tp, node, peri, i) of an element by its SBDB name or label */
static int el_index(const char *s) {
    if (!s) return -1;
    if (!strcmp(s, "e")) return 0;
    if (!strcmp(s, "q")) return 1;
    if (!strcmp(s, "tp")) return 2;
    if (!strcmp(s, "node") || !strcmp(s, "om")) return 3;
    if (!strcmp(s, "peri") || !strcmp(s, "w")) return 4;
    if (!strcmp(s, "i") || !strcmp(s, "in")) return 5;
    return -1;
}

/* fills el[] from an array of {name, label, value}; returns how many of the six were found */
static int read_elements(const JVal *arr, double el[6]) {
    int got = 0;
    if (!arr || arr->type != J_ARR) return 0;
    for (int i = 0; i < arr->nkids; i++) {
        const JVal *e = &arr->kids[i];
        const JVal *nm = jget(e, "name"), *lb = jget(e, "label"), *val = jget(e, "value");
        int k = el_index(nm && nm->type == J_STR ? nm->str : NULL);
        if (k < 0) k = el_index(lb && lb->type == J_STR ? lb->str : NULL);
        double x = jnum(val);
        if (k >= 0 && isfinite(x)) { el[k] = x; got |= 1 << k; }
    }
    int n = 0;
    for (int k = 0; k < 6; k++) n += (got >> k) & 1;
    return n;
}

int sbdb_parse(const char *json, SbdbOrbit *o, char *msg, size_t msglen) {
    memset(o, 0, sizeof *o);
    if (msg && msglen) msg[0] = 0;
    JP j = { json, 0, 0 };
    JVal root;
    if (jvalue(&j, &root) || j.err) { jfree(&root); snprintf(msg, msglen, "JSON"); return -1; }
    int rc = -1;
    const JVal *err = jget(&root, "message");
    const JVal *obj = jget(&root, "object"), *orb = jget(&root, "orbit");
    if (!orb) {
        snprintf(msg, msglen, "%s", err && err->type == J_STR ? err->str : jget(&root, "list") ? "ambiguous" : "no orbit");
        goto out;
    }
    if (obj) {
        const JVal *d = jget(obj, "des"), *f = jget(obj, "fullname"), *k = jget(obj, "kind");
        if (d && d->type == J_STR) snprintf(o->des, sizeof o->des, "%s", d->str);
        if (f && f->type == J_STR) snprintf(o->fullname, sizeof o->fullname, "%s", f->str);
        if (k && k->type == J_STR && k->str[0] == 'c') { snprintf(msg, msglen, "comet"); goto out; }
    }
    const JVal *cov = jget(orb, "covariance");
    if (!cov || cov->type != J_OBJ) { snprintf(msg, msglen, "no covariance"); goto out; }
    o->epoch = jnum(jget(cov, "epoch"));
    const JVal *labels = jget(cov, "labels"), *data = jget(cov, "data");
    if (!isfinite(o->epoch) || !labels || labels->type != J_ARR || !data || data->type != J_ARR || data->nkids != labels->nkids) {
        snprintf(msg, msglen, "covariance"); goto out;
    }
    int map[64], nl = labels->nkids < 64 ? labels->nkids : 64, found = 0;
    for (int i = 0; i < nl; i++) {
        map[i] = el_index(labels->kids[i].type == J_STR ? labels->kids[i].str : NULL);
        if (map[i] >= 0) found |= 1 << map[i];
    }
    if (found != 0x3f) { snprintf(msg, msglen, "covariance labels"); goto out; }
    for (int r = 0; r < nl; r++) {
        const JVal *row = &data->kids[r];
        if (row->type != J_ARR || row->nkids != labels->nkids) { snprintf(msg, msglen, "covariance data"); goto out; }
        if (map[r] < 0) continue;
        for (int c = 0; c < nl; c++) if (map[c] >= 0) o->P[map[r]][map[c]] = jnum(&row->kids[c]);
    }
    /* the elements at the epoch of the covariance: given apart when it differs from the epoch of the orbit */
    if (read_elements(jget(cov, "elements"), o->el) < 6) {
        double ep = jnum(jget(orb, "epoch"));
        if (!(fabs(ep - o->epoch) < 1e-6) || read_elements(jget(orb, "elements"), o->el) < 6) { snprintf(msg, msglen, "elements"); goto out; }
    }
    for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) if (!isfinite(o->P[a][b])) { snprintf(msg, msglen, "covariance values"); goto out; }
    if (!(o->el[0] >= 0 && o->el[0] < 1 && o->el[1] > 0)) { snprintf(msg, msglen, "not elliptic"); goto out; }
    rc = 0;
out:
    jfree(&root);
    return rc;
}

/* ------------------------------------------------------------------ to the sky */

typedef struct { double epoch; const double *O; double t; } PlaceCtx;

static int cometary_state(const double p[6], double epoch, State *st) {
    double e = p[0], q = p[1];
    if (!(e >= 0 && e < 1 && q > 0)) return -1;
    Elements el; memset(&el, 0, sizeof el);
    el.epoch = epoch; el.a = q / (1 - e); el.e = e; el.i = p[5]; el.node = p[3]; el.peri = p[4];
    double n = 0.01720209895 / (el.a * sqrt(el.a)) / D2R;           /* deg/day */
    el.M = fmod(n * (epoch - p[2]), 360); if (el.M < 0) el.M += 360;
    state_from_elements(&el, st);
    st->pert = 1;
    return 0;
}

static int place_fn(const double p[6], void *ud, double *ra, double *dec) {
    const PlaceCtx *c = ud;
    State st;
    if (cometary_state(p, c->epoch, &st)) return -1;
    predict(&st, c->O, c->t, ra, dec, NULL, NULL);
    return isfinite(*ra) && isfinite(*dec) ? 0 : -1;
}

int sbdb_sky(const SbdbOrbit *o, const double O[3], double jd_tdb, double *ra, double *dec, double C[3]) {
    PlaceCtx c = { o->epoch, O, jd_tdb };
    if (place_fn(o->el, &c, ra, dec)) return -1;
    return sky_cov_numeric(place_fn, &c, o->el, o->P, C);
}

void sbdb_query_name(const char *readable, unsigned number, char *out, size_t outlen) {
    if (number) { snprintf(out, outlen, "%u", number); return; }
    snprintf(out, outlen, "%s", readable ? readable : "");
}
