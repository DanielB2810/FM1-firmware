/* Randomizer voor CZ-patches: alleen gehele getallen, geen malloc, geen float.
 * Werkt uitsluitend op de 128 patchbytes; effecten en instellingen kent hij niet.
 * Vaste regel: elke line die klinkt houdt een hoorbare DCA. */
#pragma once
#include "dsp/cz_libc.h"
#include "dsp/cz_params.h"

enum { RS_PLUCK, RS_ORGAN, RS_PAD, RS_BRASS, RS_PIANO, RS_COUNT };

static uint32_t rnd_next(uint32_t *s)                   /* xorshift32 */
{
    uint32_t x = *s ? *s : 0x2545F491u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
static int rnd_in(uint32_t *s, int lo, int hi) { return lo + (int)(rnd_next(s) % (uint32_t)(hi - lo + 1)); }
static int rnd_pct(uint32_t *s, int pct) { return rnd_in(s, 0, 99) < pct; }

/* ------------------------------------------------------------ envelopes */
static void rnd_env_clear(cz_env_t *e)
{
    int i;
    for (i = 0; i < 8; i++) {
        e->step[i].rate = 60;
        e->step[i].level = 0;
    }
    e->end = 0;
}

static void rnd_step(cz_env_t *e, int env, int i, int rate, int level)
{
    e->step[i].rate = (uint8_t)cz_rate_byte(env, rate);
    e->step[i].level = (uint8_t)cz_level_byte(env, level);
}

/* sus: stap die blijft staan (-1 = geen), altijd vóór de eindstap; de eindstap is de release naar 0 */
static void rnd_env_close(cz_env_t *e, int env, int end, int sus, int release)
{
    rnd_step(e, env, end, release, 0);
    e->end = (uint8_t)end;
    if (sus >= 0) e->step[sus].level |= 0x80;
    cz_env_directions(e);
}

static void rnd_dca(cz_env_t *e, int style, uint32_t *s)
{
    const int d = CZ_DCA;
    rnd_env_clear(e);
    switch (style) {
    case RS_PLUCK:                                      /* geen sustain: sterft vanzelf uit */
        rnd_step(e, d, 0, rnd_in(s, 92, 99), 99);
        rnd_step(e, d, 1, rnd_in(s, 55, 72), rnd_in(s, 60, 78));
        rnd_step(e, d, 2, rnd_in(s, 36, 52), rnd_in(s, 30, 45));
        rnd_env_close(e, d, 3, -1, rnd_in(s, 48, 68));
        break;
    case RS_ORGAN:
        rnd_step(e, d, 0, rnd_in(s, 82, 99), rnd_in(s, 88, 99));
        rnd_env_close(e, d, 1, 0, rnd_in(s, 60, 82));
        break;
    case RS_PAD:
        rnd_step(e, d, 0, rnd_in(s, 56, 68), rnd_in(s, 90, 99));
        rnd_step(e, d, 1, rnd_in(s, 36, 52), rnd_in(s, 74, 90));
        rnd_env_close(e, d, 2, 1, rnd_in(s, 36, 50));
        break;
    case RS_BRASS:
        rnd_step(e, d, 0, rnd_in(s, 68, 86), 99);
        rnd_step(e, d, 1, rnd_in(s, 52, 70), rnd_in(s, 72, 88));
        rnd_step(e, d, 2, rnd_in(s, 40, 60), rnd_in(s, 68, 82));
        rnd_env_close(e, d, 3, 2, rnd_in(s, 55, 72));
        break;
    default:                                            /* piano: snelle aanslag, lange uitklank */
        rnd_step(e, d, 0, rnd_in(s, 94, 99), 99);
        rnd_step(e, d, 1, rnd_in(s, 62, 75), rnd_in(s, 72, 84));
        rnd_step(e, d, 2, rnd_in(s, 32, 44), rnd_in(s, 45, 62));
        rnd_env_close(e, d, 3, 2, rnd_in(s, 55, 70));
        break;
    }
}

static void rnd_dcw(cz_env_t *e, int style, uint32_t *s)
{
    const int d = CZ_DCW;
    rnd_env_clear(e);
    switch (style) {
    case RS_PLUCK:
    case RS_PIANO:                                      /* helder begin, dan dicht */
        rnd_step(e, d, 0, 99, rnd_in(s, 60, 95));
        rnd_step(e, d, 1, rnd_in(s, 45, 70), rnd_in(s, 15, 40));
        rnd_env_close(e, d, 2, 1, rnd_in(s, 45, 70));
        break;
    case RS_ORGAN:
        rnd_step(e, d, 0, 99, rnd_in(s, 35, 80));
        rnd_env_close(e, d, 1, 0, rnd_in(s, 55, 80));
        break;
    case RS_PAD:                                        /* langzaam open */
        rnd_step(e, d, 0, rnd_in(s, 30, 48), rnd_in(s, 55, 90));
        rnd_step(e, d, 1, rnd_in(s, 25, 42), rnd_in(s, 25, 60));
        rnd_env_close(e, d, 2, 1, rnd_in(s, 35, 52));
        break;
    default:                                            /* brass: open, dip, weer iets open */
        rnd_step(e, d, 0, rnd_in(s, 62, 80), rnd_in(s, 70, 95));
        rnd_step(e, d, 1, rnd_in(s, 50, 70), rnd_in(s, 30, 50));
        rnd_step(e, d, 2, rnd_in(s, 40, 60), rnd_in(s, 45, 65));
        rnd_env_close(e, d, 3, 2, rnd_in(s, 50, 70));
        break;
    }
}

/* toonhoogte: meestal vlak, soms een korte "blip" bij de aanslag die op 0 uitkomt */
static void rnd_dco(cz_env_t *e, uint32_t *s)
{
    const int d = CZ_DCO;
    rnd_env_clear(e);
    if (rnd_pct(s, 75)) {
        rnd_step(e, d, 0, 99, 0);
        rnd_env_close(e, d, 1, 0, 60);
    } else {
        rnd_step(e, d, 0, 99, rnd_in(s, 3, 12));
        rnd_step(e, d, 1, rnd_in(s, 60, 85), 0);
        rnd_env_close(e, d, 2, 1, 60);
    }
}

/* één envelope (which: CZ_DCA / CZ_DCW / CZ_DCO) van één line */
static void rnd_one_env(cz_patch_t *p, int line, int which, uint32_t *s)
{
    cz_env_t *e = &p->line[line].env[which];
    const int style = rnd_in(s, 0, RS_COUNT - 1);
    if (which == CZ_DCA) rnd_dca(e, style, s);
    else if (which == CZ_DCW) rnd_dcw(e, style, s);
    else rnd_dco(e, s);
}

/* alle zes envelopes, beide lines in dezelfde stijl */
static void rnd_all_envs(cz_patch_t *p, uint32_t *s)
{
    const int style = rnd_in(s, 0, RS_COUNT - 1);
    rnd_dca(&p->line[0].env[CZ_DCA], style, s);
    rnd_dcw(&p->line[0].env[CZ_DCW], style, s);
    rnd_dco(&p->line[0].env[CZ_DCO], s);
    memcpy(p->line[1].env, p->line[0].env, sizeof p->line[1].env);
    if (rnd_pct(s, 55)) rnd_dcw(&p->line[1].env[CZ_DCW], style, s);    /* eigen klankverloop voor line 2 */
    if (rnd_pct(s, 30)) rnd_dca(&p->line[1].env[CZ_DCA], style, s);
}

/* ------------------------------------------------------------ oscillators */
static int rnd_line_used(int sel, int line) { return sel == CZ_LINE_1_2 || line == (sel == CZ_LINE_2); }

/* bereikt de DCA vlot een duidelijk niveau? */
static int rnd_quick(const cz_line_t *l)
{
    const cz_env_t *e = &l->env[CZ_DCA];
    int i;
    for (i = 0; i < (e->end & 7); i++) {
        if (cz_rate_value(CZ_DCA, e->step[i].rate) < 55) return 0;
        if (cz_level_value(CZ_DCA, e->step[i].level) >= 70) return 1;
    }
    return 0;
}

/* line-keuze, golfvormen, detune en ring/noise */
static void rnd_osc(cz_patch_t *p, uint32_t *s)
{
    const int r = rnd_in(s, 0, 99);
    const int sel = r < 25 ? CZ_LINE_1 : r < 35 ? CZ_LINE_2 : r < 72 ? CZ_LINE_1_1 : CZ_LINE_1_2;
    const int before = p->pflag & 3;
    int i, semi = 0, fine = 0, neg = 0, mod = 0;
    p->pflag = (uint8_t)((p->pflag & ~3) | sel);
    for (i = 0; i < 2; i++) {
        const int a = rnd_in(s, 1, 8);
        const int b = rnd_pct(s, 50) ? 0 : rnd_in(s, 1, a >= 6 ? 5 : 8);    /* niet twee resonantiegolven */
        cz_wave_set(&p->line[i], a, b);
    }
    if (sel >= CZ_LINE_1_1) {
        const int d = rnd_in(s, 0, 99), m = rnd_in(s, 0, 99);
        if (d < 65) fine = rnd_in(s, 3, 14);                              /* zweving */
        else {
            semi = d < 85 ? 12 : 7;
            neg = semi == 12 && rnd_pct(s, 50);
            fine = rnd_in(s, 0, 5);
        }
        mod = m < 12 ? 0x20 : m < 18 ? 0x18 : 0;                          /* ring / noise */
    }
    p->detune_semi = (uint8_t)semi;
    p->detune_negative = (uint8_t)neg;
    p->detune_fine = (uint8_t)(fine << 2);
    p->line[0].wave[1] = (uint8_t)((p->line[0].wave[1] & ~0x38) | mod);
    /* Een line die stil meeliep, of die alleen een zacht laagje onder de andere was, kan in zijn
     * eentje te zwak zijn: dan krijgt hij de envelopes van de andere line. */
    for (i = 0; i < 2; i++) {
        if (!rnd_line_used(sel, i) || rnd_quick(&p->line[i])) continue;
        if (!rnd_line_used(before, i) || (sel != CZ_LINE_1_2 && rnd_quick(&p->line[i ^ 1]))) {
            memcpy(p->line[i].env, p->line[i ^ 1].env, sizeof p->line[i].env);
            p->line[i].dca_kf = p->line[i ^ 1].dca_kf;
            p->line[i].dcw_kf = p->line[i ^ 1].dcw_kf;
        }
    }
}

/* ------------------------------------------------------------ hele patch */
static void rnd_full(cz_patch_t *p, uint32_t *s)
{
    int i;
    memset(p, 0, sizeof *p);
    rnd_all_envs(p, s);                 /* beide lines krijgen bruikbare envelopes */
    rnd_osc(p, s);
    for (i = 0; i < 2; i++) {
        cz_kf_set(&p->line[i].dcw_kf, CZ_DCW, rnd_in(s, 0, 3));
        cz_kf_set(&p->line[i].dca_kf, CZ_DCA, rnd_in(s, 0, 2));
    }
    if (rnd_pct(s, 12)) p->pflag |= 0x08;                                 /* octaaf omlaag */
    p->vib_wave = 0x08;
    if (rnd_pct(s, 25)) cz_vib_set(p, rnd_in(s, 30, 55), rnd_in(s, 48, 62), rnd_in(s, 4, 12));
    else cz_vib_set(p, 0, 55, 0);
}
