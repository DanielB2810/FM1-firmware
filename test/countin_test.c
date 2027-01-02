/* v2.2.1: aftellen, losse metronoom en vasthouden, op sample-niveau. Bouwen:
 * gcc -std=c11 -O2 -Iapp test/countin_test.c app/seq_engine.c app/dsp/{upd933,cz_synth,cz_params,cz_multi,drum_synth}.c -o countin && ./countin */
#include <stdio.h>
#include <string.h>
#include "seq_engine.h"
#include "cz_bank.h"
static int fails;
#define CHECK(c, ...) do { int ok_ = (c); printf("%s ", ok_ ? "ok  " : "FOUT"); printf(__VA_ARGS__); printf("\n"); if (!ok_) fails++; } while (0)
static const uint8_t *patch_of(int n) { return n < 32 ? CZ_BANK[n] : CZ_INIT; }
static seq_t sq;
static cz_synth_t live;
static long t, tick_at[64], start_at;
static int hi[64], nticks, was;

static void fresh(void)
{
    cz_init(&live); cz_set_patch(&live, CZ_BANK[0]);
    memset(&sq, 0, sizeof sq);
    seq_defaults(&sq.d);
    seq_init(&sq, &live, patch_of);
    t = 0; nticks = was = 0; start_at = -1;
}
static void run(double sec)
{
    long end = t + (long)(sec * 44100);
    while (t < end) {
        const int busy = seq_block(&sq);
        int i;
        for (i = 0; i < 256; i++, t++) {
            const uint32_t before = sq.click_env;
            if (busy) seq_tick(&sq);
            seq_metro(&sq);
            if (sq.click_env > before && nticks < 64) { hi[nticks] = sq.click_inc > 100000000u; tick_at[nticks++] = t; }
            if (sq.playing && start_at < 0) start_at = t;
            if (sq.click_env) (void)seq_click(&sq);
        }
    }
}

int main(void)
{
    int i, ok, kicks;
    /* losse metronoom: direct, op tempo, zonder dat er iets speelt */
    fresh(); sq.metro = 1; run(3.99);
    CHECK(!sq.playing && nticks == 8 && tick_at[0] < 256, "losse metronoom 120 BPM: %d tikken in 4 s, eerste na %ld samples", nticks, tick_at[0]);
    CHECK(hi[0] && !hi[1] && !hi[2] && !hi[3] && hi[4], "hoge tik op tel 1");
    for (ok = 1, i = 1; i < nticks; i++) ok &= labs(tick_at[i] - tick_at[i - 1] - 22050) <= 1;
    CHECK(ok, "tikafstand 22050 samples");
    sq.metro = 0; nticks = 0; run(1); CHECK(!nticks, "REC uit: stil");

    /* aftellen: 8 tikken, dan stap 1 precies 2 maten later, metronoom loopt door */
    fresh(); sq.metro = 1; sq.count_req = 1; sq.want_play = 1; run(0.01);
    CHECK(!sq.playing && sq.counting == 1, "aftellen begint, sequencer speelt nog niet");
    run(1.99); CHECK(sq.counting == 2, "maat 2");
    kicks = drum_active(&sq.drum);
    CHECK(!sq.playing && !kicks, "tijdens het aftellen geen drums");
    run(3.99);
    CHECK(sq.playing && !sq.counting, "na 2 maten speelt hij");
    CHECK(labs(start_at - 176400) <= 1, "start op sample %ld (verwacht 176400)", start_at);
    CHECK(nticks == 12, "%d tikken: 8 aftellen + 4 in de eerste maat", nticks);
    for (ok = 1, i = 0; i < 12; i++) ok &= hi[i] == !(i & 3) && (!i || labs(tick_at[i] - tick_at[i - 1] - 22050) <= 1);
    CHECK(ok, "hoog op tel 1, gelijkmatig over de overgang");
    CHECK(sq.out_start, "MIDI Start pas bij stap 1");

    /* afbreken */
    fresh(); sq.metro = 1; sq.count_req = 1; sq.want_play = 1; run(1); sq.want_play = 0; run(0.1);
    CHECK(!sq.counting && !sq.playing && !sq.out_start && !sq.out_stop, "PLAY tijdens aftellen: afgebroken, niets verstuurd");

    /* een DAW-start gaat voor */
    fresh(); sq.metro = 1; sq.count_req = 1; sq.want_play = 1; run(1); seq_midi(&sq, 0xFA, 0); run(0.01);
    CHECK(sq.playing && sq.ext && !sq.counting, "externe Start tijdens aftellen: meteen mee");

    /* zonder count_req: als v2.2.0 */
    fresh(); sq.metro = 1; sq.want_play = 1; run(0.01);
    CHECK(sq.playing && !sq.counting, "al spelend of zonder REC: geen aftellen");

    /* een vastgehouden live noot: het spoor blijft van die stap af */
    fresh(); sq.d.pat[0].note[0][0] = 60; sq.held = 1; sq.mon = 0; sq.want_play = 1; run(0.05);
    CHECK(!sq.syn[0].voice[0].held, "spoor slaat niet dubbel aan");
    sq.want_play = 0; run(0.05); CHECK(!sq.held, "stop wist het vasthouden");

    printf(fails ? "%d FOUT\n" : "alles ok\n", fails);
    return fails != 0;
}
