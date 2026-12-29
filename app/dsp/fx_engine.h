/* Stereo delay en reverb, fixed-point, zonder heap. De app levert de buffers (op de FM-1: PLAT_POOL). */
#pragma once
#include <stdint.h>
#define FX_DELAY_LEN 32768u                 /* per kanaal, macht van 2: 743 ms bij 44,1 kHz */
#define FX_PRE_LEN 1323u                    /* pre-delay 30 ms */
#define FX_SHIM_LEN 2048u                   /* 46 ms, macht van 2 */
#define FX_MOD_ROOM 24u                     /* extra ruimte per gemoduleerde lijn */
#define FX_REVERB_LEN (FX_PRE_LEN + 905u + 22800u + 4u * FX_MOD_ROOM + FX_SHIM_LEN)
typedef struct { uint8_t on, sync, time10, feedback, damp, mix; } fx_delay_par_t;   /* time10: x 10 ms */
typedef struct { uint8_t on, size, damp, mix; } fx_reverb_par_t;                     /* 0..100 */
typedef struct {
    int16_t *l, *r;
    uint32_t w, target_q8, cur_q8;
    int32_t lp_l, lp_r, fb, coef, mix, mix_to;
    uint8_t on;
} fx_delay_t;
typedef struct { int16_t *buf; uint32_t len, pos; } fx_line_t;
typedef struct {
    fx_line_t pre, ap[4], tank[8];
    int16_t *shim;
    uint32_t shim_w, mod[4];
    int32_t lp[8], hp[8];                   /* filtertoestanden in Q8 */
    int32_t shim_in, shim_out, shim_amt, in_hp;
    int32_t fb, damp, mix, mix_to;
    uint8_t on;
} fx_reverb_t;
void fx_delay_init(fx_delay_t *d, int16_t *left, int16_t *right);
void fx_delay_set(fx_delay_t *d, const fx_delay_par_t *p, uint32_t rate, uint32_t beat_samples);
void fx_delay_run(fx_delay_t *d, int32_t *l, int32_t *r);
void fx_reverb_init(fx_reverb_t *v, int16_t *mem);
void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer);
void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r);
