/* Astrometria — tests of the own orbits and the identification (no network, no GTK). */
#include "../src/astfield.h"
#include "../src/orbreport.h"
#include "../core/timeconv.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../core/tests/test_rand.h"      /* el mismo rand() en todos los sistemas */
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FALLA: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double gauss_noise(void) {
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

static double sep_arcsec(double ra1, double d1, double ra2, double d2) {
    double r = M_PI / 180;
    double c = sin(d1 * r) * sin(d2 * r) + cos(d1 * r) * cos(d2 * r) * cos((ra1 - ra2) * r);
    return acos(c > 1 ? 1 : c) / r * 3600;
}

/* the true place from the site */
static void truth(const State *s, const Site *site, double jd, double *ra, double *dec) {
    Obs o; memset(&o, 0, sizeof o);
    o.jd_utc = jd; memcpy(o.code, site->code, 4); o.use = 1;
    obs_prepare(&o, 1, NULL, site);
    predict(s, o.O, o.jd_tdb, ra, dec, NULL, NULL);
}

int main(void) {
    srand(11);
    Site site; site_from_geodetic(&site, "844", -56.19, -34.755, 130);
    Elements el = { .epoch = 2461380.5, .a = 2.93, .e = 0.16, .i = 14.6, .node = 70.4, .peri = 177.9, .M = 150.0 };
    State st; state_from_elements(&el, &st);

    /* two nights, four positions each, 0.3" of noise */
    double t0 = 2461380.60;
    double jd[8] = { t0, t0 + 0.02, t0 + 0.04, t0 + 0.06, t0 + 1, t0 + 1.02, t0 + 1.04, t0 + 1.06 };
    Obs o[8];
    for (int i = 0; i < 8; i++) {
        memset(&o[i], 0, sizeof o[i]);
        strcpy(o[i].desig, "objeto1");
        o[i].jd_utc = jd[i]; memcpy(o[i].code, "844", 4);
        o[i].sig = 0.3; o[i].use = 1; o[i].mag = 17.0; o[i].band = 'V';
        double ra, dec; truth(&st, &site, jd[i], &ra, &dec);
        o[i].dec = dec + 0.3 * gauss_noise() / 3600;
        o[i].ra = ra + 0.3 * gauss_noise() / 3600 / cos(dec * M_PI / 180);
    }
    SiteList sites = { 0 };
    OrbitJob j; memset(&j, 0, sizeof j);
    int r = orbit_job_run(&j, o, 8, "objeto1", &sites, &site, 1);
    CHECK(r == 0 && j.ok, "el ajuste de la órbita falló: %s", j.msg);

    /* the name of the file says the object, the date, the observations, the arc and the method */
    char name[256]; astfield_own_filename(&j, name, sizeof name);
    CHECK(strstr(name, "objeto1_2026-12-") == name && strstr(name, "_8obs_") && strstr(name, "arco") && strstr(name, ".agorb"),
          "nombre de archivo: %s", name);

    double val = astfield_own_validity(&j, &site, 1800);
    CHECK(val >= 1 && val <= 365, "validez %.1f días", val);

    /* save it and read it back: the same state, the same observations */
    char path[] = "/tmp/agorb_testXXXXXX";
    int fd = mkstemp(path);
    FILE *f = fdopen(fd, "w");
    fprintf(f, "Texto del informe para leer.\n");
    orbit_job_save_block(f, &j);
    fclose(f);
    OrbitJob k; memset(&k, 0, sizeof k);
    char err[256] = "";
    CHECK(orbit_job_load(path, &k, &sites, &site, 1, err, sizeof err) == 0 && k.ok, "no se pudo leer la órbita guardada: %s", err);
    CHECK(k.n == 8 && k.orb.nobs == j.orb.nobs && fabs(k.orb.st.r[0] - j.orb.st.r[0]) < 1e-12 &&
          fabs(k.orb.st.v[2] - j.orb.st.v[2]) < 1e-14 && k.orb.method == j.orb.method && k.orb.have_cov == j.orb.have_cov,
          "la órbita leída no es la guardada: n %d/%d nobs %d/%d dr %.3g dv %.3g método %d/%d cov %d/%d", k.n, j.n, k.orb.nobs, j.orb.nobs,
          k.orb.st.r[0] - j.orb.st.r[0], k.orb.st.v[2] - j.orb.st.v[2], k.orb.method, j.orb.method, k.orb.have_cov, j.orb.have_cov);
    unlink(path);

    /* three nights later: the own orbit appears in the field, close to the truth */
    double t3 = t0 + 3.0, ra3, dec3;
    truth(&st, &site, t3, &ra3, &dec3);
    AstField af;
    int n = astfield_search(&af, NULL, &k, 1, &site, 1, t3, ra3 + 0.1, dec3 - 0.1, 0.5, 25, NULL, NULL);
    CHECK(n == 1 && af.o[0].fam == FAM_OWN, "la órbita propia no aparece en el campo (%d)", n);
    if (n == 1) {
        double d = sep_arcsec(af.o[0].ra, af.o[0].dec, ra3, dec3);
        printf("  órbita propia (%s, %d obs, válida %.1f días) 3 días después: a %.1f\" de la verdad, incertidumbre %.0f\"\n",
               j.orb.method == ORB_VAISALA ? "Väisälä" : "mínimos cuadrados", j.orb.nobs, val, d, af.o[0].unc);
        CHECK(d < af.o[0].unc, "órbita propia a %.1f\" de la verdad (incertidumbre %.1f\")", d, af.o[0].unc);
        CHECK(af.o[0].rate > 0.05 && af.o[0].rate < 2, "velocidad %.3f\"/min", af.o[0].rate);
        /* its ellipse (of the covariance of the fit, or of the family of Väisälä) holds the truth at 3 sigma */
        const MpcEll *el = &af.o[0].ell[ELL_COV];
        double dx = (ra3 - af.o[0].ra) * cos(dec3 * M_PI / 180) * 3600, dy = (dec3 - af.o[0].dec) * 3600;
        double pa = el->pa * M_PI / 180, u = dx * sin(pa) + dy * cos(pa), v = dx * cos(pa) - dy * sin(pa);
        double q = el->ok ? (u / el->a) * (u / el->a) + (v / el->b) * (v / el->b) : 1e9;
        CHECK(el->ok && q <= 9, "elipse de la órbita propia: %.1f\" × %.1f\" (1σ) AP %.0f°; la verdad a %.1fσ", el->a, el->b, el->pa, sqrt(q));
        printf("  elipse 1σ %.1f\" × %.1f\" AP %.0f°, verdad a %.1fσ\n", el->a, el->b, el->pa, sqrt(q));

        /* the object measured twice that night is identified; a star a few arcminutes away is not */
        AstMeas m[2];
        for (int i = 0; i < 2; i++) {
            m[i].jd_utc = t3 + 0.03 * i; m[i].sig = 0.5; m[i].mag = 17.0;
            truth(&st, &site, m[i].jd_utc, &m[i].ra, &m[i].dec);
        }
        AstMatch mt[4];
        int nm = astfield_identify(&af, &k, m, 2, mt, 4);
        CHECK(nm >= 1 && mt[0].verdict == ID_MATCH, "no lo identifica (%d, veredicto %d, %.1f\", Δv %.3f, ΔAP %.1f)",
              nm, nm ? mt[0].verdict : -1, nm ? mt[0].dpos : NAN, nm ? mt[0].drate : NAN, nm ? mt[0].dpa : NAN);
        /* 3' away, about twice the uncertainty: at most "possible"; 15' away: no */
        for (int i = 0; i < 2; i++) m[i].dec += 0.05;
        nm = astfield_identify(&af, &k, m, 2, mt, 4);
        CHECK(nm == 0 || mt[0].verdict != ID_MATCH, "coincide a 3' (%.1f\")", mt[0].dpos);
        for (int i = 0; i < 2; i++) m[i].dec += 0.2;
        nm = astfield_identify(&af, &k, m, 2, mt, 4);
        CHECK(nm == 0 || mt[0].verdict == ID_NO, "identifica algo a 15' (veredicto %d, %.1f\")", mt[0].verdict, mt[0].dpos);
        /* still, moving the wrong way is not the same object */
        for (int i = 0; i < 2; i++) truth(&st, &site, t3 - 0.03 * i, &m[i].ra, &m[i].dec);
        nm = astfield_identify(&af, &k, m, 2, mt, 4);
        CHECK(nm == 0 || mt[0].verdict != ID_MATCH, "coincide moviéndose al revés");
    }
    astfield_free(&af);

    /* one night only: Väisälä; the next night its ellipse (the family) holds the truth */
    {
        OrbitJob v; memset(&v, 0, sizeof v);
        int rv = orbit_job_run(&v, o, 4, "objeto1", &sites, &site, 1);
        CHECK(rv == 0 && v.ok && v.orb.method == ORB_VAISALA, "una noche: Väisälä (%s)", v.msg);
        if (v.ok) {
            double tn = t0 + 1.0, ran, den;
            truth(&st, &site, tn, &ran, &den);
            AstField av;
            int nv = astfield_search(&av, NULL, &v, 1, &site, 1, tn, ran, den, 1.0, 25, NULL, NULL);
            if (nv == 1) {
                const MpcEll *el = &av.o[0].ell[ELL_COV];
                double dx = (ran - av.o[0].ra) * cos(den * M_PI / 180) * 3600, dy = (den - av.o[0].dec) * 3600;
                double pa = el->pa * M_PI / 180, u = dx * sin(pa) + dy * cos(pa), w = dx * cos(pa) - dy * sin(pa);
                double q = el->ok ? (u / el->a) * (u / el->a) + (w / el->b) * (w / el->b) : 1e9;
                CHECK(el->ok && q <= 9 && 3 * el->a <= av.o[0].unc * 1.2, "elipse de Väisälä al día siguiente: %.0f\" × %.0f\" (1σ) AP %.0f°, la verdad a %.1fσ",
                      el->a, el->b, el->pa, sqrt(q));
                printf("  Väisälä: elipse 1σ %.0f\" × %.0f\" AP %.0f° (movimiento AP %.0f°), verdad a %.1fσ, radio de búsqueda %.0f\"\n",
                       el->a, el->b, el->pa, av.o[0].pa, sqrt(q), av.o[0].unc);
            } else CHECK(0, "la órbita de una noche no aparece (%d)", nv);
            astfield_free(&av);
        }
        orbit_job_free(&v);
    }
    orbit_job_free(&j); orbit_job_free(&k);

    if (fails) { printf("astfield_test: %d fallas\n", fails); return 1; }
    printf("astfield_test: todo bien\n");
    return 0;
}
