/* Astrographia — orbit of one object and its report. Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later. */
#include "orbreport.h"
#include "version.h"
#include "../core/timeconv.h"
#include "../core/wcs.h"
#include "i18n.h"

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

void orbit_job_ephemeris(FILE *f, OrbitJob *j, double jd0, double step, int nrows) {
    if (!j->ok) return;
    const char *sn = j->eph_site.name[0] ? j->eph_site.name : "";
    fprintf(f, _("\nEfemérides para %s %s (posiciones astrométricas J2000)\n"), j->eph_site.code, sn);
    int vais = j->orb.method == ORB_VAISALA;
    fprintf(f, _("  Fecha (UTC)        AR            Dec           Delta     r       Elong.  Fase  Mag.   Mov.\"/min  AP     %s\n"),
            vais ? _("Radio de búsqueda") : "Incert. 3σ");
    for (int r = 0; r < nrows; r++) {
        double jd = jd0 + r * step;
        Ephem e; ephemeris(&j->orb, &j->eph_site, jd, &e);
        char t[40], a[24], d[24], m[12] = "  -- ", u[48];
        fmt_iso(jd, t, sizeof t, 0); t[16] = 0;
        fmt_ra(e.ra, a, sizeof a, 1); fmt_dec(e.dec, d, sizeof d, 0);
        if (isfinite(e.mag)) snprintf(m, sizeof m, "%5.1f", e.mag);
        if (vais) {
            double sp = vaisala_spread(j->o, j->n, &j->orb, &j->eph_site, jd);
            if (sp < 120) snprintf(u, sizeof u, "%.0f\"", sp);
            else if (sp < 7200) snprintf(u, sizeof u, "%.1f'", sp / 60);
            else snprintf(u, sizeof u, "%.1f°", sp / 3600);
        } else {
            double sa = 3 * e.sig_ra, sd = 3 * e.sig_dec, mx = fmax(sa, sd);
            if (mx < 120) snprintf(u, sizeof u, "%.1f\" × %.1f\"", sa, sd);
            else if (mx < 7200) snprintf(u, sizeof u, "%.1f' × %.1f'", sa / 60, sd / 60);
            else snprintf(u, sizeof u, "%.1f° × %.1f°", sa / 3600, sd / 3600);
        }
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
