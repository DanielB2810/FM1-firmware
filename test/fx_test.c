/* meet niveau, stabiliteit en breedte van de effecten */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../app/dsp/fx_engine.h"
static int16_t mem[FX_REVERB_LEN];
static double db(double x) { return 20 * log10(x / 32768.0 + 1e-9); }
int main(void)
{
    static const int cases[][3] = {{60,40,0},{60,40,50},{100,0,0},{100,0,100},{100,40,100},{0,100,0}};
    int c, i, fail = 0;
    for (c = 0; c < 6; c++) {
        fx_reverb_t v; fx_reverb_par_t p = {1, (uint8_t)cases[c][0], (uint8_t)cases[c][1], 100};
        double dry = 0, wet = 0, lr = 0, ll = 0, rr = 0, e[5] = {0}; int peak = 0;
        fx_reverb_init(&v, mem); fx_reverb_set(&v, &p, cases[c][2]);
        for (i = 0; i < 44100 * 100; i++) {       /* 4 s akkoord, daarna stilte */
            int32_t x = i < 176400 ? (int32_t)(3000 * (sin(i*.0372) + sin(i*.0469) + sin(i*.0558))) : 0, L = x, R = x;
            double wl, wr;
            fx_reverb_run(&v, &L, &R); wl = L - x; wr = R - x;
            if (i >= 88200 && i < 176400) { dry += (double)x * x; wet += (wl*wl + wr*wr) / 2; lr += wl*wr; ll += wl*wl; rr += wr*wr; }
            if (i >= 176400) { int s = (i - 176400) / 44100; int b = s < 1 ? 0 : s < 3 ? 1 : s < 8 ? 2 : s < 30 ? 3 : 4;
                               if (s == 0 || s == 2 || s == 7 || s == 29 || s == 90) e[b] += (wl*wl + wr*wr) / 2 / 44100; }
            if (abs((int)wl) > peak) peak = abs((int)wl);
        }
        printf("size %3d damp %3d shim %3d: droog %.1f dB, galm %.1f dB, piek %5d, L/R-correlatie %.2f | staart 1s %.0f 3s %.0f 8s %.0f 30s %.0f 90s %.0f dB\n",
               cases[c][0], cases[c][1], cases[c][2], db(sqrt(dry/88200)), db(sqrt(wet/88200)), peak, lr/sqrt(ll*rr),
               db(sqrt(e[0])), db(sqrt(e[1])), db(sqrt(e[2])), db(sqrt(e[3])), db(sqrt(e[4])));
        if (db(sqrt(e[4])) > -80) fail = 1;
    }
    puts(fail ? "FOUT: staart sterft niet uit" : "ok: alle staarten sterven uit");
    return fail;
}
