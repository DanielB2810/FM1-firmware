#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "../app/dsp/cz_synth.h"
#include "../app/dsp/cz_params.h"
#include "../app/dsp/fx_engine.h"
#include "../app/dsp/resampler.h"
#include "../app/cz_bank.h"
static int fails;
#define CHECK(c, ...) do { printf("%s ", (c) ? "ok  " : "FOUT"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)
static cz_synth_t s;
static int16_t pull(void *c) { return cz_render(c); }
static int16_t dl[FX_DELAY_LEN], dr[FX_DELAY_LEN], rm[FX_REVERB_LEN];

/* één kale zaagtand (DCW 0 = sinus), DCA direct vol en sustain */
static void plain(uint8_t *out)
{
    cz_patch_t p; int l, e;
    memset(&p, 0, sizeof p);
    for (l = 0; l < 2; l++) for (e = 0; e < 3; e++) {
        cz_env_t *v = &p.line[l].env[e];
        v->end = 1;
        v->step[0].rate = 0x7f; v->step[0].level = (e == CZ_DCA ? 0x7f : 0) | 0x80;
        v->step[1].rate = 0xC0;
    }
    p.vib_wave = 0x08;
    cz_vib_set(&p, 0, 60, 0);
    memcpy(out, &p, 128);
}
static void run(int n) { while (n--) cz_render(&s); }

int main(void)
{
    uint8_t pl[128];
    int i, k;
    plain(pl);

    /* toonhoogte op 44,1 en 48 kHz */
    for (k = 0; k < 2; k++) {
        const uint32_t rate = k ? 48000 : 44100;
        cz_resamp_t r; int prev = 0, first = -1, last = 0, n = 0; double f0 = 0, f1 = 0;
        cz_init(&s); cz_set_patch(&s, pl); cz_resamp_init(&r, rate); cz_note_on(&s, 69);
        for (i = 0; i < (int)rate * 4; i++) {
            int x = cz_resamp_next(&r, pull, &s);
            if (i > 2000 && prev < 0 && x >= 0) { double t = i - 1 + (double)-prev / (x - prev); if (first < 0) { first = 0; f0 = t; } else { f1 = t; n++; } }
            prev = x;
        }
        (void)last;
        double hz = n * (double)rate / (f1 - f0);
        CHECK(fabs(hz - 442.0) < 0.1, "A4 op %u Hz: %.3f Hz (chip-stemming 442)", rate, hz);
    }
    /* vibrato: toonhoogteregister beweegt, en stopt via CC1 */
    cz_init(&s); cz_set_patch(&s, pl); cz_vib_set(&s.patch, 0, 60, 30); cz_note_on(&s, 69);
    { int lo = 99999, hi = 0; for (i = 0; i < 80000; i++) { cz_render(&s); if (i > 1000) { int p = s.voice[0].written; if (p < lo) lo = p; if (p > hi) hi = p; } }
      CHECK(hi - lo > 100, "vibrato zwaait %.2f halve tonen", (hi - lo) / 512.0); }
    /* portamento: vaste glijtijd, onafhankelijk van de afstand */
    for (k = 0; k < 2; k++) {
        cz_init(&s); cz_set_patch(&s, pl); s.solo = s.porta_on = 1; s.porta_time = 50;
        cz_note_on(&s, 48); run(4000); cz_note_on(&s, k ? 84 : 55);
        for (i = 0; i < 40000 * 20 && s.voice[0].gliding; i++) cz_render(&s);
        CHECK(!s.voice[0].gliding && s.voice[0].current == s.voice[0].target,
              "portamento over %2d halve tonen: %.3f s", k ? 36 : 7, i / 40000.0);
    }
    /* pitch bend */
    cz_init(&s); cz_set_bend_range(&s, 12);
    cz_pitch_bend(&s, 16383); CHECK(s.bend == 12 << 8, "bend max = +%.2f halve tonen", s.bend / 256.0);
    cz_pitch_bend(&s, 0);     CHECK(s.bend == -(12 << 8), "bend min = %.2f", s.bend / 256.0);
    cz_pitch_bend(&s, 8192);  CHECK(s.bend == 0, "bend midden = 0");

    /* effecten: mix 0 is bit-gelijk; staarten sterven uit bij maximale instellingen */
    {
        fx_delay_t d; fx_reverb_t v;
        fx_delay_par_t dp = {0, 0, 35, 35, 30, 0}; fx_reverb_par_t rp = {0, 60, 40, 0};
        int same = 1; long tail = 0;
        fx_delay_init(&d, dl, dr); fx_reverb_init(&v, rm);
        fx_delay_set(&d, &dp, 44100, 22050); fx_reverb_set(&v, &rp, 0);
        for (i = 0; i < 50000; i++) { int32_t x = (rand() % 60000) - 30000, L = x, R = x; fx_delay_run(&d, &L, &R); fx_reverb_run(&v, &L, &R); same &= L == x && R == x; }
        CHECK(same, "uitgeschakeld: uitgang bit-gelijk aan droog signaal");
        dp = (fx_delay_par_t){1, 0, 74, 100, 0, 100}; rp = (fx_reverb_par_t){1, 100, 0, 100};
        fx_delay_set(&d, &dp, 44100, 22050); fx_reverb_set(&v, &rp, 100);
        for (i = 0; i < 44100 * 90; i++) { int32_t L = i < 4410 ? (rand() % 60000) - 30000 : 0, R = L; fx_delay_run(&d, &L, &R); fx_reverb_run(&v, &L, &R); if (i > 44100 * 89) tail += labs(L) + labs(R); }
        CHECK(tail / 88200 < 4, "staart na 90 s bij maximum: gemiddeld %ld", tail / 88200);
        dp.sync = 1; fx_delay_set(&d, &dp, 44100, 22050);
        CHECK(d.target_q8 >> 8 == 22048, "sync 1/4 bij 120 bpm: %u samples", d.target_q8 >> 8);
    }
    /* willekeurige noten, patches, modi en kapotte SysEx-patches */
    cz_init(&s);
    for (i = 0; i < 300000; i++) {
        int what = rand() % 100;
        if (what < 40) cz_note_on(&s, rand() % 128);
        else if (what < 75) cz_note_off(&s, rand() % 128);
        else if (what < 78) cz_pitch_bend(&s, rand() % 16384);
        else if (what < 79) { s.solo = rand() & 1; s.porta_on = rand() & 1; s.porta_time = rand() % 100; cz_all_off(&s); }
        else if (what < 81) cz_pedal(&s, rand() & 1);
        else if (what == 81 && !(rand() % 20)) cz_set_patch(&s, CZ_BANK[rand() % 32]);
        else if (what == 82 && !(rand() % 50)) { uint8_t junk[128]; for (k = 0; k < 128; k++) junk[k] = rand(); cz_set_patch(&s, junk); }
        run(rand() % 40);
    }
    CHECK(1, "stresstest voltooid");
    /* alle 32 presets klinken en eindigen */
    { int silent = 0, stuck = 0;
      for (k = 0; k < 32; k++) { int peak = 0, busy = 0; cz_init(&s); cz_set_patch(&s, CZ_BANK[k]); cz_note_on(&s, 60);
        for (i = 0; i < 40000; i++) { int x = abs(cz_render(&s)); if (x > peak) peak = x; }
        cz_note_off(&s, 60); run(40000 * 30); for (i = 0; i < 8; i++) busy += s.voice[i].active;
        if (!peak) { silent++; printf("     stil: %d %s\n", k + 1, CZ_NAME[k]); } if (busy) { stuck++; printf("     hangt: %d %s\n", k + 1, CZ_NAME[k]); } }
      CHECK(!silent && !stuck, "32 presets: %d stil, %d hangend", silent, stuck); }
    return fails != 0;
}
