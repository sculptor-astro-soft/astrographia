/* Astrographia — orbit of one object and its report. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "orbreport.h"
#include "../core/mpcorb.h"
#include "version.h"
#include "../core/timeconv.h"
#include "../core/wcs.h"
#include "i18n.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void orbit_job_free(OrbitJob *j) { free(j->o); j->o = NULL; j->n = 0; }

int orbit_job_run(OrbitJob *j, const Obs *all, int n, const char *desig, const SiteList *sites, const Site *own, int own_ok) {
    memset(j, 0, sizeof *j);
    const char *want = desig && desig[0] ? desig : NULL;
    if (!want) {
        /* the object with most observations */
        const char **names; int no = obs_objects(all, n, &names), best = -1, bn = 0;
        for (int k = 0; k < no; k++) {
            int c = 0;
            for (int i = 0; i < n; i++) if (!strcmp(all[i].desig, names[k])) c++;
            if (c > bn) { bn = c; best = k; }
        }
        want = best >= 0 ? names[best] : "";
        j->o = malloc((size_t)(bn ? bn : 1) * sizeof(Obs));
        for (int i = 0; i < n; i++) if (!strcmp(all[i].desig, want)) j->o[j->n++] = all[i];
        free(names);
    } else {
        j->o = malloc((size_t)(n ? n : 1) * sizeof(Obs));
        for (int i = 0; i < n; i++) if (!strcmp(all[i].desig, want)) j->o[j->n++] = all[i];
    }
    if (!j->n) { snprintf(j->msg, sizeof j->msg, _("no hay observaciones de %s"), want ? want : _("ningún objeto")); return -1; }
    /* in time order */
    for (int i = 1; i < j->n; i++)
        for (int k = i; k > 0 && j->o[k].jd_utc < j->o[k - 1].jd_utc; k--) { Obs t = j->o[k]; j->o[k] = j->o[k - 1]; j->o[k - 1] = t; }
    for (int i = 0; i < j->n; i++) j->o[i].use = 1;
    obs_prepare(j->o, j->n, sites, own_ok ? own : NULL);
    for (int i = 0; i < j->n; i++) if (!j->o[i].known_site) j->unknown_sites++;
    /* the ephemeris: for the own observatory if it is set, else for the last site observed from */
    if (own_ok) j->eph_site = *own;
    else j->eph_site = j->o[j->n - 1].site;
    if (j->n < 2) { snprintf(j->msg, sizeof j->msg, _("%s: hace falta más de una posición"), j->o[0].desig); return -1; }
    j->ok = orbit_auto(j->o, j->n, &j->orb, j->msg, sizeof j->msg) == 0;
    if (!j->ok) return -1;
    orbit_estimate_H(&j->orb, j->o, j->n);
    /* elements at a round epoch (0h TDB) near the fit epoch */
    j->epoch_out = floor(j->orb.st.t - 0.5 + 0.5) + 0.5;
    return 0;
}

static void date_str(double jd, char *out, int len) {
    int y, mo, d, h, mi; double s;
    cal_from_jd(jd, &y, &mo, &d, &h, &mi, &s);
    snprintf(out, (size_t)len, "%04d-%02d-%02d", y, mo, d);
}

void orbit_job_elements(FILE *f, OrbitJob *j) {
    if (!j->ok) { fprintf(f, "%s\n", j->msg); return; }
    State s;
    if (propagate(&j->orb.st, j->epoch_out, &s)) s = j->orb.st;
    Elements e; elements_from_state(&s, &e);
    /* the covariance of the fit, carried to the epoch of the elements with the transition matrix */
    double C[6][6], P[6][6], sg[6];
    int hs = 0;
    if (j->orb.have_cov) {
        int okp = 1;
        for (int k = 0; k < 6 && okp; k++) {
            State a = j->orb.st, b = j->orb.st, pa, pb;
            double h = k < 3 ? 1e-7 : 1e-9;
            if (k < 3) { a.r[k] += h; b.r[k] -= h; } else { a.v[k - 3] += h; b.v[k - 3] -= h; }
            if (propagate(&a, j->epoch_out, &pa) || propagate(&b, j->epoch_out, &pb)) okp = 0;
            for (int q = 0; q < 3; q++) { P[q][k] = (pa.r[q] - pb.r[q]) / (2 * h); P[3 + q][k] = (pa.v[q] - pb.v[q]) / (2 * h); }
        }
        if (okp) {
            for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) {
                double v = 0;
                for (int c = 0; c < 6; c++) for (int d = 0; d < 6; d++) v += P[a][c] * j->orb.cov[c][d] * P[b][d];
                C[a][b] = v;
            }
            hs = elements_sigma(&s, (const double (*)[6])C, sg) == 0;
        }
    }
    char ep[16], tp[40];
    date_str(e.epoch, ep, sizeof ep);
    fmt_iso(e.T - tt_minus_utc(e.T) / 86400.0, tp, sizeof tp, 0);
    const char *what = j->orb.method == ORB_VAISALA ? _("ÓRBITA PROVISORIA DE VÄISÄLÄ (un arco corto: sólo para volver a encontrarlo)")
                                                     : _("ÓRBITA AJUSTADA POR MÍNIMOS CUADRADOS");
    fprintf(f, "%s\nObjeto %s: %s\n", what, j->o[0].desig, j->msg);
    if (j->orb.method == ORB_VAISALA) fprintf(f, "%s\n", j->orb.note);
    if (j->unknown_sites) fprintf(f, _("Atención: %d observaciones con código de observatorio desconocido, tomadas como geocéntricas.\n"), j->unknown_sites);
    fprintf(f, _("\nElementos osculantes heliocéntricos, eclíptica y equinoccio J2000\n"));
    fprintf(f, _("  Época    %s  (JD %.1f TDB)\n"), ep, e.epoch);
#define EL(name, val, k, fmt, unit) do { fprintf(f, "  %-8s " fmt "%s", name, val, unit); if (hs) fprintf(f, "  ± " fmt, sg[k]); fprintf(f, "\n"); } while (0)
    EL("M", e.M, 5, "%11.5f", "°");
    EL(_("Peri."), e.peri, 4, "%11.5f", "°");
    EL(_("Nodo"), e.node, 3, "%11.5f", "°");
    EL(_("Incl."), e.i, 2, "%11.5f", "°");
    EL("e", e.e, 1, "%11.7f", " ");
    if (e.e < 1) EL("a", e.a, 0, "%11.7f", " au");
#undef EL
    fprintf(f, "  q        %11.7f au", e.q);
    if (e.e < 1) fprintf(f, _("     Q %.4f au     n %.8f°/día     P %.3f años\n"), e.Q, e.n, e.P);
    else fprintf(f, _("     órbita %s\n"), e.e < 1.0001 ? _("parabólica") : _("hiperbólica"));
    fprintf(f, _("  Perihelio %s UTC\n"), tp);
    if (isfinite(j->orb.H)) fprintf(f, _("  H %.1f  (G = 0.15, de %d magnitudes)\n"), j->orb.H, j->orb.nH);
    fprintf(f, _("  Arco %.2f días, %d de %d observaciones, rms %.2f\"%s\n"), j->orb.arc, j->orb.nused, j->orb.nobs, j->orb.rms,
            j->orb.st.pert ? _(", integrada con los ocho planetas") : _(", movimiento de dos cuerpos"));
    if (j->orb.method == ORB_VAISALA)
        fprintf(f, _("  Supuesto: el objeto está en el %s a mitad del arco; los elementos son indicativos.\n"),
                strstr(j->orb.note, "afelio") ? "afelio" : "perihelio");
    /* geocentric-equatorial state, for other programs */
    fprintf(f, _("  Vector (J2000 ecuatorial, au y au/día, TDB %.6f):\n    %+.12f %+.12f %+.12f\n    %+.12e %+.12e %+.12e\n"),
            j->orb.st.t, j->orb.st.r[0], j->orb.st.r[1], j->orb.st.r[2], j->orb.st.v[0], j->orb.st.v[1], j->orb.st.v[2]);
}

void orbit_job_residuals(FILE *f, const OrbitJob *j) {
    fprintf(f, _("\nResiduos (O - C)\n  Fecha (UTC)               Cód.  AR                Dec               O-C AR  O-C Dec\n"));
    for (int i = 0; i < j->n; i++) {
        const Obs *o = &j->o[i];
        char t[40], a[24], d[24];
        fmt_iso(o->jd_utc, t, sizeof t, 1);
        fmt_ra(o->ra, a, sizeof a, 2); fmt_dec(o->dec, d, sizeof d, 1);
        fprintf(f, "  %-24s  %-4s  %-16s  %-16s  %+6.2f  %+6.2f%s%s\n", t, o->code, a, d, o->res_ra, o->res_dec,
                o->use ? "" : "   rechazada", o->known_site ? "" : _("   (geocéntrica)"));
    }
}

double orbit_job_default_start(const OrbitJob *j) {
    if (!j->n) return 2451545.0;
    double last = j->o[j->n - 1].jd_utc;
    return floor(last * 24 + 0.5) / 24 + 1;          /* to the hour, the next night */
}

/* an angle in arcsec, short: 12", 3.4', 1.2° */
static void fmt_ang(double x, char *o, size_t n) {
    if (x < 120) snprintf(o, n, "%.1f\"", x);
    else if (x < 7200) snprintf(o, n, "%.1f'", x / 60);
    else snprintf(o, n, "%.1f°", x / 3600);
}

void orbit_job_ephemeris(FILE *f, OrbitJob *j, double jd0, double step, int nrows) {
    if (!j->ok) return;
    const char *sn = j->eph_site.name[0] ? j->eph_site.name : "";
    fprintf(f, _("\nEfemérides para %s %s (posiciones astrométricas J2000)\n"), j->eph_site.code, sn);
    int vais = j->orb.method == ORB_VAISALA;
    fprintf(f, _("  Fecha (UTC)        AR            Dec           Delta     r       Elong.  Fase  Mag.   Mov.\"/min  AP     %s\n"),
            vais ? _("Radio de búsqueda   Elipse 3σ (ejes, AP)") : _("Elipse 3σ (ejes, AP)"));
    for (int r = 0; r < nrows; r++) {
        double jd = jd0 + r * step;
        Ephem e; ephemeris(&j->orb, &j->eph_site, jd, &e);
        char t[40], a[24], d[24], m[12] = "  -- ", u[96] = "", ea[24], eb[24];
        fmt_iso(jd, t, sizeof t, 0); t[16] = 0;
        fmt_ra(e.ra, a, sizeof a, 1); fmt_dec(e.dec, d, sizeof d, 0);
        if (isfinite(e.mag)) snprintf(m, sizeof m, "%5.1f", e.mag);
        /* the ellipse: of the family of Väisälä, or of the covariance of the fit */
        double C[3] = { 0, 0, 0 };
        if (vais) vaisala_sky_cov(j->o, j->n, &j->orb, &j->eph_site, jd, C);
        else { C[0] = e.sig_ra * e.sig_ra; C[1] = e.sig_dec * e.sig_dec; C[2] = e.cov_ad; }
        MpcEll el; mpc_ell_from_cov(C, &el);
        char es[64] = "--";
        if (el.ok) { fmt_ang(3 * el.a, ea, sizeof ea); fmt_ang(3 * el.b, eb, sizeof eb); snprintf(es, sizeof es, "%s × %s  %3.0f°", ea, eb, el.pa); }
        if (vais) {
            char sp[24]; fmt_ang(vaisala_spread(j->o, j->n, &j->orb, &j->eph_site, jd), sp, sizeof sp);
            snprintf(u, sizeof u, "%-18s  %s", sp, es);
        } else snprintf(u, sizeof u, "%s", es);
        fprintf(f, "  %s   %-12s  %-12s  %7.4f  %7.4f  %5.1f  %5.1f  %s  %7.3f   %5.1f  %s\n",
                t, a, d, e.delta, e.r, e.elong, e.phase, m, e.rate, e.pa, u);
    }
}

void orbit_job_report(FILE *f, OrbitJob *j, double jd0, double step, int nrows) {
    fprintf(f, _("Astrographia %s — órbita\n\n"), AG_VERSION);
    orbit_job_elements(f, j);
    if (j->ok) orbit_job_residuals(f, j);
    if (j->ok && nrows > 0) orbit_job_ephemeris(f, j, jd0, step, nrows);
}

/* ------------------------------------------------------------------ the block that is read back */

void orbit_job_save_block(FILE *f, const OrbitJob *j) {
    if (!j->ok) return;
    const Orbit *o = &j->orb;
    fprintf(f, "\n#AGORB 1\n");
    fprintf(f, "#program Astrographia %s\n", AG_VERSION);
    fprintf(f, "#desig %s\n", j->n ? j->o[0].desig : "");
    fprintf(f, "#method %d\n#rms %.4f\n#arc %.6f\n#nobs %d %d\n", o->method, o->rms, o->arc, o->nobs, o->nused);
    fprintf(f, "#H %.3f %d\n", isfinite(o->H) ? o->H : 99.0, o->nH);
    fprintf(f, "#state %.10f %d %.17g %.17g %.17g %.17g %.17g %.17g\n", o->st.t, o->st.pert,
            o->st.r[0], o->st.r[1], o->st.r[2], o->st.v[0], o->st.v[1], o->st.v[2]);
    if (o->have_cov) {
        fprintf(f, "#cov");
        for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) fprintf(f, " %.10e", o->cov[a][b]);
        fprintf(f, "\n");
    }
    fprintf(f, "#site %s %.8f %.10f %.10f\n", j->eph_site.code, j->eph_site.lon, j->eph_site.rcos, j->eph_site.rsin);
    for (int i = 0; i < j->n; i++) {
        const Obs *b = &j->o[i];
        fprintf(f, "#obs %.8f %.9f %.9f %.4f %.3f %c %.3s %d %s\n", b->jd_utc, b->ra, b->dec, b->sig,
                isfinite(b->mag) ? b->mag : 99.0, b->band ? b->band : '-', b->code[0] ? b->code : "500", b->use, b->desig);
    }
    fprintf(f, "#AGORB END\n");
}

int orbit_job_load(const char *path, OrbitJob *j, const SiteList *sites, const Site *own, int own_ok, char *err, size_t errlen) {
    memset(j, 0, sizeof *j);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, errlen, "%s: %s", path, strerror(errno)); return -1; }
    char line[2048];             /* the covariance takes 36 numbers in one line */
    int in = 0, have_state = 0, cap = 0;
    Orbit *o = &j->orb;
    o->H = NAN;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "#AGORB 1", 8)) { in = 1; continue; }
        if (!in) continue;
        if (!strncmp(line, "#AGORB END", 10)) break;
        if (!strncmp(line, "#method ", 8)) o->method = atoi(line + 8);
        else if (!strncmp(line, "#rms ", 5)) o->rms = atof(line + 5);
        else if (!strncmp(line, "#arc ", 5)) o->arc = atof(line + 5);
        else if (!strncmp(line, "#nobs ", 6)) sscanf(line + 6, "%d %d", &o->nobs, &o->nused);
        else if (!strncmp(line, "#H ", 3)) { double H = 99; sscanf(line + 3, "%lf %d", &H, &o->nH); o->H = H < 90 ? H : NAN; }
        else if (!strncmp(line, "#state ", 7))
            have_state = sscanf(line + 7, "%lf %d %lf %lf %lf %lf %lf %lf", &o->st.t, &o->st.pert, &o->st.r[0], &o->st.r[1], &o->st.r[2],
                                &o->st.v[0], &o->st.v[1], &o->st.v[2]) == 8;
        else if (!strncmp(line, "#cov ", 5)) {
            const char *p = line + 5; int k = 0;
            for (; k < 36; k++) { char *e; double v = strtod(p, &e); if (e == p) break; o->cov[k / 6][k % 6] = v; p = e; }
            o->have_cov = k == 36;
        } else if (!strncmp(line, "#site ", 6)) {
            Site s; memset(&s, 0, sizeof s);
            char code[8] = "";
            if (sscanf(line + 6, "%7s %lf %lf %lf", code, &s.lon, &s.rcos, &s.rsin) == 4) { snprintf(s.code, sizeof s.code, "%.3s", code); j->eph_site = s; }
        } else if (!strncmp(line, "#obs ", 5)) {
            Obs b; memset(&b, 0, sizeof b);
            char band = '-', code[8] = "", desig[64] = "";
            int n = 0;
            if (sscanf(line + 5, "%lf %lf %lf %lf %lf %c %7s %d %n", &b.jd_utc, &b.ra, &b.dec, &b.sig, &b.mag, &band, code, &b.use, &n) < 8) continue;
            snprintf(desig, sizeof desig, "%s", line + 5 + n);
            snprintf(b.desig, sizeof b.desig, "%s", desig);
            snprintf(b.code, sizeof b.code, "%.3s", code);
            b.band = band == '-' ? 0 : band;
            if (b.mag > 90) b.mag = NAN;
            if (j->n == cap) { cap = cap ? cap * 2 : 16; Obs *nn = realloc(j->o, (size_t)cap * sizeof(Obs)); if (!nn) break; j->o = nn; }
            j->o[j->n++] = b;
        }
    }
    fclose(f);
    if (!in || !have_state) {
        snprintf(err, errlen, _("%s no tiene una órbita guardada por Astrographia (se guardan desde la ventana Órbita)"), path);
        orbit_job_free(j);
        return -1;
    }
    if (j->n) obs_prepare(j->o, j->n, sites, own_ok ? own : NULL);
    if (!j->eph_site.code[0]) { if (own_ok) j->eph_site = *own; }
    j->ok = 1;
    j->epoch_out = floor(o->st.t - 0.5 + 0.5) + 0.5;
    snprintf(j->msg, sizeof j->msg, "%s", path);
    return 0;
}
