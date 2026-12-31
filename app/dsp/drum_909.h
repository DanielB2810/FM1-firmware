/* Synthetische drumkit naar TR-909-voorbeeld. Alleen 32-bit gehele getallen, geen heap,
 * geen deling per sample. Uitgang op 44,1 kHz, mono. */
#pragma once
#include <stdint.h>

enum { D9_BD, D9_SD, D9_CP, D9_CH, D9_OH, D9_TM, D9_NINST };
/* parametergroepen: CH en OH delen er een */
enum { D9G_BD, D9G_SD, D9G_CP, D9G_HH, D9G_TM, D9_NGROUP };

typedef struct {
    /* afgeleid van de knoppen (0..99) */
    int32_t level[D9_NGROUP];               /* Q8 */
    uint32_t bd_inc, bd_sweep, bd_amp_c, bd_click;
    uint32_t sd_inc1, sd_inc2, sd_noise_c, sd_snappy, sd_lp;
    uint32_t cp_f, cp_tail_c, cp_gap;
    uint32_t hh_inc[6], hh_a, ch_c, oh_c;
    uint32_t tm_inc, tm_sweep, tm_amp_c, tm_rim;
    /* toestand; omhullenden in Q24 */
    uint32_t env[D9_NINST], penv_bd, penv_tm, click, sd_tone_env;
    uint32_t oh_coef;                       /* normaal oh_c, na een CH-slag snel */
    uint32_t ph_bd, ph_sd1, ph_sd2, ph_tm, ph_rim, ph_hh[6];
    uint32_t cp_t, noise;
    uint8_t cp_burst, ctl;
    int32_t sd_hp, sd_lpz, cp_low, cp_band, hh_z1, hh_z2;
    int32_t last_bd, last_tm, tail_bd, tail_tm;     /* tegen tikken bij opnieuw aanslaan */
} drum909_t;

void    drum909_init(drum909_t *d);
void    drum909_set(drum909_t *d, const uint8_t par[D9_NGROUP][4]);
void    drum909_trigger(drum909_t *d, int inst);
int     drum909_active(const drum909_t *d);
void    drum909_silence(drum909_t *d);
int32_t drum909_sample(drum909_t *d);
