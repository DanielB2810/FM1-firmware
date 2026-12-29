/* Stereo delay en reverb, fixed-point, zonder heap. De app levert de buffers (op de FM-1: PLAT_POOL). */
#pragma once
#include <stdint.h>
#define FX_DELAY_LEN 32768u                 /* per kanaal, macht van 2: 743 ms bij 44,1 kHz */
#define FX_PRE_LEN 1617u                    /* pre-delay 36,7 ms */
#define FX_SHIM_LEN 2816u                   /* 64 ms */
#define FX_MOD_ROOM 32u                     /* extra ruimte per gemoduleerde allpass */
/* pre-delay + 4 diffusers + twee tankhelften + modulatieruimte + shimmer (32215 samples, 63 KB) */
#define FX_REVERB_LEN (FX_PRE_LEN + 2718u + 12570u + 12430u + 2u * FX_MOD_ROOM + FX_SHIM_LEN)
typedef struct { uint8_t on, sync, time10, feedback, damp, mix; } fx_delay_par_t;   /* time10: x 10 ms */
typedef struct { uint8_t on, size, damp, mix; } fx_reverb_par_t;                     /* 0..100 */
typedef struct {
    int16_t *l, *r;
    uint32_t w, target_q8, cur_q8;
    int32_t lp_l, lp_r, fb, coef, mix, mix_to;
    uint8_t on;
} fx_delay_t;
typedef struct { int16_t *buf; uint32_t len, pos; } fx_line_t;
typedef struct { int32_t x1, x2, y1, y2, err; } fx_biquad_t;
typedef struct { fx_line_t ap1, d1, ap2, d2; int32_t lp, hp; uint32_t phase; } fx_half_t;
typedef struct {
    fx_line_t pre, ap[4];
    fx_half_t half[2];                      /* links en rechts, kruisgekoppeld */
    int16_t *shim;
    uint32_t shim_w;
    fx_biquad_t aa[2];                      /* anti-aliasing vóór de octaaf-shifter */
    int32_t shim_out, shim_hp, shim_amt, shim_fb, in_hp;
    int32_t fb, damp, mix, mix_to;
    uint8_t on;
} fx_reverb_t;
/* zachte begrenzing: lineair tot 24576, daarboven een vloeiende knie tot 32767 */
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
void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer);
void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r);
