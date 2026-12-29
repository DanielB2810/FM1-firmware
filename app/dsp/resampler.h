/* 40 kHz -> uitgangssnelheid, lineair, alleen integers. De verhouding is exact (geen afrondingsdrift). */
#pragma once
#include <stdint.h>
typedef struct { uint32_t out_rate, acc, scale; int32_t prev, cur; } cz_resamp_t;
static inline void cz_resamp_init(cz_resamp_t *r, uint32_t out_rate)    /* 44100 of 48000 */
{
    r->out_rate = out_rate;
    r->acc = 0;
    r->scale = (1u << 30) / out_rate;       /* acc * scale >> 14 = fractie in Q16 */
    r->prev = r->cur = 0;
}
/* pull: levert het volgende 40 kHz-sample; hooguit één keer per uitgangssample nodig */
static inline int32_t cz_resamp_next(cz_resamp_t *r, int16_t (*pull)(void *), void *ctx)
{
    r->acc += 40000u;
    if (r->acc >= r->out_rate) {
        r->acc -= r->out_rate;
        r->prev = r->cur;
        r->cur = pull(ctx);
    }
    return r->prev + (((r->cur - r->prev) * (int32_t)((r->acc * r->scale) >> 15)) >> 15);
}
