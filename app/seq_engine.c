#include "seq_engine.h"
#include "dsp/cz_libc.h"

#define SEQ_RATE 44100u
#define GATE_AUDITION 12000u
#define TRACK_MASK 0x21u            /* solo gebruikt alleen stem 0 en 5 */

void seq_defaults(seq_data_t *d)
{
    static const uint8_t PRESET[SEQ_SYNTHS] = {7, 4, 9, 23, 12, 1, 11};
    static const uint8_t DPAR[D9_NGROUP][4] = {
        {30, 55, 45, 82}, {35, 60, 55, 74}, {45, 40, 40, 70}, {55, 25, 45, 60}, {30, 45, 50, 68}};
    static const uint8_t BASS[SEQ_STEPS] = {36, 0, 36, 0, 48, 0, 36, 39, 36, 0, 36, 0, 46, 0, 43, 0};
    int i;
    memset(d, 0, sizeof *d);
    d->magic = SEQ_MAGIC;
    d->bpm = 120;
    d->rev_send = 15;
    d->drum[D9_BD] = 0x1111;
    d->drum[D9_SD] = 0x1010;
    d->drum[D9_CH] = 0xBBBB;
    d->drum[D9_OH] = 0x4444;
    for (i = 0; i < SEQ_SYNTHS; i++) { d->preset[i] = PRESET[i]; d->level[i] = 70; }
    memcpy(d->note[0], BASS, SEQ_STEPS);
    memcpy(d->dpar, DPAR, sizeof DPAR);
}

int seq_data_valid(const seq_data_t *d)
{
    int i, k;
    if (d->magic != SEQ_MAGIC || d->bpm < 60 || d->bpm > 200 || d->rev_send > 99) return 0;
    for (i = 0; i < SEQ_SYNTHS; i++) {
        if (d->preset[i] >= SEQ_PRESETS || d->level[i] > 99) return 0;
        for (k = 0; k < SEQ_STEPS; k++) if (d->note[i][k] > 127 && d->note[i][k] != SEQ_HOLD) return 0;
    }
    for (i = 0; i < D9_NGROUP; i++)
        for (k = 0; k < 4; k++) if (d->dpar[i][k] > 99) return 0;
    return 1;
}

static void load_patch(seq_t *s, int t)
{
    s->applied[t] = s->d.preset[t];
    cz_set_patch(&s->syn[t], s->patch_of(s->applied[t]));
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
    s->budget = SEQ_VOICES;
    s->calm = 0;
    s->step = 0;
    for (t = 0; t < SEQ_SYNTHS; t++) synth_init(s, t);
    drum909_silence(&s->drum);
}

/* d moet al gevuld zijn */
void seq_init(seq_t *s, cz_synth_t *live, const uint8_t *(*patch_of)(int))
{
    int i;
    s->live = live;
    s->patch_of = patch_of;
    s->order = 0;
    drum909_init(&s->drum);
    drum909_set(&s->drum, (const uint8_t (*)[4])s->d.dpar);
    for (i = 0; i < D9_NINST; i++) s->aud_drum[i] = s->seen_drum[i] = 0;
    for (i = 0; i < SEQ_SYNTHS; i++) s->aud_syn[i] = s->seen_syn[i] = 0;
    s->par_rev = s->patch_rev = s->stop_rev = s->seen_par = s->seen_patch = s->seen_stop = 0;
    s->seen_bpm = 0;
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
        if (n + need <= s->budget) return 1;
        if ((v = oldest_track(s, t, 0)) >= 0) kill_track(s, v);
        else if ((v = live_released(s)) >= 0) {
            const int paired = s->live->voice[v].paired;
            kill_voice(s->live, v);
            if (paired) kill_voice(s->live, v ^ 5);
        } else if ((v = oldest_track(s, t, 1)) >= 0) kill_track(s, v);
        else return 0;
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

static void play_step(seq_t *s)
{
    int i;
    s->step = (uint8_t)((s->step + 1) % SEQ_STEPS);
    s->gate = 1;
    if (!(s->d.mute & 1))
        for (i = 0; i < D9_NINST; i++)
            if (((s->d.drum[i] >> s->step) & 1) && !((s->d.dmute >> i) & 1)) drum909_trigger(&s->drum, i);
    for (i = 0; i < SEQ_SYNTHS; i++) {
        const uint8_t n = s->d.note[i][s->step];
        if (n == SEQ_HOLD) continue;
        if (n == SEQ_REST || ((s->d.mute >> (i + 1)) & 1)) track_off(s, i);
        else track_on(s, i, n);
        s->aud_left[i] = 0;
    }
}

void seq_tick(seq_t *s)
{
    int i;
    for (i = 0; i < SEQ_SYNTHS; i++)
        if (s->aud_left[i] && !--s->aud_left[i]) track_off(s, i);
    if (!s->playing) return;
    if (s->acc >= s->len) { s->acc -= s->len; play_step(s); }
    s->acc += 256u;
    if (s->gate && s->acc >= s->len - (s->len >> 2)) {  /* noot los op 3/4 van de stap, tenzij HOLD volgt */
        const int next = (s->step + 1) % SEQ_STEPS;
        s->gate = 0;
        for (i = 0; i < SEQ_SYNTHS; i++)
            if (s->d.note[i][next] != SEQ_HOLD) track_off(s, i);
    }
}

void seq_overload(seq_t *s)
{
    if (!s->busy) return;                   /* sequencer stil: niets veranderen aan v1.1.0 */
    if (s->budget > SEQ_VOICES_MIN) s->budget--;
    s->calm = 0;
}

int seq_block(seq_t *s)
{
    int i, busy;
    if (s->budget < SEQ_VOICES && ++s->calm >= 1024u) { s->budget++; s->calm = 0; }    /* ~6 s rust: stem terug */
    if (s->seen_par != s->par_rev) {
        s->seen_par = s->par_rev;
        drum909_set(&s->drum, (const uint8_t (*)[4])s->d.dpar);
    }
    if (s->seen_patch != s->patch_rev) {                /* een eigen slot is overschreven */
        s->seen_patch = s->patch_rev;
        for (i = 0; i < SEQ_SYNTHS; i++) load_patch(s, i);
    }
    for (i = 0; i < SEQ_SYNTHS; i++) {
        if (s->applied[i] != s->d.preset[i]) { kill_track(s, i); load_patch(s, i); }
        s->gain[i] = s->d.level[i] * 129 / 100;         /* Q7 */
        if ((s->d.mute & ~s->seen_mute) & (2u << i)) track_off(s, i);      /* net gemute */
    }
    s->seen_mute = s->d.mute;
    s->send = s->d.rev_send * 258 / 100;                /* Q8 */
    if (s->seen_bpm != s->d.bpm) set_tempo(s);
    if (s->seen_stop != s->stop_rev) {
        s->seen_stop = s->stop_rev;
        /* alle noten uit; de drums klinken vanzelf uit (afkappen zou tikken) */
        for (i = 0; i < SEQ_SYNTHS; i++) { kill_track(s, i); s->aud_left[i] = 0; }
    }
    if (s->want_play != s->playing) {
        s->playing = s->want_play;
        if (s->playing) {
            s->step = SEQ_STEPS - 1;
            s->acc = s->len;                            /* stap 1 meteen */
            s->gate = 0;
        } else
            for (i = 0; i < SEQ_SYNTHS; i++) track_off(s, i);
    }
    for (i = 0; i < D9_NINST; i++)
        if (s->seen_drum[i] != s->aud_drum[i]) { s->seen_drum[i] = s->aud_drum[i]; drum909_trigger(&s->drum, i); }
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
    busy = s->playing || s->alive || drum909_active(&s->drum);
    s->busy = (uint8_t)busy;
    if (busy)                                           /* nieuwe live noten gaan voor */
        while (seq_voices(s) > s->budget) {
            int v = oldest_track(s, -1, 0);
            if (v < 0) v = oldest_track(s, -1, 1);
            if (v < 0) break;
            kill_track(s, v);
        }
    return busy;
}

int16_t seq_synth_sample(seq_t *s)
{
    int32_t mix = s->live_alive ? cz_multi_sample(s->live, 0xFFu) : 0;
    int i;
    for (i = 0; i < SEQ_SYNTHS; i++)
        if (s->alive & (1u << i)) mix += (cz_multi_sample(&s->syn[i], TRACK_MASK) * s->gain[i]) >> 7;
    return (int16_t)(mix > 32767 ? 32767 : mix < -32768 ? -32768 : mix);
}
