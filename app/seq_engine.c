#include "seq_engine.h"
#include "dsp/cz_libc.h"

#define SEQ_RATE 44100u
#define GATE_AUDITION 12000u
#define TRACK_MASK 0x21u            /* solo gebruikt alleen stem 0 en 5 */
#define COUNT_STEPS 32              /* aftellen: 2 maten */

void seq_defaults(seq_data_t *d)
{
    static const uint8_t PRESET[SEQ_SYNTHS] = {7, 4, 9, 23, 12, 1, 11};
    static const uint8_t DPAR[DRUM_NGROUP][4] = {
        {30, 55, 45, 82}, {35, 60, 55, 74}, {45, 40, 40, 70}, {55, 25, 45, 60}, {30, 45, 50, 68}};
    static const uint8_t BASS[SEQ_STEPS] = {36, 0, 36, 0, 48, 0, 36, 39, 36, 0, 36, 0, 46, 0, 43, 0};
    int i;
    memset(d, 0, sizeof *d);
    d->magic = SEQ_MAGIC;
    d->bpm = 120;
    d->pat[0].drum[DRUM_BD] = 0x1111;
    d->pat[0].drum[DRUM_SD] = 0x1010;
    d->pat[0].drum[DRUM_CH] = 0xBBBB;
    d->pat[0].drum[DRUM_OH] = 0x4444;
    for (i = 0; i < SEQ_SYNTHS; i++) { d->preset[i] = PRESET[i]; d->level[i + 1] = 70; }
    d->level[0] = 99;                               /* drums: 99 = onverzwakt, als v2.0.0 */
    memcpy(d->pat[0].note[0], BASS, SEQ_STEPS);
    memcpy(d->dpar, DPAR, sizeof DPAR);
}

void seq_from_v2(seq_data_t *d, const seq_data_v2_t *o)
{
    int i;
    seq_defaults(d);
    d->bpm = o->bpm;
    d->mute = o->mute;
    d->dmute = o->dmute;
    memcpy(d->pat[0].drum, o->drum, sizeof o->drum);
    memcpy(d->pat[0].note, o->note, sizeof o->note);
    for (i = 0; i < SEQ_SYNTHS; i++) { d->preset[i] = o->preset[i]; d->level[i + 1] = o->level[i]; }
    memcpy(d->dpar, o->dpar, sizeof o->dpar);
    /* 15 was de ongebruikte standaard (REVERB stond uit): alleen een zelf gekozen waarde overnemen */
    if (o->rev_send != 15) d->rev[0] = (uint8_t)(o->rev_send > 99 ? 0 : o->rev_send);
}

int seq_data_valid(const seq_data_t *d)
{
    int i, k, p;
    if (d->magic != SEQ_MAGIC || d->bpm < 60 || d->bpm > 200 || d->chain > SEQ_PATTERNS || d->cur >= SEQ_PATTERNS)
        return 0;
    for (i = 0; i < SEQ_TRACKS; i++)
        if (d->level[i] > 99 || d->dly[i] > 100 || d->rev[i] > 100) return 0;
    for (i = 0; i < SEQ_SYNTHS; i++) {
        if (d->preset[i] >= SEQ_PRESETS || d->timbre[i] < -64 || d->timbre[i] > 63) return 0;
        for (p = 0; p < SEQ_PATTERNS; p++)
            for (k = 0; k < SEQ_STEPS; k++) {
                const uint8_t n = d->pat[p].note[i][k];
                if (n > 127 && n != SEQ_HOLD) return 0;
            }
    }
    for (i = 0; i < DRUM_NGROUP; i++)
        for (k = 0; k < 4; k++) if (d->dpar[i][k] > 99) return 0;
    return 1;
}

static void load_patch(seq_t *s, int t)
{
    s->applied[t] = s->d.preset[t];
    cz_set_patch(&s->syn[t], (s->d.own >> t) & 1 ? s->d.tpatch[t] : s->patch_of(s->applied[t]));
}

/* alleen loslaten wat nog ingedrukt is: een lopende release blijft met rust */
static void track_off(seq_t *s, int t)
{
    const cz_voice_t *v = s->syn[t].voice;
    if (v[0].held || v[5].held) cz_all_off(&s->syn[t]);
}

static void synth_init(seq_t *s, int t)
{
    cz_init(&s->syn[t]);
    s->syn[t].solo = 1;                     /* monofoon: stem 0, en 5 bij dubbele line */
    load_patch(s, t);
    s->age[t] = 0;
    s->aud_left[t] = 0;
}

void seq_reset(seq_t *s)
{
    int t;
    s->want_play = s->playing = s->busy = 0;
    s->alive = s->live_alive = s->seen_mute = 0;
    s->budget = s->limit = SEQ_VOICES;
    s->calm = 0;
    s->step = 0;
    s->queued = -1;
    s->ext = s->metro = 0;
    s->count_req = s->counting = s->free_on = 0;
    s->held = s->mon = 0;
    s->skip_t = -1;
    s->nstep = 0;
    s->mq_n = s->out_start = s->out_stop = s->out_clocks = 0;
    s->click_env = 0;
    for (t = 0; t < SEQ_SYNTHS; t++) synth_init(s, t);
    drum_silence(&s->drum);
}

/* d moet al gevuld zijn */
void seq_init(seq_t *s, cz_synth_t *live, const uint8_t *(*patch_of)(int))
{
    int i;
    s->live = live;
    s->patch_of = patch_of;
    s->order = 0;
    drum_init(&s->drum);
    drum_set(&s->drum, (const uint8_t (*)[4])s->d.dpar);
    for (i = 0; i < DRUM_NINST; i++) s->aud_drum[i] = s->seen_drum[i] = 0;
    for (i = 0; i < SEQ_SYNTHS; i++) s->aud_syn[i] = s->seen_syn[i] = 0;
    s->par_rev = s->patch_rev = s->stop_rev = s->seen_par = s->seen_patch = s->seen_stop = 0;
    s->seen_bpm = 0;
    s->pat = s->d.cur;
    s->live_d = s->live_r = 0;
    s->bus_on = 0;
    s->ext_len = s->len = 0;
    s->ext_bpm = 0;
    s->now = s->mark = s->pos = s->stop_pos = 0;
    s->clk_age = s->start_age = SEQ_RATE;
    s->port = s->marked = s->first = s->clk_got = s->clk_k = 0;
    seq_reset(s);
}

/* ------------------------------------------------------------ stemverdeling */
static inline int used(const cz_voice_t *v) { return v->active || v->held; }

static int count(const cz_synth_t *c)
{
    int n, k = 0;
    for (n = 0; n < 8; n++) k += used(&c->voice[n]);
    return k;
}

int seq_voices(const seq_t *s)
{
    int t, k = count(s->live);
    for (t = 0; t < SEQ_SYNTHS; t++) k += count(&s->syn[t]);
    return k;
}

/* snel (~2 ms) wegdraaien en de stem vrijgeven; zonder tik */
static void kill_voice(cz_synth_t *c, int n)
{
    cz_voice_t *v = &c->voice[n];
    v->active = v->held = v->retrigger = v->pedal = 0;
    upd933_write(&c->chip, (uint8_t)(0x00 + n), 0xFF80);    /* DCA */
    upd933_write(&c->chip, (uint8_t)(0x20 + n), 0x7F80);    /* DCW */
    upd933_write(&c->chip, (uint8_t)(0x10 + n), 0x7F80);    /* DCO */
}

static void kill_track(seq_t *s, int t)
{
    int n;
    for (n = 0; n < 8; n++)
        if (used(&s->syn[t].voice[n])) kill_voice(&s->syn[t], n);
    s->syn[t].stack_n = 0;
}

/* het oudste spoor (niet "skip") dat stemmen bezet; held = 0 alleen uitklinkende */
static int oldest_track(const seq_t *s, int skip, int held)
{
    int t, n, best = -1;
    for (t = 0; t < SEQ_SYNTHS; t++) {
        int u = 0, h = 0;
        if (t == skip) continue;
        for (n = 0; n < 8; n++) { u |= used(&s->syn[t].voice[n]); h |= s->syn[t].voice[n].held; }
        if (u && (held || !h) && (best < 0 || s->age[t] < s->age[best])) best = t;
    }
    return best;
}

static int live_released(seq_t *s)
{
    int n, best = -1;
    for (n = 0; n < 8; n++) {
        const cz_voice_t *v = &s->live->voice[n];
        if (v->active && !v->held && (best < 0 || v->age < s->live->voice[best].age)) best = n;
    }
    return best;
}

/* plaats voor "need" stemmen van spoor t: eerst uitklinkende sporen, dan uitklinkende live noten,
 * dan het oudste spoor. Ingedrukte live noten worden nooit afgepakt. */
static int make_room(seq_t *s, int t, int need)
{
    for (;;) {
        int v, n = count(s->live), i;
        for (i = 0; i < SEQ_SYNTHS; i++) if (i != t) n += count(&s->syn[i]);
        if (n + need <= s->limit) return 1;
        if ((v = oldest_track(s, t, 0)) >= 0) kill_track(s, v);
        else if ((v = live_released(s)) >= 0) {
            const int paired = s->live->voice[v].paired;
            kill_voice(s->live, v);
            if (paired) kill_voice(s->live, v ^ 5);
        } else if ((v = oldest_track(s, t, 1)) >= 0) kill_track(s, v);
        else return 0;
    }
}

/* effect aan: het toetsenbord heeft dan zelf ook maar 6 stemmen; eerst uitklinkende, dan de oudste */
static void cap_live(seq_t *s)
{
    while (count(s->live) > SEQ_VOICES_FX) {
        int v = live_released(s), n;
        if (v < 0)
            for (n = 0; n < 8; n++)
                if (used(&s->live->voice[n]) && (v < 0 || s->live->voice[n].age < s->live->voice[v].age)) v = n;
        const int paired = s->live->voice[v].paired;
        kill_voice(s->live, v);
        if (paired) kill_voice(s->live, v ^ 5);
    }
}

static void track_on(seq_t *s, int t, uint8_t note)
{
    const int need = (s->syn[t].patch.pflag & 3) >= CZ_LINE_1_1 ? 2 : 1;
    track_off(s, t);
    if (!make_room(s, t, need)) return;
    s->age[t] = ++s->order;
    s->alive |= (uint8_t)(1u << t);
    cz_note_on(&s->syn[t], note);
}

/* ------------------------------------------------------------ afspelen */
static void set_tempo(seq_t *s)
{
    s->seen_bpm = s->d.bpm;
    s->len = SEQ_RATE * 60u * 64u / s->d.bpm;           /* 16e noot in Q8 samples: (rate*60/bpm/4) << 8 */
}

/* het pattern dat na stap 16 komt: eerst de eigen keuze, dan de chain */
int seq_next_pat(const seq_t *s)
{
    if (s->queued >= 0) return s->queued;
    if (s->d.chain) return s->pat + 1 < s->d.chain ? s->pat + 1 : 0;
    return s->pat;
}

/* 1200 Hz op de eerste tel van de maat, 800 Hz op de andere */
static void click(seq_t *s, int high)
{
    s->click_env = 7000u << 8;
    s->click_ph = 1u << 30;                             /* begint op nul: geen tik in de tik */
    s->click_inc = high ? 116870916u : 77913944u;
}

static void play_step(seq_t *s)
{
    const seq_pat_t *p;
    int i;
    s->step = (uint8_t)((s->step + 1) % SEQ_STEPS);
    if (!s->step && !s->first) { s->pat = (uint8_t)seq_next_pat(s); s->queued = -1; }
    s->first = 0;
    s->gate = 1;
    s->nstep++;
    p = &s->d.pat[s->pat];
    if (!(s->d.mute & 1))
        for (i = 0; i < DRUM_NINST; i++)
            if (((p->drum[i] >> s->step) & 1) && !((s->d.dmute >> i) & 1)) drum_trigger(&s->drum, i);
    for (i = 0; i < SEQ_SYNTHS; i++) {
        const uint8_t n = p->note[i][s->step];
        const int skip = s->skip_t == i && s->skip_step == s->step;
        if (skip || ((s->held >> i) & 1)) {             /* live-opname: je speelt deze noot nu zelf */
            const int via_track = skip ? s->skip_mon : (s->mon >> i) & 1;
            if (skip) s->skip_t = -1;
            if (!via_track) { track_off(s, i); s->aud_left[i] = 0; }
            continue;
        }
        if (n == SEQ_HOLD) continue;
        if (n == SEQ_REST || ((s->d.mute >> (i + 1)) & 1)) track_off(s, i);
        else track_on(s, i, n);
        s->aud_left[i] = 0;
    }
    if (s->metro && !(s->step & 3)) click(s, !s->step); /* stap 1, 5, 9 en 13 */
}

void seq_record_pos(const seq_t *s, int *pat, int *step)
{
    int st = s->step, p = s->pat;
    if (s->acc > s->len / 2) { st = (st + 1) % SEQ_STEPS; if (!st) p = seq_next_pat(s); }
    *pat = p;
    *step = st;
}

static void transport_go(seq_t *s, int step, int ext);

static void count_tick(seq_t *s)
{
    if (s->c_acc >= s->len) {
        s->c_acc -= s->len;
        if (s->c_step == COUNT_STEPS) {                 /* afgeteld: stap 1 in deze zelfde sample */
            s->counting = 0;
            transport_go(s, 0, 0);
            return;
        }
        if (!(s->c_step & 3)) click(s, !(s->c_step & 15));
        s->counting = (uint8_t)(1 + s->c_step / SEQ_STEPS);
        s->c_step++;
    }
    s->c_acc += 256u;
}

int seq_count_early(const seq_t *s)
{
    return s->counting && s->c_step == COUNT_STEPS && s->c_acc > s->len / 2;
}

void seq_metro(seq_t *s)
{
    if (!s->metro || s->playing || s->want_play || !s->len) { s->free_on = 0; return; }
    if (!s->free_on) { s->free_on = 1; s->m_step = 0; s->m_acc = s->len; }  /* eerste tik meteen */
    if (s->m_acc >= s->len) {
        s->m_acc -= s->len;
        if (!(s->m_step & 3)) click(s, !s->m_step);
        s->m_step = (uint8_t)((s->m_step + 1) % SEQ_STEPS);
    }
    s->m_acc += 256u;
}

void seq_tick(seq_t *s)
{
    int i;
    for (i = 0; i < SEQ_SYNTHS; i++)                    /* een vastgehouden toets houdt de proefnoot aan */
        if (s->aud_left[i] && !(s->aud_left[i] == 1 && ((s->held & s->mon) >> i & 1)) && !--s->aud_left[i])
            track_off(s, i);
    if (s->counting) count_tick(s);
    if (!s->playing) return;
    if (!s->ext) {
        if (s->acc >= s->len) { s->acc -= s->len; s->clk_k = 0; play_step(s); }
        if (s->clk_k < SEQ_CLOCKS && s->acc * SEQ_CLOCKS >= s->len * s->clk_k) { s->clk_k++; s->out_clocks++; }
    }
    if (s->acc < 0x40000000u) s->acc += 256u;           /* extern: de clock zet de stappen, dit alleen de gate */
    if (s->gate && s->acc >= s->len - (s->len >> 2)) {  /* noot los op 3/4 van de stap, tenzij HOLD volgt */
        const int next = (s->step + 1) % SEQ_STEPS;
        const seq_pat_t *p = &s->d.pat[next ? s->pat : seq_next_pat(s)];
        s->gate = 0;
        for (i = 0; i < SEQ_SYNTHS; i++)
            if (p->note[i][next] != SEQ_HOLD && !((s->held & s->mon) >> i & 1) && !(s->skip_t == i && s->skip_mon))
                track_off(s, i);
    }
}

int32_t seq_click(seq_t *s)
{
    uint32_t x;
    int32_t tri, env;
    if (!s->click_env) return 0;
    s->click_ph += s->click_inc;
    x = s->click_ph >> 16;
    tri = x < 32768u ? (int32_t)(x * 2u) - 32768 : 98303 - (int32_t)(x * 2u);
    env = (int32_t)(s->click_env >> 8);
    s->click_env -= (s->click_env >> 9) + 1u;           /* ~12 ms */
    if (s->click_env < (32u << 8)) s->click_env = 0;
    return (tri * env) >> 15;
}

void seq_overload(seq_t *s)
{
    if (!s->busy) return;                   /* sequencer stil: niets veranderen aan v1.1.0 */
    if (s->budget > s->limit) s->budget = s->limit;    /* meteen onder de grens die nu geldt */
    if (s->budget > SEQ_VOICES_MIN) s->budget--;
    s->calm = 0;
}

/* ------------------------------------------------------------ transport */
static void transport_stop(seq_t *s)
{
    int i;
    s->want_play = s->playing = s->ext = 0;
    s->held = s->mon = 0;
    s->skip_t = -1;
    s->seen_bpm = 0;                        /* terug naar het eigen tempo */
    for (i = 0; i < SEQ_SYNTHS; i++) track_off(s, i);
}

/* klaarzetten zodat de volgende stap nummer "step" is */
static void transport_go(seq_t *s, int step, int ext)
{
    s->want_play = s->playing = 1;
    s->ext = (uint8_t)ext;
    s->step = (uint8_t)((step + SEQ_STEPS - 1) % SEQ_STEPS);
    s->first = 1;
    s->gate = 0;
    s->nstep = 0;
    s->count_req = s->counting = 0;
    s->clk_got = 0;
    s->local_wait = 0;
    if (s->queued >= 0) { s->pat = (uint8_t)s->queued; s->queued = -1; }
    if (ext) {
        set_tempo(s);
        if (s->ext_len) s->len = s->ext_len;
        s->acc = 0;
    } else {
        set_tempo(s);
        s->acc = s->len;                    /* stap 1 meteen */
        s->start_age = 0;
        s->out_start = 1;
    }
}

/* externe clock: tempo meten per kwartnoot */
static void clock_tempo(seq_t *s)
{
    if (s->clk_age >= SEQ_CLOCK_LOST) s->marked = 0;    /* na een gat opnieuw meten */
    if (s->marked && ++s->marked <= 24u) return;
    if (s->marked) {
        const uint32_t q = s->now - s->mark;            /* samples per kwartnoot */
        if (q > SEQ_RATE / 5 && q < SEQ_RATE * 2) {     /* 30..300 BPM */
            const uint32_t len = q * 64u, d = len > s->ext_len ? len - s->ext_len : s->ext_len - len;
            s->ext_len = !s->ext_len || d > s->ext_len / 8 ? len : (s->ext_len * 3 + len) / 4;
            s->ext_bpm = (uint16_t)((SEQ_RATE * 60u * 64u + s->ext_len / 2) / s->ext_len);
            if (s->ext) s->len = s->ext_len;
        }
    }
    s->marked = 1;
    s->mark = s->now;
}

void seq_midi(seq_t *s, uint8_t status, int port)
{
    if (s->mq_n < 16u) s->mq[s->mq_n++] = (uint16_t)(status | port << 8);
}

static void realtime(seq_t *s, uint32_t st, uint32_t port)
{
    if (s->clk_age < SEQ_CLOCK_LOST && port != s->port && st != 0xFAu) return;    /* een bron tegelijk */
    if (st == 0xFAu || st == 0xFBu) {
        if (s->playing && !s->ext && s->start_age < SEQ_RATE / 3) return;           /* onze eigen Start terug */
        s->port = (uint8_t)port;
        if (s->playing) transport_stop(s);
        if (st == 0xFAu) {
            s->pos = s->stop_pos = 0;
            s->marked = 0;
            if (s->d.chain) s->pat = 0;                 /* de DAW begint vooraan: de chain ook */
            transport_go(s, 0, 1);
        } else {
            s->pos = s->stop_pos;
            transport_go(s, (int)((s->pos + SEQ_CLOCKS - 1) / SEQ_CLOCKS % SEQ_STEPS), 1);
        }
    } else if (st == 0xFCu) {
        if (s->ext) s->stop_pos = s->pos;
        if (s->playing) transport_stop(s);
    } else if (st == 0xF8u) {
        s->port = (uint8_t)port;
        clock_tempo(s);
        s->clk_age = 0;
        if (s->playing && s->ext) {
            s->clk_got = 1;
            if (!(s->pos % SEQ_CLOCKS)) { s->acc = 0; play_step(s); }
        }
        s->pos++;
    }
}

int seq_block(seq_t *s)
{
    int i, busy, bus, sends = 0;
    if (s->budget < SEQ_VOICES && ++s->calm >= 1024u) { s->budget++; s->calm = 0; }    /* ~6 s rust: stem terug */
    if (s->seen_par != s->par_rev) {
        s->seen_par = s->par_rev;
        drum_set(&s->drum, (const uint8_t (*)[4])s->d.dpar);
    }
    if (s->seen_patch != s->patch_rev) {                /* een eigen slot is overschreven */
        s->seen_patch = s->patch_rev;
        for (i = 0; i < SEQ_SYNTHS; i++) load_patch(s, i);
    }
    for (i = 0; i < SEQ_SYNTHS; i++) {
        if (s->applied[i] != s->d.preset[i]) { kill_track(s, i); load_patch(s, i); }
        s->gain[i] = s->d.level[i + 1] * 129 / 100;     /* Q7 */
        s->syn[i].chip.dcw_bias = (int16_t)(s->d.timbre[i] * 8);
        if ((s->d.mute & ~s->seen_mute) & (2u << i)) track_off(s, i);      /* net gemute */
    }
    s->seen_mute = s->d.mute;
    s->dgain = (s->d.level[0] * 128 + 49) / 99;
    for (i = 0; i < SEQ_TRACKS; i++) {
        s->dsend[i] = s->d.dly[i] * 128 / 100;
        s->rsend[i] = s->d.rev[i] * 128 / 100;
        sends |= s->d.dly[i] | s->d.rev[i];
    }
    bus = s->live_d | s->live_r | sends;
    s->bus_on = bus != 0;
    if (bus) cap_live(s);
    /* voor de stappen hieronder: die verdelen al stemmen */
    s->limit = bus && s->budget > SEQ_VOICES_FX ? SEQ_VOICES_FX : s->budget;
    if (s->seen_bpm != s->d.bpm && !s->ext) set_tempo(s);
    if (s->seen_stop != s->stop_rev) {
        s->seen_stop = s->stop_rev;
        /* alle noten uit; de drums klinken vanzelf uit (afkappen zou tikken) */
        for (i = 0; i < SEQ_SYNTHS; i++) { kill_track(s, i); s->aud_left[i] = 0; }
    }

    s->now += 256u;                                     /* een audioblok */
    if (s->clk_age < SEQ_RATE) s->clk_age += 256u;
    if (s->start_age < SEQ_RATE) s->start_age += 256u;
    for (i = 0; i < s->mq_n; i++) realtime(s, s->mq[i] & 0xFFu, s->mq[i] >> 8);
    s->mq_n = 0;
    if (s->playing && s->ext && s->clk_got && s->clk_age >= SEQ_CLOCK_LOST) {      /* kabel los of DAW weg */
        s->stop_pos = s->pos;
        transport_stop(s);
    }

    if (s->want_play != s->playing) {
        if (s->want_play) {
            if (s->d.chain && s->pat >= s->d.chain && s->queued < 0) s->pat = 0;
            if (s->clk_age < SEQ_CLOCK_LOST) {          /* er loopt een clock: meteen in de maat meelopen */
                transport_go(s, (int)((s->pos + SEQ_CLOCKS - 1) / SEQ_CLOCKS % SEQ_STEPS), 1);
                s->local_wait = 1;
            } else if (s->counting || s->count_req) {
                if (!s->counting) {
                    s->count_req = 0;
                    s->counting = 1;
                    s->c_step = 0;
                    s->c_acc = s->len;                  /* eerste tik meteen */
                }
            } else
                transport_go(s, 0, 0);
        } else {
            if (!s->ext) s->out_stop = 1;
            else s->stop_pos = s->pos;
            transport_stop(s);
        }
    }
    if (!s->want_play) {                                /* PLAY of REC tijdens het aftellen: afbreken */
        if (s->counting) { s->held = s->mon = 0; s->skip_t = -1; }
        s->count_req = s->counting = 0;
    }
    if (s->playing && s->local_wait && !s->clk_got && s->clk_age >= SEQ_CLOCK_LOST)
        transport_go(s, 0, 0);                          /* PLAY op de FM-1, maar de clock was net weg */
    if (!s->playing && s->queued >= 0) { s->pat = (uint8_t)s->queued; s->queued = -1; }

    for (i = 0; i < DRUM_NINST; i++)
        if (s->seen_drum[i] != s->aud_drum[i]) { s->seen_drum[i] = s->aud_drum[i]; drum_trigger(&s->drum, i); }
    for (i = 0; i < SEQ_SYNTHS; i++)
        if (s->seen_syn[i] != s->aud_syn[i]) {
            s->seen_syn[i] = s->aud_syn[i];
            track_on(s, i, s->aud_note[i]);
            s->aud_left[i] = GATE_AUDITION;
        }
    s->alive = 0;
    for (i = 0; i < SEQ_SYNTHS; i++)
        if (s->aud_left[i] || !cz_multi_quiet(&s->syn[i], TRACK_MASK)) s->alive |= (uint8_t)(1u << i);
    s->live_alive = !cz_multi_quiet(s->live, 0xFFu);       /* live noten beginnen altijd op een blokgrens */
    busy = s->playing || s->counting || s->alive || drum_active(&s->drum);   /* de tik loopt buiten de synth om */
    s->busy = (uint8_t)busy;
    if (busy)                                           /* nieuwe live noten gaan voor */
        while (seq_voices(s) > s->limit) {
            int v = oldest_track(s, -1, 0);
            if (v < 0) v = oldest_track(s, -1, 1);
            if (v < 0) break;
            kill_track(s, v);
        }
    return busy;
}

static inline int32_t clip16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }

/* Een render per spoor; de sends zijn alleen een vermenigvuldiging en een shift. */
void seq_synth_frame(seq_t *s, int32_t out[3])
{
    int32_t mix = s->live_alive ? cz_multi_sample(s->live, 0xFFu) : 0;
    int32_t dbus = 0, rbus = 0;
    uint32_t a;
    if (s->bus_on) { dbus = (mix * s->live_d) >> 7; rbus = (mix * s->live_r) >> 7; }
    for (a = s->alive; a; a &= a - 1u) {               /* alleen sporen die klinken */
        const int i = __builtin_ctz(a);
        const int32_t v = (cz_multi_sample(&s->syn[i], TRACK_MASK) * s->gain[i]) >> 7;
        const int32_t ds = s->dsend[i + 1], rv = s->rsend[i + 1];
        mix += v;
        if (ds | rv) { dbus += (v * ds) >> 7; rbus += (v * rv) >> 7; }
    }
    out[0] = clip16(mix);
    out[1] = clip16(dbus);
    out[2] = clip16(rbus);
}
