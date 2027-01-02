/* Stereo chorus:  gcc -std=c11 -O2 -Iapp test/chorus_test.c app/dsp/fx_engine.c -lm -o chorus && ./chorus */
#include "dsp/fx_engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static fx_chorus_t c;
static int16_t bl[FX_CHORUS_LEN], br[FX_CHORUS_LEN];
static int fails;
#define CHECK(x, ...) do { const int ok_ = !!(x); printf(ok_ ? "ok   " : "FOUT "); printf(__VA_ARGS__); puts(""); fails += !ok_; } while (0)
static int32_t sine(int n, int amp) { return (int32_t)(amp * sin(n * 2 * 3.14159265 * 440 / 44100)); }
static void start(int on, int mix, int rate, int depth, int tone)
{
    const fx_chorus_par_t p = {(uint8_t)on, (uint8_t)rate, (uint8_t)depth, (uint8_t)tone, (uint8_t)mix};
    fx_chorus_init(&c, bl, br);
    fx_chorus_set(&c, &p);
}
int main(void)
{
    int n, changed = 0, jump = 0, peak = 0;
    long wide = 0;
    int32_t l, r, last = 0;
    start(0, 50, 30, 50, 70);
    for (n = 0; n < 44100; n++) { l = sine(n, 20000); r = -l; fx_chorus_run(&c, &l, &r); changed += l != sine(n, 20000) || r != -l; }
    CHECK(!changed, "uit: signaal onaangeroerd");
    start(1, 50, 30, 50, 70);
    for (n = 0; n < 5 * 44100; n++) {
        l = r = sine(n, 8000); fx_chorus_run(&c, &l, &r);
        wide += labs(l - r);
        if (n && abs(l - last) > jump) jump = abs(l - last);
        last = l;
        if (abs(l) > peak) peak = abs(l);
    }
    CHECK(wide / (5 * 44100) > 500, "mono in, stereo uit (gemiddeld L-R %ld)", wide / (5 * 44100));
    CHECK(jump < 900 && peak <= 8100, "geen tikken of opslingeren: grootste stap %d (sinus zelf ~500), piek %d", jump, peak);
    {   /* uit- en weer aanzetten tijdens het spelen */
        fx_chorus_par_t p = {0, 30, 50, 70, 50};
        jump = 0;
        for (n = 0; n < 4 * 44100; n++) {
            if (n % 22050 == 11025) { p.on = !p.on; fx_chorus_set(&c, &p); }
            l = r = sine(n, 8000); fx_chorus_run(&c, &l, &r);
            if (n && abs(l - last) > jump) jump = abs(l - last);
            last = l;
        }
        CHECK(jump < 900, "aan/uit zonder tik: grootste stap %d", jump);
    }
    for (int extreme = 0; extreme < 2; extreme++) {
        start(1, 100, extreme ? 99 : 0, extreme ? 99 : 0, extreme ? 99 : 0);
        peak = 0;
        for (n = 0; n < 3 * 44100; n++) { l = r = (n / 50) & 1 ? 60000 : -60000; fx_chorus_run(&c, &l, &r); if (abs(l) > peak) peak = abs(l); if (abs(r) > peak) peak = abs(r); }
        CHECK(peak <= 65536, "uiterste stand %d met hard signaal: piek %d", extreme, peak);
    }
    printf(fails ? "%d FOUT\n" : "alles ok\n", fails);
    return !!fails;
}
