/* Reverbbuffers bevatten gecompandeerde waarden (teken, 4 bit exponent,
 * 11 bit mantisse), geen lineaire PCM.
 * Stereo delay en reverb, fixed-point, zonder heap. De app levert de buffers (op de FM-1: PLAT_POOL). */
#pragma once
#include <stdint.h>
#define FX_DELAY_LEN 32768u
#define FX_PRE_LEN 1617u
#define FX_SHIM_LEN 2816u
#define FX_MOD_ROOM 32u
#define FX_REVERB_LEN (FX_PRE_LEN + 2718u + 12570u + 12430u + 2u * FX_MOD_ROOM + FX_SHIM_LEN)
/* Uitgangsdiffusie van de hall: 3 allpasses per kanaal. Ligt in fx_reverb_t,
 * niet in PLAT_POOL. */
#define FX_HALL_DIFF_L (149u + 397u + 1051u)
#define FX_HALL_DIFF_R (193u + 461u + 1187u)
typedef struct { uint8_t on, sync, time10, feedback, damp, mix; } fx_delay_par_t;
typedef struct { uint8_t on, size, damp, mix; } fx_reverb_par_t;
typedef struct { int16_t *l, *r; uint32_t w, target_q8, cur_q8; int32_t lp_l, lp_r, fb, coef, mix, mix_to; uint8_t on; } fx_delay_t;
typedef struct { int16_t *buf; uint32_t len, pos; } fx_line_t;
typedef struct { int32_t x1, x2, y1, y2, err; } fx_biquad_t;
typedef struct { fx_line_t ap1, d1, ap2, d2; int32_t lp, hp; uint32_t phase; } fx_half_t;
typedef struct {
    fx_line_t pre, ap[4];
    fx_half_t half[2];
    int16_t *shim;
    uint32_t shim_w;
    fx_biquad_t aa[2];
    int32_t shim_out, shim_hp, shim_amt, in_hp;
    int32_t shim_warm; /* uitsluitend post-pitch shimmer filtering */
    int32_t shim_out_r, shim_warm_r; /* tweede, gedecorreleerde shimmer-uitgang */
    /* Alleen shimmer: twee korte allpass diffusers, geen extra PLAT_POOL nodig. */
    int16_t shim_diff_l[149], shim_diff_r[211];
    uint16_t shim_diff_pos_l, shim_diff_pos_r;
    /* Alleen hall: uitgangsdiffusers. */
    int16_t hall_l[FX_HALL_DIFF_L], hall_r[FX_HALL_DIFF_R];
    fx_line_t hd[2][3];
    int32_t fb, damp, mix, mix_to;
    int32_t in_gain; /* Q10, daalt bij grotere SIZE (headroom) */
    int32_t env, gain; /* wet-limiter: piekvolger en gain (Q14) */
    int32_t hall_g, hall_g_to, dir_g, dir_g_to, send, send_to, keep, keep_to; /* shimmerbalans, Q15 */
    uint32_t rnd; /* dither */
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
void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer);
void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r);
