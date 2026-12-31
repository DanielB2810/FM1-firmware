/* Randomizer tegen de echte engine: elke worp moet klinken en na loslaten weer stoppen.
 *   gcc -std=c11 -O2 -Iapp test/random_test.c app/dsp/{upd933,cz_synth,cz_params}.c -o rnd && ./rnd */
#include <stdio.h>
#include <stdlib.h>
#include "dsp/cz_synth.h"
#include "cz_bank.h"
#include "cz_random.h"

#define SR 40000
#define RUNS 6000

static cz_synth_t cz;

/* piek in de eerste seconde; *stuck = stem nog actief 30 s na loslaten */
static int play(const cz_patch_t *p, int note, int *stuck)
{
    int i, v, peak = 0;
    cz_init(&cz);
    cz_set_patch(&cz, (const uint8_t *)p);
    cz_note_on(&cz, (uint8_t)note);
    for (i = 0; i < SR; i++) {
        const int x = abs(cz_render(&cz));
        if (x > peak) peak = x;
    }
    cz_note_off(&cz, (uint8_t)note);
    for (i = 0; i < 30 * SR; i++) {
        int active = 0;
        cz_render(&cz);
        if (i % 4000) continue;
        for (v = 0; v < 8; v++) active |= cz.voice[v].active;
        if (!active) break;
    }
    *stuck = i >= 30 * SR;
    return peak;
}

int main(void)
{
    static const char *const NAME[4] = {"osc", "envelopes", "vol", "losse envelope"};
    static const int NOTE[3] = {41, 60, 79};
    int i, n, st, lo[4] = {99999, 99999, 99999, 99999}, silent[4] = {0}, hang[4] = {0};
    int ref = 0, bad = 0;
    uint32_t seed = 12345;
    cz_patch_t p;

    for (i = 0; i < 32; i++) {
        memcpy(&p, CZ_BANK[i], 128);
        ref += play(&p, 60, &st);
    }
    ref /= 32;
    printf("gemiddelde piek fabriekspresets: %d\n", ref);
    for (i = 0; i < RUNS; i++) {
        const int kind = i % 4;
        /* begin vanaf een preset, of bouw voort op de vorige worp (ketting) */
        if (i < 4 || rnd_pct(&seed, 50)) memcpy(&p, CZ_BANK[rnd_in(&seed, 0, 31)], 128);
        if (kind == 0) rnd_osc(&p, &seed);
        else if (kind == 1) rnd_all_envs(&p, &seed);
        else if (kind == 2) rnd_full(&p, &seed);
        else rnd_one_env(&p, rnd_in(&seed, 0, 1), rnd_in(&seed, 0, 2), &seed);
        for (n = 0; n < 3; n++) {
            const int peak = play(&p, NOTE[n], &st);
            if (peak < lo[kind]) lo[kind] = peak;
            if (peak < ref / 10) silent[kind]++;
            hang[kind] += st;
        }
    }
    for (i = 0; i < 4; i++) {
        printf("%-15s laagste piek %5d  te zacht %d  blijft hangen %d\n", NAME[i], lo[i], silent[i], hang[i]);
        bad += silent[i] + hang[i];
    }
    return bad != 0;
}
