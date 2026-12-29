#include "cz_synth.h"
#include "cz_libc.h"

enum { REG_DCA = 0x00, REG_DCO = 0x10, REG_DCW = 0x20, REG_PITCH = 0x60,
       REG_WAVE = 0x68, REG_PHASE = 0x98, REG_PM = 0xB8 };
#define TICK_PERIOD 327648u     /* 8,1912 ms (ETM1 = 0x0D55 bij 10 MHz, om de andere) in 1/1000 sample */

/* ROM $03C1 */
static const uint8_t KF_CURVE[61] = {
    0,0,1,1,1,1,2,2,2,3,3,4,4,5,5,6,6,7,7,8,9,10,11,11,12,13,14,15,17,18,19,20,22,23,25,27,29,
    31,33,35,37,40,42,45,48,51,54,58,61,65,69,74,78,83,89,94,100,106,113,120,127 };

/* ROM $044F, index = noot - 0x24. Voor noot 0x71 leest de ROM een byte voorbij de tabel; hier 0 aangenomen. */
static const uint8_t DCO_LIMIT[78] = {
    102,102,101,101,100,100,99,99,98,98,97,97,96,96,
    95,95,94,94,93,93,92,92,91,91,90,90,89,89,
    88,88,87,87,86,86,85,85,84,84,83,83,82,82,
    81,81,80,80,79,79,78,78,77,77,76,76,75,75,
    74,74,73,73,72,72,71,71,70,70,69,69,68,68,
    56,48,40,32,24,16,8,
    0 };
static uint8_t dco_limit(int note) { return DCO_LIMIT[(note > 0x71 ? 0x71 : note) - 0x24]; }

static const uint8_t SLOT[8] = {0, 5, 2, 7, 4, 1, 6, 3};
#define PARTNER(n) ((n) ^ 5)

static uint32_t exp_word(uint32_t x)
{
    uint32_t c = x & 15, b = x & 0x70;
    if (!b) return c;
    for (c |= 16; b != 16; b -= 16) c = c << 1 | 1;
    return c & 0xffff;
}

/* ---------------------------------------------------------------- toonhoogte */
static void write_pitch(cz_synth_t *s, int n)
{
    cz_voice_t *v = &s->voice[n];
    int32_t p = v->current + s->bend;
    if (s->vib_on && s->patch.vib_depth[0]) p += s->lfo_neg ? -(int32_t)s->lfo_out : (int32_t)s->lfo_out;
    if (p < 0) p = 0;
    if (p > 0xffff) p = 0xffff;
    if ((p >> 8) >= 0x71) p = 0x7100;
    p <<= 1;
    if (v->written != (uint16_t)p) {
        v->written = (uint16_t)p;
        upd933_write(&s->chip, (uint8_t)(REG_PITCH + n), (uint16_t)p);
    }
}

/* begint een glijbaan van v->current naar v->target, in vaste tijd ongeacht de afstand */
static void glide_start(cz_synth_t *s, cz_voice_t *v)
{
    static const uint16_t FAST[5] = {0x800, 0x400, 0x380, 0x300, 0x280};
    int32_t d = v->target - v->current;
    uint32_t dist, bc;
    v->gliding = 0;
    v->glide_down = d < 0;
    dist = (uint32_t)(d < 0 ? -d : d);
    dist = (dist + 255) >> 8;
    if (dist > 127) dist = 127;
    bc = s->porta_time < 5 ? FAST[s->porta_time] : exp_word(100u - s->porta_time);
    if (!s->porta_on || !v->played || !dist || ((dist * bc * 32) >> 16) >= dist) {
        v->current = v->target;
        return;
    }
    v->from = v->current;
    v->glide_acc = 0;
    v->glide_inc = dist * bc * 32;          /* bits 16..23 = halve tonen */
    v->glide_dist = dist;
    v->gliding = 1;
}

static void set_pitch(cz_synth_t *s, int n)
{
    cz_voice_t *v = &s->voice[n];
    const cz_patch_t *pt = &s->patch;
    const cz_line_t *l = &pt->line[v->line];
    int32_t offset = 0, p;
    int k;
    if (v->paired && !(n & 1)) {
        offset = ((pt->detune_semi & 0x7f) << 8) | pt->detune_fine;
        if (pt->detune_negative & 1) offset = -offset;
    }
    if (pt->pflag & 0x04) offset += 12 << 8;
    else if (pt->pflag & 0x08) offset -= 12 << 8;
    p = ((int32_t)(v->note - 7) * 256) + offset;       /* uPD933-noot = MIDI - 7 */
    if (p < 0) p = 0;
    if (p > 0xffff) p = 0xffff;
    v->target = p;
    v->target_note = (uint8_t)(p >> 8);
    k = v->target_note - 0x1d;
    k = k < 0 ? 0 : k > 60 ? 60 : k;
    v->dcw_kf = (uint8_t)((KF_CURVE[k] * l->dcw_kf.scale) >> 8);
    v->dca_kf = (uint8_t)((KF_CURVE[k] * l->dca_kf.scale) >> 8);
}

/* ---------------------------------------------------------------- envelopes (ROM $71DC/$7253/$72D4) */
static void write_env(cz_synth_t *s, int n, int which)
{
    cz_voice_t *v = &s->voice[n];
    const cz_line_t *l = &s->patch.line[v->line];
    const cz_env_t *e = &l->env[which];
    const uint8_t bit = (uint8_t)(1 << which);
    const int end = e->end & 7, i = v->step[which] < end ? v->step[which] : end;
    uint8_t rate = e->step[i].rate, lvl = e->step[i].level & 0x7f;
    const int sus = e->step[i].level & 0x80;
    const int reso = (l->wave[0] & 0xE0) == 0xC0 || (l->wave[0] & 0x1E) == 0x1A;
    v->sustain_pending &= (uint8_t)~bit;
    if (which == CZ_DCA) {
        unsigned r = (rate & 0x7f) + v->dca_kf;
        rate = (uint8_t)((r > 0x7f ? 0x7f : r) | (rate & 0x80));
    } else if (which == CZ_DCW) {
        lvl = lvl > v->dcw_kf ? lvl - v->dcw_kf : 0;
        if (lvl < 7 && reso) lvl = 7;
    } else if (v->target_note > 0x23) {
        const uint8_t lim = dco_limit(v->target_note);
        if (lvl > lim) lvl = lim;
    }
    if (sus) {
        if (v->sustained & bit) lvl |= 0x80;
        else v->sustain_pending |= bit;
    }
    if (i == end) {
        if (which == CZ_DCA) {
            uint8_t r = rate & 0x7f;
            rate = (uint8_t)((r > 0x66 ? 0x66 : r) | 0x80); lvl = 0;
        } else {
            rate |= 0x80;
            lvl = (which == CZ_DCW && reso) ? 0x87 : 0x80;
        }
    }
    upd933_write(&s->chip, (uint8_t)((which == CZ_DCA ? REG_DCA : which == CZ_DCW ? REG_DCW : REG_DCO) + n),
                 (uint16_t)((rate << 8) | lvl));
}

/* ---------------------------------------------------------------- patch */
void cz_apply_waves(cz_synth_t *s)
{
    const int sel = s->patch.pflag & 3, paired = sel >= CZ_LINE_1_1;
    int n;
    for (n = 0; n < 8; n++) {
        const int line = paired ? (!(n & 1) && sel == CZ_LINE_1_2) : (sel == CZ_LINE_2);
        const uint8_t *w = s->patch.line[line].wave;
        s->wave_reg[n] = (uint16_t)((s->wave_reg[n] & 0x3C) | (w[0] << 8) | (w[1] & 0xC0));
        upd933_write(&s->chip, (uint8_t)(REG_WAVE + n), s->wave_reg[n]);
    }
    for (n = 0; n < 8; n += 2) {            /* ring/noise: DCO1-bits, op de even stem */
        const int m = (n + 2) & 7;
        const uint16_t mod = paired ? (s->patch.line[0].wave[1] & 0x3C) : 0;
        s->wave_reg[m] = (uint16_t)((s->wave_reg[m] & ~0x3C) | mod);
        upd933_write(&s->chip, (uint8_t)(REG_WAVE + m), s->wave_reg[m]);
        if (!(mod & 0x10)) upd933_write(&s->chip, (uint8_t)(REG_PM + (n >> 1)), 0);
    }
}

void cz_set_patch(cz_synth_t *s, const uint8_t bytes[128])
{
    int n;
    memcpy(&s->patch, bytes, sizeof s->patch);
    for (n = 0; n < 8; n++) {
        cz_voice_t *v = &s->voice[n];
        v->retrigger = v->held = v->pedal = 0;
        if (v->active) {
            v->step[CZ_DCA] = s->patch.line[v->line].env[CZ_DCA].end;
            v->sustain_pending = v->sustained = 0;
            upd933_write(&s->chip, (uint8_t)(REG_DCA + n), 0xE500);
        }
    }
    s->stack_n = 0;
    cz_apply_waves(s);
}

void cz_init(cz_synth_t *s)
{
    memset(s, 0, sizeof *s);
    upd933_init(&s->chip);
    s->bend_range = 2;
    s->vib_on = 1;
    s->porta_time = 30;
}

/* ---------------------------------------------------------------- noten */
static void start_group(cz_synth_t *s, int n)
{
    const int g[2] = {n, PARTNER(n)}, count = s->voice[n].paired ? 2 : 1;
    int k, w;
    for (k = 0; k < count; k++) {
        cz_voice_t *v = &s->voice[g[k]];
        v->step[0] = v->step[1] = v->step[2] = 0;
        set_pitch(s, g[k]);
        glide_start(s, v);
        v->played = 1;
        v->written = 0xffff;
        write_pitch(s, g[k]);
    }
    for (k = 0; k < count; k++) upd933_write(&s->chip, (uint8_t)(REG_PHASE + g[k]), 0);
    for (w = 0; w < 3; w++)
        for (k = 0; k < count; k++) {
            cz_voice_t *v = &s->voice[g[k]];
            if (!w) { v->active = 1; v->sustained = v->sustain_pending = 0; }
            write_env(s, g[k], w);
        }
}

static void trigger(cz_synth_t *s, int best, uint8_t note)
{
    const int sel = s->patch.pflag & 3, paired = sel >= CZ_LINE_1_1;
    const int g[2] = {best, PARTNER(best)}, count = paired ? 2 : 1;
    int k, wait = 0;
    ++s->clock;
    for (k = 0; k < count; k++) {
        cz_voice_t *v = &s->voice[g[k]];
        v->paired = (uint8_t)paired;
        v->line = (uint8_t)(paired ? (!(g[k] & 1) && sel == CZ_LINE_1_2) : (sel == CZ_LINE_2));
        v->held = 1;
        v->pedal = 0;
        v->age = s->clock;
        v->pending_note = note;
        if (!v->active) v->note = note;
        else {                              /* eerst snel dempen, dan pas starten */
            v->retrigger = 1;
            v->step[CZ_DCA] = s->patch.line[v->line].env[CZ_DCA].end;
            upd933_write(&s->chip, (uint8_t)(REG_DCA + g[k]), 0xEB00);
            wait = 1;
        }
    }
    if (!wait) start_group(s, best);
}

static void release(cz_synth_t *s, int n)
{
    cz_voice_t *v = &s->voice[n];
    int w;
    v->held = v->retrigger = v->pedal = 0;
    if (!v->active) return;
    for (w = 0; w < 3; w++) {
        const uint8_t bit = (uint8_t)(1 << w);
        if (v->sustained & bit) { v->sustained &= (uint8_t)~bit; v->step[w]++; }
        else v->step[w] = s->patch.line[v->line].env[w].end;
        write_env(s, n, w);
    }
}

/* solo + portamento: dezelfde stem glijdt naar de nieuwe noot, zonder nieuwe envelope */
static void retarget(cz_synth_t *s, uint8_t note)
{
    int k;
    for (k = 0; k < (s->voice[0].paired ? 2 : 1); k++) {
        const int n = k ? PARTNER(0) : 0;
        cz_voice_t *v = &s->voice[n];
        v->note = v->pending_note = note;
        set_pitch(s, n);
        glide_start(s, v);
        write_pitch(s, n);
    }
}

static void stack_remove(cz_synth_t *s, uint8_t note)
{
    int i, j = 0;
    for (i = 0; i < s->stack_n; i++)
        if (s->stack[i] != note) s->stack[j++] = s->stack[i];
    s->stack_n = (uint8_t)j;
}

void cz_note_on(cz_synth_t *s, uint8_t note)
{
    const int paired = (s->patch.pflag & 3) >= CZ_LINE_1_1;
    int i, best = 0, idle = 1;
    uint32_t best_score = 0xffffffffu;
    for (i = 0; i < 8; i++) idle &= !s->voice[i].held;
    if (idle) {                             /* eerste noot: LFO-delay opnieuw */
        s->lfo_delay = (uint16_t)(s->patch.vib_delay[1] | s->patch.vib_delay[2] << 8);
        s->lfo_phase = s->lfo_out = 0;
    }
    if (s->solo) {
        stack_remove(s, note);
        if (s->stack_n == 8) stack_remove(s, s->stack[0]);
        s->stack[s->stack_n++] = note;
        if (s->porta_on && s->voice[0].held && !s->voice[0].retrigger && s->voice[0].active) retarget(s, note);
        else trigger(s, 0, note);
        return;
    }
    for (i = 0; i < (paired ? 4 : 8); i++) {
        const int n = paired ? SLOT[i * 2] : SLOT[i];
        const cz_voice_t *v = &s->voice[n];
        const uint32_t cls = !v->active ? 0 : !v->held ? 1 : 2;
        const uint32_t score = (cls << 28) | (v->age & 0x0fffffff);
        if (score < best_score) { best_score = score; best = n; }
    }
    trigger(s, best, note);
}

void cz_note_off(cz_synth_t *s, uint8_t note)
{
    int n;
    if (s->solo) {
        const int top = s->stack_n && s->stack[s->stack_n - 1] == note;
        stack_remove(s, note);
        if (top && s->stack_n) {
            if (s->porta_on && s->voice[0].active && !s->voice[0].retrigger) retarget(s, s->stack[s->stack_n - 1]);
            else trigger(s, 0, s->stack[s->stack_n - 1]);
            return;
        }
        if (s->stack_n) return;
    }
    for (n = 0; n < 8; n++) {
        cz_voice_t *v = &s->voice[n];
        if (!v->held || (!s->solo && (v->retrigger ? v->pending_note : v->note) != note)) continue;
        if (s->pedal) v->pedal = 1;
        else release(s, n);
    }
}

void cz_pedal(cz_synth_t *s, int down)
{
    int n;
    s->pedal = (uint8_t)(down != 0);
    if (!down)
        for (n = 0; n < 8; n++)
            if (s->voice[n].pedal) release(s, n);
}

void cz_all_off(cz_synth_t *s)
{
    int n;
    s->pedal = 0;
    s->stack_n = 0;
    for (n = 0; n < 8; n++)
        if (s->voice[n].held || s->voice[n].active) release(s, n);
}

/* ---------------------------------------------------------------- pitch bend */
static void bend_update(cz_synth_t *s)
{
    int32_t o;
    if (s->bend_mag >= 100) o = s->bend_range << 8;
    else o = s->bend_range ? (s->bend_mag * (s->bend_range * 41 - 1)) >> 4 : 0;   /* ROM $03A9 */
    s->bend = s->bend_neg ? -o : o;
}

void cz_pitch_bend(cz_synth_t *s, uint32_t value14)
{
    const uint32_t a = (value14 >> 6) & 0xff;            /* 8 bits, zoals de CZ-101 */
    s->bend_neg = a < 0x80;
    s->bend_mag = (uint8_t)((a < 0x80 ? 0x7f - a : a - 0x80) * 100 / 127);
    bend_update(s);
}

void cz_set_bend_range(cz_synth_t *s, int semitones)
{
    s->bend_range = (uint8_t)(semitones < 0 ? 0 : semitones > 12 ? 12 : semitones);
    bend_update(s);
}

/* ---------------------------------------------------------------- tick: LFO en glide */
static void lfo_step(cz_synth_t *s)
{
    const uint16_t rate = (uint16_t)(s->patch.vib_rate[1] | s->patch.vib_rate[2] << 8);
    const uint16_t depth = (uint16_t)(s->patch.vib_depth[1] | s->patch.vib_depth[2] << 8);
    uint16_t x, ph;
    uint32_t c;
    int neg;
    if (s->lfo_delay) { s->lfo_delay--; s->lfo_out = 0; return; }
    ph = s->lfo_phase;
    if (!(ph & 0x8000)) { ph = (uint16_t)(ph + rate); if (ph & 0x8000) ph = 0x8000; }
    else { ph = (uint16_t)(ph + rate); if (!(ph & 0x8000)) ph = 0; }
    s->lfo_phase = ph;
    neg = ph >> 15;
    x = (uint16_t)(ph << 1);
    c = x >> 8;
    if (s->patch.vib_wave & 0x02) { c = neg ? 0xff : 0; neg = 0; }          /* square */
    else if (s->patch.vib_wave & 0x04) { if (neg) c ^= 0xff; }              /* saw up */
    else if (s->patch.vib_wave & 0x20) { if (!neg) c ^= 0xff; }             /* saw down */
    else { if (x & 0x8000) x = (uint16_t)(0xffff - x); c = (uint16_t)(x << 1) >> 8; }   /* triangle */
    s->lfo_out = (uint16_t)(((c * depth) >> 8) << 2);
    s->lfo_neg = (uint8_t)neg;
}

static void tick(cz_synth_t *s)
{
    int n, stepped = 0;
    if (!s->lfo_used) {                     /* geen stem klinkt: LFO terug naar het begin */
        s->lfo_delay = (uint16_t)(s->patch.vib_delay[1] | s->patch.vib_delay[2] << 8);
        s->lfo_phase = s->lfo_out = 0;
    }
    for (n = 0; n < 8; n++) {
        cz_voice_t *v = &s->voice[n];
        if (!v->active) continue;
        if (!stepped) { lfo_step(s); stepped = 1; }
        if (v->gliding) {
            v->glide_acc += v->glide_inc;
            if ((v->glide_acc >> 16) >= v->glide_dist) { v->gliding = 0; v->current = v->target; }
            else {
                const int32_t o = (int32_t)(v->glide_acc >> 8);
                v->current = v->glide_down ? v->from - o : v->from + o;
                if (v->glide_down ? v->current < v->target : v->current > v->target) v->current = v->target;
            }
        }
        write_pitch(s, n);
    }
    s->lfo_used = (uint8_t)stepped;
}

/* ---------------------------------------------------------------- envelope-interrupts (ROM $6DC3) */
static void dca_irq(cz_synth_t *s, int n)
{
    cz_voice_t *v = &s->voice[n];
    if (v->step[CZ_DCA] < (s->patch.line[v->line].env[CZ_DCA].end & 7)) {
        if (v->sustain_pending & 1) v->sustained |= 1;
        else v->step[CZ_DCA]++;
        write_env(s, n, CZ_DCA);
        return;
    }
    v->active = 0;
    upd933_write(&s->chip, (uint8_t)(REG_DCW + n), 0x7F80);
    upd933_write(&s->chip, (uint8_t)(REG_DCO + n), 0x7F80);
    if (v->retrigger) {
        v->retrigger = 0;
        v->note = v->pending_note;
        if (v->paired) {
            cz_voice_t *p = &s->voice[PARTNER(n)];
            if (p->active) { upd933_write(&s->chip, (uint8_t)(REG_DCA + n), 0xFF80); return; }
            p->note = p->pending_note;
            p->retrigger = 0;
            start_group(s, (n & 1) ? PARTNER(n) : n);
        } else start_group(s, n);
        return;
    }
    upd933_write(&s->chip, (uint8_t)(REG_DCA + n), 0xFF80);
}

static void service_irq(cz_synth_t *s)
{
    static const uint8_t which[3] = {CZ_DCO, CZ_DCW, CZ_DCA};
    int i, n;
    for (i = 0; i < 3; i++) {
        const int w = which[i], shift = w * 8;
        for (n = 0; n < 8; n++) {
            cz_voice_t *v = &s->voice[n];
            if (!(s->chip.irq & (1u << (shift + n)))) continue;
            s->chip.irq &= ~(1u << (shift + n));
            if (!v->active) continue;
            if (w == CZ_DCA) { dca_irq(s, n); continue; }
            if (v->sustain_pending & (1 << w)) v->sustained |= (uint8_t)(1 << w);
            else v->step[w]++;
            write_env(s, n, w);
        }
    }
}

int16_t cz_render(cz_synth_t *s)
{
    int16_t x;
    s->tick_acc += 1000;
    if (s->tick_acc >= TICK_PERIOD) { s->tick_acc -= TICK_PERIOD; tick(s); }
    x = upd933_render(&s->chip);
    if (s->chip.irq) service_irq(s);
    return x;
}
