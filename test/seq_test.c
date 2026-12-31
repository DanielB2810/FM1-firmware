/* Sequencer, stemverdeling, drums en de stemrenderer. Bouwen:
 * gcc -std=c11 -O2 -Iapp test/seq_test.c app/seq_engine.c app/dsp/{upd933,cz_synth,cz_params,cz_multi,drum_909}.c -o seq && ./seq */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "seq_engine.h"
#include "cz_bank.h"
static int fails;
#define CHECK(c, ...) do { int ok_ = (c); printf("%s ", ok_ ? "ok  " : "FOUT"); printf(__VA_ARGS__); printf("\n"); if (!ok_) fails++; } while (0)
static const uint8_t *patch_of(int n) { return CZ_BANK[n < 32 ? n : 0]; }
static seq_t sq;
static cz_synth_t live, ref;

/* een audioblok zoals app_render het doet; 44,1 kHz volstaat hier als 40 kHz */
static int peak_voices;
static void run(int blocks, int *peak_drum, int *peak_syn)
{
    while (blocks--) {
        const int busy = seq_block(&sq);
        int i;
        for (i = 0; i < 256; i++) {
            int s, d = 0;
            if (busy) { seq_tick(&sq); s = seq_synth_sample(&sq); d = drum909_sample(&sq.drum); }
            else s = cz_render(&live);
            if (peak_syn && abs(s) > *peak_syn) *peak_syn = abs(s);
            if (peak_drum && abs(d) > *peak_drum) *peak_drum = abs(d);
        }
        if (seq_voices(&sq) > peak_voices) peak_voices = seq_voices(&sq);
    }
}
static void fresh(void)
{
    cz_init(&live); cz_set_patch(&live, CZ_BANK[0]);
    memset(&sq, 0, sizeof sq);
    seq_defaults(&sq.d);
    seq_init(&sq, &live, patch_of);
    peak_voices = 0;
}

int main(void)
{
    int i, k, t;

    /* 1. de overslaande renderer geeft sample voor sample hetzelfde als cz_render */
    {
        int bad = 0;
        for (k = 0; k < 32; k++) {
            long diff = 0;
            unsigned seed = 1234u + (unsigned)k;
            cz_init(&ref); cz_init(&live); cz_set_patch(&ref, CZ_BANK[k]); cz_set_patch(&live, CZ_BANK[k]);
            for (i = 0; i < 40000 * 8; i++) {
                if (!(i % 3000)) {
                    int note = 36 + (int)(rand_r(&seed) % 48), on = rand_r(&seed) % 100 < 45;
                    if (on) { cz_note_on(&ref, (uint8_t)note); cz_note_on(&live, (uint8_t)note); }
                    else { cz_all_off(&ref); cz_all_off(&live); }
                }
                diff += cz_render(&ref) != cz_multi_sample(&live, 0xFF);
            }
            if (diff) { bad++; printf("     preset %d %s: %ld samples anders\n", k + 1, CZ_NAME[k], diff); }
        }
        CHECK(!bad, "cz_multi == cz_render voor 32 presets (8 s willekeurige noten per preset), %d afwijkend", bad);
    }

    /* 2. niets te doen: de app blijft op het v1.1.0-pad */
    fresh();
    CHECK(!seq_block(&sq), "gestopt en stil: niet busy");

    /* 3. timing: 120 BPM = 8 stappen per seconde */
    fresh(); sq.want_play = 1;
    { int changes = 0, last = -1, b = 44100 * 8 / 256, j;
      while (b--) { seq_block(&sq); for (j = 0; j < 256; j++) { seq_tick(&sq); if (sq.step != last) { last = sq.step; changes++; } } }
      CHECK(changes >= 64 && changes <= 66, "120 BPM: %d stappen in 8 s (verwacht 64-65)", changes); }

    /* 4. zeven sporen tegelijk, dubbele lines, live erbij: nooit meer dan 8 stemmen */
    fresh();
    for (t = 0; t < SEQ_SYNTHS; t++) { sq.d.preset[t] = (uint8_t)(t * 4); for (i = 0; i < 16; i++) sq.d.note[t][i] = (uint8_t)(40 + 5 * t + i % 3); }
    sq.d.bpm = 200; sq.want_play = 1;
    { unsigned seed = 7; int over = 0, live_lost = 0, b;
      for (b = 0; b < 3000; b++) {
          if (b == 500) { cz_note_on(&live, 60); cz_note_on(&live, 64); cz_note_on(&live, 67); }
          if (b > 1500 && b % 40 == 0) { if (rand_r(&seed) & 1) cz_note_on(&live, (uint8_t)(50 + rand_r(&seed) % 30)); else cz_all_off(&live); }
          run(1, 0, 0);
          if (seq_voices(&sq) > 8) over++;
          if (b > 500 && b < 1500) { int n, held = 0; for (n = 0; n < 8; n++) held += live.voice[n].held; if (held < 3) live_lost++; }
      }
      CHECK(!over, "stembudget: %d blokken boven 8 (piek %d)", over, peak_voices);
      CHECK(!live_lost, "ingedrukte live noten worden niet afgepakt (%d blokken)", live_lost); }
    sq.want_play = 0; cz_all_off(&live);
    run(44100 * 30 / 256, 0, 0);
    CHECK(seq_voices(&sq) == 0 && !sq.busy, "na stop: geen hangende noten, weer op het v1.1.0-pad (%d stemmen)", seq_voices(&sq));

    /* 4b. vangnet bij overbelasting: budget omlaag tot 4 en later terug */
    fresh();
    for (t = 0; t < SEQ_SYNTHS; t++) for (i = 0; i < 16; i++) sq.d.note[t][i] = (uint8_t)(48 + t);
    sq.want_play = 1; run(200, 0, 0);
    for (i = 0; i < 20; i++) seq_overload(&sq);
    run(10, 0, 0); peak_voices = 0; run(500, 0, 0);
    CHECK(sq.budget == 4 && peak_voices <= 4, "overbelasting: budget %d, piek %d stemmen", sq.budget, peak_voices);
    run(6000, 0, 0);
    CHECK(sq.budget == 8, "na rust weer 8 stemmen (%d)", sq.budget);

    /* 5. mute per spoor en per drum, en niveaus */
    fresh(); memset(sq.d.drum, 0, sizeof sq.d.drum); memset(sq.d.note, 0, sizeof sq.d.note);
    for (k = 0; k < D9_NINST; k++) {
        static const char *const N[] = {"BD", "SD", "CP", "CH", "OH", "TM"};
        int pk = 0, pk2 = 0;
        sq.aud_drum[k]++; run(200, &pk, 0);
        CHECK(pk > 2000 && pk < 24000, "%s klinkt, piek %d", N[k], pk);
        run(800, 0, 0);
        CHECK(!drum909_active(&sq.drum), "%s sterft uit", N[k]);
        sq.d.drum[k] = 0xFFFF; sq.d.dmute = (uint8_t)(1 << k); sq.want_play = 1; run(100, &pk2, 0);
        CHECK(pk2 == 0, "%s gemute: stil", N[k]);
        sq.want_play = 0; run(20, 0, 0); sq.d.drum[k] = 0; sq.d.dmute = 0;
    }
    for (t = 0; t < SEQ_SYNTHS; t++) {
        int pk = 0, pk2 = 0;
        sq.d.note[t][0] = sq.d.note[t][8] = 48;
        sq.want_play = 1; run(200, 0, &pk);
        sq.d.mute = (uint8_t)(2 << t); run(2000, 0, 0); run(200, 0, &pk2);
        CHECK(pk > 300 && pk2 < 50, "spoor %d (%s): piek %d, gemute %d", t + 2, CZ_NAME[sq.d.preset[t]], pk, pk2);
        sq.want_play = 0; sq.d.mute = 0; sq.d.note[t][0] = sq.d.note[t][8] = 0; run(1500, 0, 0);
    }

    /* 6. alle drumknoppen op hun uitersten: geen oversturing van de rekenkunde */
    fresh(); sq.want_play = 1; sq.d.bpm = 200;
    for (k = 0; k < D9_NINST; k++) sq.d.drum[k] = 0xFFFF;
    { int pk = 0; unsigned seed = 99;
      for (i = 0; i < 400; i++) { int g, p; for (g = 0; g < D9_NGROUP; g++) for (p = 0; p < 4; p++) sq.d.dpar[g][p] = (uint8_t)(i < 4 ? (i & 1) * 99 : i == 4 ? 99 : rand_r(&seed) % 100); sq.par_rev++; run(20, &pk, 0); }
      CHECK(pk < 120000, "drumsom blijft begrensd, piek %d", pk); }

    /* 7. opslag */
    { seq_data_t d; seq_defaults(&d); CHECK(seq_data_valid(&d), "standaardpatroon is geldig");
      d.preset[3] = 90; CHECK(!seq_data_valid(&d), "kapotte data wordt geweigerd (%u bytes)", (unsigned)sizeof d); }
    printf(fails ? "%d FOUT\n" : "alles ok\n", fails);
    return fails != 0;
}
