/* Synthetische drumkit. Alleen 32-bit gehele getallen, geen heap,
 * geen deling per sample. Uitgang op 44,1 kHz, mono. */
#pragma once
#include <stdint.h>

enum { DRUM_BD, DRUM_SD, DRUM_CP, DRUM_CH, DRUM_OH, DRUM_TM, DRUM_NINST };
/* parametergroepen: CH en OH delen er een */
enum { DRUMG_BD, DRUMG_SD, DRUMG_CP, DRUMG_HH, DRUMG_TM, DRUM_NGROUP };

typedef struct {
    /* afgeleid van de knoppen (0..99) */
    int32_t level[DRUM_NGROUP];               /* Q8 */
    uint32_t bd_inc, bd_sweep, bd_amp_c, bd_click;
    uint32_t sd_inc1, sd_inc2, sd_noise_c, sd_snappy, sd_lp;
    uint32_t cp_f, cp_tail_c, cp_gap;
    uint32_t hh_inc[6], hh_a, ch_c, oh_c;
    uint32_t tm_inc, tm_sweep, tm_amp_c, tm_rim;
    /* toestand; omhullenden in Q24 */
    uint32_t env[DRUM_NINST], penv_bd, penv_tm, click, sd_tone_env;
    uint32_t oh_coef;                       /* normaal oh_c, na een CH-slag snel */
    uint32_t ph_bd, ph_sd1, ph_sd2, ph_tm, ph_rim, ph_hh[6];
    uint32_t cp_t, noise;
    uint8_t cp_burst, ctl;
    int32_t sd_hp, sd_lpz, cp_low, cp_band, hh_z1, hh_z2;
    int32_t last_bd, last_tm, tail_bd, tail_tm;     /* tegen tikken bij opnieuw aanslaan */
} drum_t;

void    drum_init(drum_t *d);
void    drum_set(drum_t *d, const uint8_t par[DRUM_NGROUP][4]);
void    drum_trigger(drum_t *d, int inst);
int     drum_active(const drum_t *d);
void    drum_silence(drum_t *d);
int32_t drum_sample(drum_t *d);
