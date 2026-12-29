/* Afgeleid van MAME upd933.cpp. license:BSD-3-Clause, copyright-holders: Devin Acker
 * Geen float, geen 64-bit, geen heap, geen deling per samplep-> */
#include "upd933.h"
#include "cz_tables.h"
#include "cz_libc.h"

/* floor(x * 1024 / d), voor x < 2 * d en 1 <= d <= 2048: exact, zonder deling */
static inline uint32_t q1024(uint32_t x, uint32_t d)
{
    uint32_t q = (x * CZ_RECIP[d]) >> 20;
    return q * d > (x << 10) ? q - 1 : q;
}

static inline uint32_t env_rate(uint8_t d) { return (uint32_t)(8 | (d & 7)) << (d >> 3); }

static inline void env_tick(cz_cenv_t *ep, uint32_t *irq, uint32_t bit)
{
    if (ep->current != ep->target) {
        if (!ep->direction) {
            if (ep->current > ep->target || ep->target - ep->current <= ep->rate) ep->current = ep->target;
            else ep->current += ep->rate;
        } else {
            if (ep->current < ep->target || ep->current - ep->target <= ep->rate) ep->current = ep->target;
            else ep->current -= ep->rate;
        }
    }
    if (!ep->sustain && ep->current == ep->target) { ep->sustain = 1; *irq |= bit; }
}

static inline void env_load(cz_cenv_t *ep, uint16_t value, uint32_t target)
{
    ep->direction = value >> 15;
    ep->rate      = env_rate((value >> 8) & 0x7f);
    ep->sustain   = (value >> 7) & 1;
    ep->target    = target;
}

static void update_pitch_step(upd933_t *c, int n)
{
    cz_cvoice_t *v = &c->v[n];
    const int32_t pitch = (int32_t)(v->pitch + (v->env[2].current >> 11)) + v->pm_level;
    uint32_t step = 0, lim;
    if (pitch > 0 && pitch < (1 << 16)) {
        const uint32_t fine = pitch & 0x1ff;
        step = CZ_PITCH[pitch >> 9];
        if (fine) step += (step >> 12) * CZ_PITCH_FINE[fine];
    }
    v->step = step;
    lim = step >> 18;                       /* DCW wordt begrensd bij hoge tonen */
    v->dcw_limit = (uint16_t)(0x400 - (lim < 0x400 ? lim : 0x400));
}

void upd933_init(upd933_t *c)
{
    int n, e;
    memset(c, 0, sizeof *c);
    c->lfsr = 0xACE1;
    for (n = 0; n < 8; n++)
        for (e = 0; e < 3; e++) c->v[n].env[e].sustain = 1;
}

void upd933_write(upd933_t *c, uint8_t reg, uint16_t value)
{
    const int n = reg & 7;
    cz_cvoice_t *v = &c->v[n];
    switch (reg >> 3) {
    case 0x00: env_load(&v->env[0], value, (uint32_t)(value & 0x7f) << 18); c->irq &= ~(1u << n); break;
    case 0x02: {
        uint32_t t = (uint32_t)(value & 0x3f) << 16;
        if (value & 0x40) t <<= 5;
        env_load(&v->env[2], value, t); c->irq &= ~(1u << (16 + n)); break;
    }
    case 0x04: env_load(&v->env[1], value, (uint32_t)(value & 0x7f) << 19); c->irq &= ~(1u << (8 + n)); break;
    case 0x0c: v->pitch = value; update_pitch_step(c, n); break;
    case 0x0d:
        v->wave[0] = (value >> 13) & 7;
        v->wave[1] = (value & 0x200) ? ((value >> 10) & 7) : v->wave[0];
        v->window = (value >> 6) & 7;
        if (!(n & 1)) {                     /* even register stuurt modulatie van stem n-2 */
            cz_cvoice_t *m = &c->v[(n + 6) & 7];
            m->ring_mod = (value >> 5) & 1;
            m->pitch_mod = (value >> 3) & 3;
            m->mute_other = (value >> 2) & 1;
        }
        break;
    case 0x13: v->position = (uint32_t)value << 16; break;
    case 0x17: if (n < 4) c->v[n << 1].pm_level = (int16_t)value; break;
    default: break;
    }
}

static inline int16_t voice_sample(upd933_t *u, int n)
{
    cz_cvoice_t *v = &u->v[n];
    const uint32_t pos = (v->position >> 20) & 0x7ff;
    const uint32_t sel = v->position >> 31;    // wisselt Wave A/B per periode
    uint32_t dcw = (uint16_t)(v->env[1].current >> 16);
    if (u->dcw_bias) {
        const int32_t b = (int32_t)dcw + u->dcw_bias;
        dcw = b < 0 ? 0 : b > 0x3f8 ? 0x3f8 : (uint32_t)b;
    }
    if (dcw > v->dcw_limit) dcw = v->dcw_limit;
    const uint32_t pivot = 0x400 - dcw;
    uint32_t phase = 0, window = 0;

    /* Phase Distortion-curves */
    switch (v->wave[sel] & 7) {
    case 0: phase = pos < pivot ? q1024(pos, pivot) : 0x400 + q1024(pos - pivot, 0x800 - pivot); break;  /* saw */
    case 1: phase = (pos & 0x3ff) < pivot ? q1024(pos & 0x3ff, pivot) : 0x3ff;
            phase |= pos & 0x400; break;                                              /* square */
    case 2: phase = pos < pivot * 2 ? q1024(pos, pivot) : 0x7ff; break;              /* pulse */
    case 3: break;                                                                    /* stil */
    case 4: phase = pos < pivot ? q1024(pos * 2, pivot) : q1024((pos - pivot) * 2, 0x800 - pivot); break;  /* double sine */
    case 5: if (pos < 0x400) phase = pos;                                             /* saw-pulse */
            else if (pos < pivot + 0x400) phase = 0x400 + q1024(pos & 0x3ff, pivot);
            else phase = 0x7ff;
            break;
    case 6: phase = (pos + ((pos * dcw) >> 6)) & 0x7ff; break;                        /* resonance */
    case 7: phase = (pos & 0x3ff) < pivot ? q1024(pos & 0x3ff, pivot) : 0x7ff; break; /* double pulse */
    }

    /* Vensters (resonantie I/II/III = golfvorm 6 + venster 1/2/3) */
    switch (v->window & 7) {
    case 0: break;
    case 1: window = pos; break;
    case 2: window = (pos & 0x3ff) * 2; if (pos < 0x400) window ^= 0x7fe; break;
    case 3: if (pos >= 0x400) window = (pos & 0x3ff) * 2; break;
    case 4: window = pos < 0x400 ? pos * 2 : 0x7ff; break;
    default: window = (0x3ff ^ (pos & 0x3ff)) * 2; break;
    }

    int16_t s = CZ_COSINE[phase];
    if (window) s = (int16_t)((int32_t)s * (int32_t)(0x800 - window) / 0x800);
    const uint32_t vol = CZ_VOLUME[(v->env[0].current >> 16) & 0x1ff];
    s = (int16_t)(((int32_t)s * (int32_t)vol) >> 12);
    s = (int16_t)(s - (int32_t)(vol / 2));
    if (v->ring_mod)   s = (int16_t)((int32_t)s * u->last_sample / 0x1000);
    if (v->mute_other) s = (int16_t)(s - u->last_sample);

    const uint32_t old_dco = v->env[2].current;
    const int16_t  old_pm  = v->pm_level;
    env_tick(&v->env[0], &u->irq, 1u << n);
    env_tick(&v->env[1], &u->irq, 1u << (8 + n));
    env_tick(&v->env[2], &u->irq, 1u << (16 + n));

    if (!(u->sample_count & 7)) {
        switch (v->pitch_mod & 3) {
        case 2:  v->pm_level = u->last_sample; break;
        case 3:  /* ruis: MAME gebruikt rand(); hier een 16-bit LFSR */
                 u->lfsr = (uint16_t)((u->lfsr >> 1) ^ (-(u->lfsr & 1) & 0xB400));
                 v->pm_level = (u->lfsr & 1) ? (32 << 9) : 0; break;
        default: v->pm_level = 0; break;
        }
    }
    if (((old_dco ^ v->env[2].current) >> 11) || old_pm != v->pm_level) update_pitch_step(u, n);

    v->position += v->step;
    u->last_sample = s;
    return s;
}

int16_t upd933_render(upd933_t *c)
{
    static const uint8_t order[8] = {5, 0, 7, 2, 1, 4, 3, 6};
    int32_t mix = 0;
    int i;
    for (i = 0; i < 8; i++) mix += voice_sample(c, order[i]);
    ++c->sample_count;
    if (mix > 32767) mix = 32767;
    if (mix < -32768) mix = -32768;
    return (int16_t)mix;
}
