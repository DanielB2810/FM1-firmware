/* CZ-101 op de FM-1: audio-callback, MIDI, bediening en scherm.
 * De synth (audio-interrupt) is eigenaar van cz; de hoofdlus stuurt noten via een wachtrij. */
#include "dsp/cz_libc.h"
#include "dsp/cz_synth.h"
#include "dsp/cz_params.h"
#include "dsp/fx_engine.h"
#include "dsp/resampler.h"
#include "cz_bank.h"
#include "cz_random.h"
#include "seq_engine.h"

#define RATE 44100u
#define NUSER 8
#define NPRESET (32 + NUSER)
#define SET_MAGIC 0x435A4631u

typedef struct {
    uint32_t magic;
    uint8_t preset, bend_range, porta_on, porta_time, solo, user_used;
    int8_t octave, timbre;
    fx_delay_par_t dly;
    fx_reverb_par_t rev;
    uint8_t user[NUSER][128];
    uint8_t gereserveerd;           /* was shimmer; houdt de grootte van opgeslagen instellingen gelijk */
} settings_t;
_Static_assert(__builtin_offsetof(settings_t, user) == 22, "indeling van opgeslagen slots");
_Static_assert(sizeof(settings_t) <= PLAT_STORE_MAX, "instellingen passen in een object");

static settings_t set;
static cz_synth_t cz;
static cz_resamp_t rs;
static fx_delay_t dly;
static fx_reverb_t rev;
static int16_t dly_l[FX_DELAY_LEN] PLAT_POOL, dly_r[FX_DELAY_LEN] PLAT_POOL;
static int16_t rev_mem[FX_REVERB_LEN] PLAT_POOL;
static seq_t sq;

/* ------------------------------------------------------------ hoofdlus -> audio */
enum { EV_ON = 1, EV_OFF, EV_PATCH, EV_WAVES, EV_PANIC };
static volatile uint16_t q[64];
static volatile uint32_t q_w, q_r;
static uint8_t staged[128];
static void post(uint32_t type, uint32_t arg)
{
    if (q_w - q_r < 64u) { q[q_w & 63u] = (uint16_t)(type << 8 | arg); q_w++; }
}

/* ------------------------------------------------------------ tempo en effecten */
static uint32_t beat = RATE / 2, clock_n, clock_t0, samples;
static volatile uint8_t fx_dirty = 1;

static void midi_clock(void)
{
    if (!clock_n) clock_t0 = samples;
    if (++clock_n > 24u) {
        uint32_t len = samples - clock_t0;
        if (len > RATE / 5 && len < RATE * 3 && !sq.playing) { beat = (beat * 3 + len) / 4; fx_dirty = 1; }
        clock_n = 1;
        clock_t0 = samples;
    }
}

static volatile int32_t midi_program = -1;
static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        const uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if (st == 0xF8u) { midi_clock(); continue; }
        if (st == 0xFAu) { clock_n = 0; continue; }
        switch (st & 0xF0u) {
        case 0x90: if (d2) { cz_note_on(&cz, (uint8_t)d1); break; }
            /* fall through */
        case 0x80: cz_note_off(&cz, (uint8_t)d1); break;
        case 0xE0: cz_pitch_bend(&cz, d1 | d2 << 7); break;
        case 0xC0: midi_program = (int32_t)d1; break;
        case 0xB0:
            if (d1 == 1) cz.vib_on = d2 != 0;                       /* CC1: vibrato aan/uit, als de CZ */
            else if (d1 == 5) set.porta_time = cz.porta_time = (uint8_t)(d2 * 99u / 127u);
            else if (d1 == 65) set.porta_on = cz.porta_on = d2 >= 64;
            else if (d1 == 64) cz_pedal(&cz, d2 >= 64);
            else if (d1 == 71) { set.timbre = (int8_t)(d2 - 64); cz.chip.dcw_bias = (int16_t)(set.timbre * 8); }
            else if (d1 == 91) { set.rev.mix = (uint8_t)(d2 * 100u / 127u); set.rev.on = d2 != 0; fx_dirty = 1; }
            else if (d1 == 94) { set.dly.mix = (uint8_t)(d2 * 100u / 127u); set.dly.on = d2 != 0; fx_dirty = 1; }
            else if (d1 == 120 || d1 == 123) cz_all_off(&cz);
            break;
        }
    }
}

static int16_t pull(void *ctx) { return cz_render((cz_synth_t *)ctx); }
static int16_t pull_seq(void *ctx) { return seq_synth_sample((seq_t *)ctx); }

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    while (q_r != q_w) {
        const uint16_t e = q[q_r & 63u];
        q_r++;
        switch (e >> 8) {
        case EV_ON: cz_note_on(&cz, (uint8_t)e); break;
        case EV_OFF: cz_note_off(&cz, (uint8_t)e); break;
        case EV_PATCH: cz_set_patch(&cz, staged); break;
        case EV_WAVES: cz_apply_waves(&cz); break;
        case EV_PANIC: cz_all_off(&cz); break;
        }
    }
    midi_in();
    if (fx_dirty) {
        fx_dirty = 0;
        fx_delay_set(&dly, &set.dly, RATE, beat);
        fx_reverb_set(&rev, &set.rev);
    }
    const int busy = seq_block(&sq);            /* 0: precies het pad van v1.1.0 */
    for (i = 0; i < n; i++) {
        int32_t l, r, drum = 0, send = 0;
        if (busy) {
            seq_tick(&sq);
            l = cz_resamp_next(&rs, pull_seq, &sq);
            drum = drum909_sample(&sq.drum);
            send = (drum * sq.send) >> 8;
        } else
            l = cz_resamp_next(&rs, pull, &cz);
        r = l;
        samples++;
        fx_delay_run(&dly, &l, &r);
        l += send; r += send;                   /* drums: niet door de delay, deels in de reverb */
        fx_reverb_run(&rev, &l, &r);
        l += drum - send; r += drum - send;     /* droog blijft 100 % */
        l = (l * (int32_t)master_q12) >> 12;
        r = (r * (int32_t)master_q12) >> 12;
        if (rev.mix || dly.mix || busy) { l = fx_soft(l); r = fx_soft(r); }    /* droog + galm: niet hard clippen */
        lr[2 * i] = clamp(l, -32768, 32767) * 256;
        lr[2 * i + 1] = clamp(r, -32768, 32767) * 256;
    }
}

void app_overload(void) { seq_overload(&sq); }

static void apply_settings(void);
static void seq_load(void);
static const uint8_t *seq_patch(int n);
void app_panic(void)                    /* direct stil, de geladen patch blijft */
{
    uint8_t keep[128];
    memcpy(keep, &cz.patch, 128);
    cz_init(&cz);
    cz_set_patch(&cz, keep);
    seq_reset(&sq);
    apply_settings();
}

/* ------------------------------------------------------------ presets en opslag */
static struct {
    char msg[2][24];
    uint32_t msg_until, keys, btn, live;    /* live: toetsen die een live noot spelen */
    uint8_t note[NKEYS], page, line, env, step, slot, edited, redraw;
    uint8_t rolled;                 /* patch komt uit de volledige randomizer */
    uint8_t has_undo, undo_edited, undo_rolled;
    uint8_t undo[128];              /* patch van vóór de laatste reeks worpen */
} ui;

/* elke preset start droog: delay en reverb zet je zelf aan */
static void fx_dry(void)
{
    set.dly.on = set.dly.mix = 0;
    set.rev.on = set.rev.mix = 0;
    fx_dirty = 1;
}

static void send_patch(const uint8_t *p)
{
    memcpy(staged, p, 128);
    fx_dry();
    post(EV_PATCH, 0);
}

static void load_preset(int n)
{
    n = (n + NPRESET) % NPRESET;
    set.preset = (uint8_t)n;
    if (n < 32) send_patch(CZ_BANK[n]);
    else if (set.user_used & (1u << (n - 32))) send_patch(set.user[n - 32]);
    else send_patch(CZ_BANK[0]);
    ui.edited = ui.rolled = ui.has_undo = 0;
    ui.redraw = 1;
}

static void apply_settings(void)
{
    cz.porta_on = set.porta_on;
    cz.porta_time = set.porta_time;
    cz.solo = set.solo;
    cz_set_bend_range(&cz, set.bend_range);
    cz.chip.dcw_bias = (int16_t)(set.timbre * 8);
    fx_dirty = 1;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC
        || set.preset >= NPRESET || set.bend_range > 12 || set.porta_time > 99 || set.dly.sync > 4) {
        memset(&set, 0, sizeof set);
        set.magic = SET_MAGIC;
        set.bend_range = 2;
        set.porta_time = 30;
        set.dly = (fx_delay_par_t){0, 0, 35, 35, 30, 0};      /* mix 0: presets starten droog */
        set.rev = (fx_reverb_par_t){0, 70, 30, 0};
    }
    fx_dry();                   /* ook na een opgeslagen "aan": droog opstarten */
}

void app_init(void)
{
    settings_load();
    seq_load();
    seq_init(&sq, &cz, seq_patch);
    cz_init(&cz);
    cz_resamp_init(&rs, RATE);
    fx_delay_init(&dly, dly_l, dly_r);
    fx_reverb_init(&rev, rev_mem);
    apply_settings();
    cz_set_patch(&cz, set.preset < 32 ? CZ_BANK[set.preset] :
                 (set.user_used & (1u << (set.preset - 32))) ? set.user[set.preset - 32] : CZ_BANK[0]);
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    uint8_t patch[128];
    if (!cz_syx_parse(p, n, patch)) return 0;
    send_patch(patch);
    ui.edited = 1;
    ui.rolled = ui.has_undo = 0;
    app_say("SYSEX", "GELADEN");
    return 1;
}

/* ------------------------------------------------------------ tekst */
static void cat(char *d, const char *s) { while (*d) d++; while ((*d++ = *s++)) { } }
static const char *num(int v)
{
    static char b[4][12];
    static int at;
    char t[12], *o = b[at = (at + 1) & 3], *p = o;
    int n = 0;
    unsigned u = (unsigned)(v < 0 ? -v : v);
    do t[n++] = (char)('0' + u % 10u); while ((u /= 10u));
    if (v < 0) *p++ = '-';
    while (n) *p++ = t[--n];
    *p = 0;
    return o;
}

void app_say(const char *a, const char *b)
{
    int i;
    for (i = 0; i < 23 && a[i]; i++) ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23 && b[i]; i++) ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1200u;
    ui.redraw = 1;
}

/* ------------------------------------------------------------ vibrato */
#define VIB_DEFAULT_RATE 55     /* gebruikelijke waarde in de fabriekspresets */
static void vib_edit(int delay, int rate, int depth)
{
    /* rate 0 duurt 17 s per golf: onhoorbaar. Alleen invullen op het moment dat diepte wordt aangezet. */
    if (depth > 0 && !cz.patch.vib_depth[0] && !rate) rate = VIB_DEFAULT_RATE;
    cz_vib_set(&cz.patch, delay, rate, depth);
    cz.vib_on = 1;              /* een modwheel op 0 (CC1) mag de knoppen niet blokkeren */
}

/* ------------------------------------------------------------ pagina's: vier parameters elk */
/* volgorde bij bladeren met SELECT: spelen, oscillator, vorm, modulatie, effecten, gereedschap */
enum { P_PLAY, P_EDIT, P_TUNE, P_ENV, P_KEYF, P_LFO, P_DELAY, P_REVERB, P_RANDOM, P_GLOBAL, P_SAVE, NPAGE };
static const char *const PAGE[NPAGE] = {"PLAY", "LINE / WAVE", "DETUNE", "ENVELOPE", "KEY FOLLOW", "VIBRATO",
                                        "STEREO DELAY", "STEREO REVERB", "RANDOMIZE", "GLOBAL", "SAVE"};
static const char *const GROUP[NPAGE] = {"PERFORM", "OSC", "OSC", "SHAPE", "SHAPE", "MOD",
                                         "FX", "FX", "TOOLS", "SYSTEM", "SYSTEM"};
/* onderste regel: welke knop doet wat op deze pagina */
static const char *const HINT[NPAGE] = {
    "SELECT: PAGE   ARP: RANDOM", "ALGO: LINE   EDIT: LINE   SEQ: RANDOM", "SELECT: PAGE   SEQ: RANDOM",
    "SELECT: STEP  ALGO/ENV: TYPE  SEQ: RND", "SELECT: PAGE   SEL: DETUNE", "SELECT: PAGE",
    "PLAY: ON/OFF  SEQ: SYNC  FX: REVERB", "PLAY: ON/OFF   FX: DELAY", "TURN A KNOB TO ROLL",
    "SELECT: PAGE   REC: NOTES OFF", "PRESS SAVE AGAIN TO STORE"};
typedef struct { const char *name; int value, lo, hi; const char *text; } param_t;
static const char *const LINES[4] = {"1", "2", "1+1'", "1+2'"};
static const char *const WAVES[9] = {"-", "1:SAW", "2:SQUARE", "3:PULSE", "4:DBL SINE", "5:SAW-PLS", "6:RESO I", "7:RESO II", "8:RESO III"};
static const char *const MODS[3] = {"OFF", "RING", "NOISE"};
static const char *const LFOW[4] = {"TRI", "SAW UP", "SAW DN", "SQUARE"};
static const uint8_t LFOB[4] = {0x08, 0x04, 0x20, 0x02};
static const char *const ENVN[3] = {"DCA", "DCW", "DCO"};
static const char *const SYNC[5] = {"FREE", "1/4", "1/8.", "1/8", "1/16"};
static const char *const ONOFF[2] = {"OFF", "ON"};

static int detune_semi(void)
{
    const int s = cz.patch.detune_semi & 0x7f;
    return (cz.patch.detune_negative & 1) ? -s : s;
}

static param_t param(int k)
{
    param_t p = {"", 0, 0, 0, 0};
    cz_patch_t *pt = &cz.patch;
    cz_line_t *l = &pt->line[ui.line];
    cz_env_t *e = &l->env[ui.env];
    switch (ui.page) {
    case P_PLAY:
        if (k == 0) p = (param_t){"TIMBRE", set.timbre, -64, 63, 0};
        else if (k == 1) p = (param_t){"VIB DEPTH", pt->vib_depth[0], 0, 99, 0};
        else if (k == 2) p = (param_t){"DELAY MIX", set.dly.mix, 0, 100, 0};
        else p = (param_t){"REVERB MIX", set.rev.mix, 0, 100, 0};
        break;
    case P_EDIT:
        if (k == 0) p = (param_t){"LINE", pt->pflag & 3, 0, 3, LINES[pt->pflag & 3]};
        else if (k == 3) {
            const int m = (pt->line[0].wave[1] & 0x20) ? 1 : (pt->line[0].wave[1] & 0x10) ? 2 : 0;
            p = (param_t){"RING/NOISE", m, 0, 2, MODS[m]};
        } else {
            const int w = cz_wave_get(l, k == 2);
            p = (param_t){k == 1 ? "WAVE A" : "WAVE B", w, k == 1 ? 1 : 0, 8, WAVES[w]};
        }
        break;
    case P_TUNE:
        if (k == 0) {
            const int o = (pt->pflag & 4) ? 1 : (pt->pflag & 8) ? -1 : 0;
            p = (param_t){"OCTAVE", o, -1, 1, 0};
        } else if (k == 1) p = (param_t){"DETUNE SEMI", detune_semi(), -47, 47, 0};
        else if (k == 2) p = (param_t){"DETUNE FINE", pt->detune_fine >> 2, 0, 63, 0};
        else p = (param_t){"LINE", pt->pflag & 3, 0, 3, LINES[pt->pflag & 3]};   /* detune hoor je bij 1+1' en 1+2' */
        break;
    case P_KEYF: {
        static const char *const N[4] = {"L1 DCW KF", "L1 DCA KF", "L2 DCW KF", "L2 DCA KF"};
        const cz_line_t *kl = &pt->line[k >> 1];
        p = (param_t){N[k], (k & 1) ? kl->dca_kf.value : kl->dcw_kf.value, 0, 9, 0};
        break;
    }
    case P_ENV: {
        const cz_step_t *s = &e->step[ui.step];
        if (k == 0) p = (param_t){"RATE", cz_rate_value(ui.env, s->rate), 0, 99, 0};
        else if (k == 1) p = (param_t){"LEVEL", cz_level_value(ui.env, s->level), 0, 99, 0};
        else if (k == 2) {
            int i, sus = 0;
            for (i = 0; i < 8; i++) if (e->step[i].level & 0x80) sus = i + 1;
            p = (param_t){"SUSTAIN", sus, 0, 8, sus ? 0 : "-"};
        } else p = (param_t){"END", (e->end & 7) + 1, 1, 8, 0};
        break;
    }
    case P_LFO: {
        const int w = (pt->vib_wave & 0x02) ? 3 : (pt->vib_wave & 0x04) ? 1 : (pt->vib_wave & 0x20) ? 2 : 0;
        if (k == 0) p = (param_t){"WAVE", w, 0, 3, LFOW[w]};
        else if (k == 1) p = (param_t){"DELAY", pt->vib_delay[0], 0, 99, 0};
        else if (k == 2) p = (param_t){"RATE", pt->vib_rate[0], 0, 99, 0};
        else p = (param_t){"DEPTH", pt->vib_depth[0], 0, 99, 0};
        break;
    }
    case P_DELAY:
        if (k == 0) p = set.dly.sync ? (param_t){"DIVISION", set.dly.sync, 1, 4, SYNC[set.dly.sync]}
                                     : (param_t){"TIME x10ms", set.dly.time10, 2, 74, 0};
        else if (k == 1) p = (param_t){"FEEDBACK", set.dly.feedback, 0, 100, 0};
        else if (k == 2) p = (param_t){"DAMPING", set.dly.damp, 0, 100, 0};
        else p = (param_t){"MIX", set.dly.mix, 0, 100, 0};
        break;
    case P_REVERB:
        if (k == 0) p = (param_t){"SIZE", set.rev.size, 0, 100, 0};
        else if (k == 1) p = (param_t){"DAMPING", set.rev.damp, 0, 100, 0};
        else if (k == 2) p = (param_t){"MIX", set.rev.mix, 0, 100, 0};
        break;
    case P_GLOBAL:
        if (k == 0) p = (param_t){"BEND RANGE", set.bend_range, 0, 12, 0};
        else if (k == 1) p = (param_t){"PORTA TIME", set.porta_time, 0, 99, 0};
        else if (k == 2) p = (param_t){"PORTAMENTO", set.porta_on, 0, 1, ONOFF[set.porta_on]};
        else p = (param_t){"SOLO", set.solo, 0, 1, ONOFF[set.solo]};
        break;
    case P_RANDOM: {
        static const char *const N[4] = {"OSC / WAVE", "ENVELOPES", "FULL PATCH", "UNDO"};
        p = (param_t){N[k], 0, 0, 0, k < 3 ? "ROLL" : ui.has_undo ? "READY" : "-"};
        break;
    }
    case P_SAVE:
        if (k == 0) p = (param_t){"USER SLOT", ui.slot + 1, 1, NUSER, 0};
        break;
    }
    return p;
}

static void line_select(int v)                  /* verandert de stemverdeling: patch opnieuw laden */
{
    memcpy(staged, &cz.patch, 128);
    staged[0] = (uint8_t)((staged[0] & ~3) | v);
    post(EV_PATCH, 0);
}

/* ------------------------------------------------------------ randomizer */
enum { R_OSC, R_ENVS, R_FULL, R_ENV };          /* R_ENV: alleen de getoonde envelope */
static uint32_t rnd_state;

/* Nooit via send_patch(): die zet delay en reverb uit. Effecten en instellingen blijven hier ongemoeid. */
static void randomize(int what)
{
    cz_patch_t next;
    memcpy(&next, &cz.patch, 128);
    if (!ui.has_undo) {
        memcpy(ui.undo, &next, 128);
        ui.undo_edited = ui.edited;
        ui.undo_rolled = ui.rolled;
        ui.has_undo = 1;
    }
    rnd_state ^= plat_ms() * 2654435761u;
    if (what == R_OSC) {
        rnd_osc(&next, &rnd_state);
        app_say("RANDOM", "OSC/WAVE");
    } else if (what == R_ENVS) {
        rnd_all_envs(&next, &rnd_state);
        app_say("RANDOM", "ENVELOPES");
    } else if (what == R_FULL) {
        rnd_full(&next, &rnd_state);
        cz.vib_on = 1;
        ui.rolled = 1;
        app_say("RANDOM", "PATCH");
    } else {
        char name[8] = {0};
        cat(name, ENVN[ui.env]); cat(name, " "); cat(name, num(ui.line + 1));
        rnd_one_env(&next, ui.line, ui.env, &rnd_state);
        app_say("RANDOM", name);
    }
    memcpy(staged, &next, 128);
    post(EV_PATCH, 0);
    ui.step = 0;
    ui.edited = 1;
    ui.redraw = 1;
}

static void undo_random(void)
{
    if (!ui.has_undo) return;
    memcpy(staged, ui.undo, 128);
    post(EV_PATCH, 0);
    ui.edited = ui.undo_edited;
    ui.rolled = ui.undo_rolled;
    ui.has_undo = 0;
    app_say("UNDO", "");
}

static void change(int k, int delta)
{
    if (ui.page == P_RANDOM) {                  /* elke draaistap is een nieuwe worp */
        if (k == 3) undo_random();
        else randomize(k == 0 ? R_OSC : k == 1 ? R_ENVS : R_FULL);
        return;
    }
    const param_t p = param(k);
    cz_patch_t *pt = &cz.patch;
    cz_line_t *l = &pt->line[ui.line];
    cz_env_t *e = &l->env[ui.env];
    const int v = clamp(p.value + delta, p.lo, p.hi);
    int patch_edit = 0, i;
    if (v == p.value) return;
    switch (ui.page) {
    case P_PLAY:
        if (k == 0) set.timbre = (int8_t)v;
        else if (k == 1) { vib_edit(pt->vib_delay[0], pt->vib_rate[0], v); patch_edit = 1; }
        else if (k == 2) { set.dly.mix = (uint8_t)v; set.dly.on = v != 0; }
        else { set.rev.mix = (uint8_t)v; set.rev.on = v != 0; }
        break;
    case P_EDIT:
        patch_edit = 1;
        if (k == 0) line_select(v);
        else {
            if (k == 3) pt->line[0].wave[1] = (uint8_t)((pt->line[0].wave[1] & ~0x38) | (v == 1 ? 0x20 : v == 2 ? 0x18 : 0));
            else cz_wave_set(l, k == 1 ? v : cz_wave_get(l, 0), k == 2 ? v : cz_wave_get(l, 1));
            post(EV_WAVES, 0);
        }
        break;
    case P_TUNE:
        patch_edit = 1;
        if (k == 0) pt->pflag = (uint8_t)((pt->pflag & 3) | (v > 0 ? 4 : v < 0 ? 8 : 0));
        else if (k == 1) { pt->detune_negative = v < 0; pt->detune_semi = (uint8_t)(v < 0 ? -v : v); }
        else if (k == 2) pt->detune_fine = (uint8_t)(v << 2);
        else line_select(v);
        break;
    case P_KEYF:                                        /* werkt vanaf de volgende noot */
        patch_edit = 1;
        cz_kf_set((k & 1) ? &pt->line[k >> 1].dca_kf : &pt->line[k >> 1].dcw_kf, (k & 1) ? CZ_DCA : CZ_DCW, v);
        break;
    case P_ENV: {
        cz_step_t *s = &e->step[ui.step];
        patch_edit = 1;
        if (k == 0) s->rate = (uint8_t)((s->rate & 0x80) | cz_rate_byte(ui.env, v));
        else if (k == 1) s->level = (uint8_t)((s->level & 0x80) | cz_level_byte(ui.env, v));
        else if (k == 2) for (i = 0; i < 8; i++) e->step[i].level = (uint8_t)((e->step[i].level & 0x7f) | (i == v - 1 ? 0x80 : 0));
        else e->end = (uint8_t)(v - 1);
        cz_env_directions(e);
        break;
    }
    case P_LFO:
        patch_edit = 1;
        if (k == 0) { pt->vib_wave = LFOB[v]; cz.vib_on = 1; }
        else vib_edit(k == 1 ? v : pt->vib_delay[0], k == 2 ? v : pt->vib_rate[0], k == 3 ? v : pt->vib_depth[0]);
        break;
    case P_DELAY:
        if (k == 0) { if (set.dly.sync) set.dly.sync = (uint8_t)v; else set.dly.time10 = (uint8_t)v; }
        else if (k == 1) set.dly.feedback = (uint8_t)v;
        else if (k == 2) set.dly.damp = (uint8_t)v;
        else { set.dly.mix = (uint8_t)v; set.dly.on = v != 0; }
        break;
    case P_REVERB:
        if (k == 0) set.rev.size = (uint8_t)v;
        else if (k == 1) set.rev.damp = (uint8_t)v;
        else if (k == 2) { set.rev.mix = (uint8_t)v; set.rev.on = v != 0; }
        break;
    case P_GLOBAL:
        if (k == 0) set.bend_range = (uint8_t)v;
        else if (k == 1) set.porta_time = (uint8_t)v;
        else if (k == 2) set.porta_on = (uint8_t)v;
        else { set.solo = (uint8_t)v; post(EV_PANIC, 0); }
        break;
    case P_SAVE:
        ui.slot = (uint8_t)(v - 1);
        break;
    }
    if (patch_edit) { ui.edited = 1; ui.has_undo = 0; }    /* handwerk: een volgende worp bewaart dit eerst */
    else apply_settings();
    ui.redraw = 1;
}

static void save(void)
{
    memcpy(set.user[ui.slot], &cz.patch, 128);
    set.user_used |= (uint8_t)(1u << ui.slot);
    set.preset = (uint8_t)(32 + ui.slot);
    ui.rolled = ui.has_undo = 0;
    sq.patch_rev++;                             /* een spoor kan dit slot gebruiken */
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) { ui.edited = 0; app_say("SAVED", ""); }
    else app_say("SAVE", "FAILED");
}

#include "seq_ui.h"

static void button(int b)
{
    if (seq_button(b)) return;
    switch (b) {
    case B_HOME: ui.page = P_PLAY; break;
    case B_EDIT:
        if (ui.page == P_EDIT) ui.line ^= 1;            /* nogmaals: andere line */
        else ui.page = P_EDIT;
        break;
    case B_SEL: ui.page = ui.page == P_TUNE ? P_KEYF : P_TUNE; break;
    case B_ENV:
        if (ui.page == P_ENV) ui.env = (uint8_t)((ui.env + 1) % 3);   /* nogmaals: DCA > DCW > DCO */
        else ui.page = P_ENV;
        break;
    case B_ARP: ui.page = P_RANDOM; break;
    case B_LFO: ui.page = P_LFO; break;
    case B_FX: ui.page = ui.page == P_DELAY ? P_REVERB : P_DELAY; break;
    case B_GLO: ui.page = P_GLOBAL; break;
    case B_SAVE:
        if (ui.page == P_SAVE) save();
        else { ui.page = P_SAVE; ui.slot = set.preset >= 32 ? (uint8_t)(set.preset - 32) : 0; }
        break;
    case B_PLAY:                                        /* effect aan/uit op de effectpagina's */
        if (ui.page == P_DELAY) { set.dly.on = !set.dly.on; if (set.dly.on && !set.dly.mix) set.dly.mix = 30; }
        else if (ui.page == P_REVERB) { set.rev.on = !set.rev.on; if (set.rev.on && !set.rev.mix) set.rev.mix = 30; }
        fx_dirty = 1;
        break;
    case B_SEQ:                                         /* delay: vrij of MIDI-clock; elders: dobbelen */
        if (ui.page == P_DELAY) { set.dly.sync = (uint8_t)((set.dly.sync + 1) % 5); fx_dirty = 1; }
        else if (ui.page == P_ENV) randomize(R_ENV);
        else if (ui.page == P_EDIT || ui.page == P_TUNE) randomize(R_OSC);
        break;
    case B_REC: post(EV_PANIC, 0); break;
    case B_OCTDN: if (set.octave > -2) set.octave--; app_say("OCTAVE", num(set.octave)); break;
    case B_OCTUP: if (set.octave < 2) set.octave++; app_say("OCTAVE", num(set.octave)); break;
    }
    ui.redraw = 1;
}

static void input(void)
{
    const uint32_t keys = plat_keys(), btn = plat_buttons();
    uint32_t k;
    int32_t d;
    for (k = 0; k < NKEYS; k++) {                       /* toets 0 = F3 (MIDI 53), geen velocity */
        const uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            if (su.page && seq_key((int)k)) continue;
            ui.live |= bit;
            const uint32_t note = (uint32_t)(53 + (int)k + 12 * set.octave);
            ui.note[k] = (uint8_t)note;
            post(EV_ON, note);
            plat_midi_send(0x09u | 0x90u << 8 | note << 16 | 64u << 24, TO_USB | TO_BLE);
        } else if (!(keys & bit) && (ui.live & bit)) {
            ui.live &= ~bit;
            post(EV_OFF, ui.note[k]);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)ui.note[k] << 16, TO_USB | TO_BLE);
        }
    }
    for (k = 0; k < NB; k++)
        if ((btn & (1u << k)) && !(ui.btn & (1u << k))) button((int)k);
    for (k = 0; k < NE; k++) {
        if (!(d = plat_enc((int)k))) continue;
        if (k == EN_PRESET) load_preset(set.preset + d);
        else if (su.page) seq_encoder((int)k, d);
        else if (k == EN_ALGO) {
            if (ui.page == P_ENV) { const int x = (ui.line * 3 + ui.env + d + 60) % 6; ui.line = (uint8_t)(x / 3); ui.env = (uint8_t)(x % 3); }
            else ui.line = (uint8_t)((ui.line + d) & 1);
            ui.redraw = 1;
        } else if (k == EN_SELECT) {
            if (ui.page == P_ENV) ui.step = (uint8_t)((ui.step + d + 80) % 8);
            else ui.page = (uint8_t)((ui.page + d + NPAGE * 8) % NPAGE);
            ui.redraw = 1;
        } else change((int)k - EN_K1, d);
    }
    ui.keys = keys;
    ui.btn = btn;
    if (su.page)
        plat_leds(btn | 1u << B_SEQ | (su.rec ? 1u << B_REC : 0u) | (sq.want_play ? 1u << B_PLAY : 0u)
                  | (su.dirty ? 1u << B_SAVE : 0u), seq_key_leds(keys));
    else
        plat_leds(btn | (ui.edited ? 1u << B_SAVE : 0u) | (sq.want_play ? 1u << B_PLAY : 0u), keys);
}

void app_input_only(void) { input(); }

/* ------------------------------------------------------------ scherm */
#define LCD_BG RGB(150, 190, 120)
#define LCD_INK RGB(24, 40, 24)
#define LCD_FAINT RGB(120, 160, 100)

/* scherm 240x240: kop 0..47, envelope 48..125, pagina 126..239 */
#define HEAD_H 48
#define GRAPH_H 78
#define PAGE_H (240 - HEAD_H - GRAPH_H)
#define ENV_BASE 75                     /* nullijn van de envelope */
#define ENV_AMP 54                      /* hoogte bij niveau 99 */

static void text_right(int xr, int y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(xr - text_w(f, s), y, f, s, c);
}

static void thick_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    cv_line(x0, y0, x1, y1, c);
    cv_line(x0 + 1, y0, x1 + 1, y1, c);
    cv_line(x0, y0 + 1, x1, y1 + 1, c);
}

static void draw_head(void)                             /* het "CZ-LCD": preset en golfvormen */
{
    const cz_patch_t *pt = &cz.patch;
    const char *name = ui.rolled ? "RANDOM" : set.preset < 32 ? CZ_NAME[set.preset] : "USER";
    char t[48];
    int x, w1, w2;

    cv_begin(240, HEAD_H, LCD_BG);
    t[0] = 0;
    if (set.preset < 32) {
        const char bank[3] = {(char)('A' + set.preset / 8), '-', 0};
        cat(t, bank); cat(t, num(set.preset % 8 + 1));
    } else { cat(t, "U-"); cat(t, num(set.preset - 31)); }
    if (ui.edited) cat(t, "*");
    x = cv_text(6, 2, &FONT_M, t, LCD_INK) + 10;
    if (x + text_w(&FONT_M, name) <= 238) cv_text(x, 2, &FONT_M, name, LCD_INK);
    else cv_text(x, 7, &FONT_B, name, LCD_INK);         /* lange naam: kleiner in plaats van afgekapt */

    cv_text(6, 29, &FONT_B, LINES[pt->pflag & 3], LCD_INK);
    w1 = cz_wave_get(&pt->line[ui.line], 0);
    w2 = cz_wave_get(&pt->line[ui.line], 1);
    t[0] = 0; cat(t, ui.line ? "L2: " : "L1: "); cat(t, WAVES[w1] + 2);    /* + 2: zonder "n:" */
    if (w2) { cat(t, " + "); cat(t, WAVES[w2] + 2); }
    text_right(236, 29, &FONT_B, t, LCD_INK);

    if (ui.msg_until > plat_ms()) {
        cv_rect(0, 0, 240, 28, LCD_INK);
        x = cv_text(6, 2, &FONT_M, ui.msg[0], LCD_BG);
        cv_text(x + 12, 2, &FONT_M, ui.msg[1], LCD_BG);
    }
    cv_blit(0, 0);
}

static void draw_graph(void)                            /* 8-staps envelope: breedte volgt uit rate */
{
    const cz_env_t *e = &cz.patch.line[ui.line].env[ui.env];
    const int end = e->end & 7;
    char t[24];
    int i, x, y, total = 0, at = 0;

    cv_begin(240, GRAPH_H, C_BLACK);
    cv_text(6, 1, &FONT_B, ui.line ? "L2" : "L1", C_WHITE);
    for (i = 0; i < 3; i++) {
        const int tx = 30 + i * 40;
        if (i == ui.env) cv_rect(tx, 0, 36, 18, C_HI);
        cv_text(tx + (36 - text_w(&FONT_B, ENVN[i])) / 2, 1, &FONT_B, ENVN[i], i == ui.env ? C_BLACK : C_GRAY);
    }
    t[0] = 0; cat(t, "STEP "); cat(t, num(ui.step + 1)); cat(t, "/"); cat(t, num(end + 1));
    text_right(236, 1, &FONT_B, t, C_WHITE);

    cv_rect(0, ENV_BASE + 2, 240, 1, C_LINE);
    for (i = 0; i <= end; i++)                          /* korte envelopes uitrekken over de breedte */
        total += 8 + (99 - cz_rate_value(ui.env, e->step[i].rate)) * 20 / 99;
    if (total < 114) total = 114;                       /* hooguit 2x */
    for (x = 4, y = ENV_BASE, i = 0; i <= end; i++) {
        const int lv = i == end ? 0 : cz_level_value(ui.env, e->step[i].level);
        const int ny = ENV_BASE - lv * ENV_AMP / 99, sel = i == ui.step && ui.page == P_ENV;
        int nx;
        at += 8 + (99 - cz_rate_value(ui.env, e->step[i].rate)) * 20 / 99;
        nx = 4 + at * 228 / total;
        if (sel) {                                      /* stippellijn en groot blokje: hier draai je aan */
            int gy;
            for (gy = 20; gy < ENV_BASE; gy += 5) cv_rect(nx, gy, 1, 2, C_GRAY);
        }
        thick_line(x, y, nx, ny, sel ? C_WHITE : C_HI);
        if (e->step[i].level & 0x80)                    /* sustain-stap, niet over de tabs */
            cv_text(nx - 3, ny >= 38 ? ny - 19 : ny + 6, &FONT_B, "S", C_WHITE);
        if (sel) { cv_rect(nx - 4, ny - 4, 9, 9, C_WHITE); cv_rect(nx - 2, ny - 2, 5, 5, C_HI); }
        else cv_rect(nx - 2, ny - 2, 5, 5, C_HI);
        x = nx; y = ny;
    }
    cv_blit(0, HEAD_H);
}

static void draw_page(void)                             /* de pagina en de vier knoppen */
{
    const char *status = GROUP[ui.page];
    int i;

    cv_begin(240, PAGE_H, C_BLACK);
    cv_rect(0, 0, 240, 2, C_LINE);
    cv_text(6, 3, &FONT_B, PAGE[ui.page], C_WHITE);
    if (ui.page == P_DELAY) status = set.dly.on ? "FX: ON" : "FX: OFF";
    if (ui.page == P_REVERB) status = set.rev.on ? "FX: ON" : "FX: OFF";
    text_right(236, 3, &FONT_B, status, C_GRAY);
    for (i = 0; i < 4; i++) {                           /* 2x2, genummerd als de encoders K1..K4 */
        const param_t p = param(i);
        const int cx = 3 + (i % 2) * 120, cy = 22 + (i / 2) * 38;
        const char digit[2] = {(char)('1' + i), 0};
        if (!p.name[0]) continue;
        cv_rect(cx, cy + 2, 11, 13, C_LINE);
        cv_text(cx + 3, cy + 1, &FONT_XS, digit, C_WHITE);
        cv_text(cx + 15, cy, &FONT_B, p.name, C_GRAY);
        cv_text(cx + 2, cy + 14, &FONT_M, p.text ? p.text : num(p.value), C_HI);
    }
    cv_text((240 - text_w(&FONT_XS, HINT[ui.page])) / 2, PAGE_H - 15, &FONT_XS, HINT[ui.page], C_GRAY);
    cv_blit(0, HEAD_H + GRAPH_H);
}

#include "seq_draw.h"

static void draw(void)
{
    if (su.page) {
        seq_draw_grid();
        seq_draw_knobs();
        return;
    }
    draw_head();
    draw_graph();
    draw_page();
}

#define SPLASH_MS 2000u
static uint32_t splash_t0;
static uint8_t splash_on, splash_seen;

static void splash_line(int y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text((240 - text_w(f, s)) / 2, y, f, s, c);
}

void app_splash(void)
{
    lcd_fill(0, 0, 240, 240, LCD_BG);
    cv_begin(240, 120, LCD_BG);
    splash_line(4, &FONT_L, "CZ-101", LCD_INK);
    splash_line(40, &FONT_XS, "PHASE DISTORTION SYNTHESIZER", LCD_INK);
    cv_rect(60, 66, 120, 1, LCD_INK);
    splash_line(82, &FONT_B, "By DanielB", LCD_INK);
    cv_blit(0, 60);
}

void app_ui_init(void)
{
    if (!splash_seen) {                     /* alleen bij het opstarten */
        splash_seen = splash_on = 1;
        splash_t0 = plat_ms();
        app_splash();
        return;
    }
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    input();
    if (splash_on) {
        if (plat_ms() - splash_t0 < SPLASH_MS) return;
        splash_on = 0;
        app_ui_init();
    }
    if (midi_program >= 0) {                            /* Program Change 1..40 */
        if (midi_program < NPRESET) load_preset(midi_program);
        midi_program = -1;
    }
    if (ui.msg_until && plat_ms() >= ui.msg_until) { ui.msg_until = 0; ui.redraw = 1; }
    if (ui.redraw && q_r == q_w) {                      /* pas tekenen als de audio de wijziging zag */
        ui.redraw = 0;
        draw();
        su.shown_step = sq.step;
    } else if (su.page && sq.playing && su.shown_step != sq.step) {   /* alleen de stappen: de loopbalk */
        su.shown_step = sq.step;
        seq_draw_grid();
    }
    if (su.page == SQ_TRACKS && plat_ms() - su.meter_t >= 1000u) {      /* CPU-meter eens per seconde */
        su.meter_t = plat_ms();
        seq_draw_knobs();
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    int i, n = 0;
    if (!strcmp(what, "preset")) *got = set.preset;
    else if (!strcmp(what, "page")) *got = ui.page;
    else if (!strcmp(what, "voices")) { for (i = 0; i < 8; i++) n += cz.voice[i].active; *got = n; }
    else if (!strcmp(what, "bend")) *got = cz.bend;
    else if (!strcmp(what, "dlymix")) *got = set.dly.mix;
    else if (!strcmp(what, "revon")) *got = set.rev.on;
    else if (!strcmp(what, "lfo")) *got = cz.lfo_out;
    else if (!strcmp(what, "edited")) *got = ui.edited;
    else if (!strcmp(what, "undo")) *got = ui.has_undo;
    else if (!strcmp(what, "seq")) *got = su.page;
    else if (!strcmp(what, "playing")) *got = sq.playing;
    else if (!strcmp(what, "seqvoices")) *got = seq_voices(&sq);
    else if (!strcmp(what, "mute")) *got = sq.d.mute;
    else if (!strcmp(what, "dmute")) *got = sq.d.dmute;
    else if (!strcmp(what, "bpm")) *got = sq.d.bpm;
    else if (!strcmp(what, "busy")) *got = sq.busy;
    else if (!strcmp(what, "bd")) *got = sq.d.drum[0];
    else return 0;
    return 1;
}
#endif
