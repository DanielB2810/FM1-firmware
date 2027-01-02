#include "drum_synth.h"
#include "drum_sine.h"
#include "cz_libc.h"

#define HZ(f) ((uint32_t)(f) * 97391u)      /* fase-stap voor f Hz op 44,1 kHz */
#define ENV_MAX 0xFFFFFFu
#define FLOOR 512u                          /* -90 dB: stem uit */
#define FAST_C 57600u                       /* ~3 ms */

/* coëfficiënt per 16 samples voor een tijdconstante in ms (Q16) */
static uint32_t coef(uint32_t ms)
{
    uint32_t t = ms * 441u / 160u;
    if (t < 2u) t = 2u;
    return 65536u - 65536u / t;
}
static inline uint32_t decay(uint32_t e, uint32_t c)
{
    e = ((e >> 8) * c) >> 8;
    return e < FLOOR ? 0u : e;
}
static inline int32_t sine(uint32_t ph)
{
    const uint32_t i = ph >> 24;
    const int32_t f = (int32_t)((ph >> 16) & 255u), a = DRUM_SINE[i];
    return a + (((DRUM_SINE[i + 1] - a) * f) >> 8);
}
static inline int32_t sat(int32_t x, int32_t m) { return x > m ? m : x < -m ? -m : x; }

void drum_set(drum_t *d, const uint8_t p[DRUM_NGROUP][4])
{
    int i;
    uint32_t v;
    static const uint16_t HH_HZ[6] = {205, 304, 370, 523, 540, 800};
    for (i = 0; i < DRUM_NGROUP; i++) {
        v = p[i][3];
        d->level[i] = (int32_t)(v * v / 38u);
    }
    /* BD: TUNE, PUNCH, DECAY */
    d->bd_inc = HZ(38) + p[DRUMG_BD][0] * HZ(1) / 2u;
    d->bd_sweep = HZ(60) + p[DRUMG_BD][1] * HZ(3);
    d->bd_click = p[DRUMG_BD][1] * 100u;
    d->bd_amp_c = coef(35u + p[DRUMG_BD][2] * 4u);
    /* SD: TUNE, TONE, SNAPPY */
    v = 70u + p[DRUMG_SD][0];                                     /* 70..169 % */
    d->sd_inc1 = HZ(180) / 100u * v;
    d->sd_inc2 = HZ(330) / 100u * v;
    d->sd_lp = 9000u + p[DRUMG_SD][1] * 220u;
    d->sd_snappy = p[DRUMG_SD][2] * 300u;
    d->sd_noise_c = coef(40u + p[DRUMG_SD][2]);
    /* CP: TONE, DECAY, SPREAD */
    d->cp_f = 2000u + p[DRUMG_CP][0] * 40u;                       /* SVF, Q14 */
    d->cp_tail_c = coef(30u + p[DRUMG_CP][1] * 3u);
    d->cp_gap = 260u + p[DRUMG_CP][2] * 4u;                       /* 6..15 ms */
    /* HH: TONE, CH DECAY, OH DECAY */
    v = 80u + p[DRUMG_HH][0] / 2u;
    for (i = 0; i < 6; i++) d->hh_inc[i] = HZ(HH_HZ[i]) / 20u * v;   /* ongeveer 4..6x */
    d->hh_a = 16000u + p[DRUMG_HH][0] * 90u;
    d->ch_c = coef(8u + p[DRUMG_HH][1]);
    d->oh_c = coef(50u + p[DRUMG_HH][2] * 5u);
    /* TM / RS: TUNE, DECAY, PITCH */
    d->tm_inc = HZ(70) + p[DRUMG_TM][0] * HZ(4);
    d->tm_amp_c = coef(12u + p[DRUMG_TM][1] * 4u);
    d->tm_sweep = (d->tm_inc >> 7) * p[DRUMG_TM][2];              /* 0..+77 % */
    d->tm_rim = p[DRUMG_TM][1] < 15u;                             /* kort = rimshot */
}

void drum_init(drum_t *d)
{
    memset(d, 0, sizeof *d);
    d->noise = 0x2545F491u;
    d->oh_coef = 65000u;
}

void drum_silence(drum_t *d)
{
    int i;
    for (i = 0; i < DRUM_NINST; i++) d->env[i] = 0;
    d->penv_bd = d->penv_tm = d->click = d->sd_tone_env = 0;
    d->cp_burst = 0;
    d->tail_bd = d->tail_tm = d->last_bd = d->last_tm = 0;
}

void drum_trigger(drum_t *d, int inst)
{
    switch (inst) {
    case DRUM_BD:
        d->tail_bd = d->last_bd; d->ph_bd = 0;
        d->penv_bd = d->click = ENV_MAX;
        break;
    case DRUM_SD:
        d->sd_tone_env = ENV_MAX; d->ph_sd1 = d->ph_sd2 = 0;
        break;
    case DRUM_CP:
        d->cp_t = 0; d->cp_burst = 3;
        break;
    case DRUM_CH: d->oh_coef = FAST_C; break;         /* CH kapt OH af */
    case DRUM_OH: d->oh_coef = d->oh_c; break;
    case DRUM_TM:
        d->tail_tm = d->last_tm; d->ph_tm = d->ph_rim = 0;
        d->penv_tm = ENV_MAX;
        break;
    default: return;
    }
    d->env[inst] = ENV_MAX;
}

int drum_active(const drum_t *d)
{
    return (d->env[0] | d->env[1] | d->env[2] | d->env[3] | d->env[4] | d->env[5] | d->sd_tone_env) != 0
           || d->tail_bd != 0 || d->tail_tm != 0;
}

/* omhullenden op 1/16 van de samplesnelheid */
static void control(drum_t *d)
{
    d->env[DRUM_BD] = decay(d->env[DRUM_BD], d->bd_amp_c);
    d->penv_bd = decay(d->penv_bd, coef(22));
    d->click = decay(d->click, 56000u);
    d->env[DRUM_SD] = decay(d->env[DRUM_SD], d->sd_noise_c);
    d->sd_tone_env = decay(d->sd_tone_env, coef(55));
    d->env[DRUM_CP] = decay(d->env[DRUM_CP], d->cp_burst ? 59600u : d->cp_tail_c);
    d->env[DRUM_CH] = decay(d->env[DRUM_CH], d->ch_c);
    d->env[DRUM_OH] = decay(d->env[DRUM_OH], d->oh_coef);
    d->env[DRUM_TM] = decay(d->env[DRUM_TM], d->tm_amp_c);
    d->penv_tm = decay(d->penv_tm, coef(40));
}

int32_t drum_sample(drum_t *d)
{
    int32_t out = 0, x, n;
    uint32_t r;
    if (!d->ctl--) { control(d); d->ctl = 15; }
    r = d->noise;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    d->noise = r;
    n = (int32_t)r >> 18;                                       /* +-8192 */

    x = 0;
    if (d->env[DRUM_BD]) {
        d->ph_bd += d->bd_inc + (d->bd_sweep >> 8) * (d->penv_bd >> 16);
        x = (sine(d->ph_bd) * (int32_t)(d->env[DRUM_BD] >> 9)) >> 15;
        x = sat(x + (x >> 1), 30000) >> 1;                      /* iets vervorming */
        x += (((n * (int32_t)(d->click >> 9)) >> 15) * (int32_t)d->bd_click) >> 14;
    }
    if (d->env[DRUM_BD] | (uint32_t)(d->tail_bd != 0)) {
        x += d->tail_bd;
        d->tail_bd = d->tail_bd * 31 / 32;
        d->last_bd = x;
        out += (x * d->level[DRUMG_BD]) >> 8;
    } else d->last_bd = 0;

    if (d->env[DRUM_SD] | d->sd_tone_env) {
        d->ph_sd1 += d->sd_inc1;
        d->ph_sd2 += d->sd_inc2;
        x = (((sine(d->ph_sd1) >> 2) + (sine(d->ph_sd2) >> 3)) * (int32_t)(d->sd_tone_env >> 9)) >> 15;
        d->sd_hp += ((n - d->sd_hp) * 3500) >> 15;
        d->sd_lpz += (((n - d->sd_hp) - d->sd_lpz) * (int32_t)d->sd_lp) >> 15;
        x += (((d->sd_lpz * (int32_t)(d->env[DRUM_SD] >> 9)) >> 15) * (int32_t)d->sd_snappy) >> 14;
        out += (x * d->level[DRUMG_SD]) >> 8;
    }

    if (d->env[DRUM_CP]) {
        if (d->cp_burst && ++d->cp_t >= d->cp_gap) {
            d->cp_t = 0;
            d->cp_burst--;
            d->env[DRUM_CP] = ENV_MAX;                            /* volgende klap, de laatste is de staart */
        }
        d->cp_low = sat(d->cp_low + ((d->cp_band * (int32_t)d->cp_f) >> 14), 24000);
        x = n - d->cp_low - ((d->cp_band * 9000) >> 14);
        d->cp_band = sat(d->cp_band + ((x * (int32_t)d->cp_f) >> 14), 24000);
        x = (d->cp_band * (int32_t)(d->env[DRUM_CP] >> 9)) >> 14;
        out += (x * d->level[DRUMG_CP]) >> 8;
    }

    if (d->env[DRUM_CH] | d->env[DRUM_OH]) {
        int i, m = 0;
        uint32_t a;
        for (i = 0; i < 6; i++) {
            d->ph_hh[i] += d->hh_inc[i];
            m += (int)(d->ph_hh[i] >> 31);
        }
        x = (m - 3) * 2600 + n;
        d->hh_z1 += ((x - d->hh_z1) * (int32_t)d->hh_a) >> 15;  /* twee maal hoogdoorlaat */
        x -= d->hh_z1;
        d->hh_z2 += ((x - d->hh_z2) * (int32_t)d->hh_a) >> 15;
        x = sat((x - d->hh_z2) * 8, 24000);
        a = (d->env[DRUM_CH] >> 9) + (d->env[DRUM_OH] >> 9);
        if (a > 32767u) a = 32767u;
        x = (x * (int32_t)a) >> 15;
        out += (x * d->level[DRUMG_HH]) >> 8;
    }

    x = 0;
    if (d->env[DRUM_TM]) {
        d->ph_tm += d->tm_inc + (d->tm_sweep >> 8) * (d->penv_tm >> 16);
        x = sine(d->ph_tm) >> 1;
        if (d->tm_rim) {
            d->ph_rim += d->tm_inc * 5u;
            x = (x >> 1) + (sine(d->ph_rim) >> 2) + (n >> 1);
        }
        x = (x * (int32_t)(d->env[DRUM_TM] >> 9)) >> 15;
    }
    if (d->env[DRUM_TM] | (uint32_t)(d->tail_tm != 0)) {
        x += d->tail_tm;
        d->tail_tm = d->tail_tm * 31 / 32;
        d->last_tm = x;
        out += (x * d->level[DRUMG_TM]) >> 8;
    } else d->last_tm = 0;
    return out;
}
