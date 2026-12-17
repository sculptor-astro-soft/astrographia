/* Sculptor Astro Core — rand() y srand() iguales en todos los sistemas, para las pruebas.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 or later.
 *
 * Las pruebas arman observaciones con ruido seudoaleatorio, y sus tolerancias están ajustadas a una secuencia
 * dada. rand() no es la misma en todos lados: en Windows (msvcrt) RAND_MAX es 32767 y el generador es otro, así
 * que las mismas pruebas daban otro ruido y fallaban por eso, no por la cuenta (con el rand() de Windows, Linux
 * falla igual, número por número). Este es el algoritmo de rand() de glibc (el aditivo con retardo, «TYPE_3»):
 * en Linux da exactamente la misma secuencia de siempre, y en Windows, BSD y macOS también.
 *
 * Cada prueba lo incluye después de <stdlib.h>; reemplaza rand, srand y RAND_MAX. */
#ifndef SAC_TEST_RAND_H
#define SAC_TEST_RAND_H

#include <stdint.h>
#include <stdlib.h>

static uint32_t sac_tr_r[34];
static int sac_tr_i = -1;              /* -1: sin srand todavía (glibc empieza como srand(1)) */

static inline void sac_test_srand(unsigned seed) {
    int32_t w = (int32_t)(seed ? seed : 1);
    sac_tr_r[0] = (uint32_t)w;
    for (int i = 1; i < 31; i++) {      /* 16807·w mod (2^31 − 1), sin desborde (Schrage) */
        int32_t hi = w / 127773, lo = w % 127773;
        w = 16807 * lo - 2836 * hi;
        if (w < 0) w += 2147483647;
        sac_tr_r[i] = (uint32_t)w;
    }
    for (int i = 31; i < 34; i++) sac_tr_r[i] = sac_tr_r[i - 31];
    sac_tr_i = 34;
    for (int k = 0; k < 310; k++) {     /* glibc descarta las primeras 310 */
        uint32_t v = sac_tr_r[(sac_tr_i - 31) % 34] + sac_tr_r[(sac_tr_i - 3) % 34];
        sac_tr_r[sac_tr_i % 34] = v;
        sac_tr_i++;
    }
}

static inline int sac_test_rand(void) {
    if (sac_tr_i < 0) sac_test_srand(1);
    uint32_t v = sac_tr_r[(sac_tr_i - 31) % 34] + sac_tr_r[(sac_tr_i - 3) % 34];
    sac_tr_r[sac_tr_i % 34] = v;
    sac_tr_i = (sac_tr_i + 1) % 34 + 34;   /* el índice avanza sin crecer sin límite */
    return (int)(v >> 1);
}

#undef RAND_MAX
#define RAND_MAX 2147483647
#define rand() sac_test_rand()
#define srand(s) sac_test_srand(s)

#endif
