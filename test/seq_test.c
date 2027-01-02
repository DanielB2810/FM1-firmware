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
            if (busy) { seq_tick(&sq); { int32_t f_[3]; seq_synth_frame(&sq, f_); s = f_[0]; } d = drum909_sample(&sq.drum); }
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
    for (t = 0; t < SEQ_SYNTHS; t++) { sq.d.preset[t] = (uint8_t)(t * 4); for (i = 0; i < 16; i++) sq.d.pat[0].note[t][i] = (uint8_t)(40 + 5 * t + i % 3); }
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
    for (t = 0; t < SEQ_SYNTHS; t++) for (i = 0; i < 16; i++) sq.d.pat[0].note[t][i] = (uint8_t)(48 + t);
    sq.want_play = 1; run(200, 0, 0);
    for (i = 0; i < 20; i++) seq_overload(&sq);
    run(10, 0, 0); peak_voices = 0; run(500, 0, 0);
    CHECK(sq.budget == 4 && peak_voices <= 4, "overbelasting: budget %d, piek %d stemmen", sq.budget, peak_voices);
    run(6000, 0, 0);
    CHECK(sq.budget == 8, "na rust weer 8 stemmen (%d)", sq.budget);

    /* 4c. met een spoor-send hooguit 6 stemmen, ook voor het vangnet; live noten blijven */
    for (k = 0; k < 2; k++) {
        int over = 0, b, before = 0, n;
        fresh();
        for (t = 0; t < SEQ_SYNTHS; t++) for (i = 0; i < 16; i++) sq.d.pat[0].note[t][i] = (uint8_t)(48 + t);
        sq.d.rev[0] = (uint8_t)(k ? 20 : 0);            /* ook alleen een drum-send telt */
        cz_note_on(&live, 60); sq.want_play = 1;
        for (n = 0; n < 8; n++) before += live.voice[n].held;
        for (b = 0; b < 1500; b++) { run(1, 0, 0); if (seq_voices(&sq) > (k ? 6 : 8)) over++; }
        CHECK(!over && (k || peak_voices == 8), "sends %s: piek %d stemmen", k ? "aan" : "uit", peak_voices);
        { int held = 0; for (n = 0; n < 8; n++) held += live.voice[n].held; CHECK(held == before, "live noot blijft"); }
    }
    fresh(); sq.live_r = 40; sq.want_play = 1; run(10, 0, 0);
    CHECK(sq.limit == 6, "live reverb zonder spoor-send: ook 6 (%d)", sq.limit);
    fresh(); sq.d.dly[2] = 10; sq.want_play = 1; run(10, 0, 0);
    seq_overload(&sq); run(1, 0, 0);
    CHECK(sq.limit == 5, "vangnet met sends: meteen naar 5 (%d)", sq.limit);

    /* 4d. toetsenbord alleen: 8 stemmen droog, 6 met een effect; de nieuwste noten blijven */
    for (k = 0; k < 4; k++) {
        const int paired = k >= 2, fx = k & 1;
        uint8_t patch[128]; int n, v = 0, newest = 0;
        fresh(); memcpy(patch, CZ_BANK[0], 128); patch[0] = (uint8_t)((patch[0] & ~3) | (paired ? 2 : 0));
        cz_set_patch(&live, patch); live.solo = 0; sq.live_r = fx ? 40 : 0;
        for (n = 0; n < 10; n++) { cz_note_on(&live, (uint8_t)(48 + n)); run(1, 0, 0); }
        for (n = 0; n < 8; n++) if (live.voice[n].active || live.voice[n].held) { v++; newest |= (live.voice[n].retrigger ? live.voice[n].pending_note : live.voice[n].note) == 57; }
        CHECK(v == (fx ? 6 : 8) && newest, "live %s, %s: %d stemmen", paired ? "2 lines" : "1 line", fx ? "reverb" : "droog", v);
    }

    /* 5. mute per spoor en per drum, en niveaus */
    fresh(); memset(&sq.d.pat[0], 0, sizeof sq.d.pat[0]);
    for (k = 0; k < D9_NINST; k++) {
        static const char *const N[] = {"BD", "SD", "CP", "CH", "OH", "TM"};
        int pk = 0, pk2 = 0;
        sq.aud_drum[k]++; run(200, &pk, 0);
        CHECK(pk > 2000 && pk < 24000, "%s klinkt, piek %d", N[k], pk);
        run(800, 0, 0);
        CHECK(!drum909_active(&sq.drum), "%s sterft uit", N[k]);
        sq.d.pat[0].drum[k] = 0xFFFF; sq.d.dmute = (uint8_t)(1 << k); sq.want_play = 1; run(100, &pk2, 0);
        CHECK(pk2 == 0, "%s gemute: stil", N[k]);
        sq.want_play = 0; run(20, 0, 0); sq.d.pat[0].drum[k] = 0; sq.d.dmute = 0;
    }
    for (t = 0; t < SEQ_SYNTHS; t++) {
        int pk = 0, pk2 = 0;
        sq.d.pat[0].note[t][0] = sq.d.pat[0].note[t][8] = 48;
        sq.want_play = 1; run(200, 0, &pk);
        sq.d.mute = (uint8_t)(2 << t); run(2000, 0, 0); run(200, 0, &pk2);
        CHECK(pk > 300 && pk2 < 50, "spoor %d (%s): piek %d, gemute %d", t + 2, CZ_NAME[sq.d.preset[t]], pk, pk2);
        sq.want_play = 0; sq.d.mute = 0; sq.d.pat[0].note[t][0] = sq.d.pat[0].note[t][8] = 0; run(1500, 0, 0);
    }

    /* 6. alle drumknoppen op hun uitersten: geen oversturing van de rekenkunde */
    fresh(); sq.want_play = 1; sq.d.bpm = 200;
    for (k = 0; k < D9_NINST; k++) sq.d.pat[0].drum[k] = 0xFFFF;
    { int pk = 0; unsigned seed = 99;
      for (i = 0; i < 400; i++) { int g, p; for (g = 0; g < D9_NGROUP; g++) for (p = 0; p < 4; p++) sq.d.dpar[g][p] = (uint8_t)(i < 4 ? (i & 1) * 99 : i == 4 ? 99 : rand_r(&seed) % 100); sq.par_rev++; run(20, &pk, 0); }
      CHECK(pk < 120000, "drumsom blijft begrensd, piek %d", pk); }

    /* 7. opslag */
    { seq_data_t d; seq_defaults(&d); CHECK(seq_data_valid(&d), "standaardpatroon is geldig");
      d.preset[3] = 90; CHECK(!seq_data_valid(&d), "kapotte data wordt geweigerd (%u bytes)", (unsigned)sizeof d); }

    /* 8. sends: per spoor, proportioneel, en niets als alles uit staat */
    fresh(); memset(&sq.d.pat[0], 0, sizeof sq.d.pat[0]); sq.d.pat[0].note[2][0] = 48; sq.want_play = 1;
    {
        long dry[3] = {0, 0, 0}; int pass, j, b;
        for (pass = 0; pass < 3; pass++) {
            long sum[3] = {0, 0, 0};
            fresh(); memset(&sq.d.pat[0], 0, sizeof sq.d.pat[0]); sq.d.pat[0].note[2][0] = 48; sq.want_play = 1;
            sq.d.dly[3] = pass == 1 ? 100 : 0; sq.d.rev[3] = pass == 2 ? 50 : 0;
            for (b = 0; b < 200; b++) { seq_block(&sq); for (j = 0; j < 256; j++) { int32_t o[3]; seq_tick(&sq); seq_synth_frame(&sq, o);
                for (k = 0; k < 3; k++) sum[k] += labs(o[k]); } }
            if (!pass) { memcpy(dry, sum, sizeof dry); CHECK(sum[0] > 0 && !sum[1] && !sum[2], "sends uit: bussen stil"); }
            if (pass == 1) CHECK(sum[0] == dry[0] && sum[1] == dry[0] && !sum[2], "DLY 100%%: delay-bus = spoor, droog gelijk");
            if (pass == 2) CHECK(sum[2] > dry[0] * 45 / 100 && sum[2] < dry[0] * 55 / 100 && !sum[1], "REV 50%%: halve bus (%ld/%ld)", sum[2], dry[0]);
        }
    }

    /* 9. pattern wisselen gebeurt pas na stap 16; chain 4 loopt rond */
    fresh(); sq.want_play = 1; run(100, 0, 0);
    sq.queued = 3;
    { int early = 0, j = 0; while (sq.queued >= 0 && j++ < 2000) { int st = sq.step; run(1, 0, 0); if (sq.pat == 3 && !(sq.step == 0 && st == 15)) early++; if (sq.queued >= 0 && sq.pat != 0) early++; break; }
      for (j = 0; j < 2000 && sq.pat == 0; j++) run(1, 0, 0);
      CHECK(sq.pat == 3 && sq.step == 0 && !early, "P1->P4 precies op stap 1 (stap %d)", sq.step + 1); }
    fresh(); sq.d.chain = 4; sq.want_play = 1;
    { int seen[12], n = 0, last = -1, j; for (j = 0; j < 4000 && n < 9; j++) { run(1, 0, 0); if (sq.pat != last) seen[n++] = last = sq.pat; }
      CHECK(n == 9 && seen[0] == 0 && seen[1] == 1 && seen[2] == 2 && seen[3] == 3 && seen[4] == 0 && seen[8] == 0, "CHAIN 4: P1 P2 P3 P4 P1 ..."); }

    /* 10. MIDI: Start, 6 clocks per stap, Stop, Continue, clock weg */
    fresh(); seq_midi(&sq, 0xFA, 0); run(1, 0, 0);
    CHECK(sq.playing && sq.ext, "FA: speelt op de externe clock");
    run(50, 0, 0); CHECK(!drum909_active(&sq.drum), "na FA geen stap zonder clock");
    { int i2, ok = 1; for (i2 = 0; i2 < 6 * 40; i2++) { seq_midi(&sq, 0xF8, 0); run(3, 0, 0); ok &= sq.step == (i2 / 6) % 16; }
      CHECK(ok, "stap = clock / 6"); }
    CHECK(!sq.out_clocks && !sq.out_start, "als volger niets terugsturen");
    { int st = sq.step; seq_midi(&sq, 0xFC, 0); run(2, 0, 0); CHECK(!sq.playing, "FC: stop");
      for (i = 0; i < 13; i++) { seq_midi(&sq, 0xF8, 0); run(3, 0, 0); }
      seq_midi(&sq, 0xFB, 0); seq_midi(&sq, 0xF8, 0); run(1, 0, 0);
      CHECK(sq.playing && sq.step == (st + 1) % 16, "FB: verder waar hij was (stap %d na %d)", sq.step + 1, st + 1); }
    run(200, 0, 0); CHECK(!sq.playing, "clock weg: stopt zelf");
    /* tempo uit een clock van 128 BPM, op blokgrenzen */
    fresh(); seq_midi(&sq, 0xFA, 0);
    { double next = 0, t = 0, iv = 44100.0 * 60 / 128 / 24; int b; for (b = 0; b < 2000; b++) { while (next <= t) { seq_midi(&sq, 0xF8, 0); next += iv; } run(1, 0, 0); t += 256; }
      CHECK(sq.ext_bpm >= 127 && sq.ext_bpm <= 129, "extern tempo %d (verwacht 128)", sq.ext_bpm); }
    /* een tweede bron telt niet mee */
    { uint32_t p0 = sq.pos; seq_midi(&sq, 0xF8, 2); run(1, 0, 0); CHECK(sq.pos == p0, "clock van een andere poort genegeerd"); }

    fresh(); seq_midi(&sq, 0xF8, 0); run(1, 0, 0); sq.want_play = 1; run(200, 0, 0);
    CHECK(sq.playing && !sq.ext, "PLAY vlak na de laatste clock: na 0,5 s op eigen tempo");

    /* 11. eigen tempo: FA, 6 clocks per stap, FC */
    fresh(); sq.want_play = 1;
    { int clocks = 0, starts = 0, steps = 0, last = -1, b, j;
      for (b = 0; b < 44100 * 8 / 256; b++) { seq_block(&sq); for (j = 0; j < 256; j++) { seq_tick(&sq); if (sq.step != last) { last = sq.step; steps++; } }
          starts += sq.out_start; sq.out_start = 0; clocks += sq.out_clocks; sq.out_clocks = 0; }
      CHECK(starts == 1 && clocks > (steps - 1) * 6 && clocks <= steps * 6, "uit: %d Start, %d clocks voor %d stappen", starts, clocks, steps);
      sq.want_play = 0; run(1, 0, 0); CHECK(sq.out_stop == 1, "uit: Stop"); }

    /* 12. metronoom: alleen met metro aan, 4 tikken per maat */
    for (k = 0; k < 2; k++) {
        int ticks = 0, was = 0, b, j, pk = 0;
        fresh(); sq.metro = (uint8_t)k; sq.want_play = 1;
        for (b = 0; b < 44100 * 2 / 256; b++) { seq_block(&sq); for (j = 0; j < 256; j++) { seq_tick(&sq); int on = sq.click_env != 0; int32_t c = seq_click(&sq); if (abs(c) > pk) pk = abs(c); if (on && !was) ticks++; was = on; } }
        CHECK(ticks == (k ? 4 : 0) && pk < 8000, "metronoom %s: %d tikken, piek %d", k ? "aan" : "uit", ticks, pk);
    }

    /* 13. eigen spoorklank wordt echt geladen */
    fresh(); memcpy(sq.d.tpatch[0], CZ_BANK[20], 128); sq.d.own = 1; sq.patch_rev++; run(1, 0, 0);
    CHECK(!memcmp(&sq.syn[0].patch, CZ_BANK[20], 128), "spoor 2 gebruikt zijn eigen klank");

    /* 14. v2.0.0-patroon wordt pattern 1 */
    { seq_data_v2_t o; seq_data_t d; memset(&o, 0, sizeof o); o.magic = SEQ_MAGIC_V2; o.bpm = 133; o.rev_send = 40; o.drum[0] = 0x8421; o.note[6][15] = 60; o.level[6] = 55;
      seq_from_v2(&d, &o);
      CHECK(seq_data_valid(&d) && d.bpm == 133 && d.pat[0].drum[0] == 0x8421 && d.pat[0].note[6][15] == 60 && d.level[7] == 55 && d.rev[0] == 40 && !d.pat[1].drum[0],
            "omzetten van v2.0.0 (%u -> %u bytes, max 3840)", (unsigned)sizeof o, (unsigned)sizeof d); }
    printf(fails ? "%d FOUT\n" : "alles ok\n", fails);
    return fails != 0;
}
