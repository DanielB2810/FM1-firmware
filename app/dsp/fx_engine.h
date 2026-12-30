/* Stereo delay en ambient hall-reverb, fixed-point, zonder heap. De app levert de buffers (op de FM-1: PLAT_POOL). */
#pragma once
#include <stdint.h>
#define FX_DELAY_LEN 32768u
#define FX_PRE_LEN 1617u
#define FX_MOD_ROOM 32u
#define FX_REVERB_LEN (FX_PRE_LEN + 2718u + 1628u + 12570u + 12430u + 2u * FX_MOD_ROOM)
typedef struct { uint8_t on, sync, time10, feedback, damp, mix; } fx_delay_par_t;
typedef struct { uint8_t on, size, damp, mix; } fx_reverb_par_t;
typedef struct { int16_t *l, *r; uint32_t w, target_q8, cur_q8; int32_t lp_l, lp_r, fb, coef, mix, mix_to; uint8_t on; } fx_delay_t;
typedef struct { int16_t *buf; uint32_t len, pos; } fx_line_t;
typedef struct { fx_line_t ap1, d1, ap2, d2; int32_t lp, hp; uint32_t phase; } fx_half_t;
typedef struct {
    fx_line_t pre, ap[6];
    fx_half_t half[2];
    int32_t in_hp, in_gain, gain; /* gain: wet-limiter, Q15 */
    int32_t fb, damp, mix, mix_to;
    uint8_t on;
} fx_reverb_t;
static inline int32_t fx_soft(int32_t x)
{
    const int32_t a = x < 0 ? -x : x;
    int32_t o, y;
    if (a <= 24576) return x;
    o = a - 24576;
    if (o > 16382) o = 16382;
    y = 24576 + o - ((o * o) >> 15);
    return x < 0 ? -y : y;
}
void fx_delay_init(fx_delay_t *d, int16_t *left, int16_t *right);
void fx_delay_set(fx_delay_t *d, const fx_delay_par_t *p, uint32_t rate, uint32_t beat_samples);
void fx_delay_run(fx_delay_t *d, int32_t *l, int32_t *r);
void fx_reverb_init(fx_reverb_t *v, int16_t *mem);
/* shimmer wordt genegeerd; het argument blijft zodat de app niet hoeft te wijzigen. */
void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer);
void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r);
