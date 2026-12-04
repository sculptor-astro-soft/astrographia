/* Astrographia — checks before reporting. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "repcheck.h"
#include "i18n.h"
#include "../core/timeconv.h"

#include <glib.h>

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define D2R (M_PI / 180)

static void add(RcResult *r, int obs, RcLevel lv, const char *fmt, ...) G_GNUC_PRINTF(4, 5);
static void add(RcResult *r, int obs, RcLevel lv, const char *fmt, ...) {
    RcIssue *ni = realloc(r->issues, (size_t)(r->nissues + 1) * sizeof(RcIssue));
    if (!ni) return;
    r->issues = ni;
    RcIssue *x = &r->issues[r->nissues++];
    x->obs = obs; x->level = lv; x->leave_out = 0;
    va_list ap; va_start(ap, fmt); vsnprintf(x->text, sizeof x->text, fmt, ap); va_end(ap);
    if (lv == RC_ERROR) r->nerror++;
    if (lv == RC_WARN) r->nwarn++;
    if (obs >= 0 && (int)lv > r->obs[obs].level) r->obs[obs].level = lv;
}

/* least squares x = a + b t (+ c t^2): coefficients; deg 1 or 2 */
static int polyfit(const double *t, const double *x, const double *w, int n, int deg, double *c) {
    double A[3][4] = { { 0 } };
    int k = deg + 1;
    for (int i = 0; i < n; i++) {
        double p[3] = { 1, t[i], t[i] * t[i] };
        for (int a = 0; a < k; a++) { for (int b = 0; b < k; b++) A[a][b] += w[i] * p[a] * p[b]; A[a][3] += w[i] * p[a] * x[i]; }
    }
    for (int col = 0; col < k; col++) {
        int piv = col;
        for (int r = col + 1; r < k; r++) if (fabs(A[r][col]) > fabs(A[piv][col])) piv = r;
        if (fabs(A[piv][col]) < 1e-30) return -1;
        if (piv != col) for (int j = 0; j < 4; j++) { double q = A[col][j]; A[col][j] = A[piv][j]; A[piv][j] = q; }
        for (int r = col + 1; r < k; r++) { double f = A[r][col] / A[col][col]; for (int j = col; j < 4; j++) A[r][j] -= f * A[col][j]; }
    }
    for (int r = k - 1; r >= 0; r--) { double s = A[r][3]; for (int j = r + 1; j < k; j++) s -= A[r][j] * c[j]; c[r] = s / A[r][r]; }
    for (int j = k; j < 3; j++) c[j] = 0;
    return 0;
}

static double peval(const double *c, double t) { return c[0] + t * (c[1] + t * c[2]); }

static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static const Meas *SORT_M;
static int cmp_idx(const void *a, const void *b) {
    const Meas *x = &SORT_M[*(const int *)a], *y = &SORT_M[*(const int *)b];
    int c = strcmp(x->desig, y->desig);
    if (c) return c;
    return (x->jd > y->jd) - (x->jd < y->jd);
}

static void check_header(const Config *c, const Meas *m, int n, const int *use, RcResult *r) {
    int ok = strlen(c->mpc_code) == 3;
    for (int i = 0; ok && i < 3; i++) if (!isalnum((unsigned char)c->mpc_code[i])) ok = 0;
    if (!ok) add(r, -1, RC_ERROR, _("El código de observatorio «%s» no es válido: tres letras o cifras (Preferencias → Sitio)."), c->mpc_code);
    else if (!strcmp(c->mpc_code, "500")) add(r, -1, RC_WARN, _("El código es 500 (geocéntrico): el MPC necesita el código de tu observatorio."));
    if (!c->contact1[0]) add(r, -1, RC_ERROR, _("Falta el contacto (CON): nombre y dirección de quien manda el reporte (Preferencias → Reporte)."));
    if (!c->email[0]) add(r, -1, RC_ERROR, _("Falta el correo (AC2): el MPC manda ahí el acuse de recibo (Preferencias → Reporte)."));
    if (!c->observer[0]) add(r, -1, RC_WARN, _("Faltan los observadores (OBS), con iniciales y apellido: «R. Salvo»."));
    if (!c->measurer[0]) add(r, -1, RC_WARN, _("Faltan los que midieron (MEA)."));
    char tel[160]; config_tel_line(c, tel, sizeof tel);
    if (!tel[0]) add(r, -1, RC_WARN, _("Falta el telescopio (TEL): apertura, relación focal, tipo y detector."));
    time_t now = time(NULL);
    double jdnow = 2440587.5 + (double)now / 86400.0;
    for (int i = 0; i < n; i++) {
        if (use && !use[i]) continue;
        if (m[i].jd > jdnow + 0.01) add(r, i, RC_ERROR, _("%s: la fecha es posterior a hoy: revisá el reloj de la cámara o el ajuste de hora."), m[i].desig);
        /* designations that are not numbers or provisional ones: 7 letters or digits in the 80-column format */
        const char *d = m[i].desig;
        int alnum = 0, other = 0, digits = 1;
        for (const char *p = d; *p; p++) { if (isalnum((unsigned char)*p)) alnum++; else if (*p != ' ') other++; if (!isdigit((unsigned char)*p)) digits = 0; }
        int prov = strlen(d) >= 6 && isdigit((unsigned char)d[0]) && isdigit((unsigned char)d[3]) && d[4] == ' ';
        if (!digits && !prov && (alnum > 7 || other)) {
            int seen = 0;
            for (int j = 0; j < i; j++) if ((!use || use[j]) && !strcmp(m[j].desig, d)) seen = 1;
            if (!seen) add(r, -1, RC_WARN, _("«%s»: la designación provisoria propia lleva hasta 7 letras o cifras; se escribe «%.*s»."), d, 7, d);
        }
    }
}

void report_check(const Config *c, const Meas *m, int n, const int *use, RcResult *r) {
    memset(r, 0, sizeof *r);
    r->obs = calloc((size_t)(n > 0 ? n : 1), sizeof(RcObs));
    for (int i = 0; i < n; i++) { r->obs[i].speed = NAN; r->obs[i].night = -1; }
    check_header(c, m, n, use, r);
    int *ix = malloc((size_t)(n > 0 ? n : 1) * sizeof(int)), k = 0;
    for (int i = 0; i < n; i++) if (!use || use[i]) ix[k++] = i;
    SORT_M = m;
    qsort(ix, (size_t)k, sizeof(int), cmp_idx);
    int night = 0;
    for (int a = 0; a < k;) {
        /* one object, one night: no gap of more than 12 hours */
        int b = a + 1;
        while (b < k && !strcmp(m[ix[b]].desig, m[ix[a]].desig) && m[ix[b]].jd - m[ix[b - 1]].jd < 0.5) b++;
        int g = b - a;
        const int *G = ix + a;
        const char *des = m[G[0]].desig;
        char day[16];
        { int y, mo, d, h, mi; double s; cal_from_jd(m[G[0]].jd, &y, &mo, &d, &h, &mi, &s); snprintf(day, sizeof day, "%04d-%02d-%02d", y, mo, d); }
        for (int q = 0; q < g; q++) r->obs[G[q]].night = night;
        if (g == 1) add(r, G[0], RC_ERROR, _("%s, %s: una sola posición en la noche; el MPC pide al menos dos, mejor tres o más."), des, day);
        else if (g == 2) add(r, G[0], RC_WARN, _("%s, %s: solo dos posiciones; con tres o más se puede comprobar que el movimiento es uniforme."), des, day);
        if (g > 10) add(r, -1, RC_INFO, _("%s, %s: %d posiciones en la noche; si son de trazas, alcanza con unas pocas bien repartidas."), des, day, g);
        /* repeated times */
        for (int q = 1; q < g; q++)
            if (fabs(m[G[q]].jd - m[G[q - 1]].jd) * 86400 < 1)
            { add(r, G[q], RC_ERROR, _("%s: dos posiciones a la misma hora (%s): ¿la misma imagen medida dos veces?"), des, m[G[q]].image);
              r->issues[r->nissues - 1].leave_out = 1; }
        /* the plane of the sky around the mean position, arcsec; times in minutes */
        double ra0 = 0, de0 = 0, t0 = 0;
        for (int q = 0; q < g; q++) {
            double dr = m[G[q]].ra - m[G[0]].ra;
            if (dr > 180) dr -= 360;
            if (dr < -180) dr += 360;
            ra0 += dr; de0 += m[G[q]].dec; t0 += m[G[q]].jd;
        }
        ra0 = m[G[0]].ra + ra0 / g; de0 /= g; t0 /= g;
        double *t = malloc((size_t)g * 6 * sizeof(double)), *X = t + g, *Y = X + g, *W = Y + g, *S = W + g, *tmp = S + g;
        double span = 0;
        for (int q = 0; q < g; q++) {
            const Meas *o = &m[G[q]];
            double a2 = (o->ra - ra0) * D2R, d = o->dec * D2R, d0 = de0 * D2R;
            double den = sin(d) * sin(d0) + cos(d) * cos(d0) * cos(a2);
            X[q] = cos(d) * sin(a2) / den * 206264.806;
            Y[q] = (sin(d) * cos(d0) - cos(d) * sin(d0) * cos(a2)) / den * 206264.806;
            t[q] = (o->jd - t0) * 1440;
            S[q] = fmax(0.15, hypot(o->sig_ra, o->sig_dec) / M_SQRT2);
            W[q] = 1 / (S[q] * S[q]);
        }
        span = t[g - 1] - t[0];
        int deg = (span > 180 && g >= 5) ? 2 : 1;
        double cx[3], cy[3];
        if (g >= 2 && span > 0 && polyfit(t, X, W, g, deg, cx) == 0 && polyfit(t, Y, W, g, deg, cy) == 0) {
            double vx = cx[1], vy = cy[1], v = hypot(vx, vy);
            double rms = 0;
            for (int q = 0; q < g; q++) {
                double rx = X[q] - peval(cx, t[q]), ry = Y[q] - peval(cy, t[q]);
                r->obs[G[q]].res_ra = rx; r->obs[G[q]].res_dec = ry;
                rms += rx * rx + ry * ry;
            }
            rms = sqrt(rms / (2.0 * g));
            /* a jump: each position against the motion of the others (leave one out) when there are enough */
            if (g >= 3) {
                int bad = 0;
                for (int q = 0; q < g; q++) {
                    double ex, ey, e;
                    if (g >= 4) {
                        double tt[64], xx[64], yy[64], ww[64], ax[3], ay[3];
                        int nn = 0;
                        for (int p2 = 0; p2 < g && nn < 64; p2++) if (p2 != q) { tt[nn] = t[p2]; xx[nn] = X[p2]; yy[nn] = Y[p2]; ww[nn] = W[p2]; nn++; }
                        int dg = (deg == 2 && nn >= 5) ? 2 : 1;
                        if (g > 64 || polyfit(tt, xx, ww, nn, dg, ax) || polyfit(tt, yy, ww, nn, dg, ay)) { ex = r->obs[G[q]].res_ra; ey = r->obs[G[q]].res_dec; }
                        else { ex = X[q] - peval(ax, t[q]); ey = Y[q] - peval(ay, t[q]); }
                    } else { ex = r->obs[G[q]].res_ra; ey = r->obs[G[q]].res_dec; }
                    e = hypot(ex, ey);
                    if (e > fmax(4 * S[q] * M_SQRT2, 1.5)) {
                        add(r, G[q], RC_ERROR, _("%s, %s: se aparta %.1f\" del movimiento uniforme (%s): ¿otro objeto, una estrella o un clic corrido?"),
                            des, m[G[q]].image, e, deg == 2 ? _("parábola") : _("recta"));
                        r->issues[r->nissues - 1].leave_out = 1;
                        bad++;
                    } else if (e > fmax(2.5 * S[q] * M_SQRT2, 0.8))
                        add(r, G[q], RC_WARN, _("%s, %s: se aparta %.1f\" del movimiento uniforme, más que su error (%.2f\")."), des, m[G[q]].image, e, S[q]);
                }
                if (!bad && rms > 1.0) add(r, G[0], RC_WARN, _("%s, %s: el rms respecto del movimiento uniforme es %.2f\", alto para una CCD."), des, day, rms);
            }
            /* the speed segment by segment */
            for (int q = 1; q < g; q++) {
                double dt = t[q] - t[q - 1];
                if (dt <= 0) continue;
                double sx = (X[q] - X[q - 1]) / dt, sy = (Y[q] - Y[q - 1]) / dt;
                r->obs[G[q]].speed = hypot(sx, sy);
                double tq = 0.5 * (t[q] + t[q - 1]);
                double fx = cx[1] + 2 * cx[2] * tq, fy = cy[1] + 2 * cy[2] * tq;
                double dv = hypot(sx - fx, sy - fy), sv = hypot(S[q], S[q - 1]) / dt;
                if (g >= 3 && dv > 4 * sv && dv > 0.3 * fmax(hypot(fx, fy), 0.05))
                    add(r, G[q], RC_WARN, _("%s: entre %s y la anterior la velocidad es %.2f\"/min y el movimiento uniforme da %.2f\"/min."),
                        des, m[G[q]].image, hypot(sx, sy), hypot(fx, fy));
            }
            if (v * span < 2.0 && g >= 2)
                add(r, G[0], RC_WARN, _("%s, %s: se movió %.1f\" en %.0f min: casi nada. ¿Es una estrella fija?"), des, day, v * span, span);
            if (v > 120)
                add(r, G[0], RC_WARN, _("%s, %s: %.0f\"/min es muy rápido; revisá que sea el mismo objeto en todas las imágenes."), des, day, v);
        }
        /* magnitude */
        int nm2 = 0;
        for (int q = 0; q < g; q++) if (isfinite(m[G[q]].mag)) tmp[nm2++] = m[G[q]].mag;
        if (nm2 >= 3) {
            qsort(tmp, (size_t)nm2, sizeof(double), cmp_double);
            double med = tmp[nm2 / 2];
            for (int q = 0; q < g; q++)
                if (isfinite(m[G[q]].mag) && fabs(m[G[q]].mag - med) > 1.0)
                    add(r, G[q], RC_WARN, _("%s, %s: magnitud %.1f frente a %.1f de las demás: ¿otro objeto o una estrella pegada?"), des, m[G[q]].image, m[G[q]].mag, med);
        }
        int nob = 0;
        for (int q = 0; q < g; q++) if (!isfinite(m[G[q]].mag)) nob++;
        if (nob) add(r, G[0], RC_INFO, _("%s, %s: %d posiciones sin magnitud (sin punto cero en la placa)."), des, day, nob);
        for (int q = 1; q < g; q++)
            if (strcmp(m[G[q]].band, m[G[0]].band)) { add(r, G[0], RC_INFO, _("%s, %s: magnitudes en bandas distintas."), des, day); break; }
        for (int q = 0; q < g; q++) {
            const char *bd = m[G[q]].band;
            if (!isfinite(m[G[q]].mag)) continue;
            if (!bd[0] || bd[0] == '?') { add(r, G[0], RC_INFO, _("%s, %s: magnitudes sin banda; el MPC las toma como sin filtro."), des, day); break; }
            if (bd[1] || !strchr("UBVRIJHKZYgrizwyocGCLuvXT", bd[0])) {
                add(r, G[0], RC_WARN, _("%s, %s: la banda «%s» no es una de las que acepta el MPC."), des, day, bd); break; }
        }
        for (int q = 0; q < g; q++)
            if (hypot(m[G[q]].sig_ra, m[G[q]].sig_dec) / M_SQRT2 > 2.0)
                add(r, G[q], RC_WARN, _("%s, %s: error de posición de %.1f\": la placa o el centroide son flojos."), des, m[G[q]].image, hypot(m[G[q]].sig_ra, m[G[q]].sig_dec) / M_SQRT2);
        free(t);
        night++;
        a = b;
    }
    free(ix);
}

void report_check_free(RcResult *r) { free(r->issues); free(r->obs); memset(r, 0, sizeof *r); }
