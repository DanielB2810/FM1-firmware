/* Schermen en bediening van de sequencer / 909. Onderdeel van app.c (gebruikt de functies daarvan).
 * Drie pagina's: TRACKS (mute), DRUMS (spoor 1) en SYNTH (spoor 2..8). */
#pragma once

enum { SQ_OFF, SQ_TRACKS, SQ_DRUM, SQ_SYNTH };

static const char *const INST[D9_NINST] = {"BD", "SD", "CP", "CH", "OH", "TM"};
static const uint8_t INST_GROUP[D9_NINST] = {D9G_BD, D9G_SD, D9G_CP, D9G_HH, D9G_HH, D9G_TM};
static const char *const DPAR_NAME[D9_NGROUP][4] = {
    {"TUNE", "PUNCH", "DECAY", "LEVEL"}, {"TUNE", "TONE", "SNAPPY", "LEVEL"}, {"TONE", "DECAY", "SPREAD", "LEVEL"},
    {"TONE", "CH DECAY", "OH DECAY", "LEVEL"}, {"TUNE", "DECAY", "PITCH", "LEVEL"}};
static const uint8_t WHITE[16] = PLAT_WHITE_KEYS;
static const uint8_t BLACK[11] = PLAT_BLACK_KEYS;

static struct {
    uint8_t page, last, track, inst, cursor, rec, dirty, lastnote, shown_step;
    uint32_t meter_t;
} su;

static int key_index(const uint8_t *list, int n, int key)
{
    int i;
    for (i = 0; i < n; i++) if (list[i] == key) return i;
    return -1;
}

static const char *note_name(int v)
{
    static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static char b[2][6];
    static int at;
    char *o = b[at ^= 1];
    if (v == SEQ_REST) return "-";
    if (v == SEQ_HOLD) return "HOLD";
    o[0] = 0;
    cat(o, N[v % 12]);
    cat(o, num(v / 12 - 1));
    return o;
}

static const uint8_t *seq_patch(int n)
{
    if (n >= 32 && (set.user_used & (1u << (n - 32)))) return set.user[n - 32];
    return CZ_BANK[n < 32 ? n : 0];
}

static const char *preset_name(int n)
{
    static char b[20];
    if (n < 32) return CZ_NAME[n];
    b[0] = 0; cat(b, "USER "); cat(b, num(n - 31));
    return b;
}

static void seq_tempo_to_delay(void)
{
    beat = RATE * 60u / sq.d.bpm;
    fx_dirty = 1;
}

static void seq_toggle_play(void)
{
    sq.want_play = !sq.want_play;
    if (sq.want_play) seq_tempo_to_delay();
    ui.redraw = 1;
}

static void seq_load(void)
{
    if (plat_store_load(OBJ_SEQ, &sq.d, sizeof sq.d) != (int)sizeof sq.d || !seq_data_valid(&sq.d))
        seq_defaults(&sq.d);
    su.track = 0; su.lastnote = 48; su.last = SQ_TRACKS; su.page = SQ_OFF; su.rec = su.dirty = 0;
}

static void seq_save(void)
{
    if (plat_store_save(OBJ_SEQ, &sq.d, sizeof sq.d) == 0) { su.dirty = 0; app_say("SEQ", "SAVED"); }
    else app_say("SAVE", "FAILED");
}

static void seq_open(int page)
{
    su.page = su.last = (uint8_t)page;
    if (page == SQ_DRUM) su.track = 0;
    if (page == SQ_SYNTH && !su.track) su.track = 1;
    ui.redraw = 1;
}

/* noot in een stap zetten (stap-opname) en laten horen */
static void seq_put_note(int note)
{
    const int t = su.track - 1;
    int st = su.cursor;
    if (sq.playing) {                               /* live opnemen: de dichtstbijzijnde stap */
        st = sq.step;
        if (sq.acc > sq.len / 2) st = (st + 1) % SEQ_STEPS;
    }
    sq.d.note[t][st] = (uint8_t)note;
    su.lastnote = (uint8_t)note;
    if (!sq.playing || st == sq.step) { sq.aud_note[t] = (uint8_t)note; sq.aud_syn[t]++; }
    if (!sq.playing) su.cursor = (uint8_t)((st + 1) % SEQ_STEPS);
    su.dirty = 1;
}

/* 1 = de sequencer gebruikt de toets; 0 = gewoon live spelen */
static int seq_key(int k)
{
    const int w = key_index(WHITE, 16, k), b = key_index(BLACK, 11, k);
    if (su.page == SQ_TRACKS) {
        if (w < 0 || w >= SEQ_TRACKS) return 0;
        sq.d.mute ^= (uint8_t)(1u << w);
        su.track = (uint8_t)w;
    } else if (su.page == SQ_DRUM) {
        if (w >= 0) {
            sq.d.drum[su.inst] ^= (uint16_t)(1u << w);
            su.cursor = (uint8_t)w;
        } else if (b >= 0 && b < D9_NINST) {
            su.inst = (uint8_t)b;
            if (su.rec) {                           /* zwarte toets: slaan en opnemen */
                int st = sq.playing ? sq.step : su.cursor;
                if (sq.playing && sq.acc > sq.len / 2) st = (st + 1) % SEQ_STEPS;
                sq.d.drum[b] |= (uint16_t)(1u << st);
                if (!sq.playing || st == sq.step) sq.aud_drum[b]++;
                if (!sq.playing) su.cursor = (uint8_t)((st + 1) % SEQ_STEPS);
            } else
                sq.d.dmute ^= (uint8_t)(1u << b);
        } else return 0;
    } else {
        const int t = su.track - 1;
        if (su.rec) seq_put_note(53 + k + 12 * set.octave);
        else if (w >= 0) {
            su.cursor = (uint8_t)w;
            if (sq.d.note[t][w] == SEQ_REST) {
                sq.d.note[t][w] = su.lastnote;
                if (!sq.playing) { sq.aud_note[t] = su.lastnote; sq.aud_syn[t]++; }
            } else sq.d.note[t][w] = SEQ_REST;
        } else return 0;
    }
    su.dirty = 1;
    ui.redraw = 1;
    return 1;
}

static param_t seq_param(int k)
{
    param_t p = {"", 0, 0, 0, 0};
    if (su.page == SQ_TRACKS) {
        if (k == 0) p = (param_t){"BPM", sq.d.bpm, 60, 200, 0};
        else if (k == 1) p = (param_t){"DRUM REV SEND", sq.d.rev_send, 0, 99, 0};
        else if (k == 2) p = (param_t){"TRACK", su.track + 1, 1, SEQ_TRACKS, 0};
        else if (su.track) p = (param_t){"LEVEL", sq.d.level[su.track - 1], 0, 99, 0};
    } else if (su.page == SQ_DRUM) {
        const int g = INST_GROUP[su.inst];
        p = (param_t){DPAR_NAME[g][k], sq.d.dpar[g][k], 0, 99, 0};
    } else {
        const int t = su.track - 1, n = sq.d.note[t][su.cursor];
        if (k == 0) p = (param_t){"PRESET", sq.d.preset[t], 0, SEQ_PRESETS - 1, preset_name(sq.d.preset[t])};
        else if (k == 1)                            /* -, HOLD, C1..C7 */
            p = (param_t){"NOTE", n == SEQ_REST ? 0 : n == SEQ_HOLD ? 1 : n - 22, 0, 74, note_name(n)};
        else if (k == 2) p = (param_t){"LEVEL", sq.d.level[t], 0, 99, 0};
        else p = (param_t){"STEP", su.cursor + 1, 1, SEQ_STEPS, 0};
    }
    return p;
}

static void seq_change(int k, int delta)
{
    const param_t p = seq_param(k);
    const int v = clamp(p.value + delta, p.lo, p.hi), t = su.track - 1;
    if (!p.name[0] || v == p.value) return;
    if (su.page == SQ_TRACKS) {
        if (k == 0) { sq.d.bpm = (uint8_t)v; seq_tempo_to_delay(); }
        else if (k == 1) sq.d.rev_send = (uint8_t)v;
        else if (k == 2) su.track = (uint8_t)(v - 1);
        else sq.d.level[t] = (uint8_t)v;
    } else if (su.page == SQ_DRUM) {
        sq.d.dpar[INST_GROUP[su.inst]][k] = (uint8_t)v;
        sq.par_rev++;
        if (!sq.playing) sq.aud_drum[su.inst]++;    /* gestopt: meteen horen */
    } else {
        if (k == 0) sq.d.preset[t] = (uint8_t)v;
        else if (k == 1) {
            const int n = v == 0 ? (int)SEQ_REST : v == 1 ? (int)SEQ_HOLD : v + 22;
            sq.d.note[t][su.cursor] = (uint8_t)n;
            if (v > 1) {
                su.lastnote = (uint8_t)n;
                if (!sq.playing) { sq.aud_note[t] = (uint8_t)n; sq.aud_syn[t]++; }
            }
        } else if (k == 2) sq.d.level[t] = (uint8_t)v;
        else su.cursor = (uint8_t)(v - 1);
    }
    if (!(su.page == SQ_TRACKS && k == 2) && !(su.page == SQ_SYNTH && k == 3)) su.dirty = 1;
    ui.redraw = 1;
}

/* 1 = knop afgehandeld; 0 = app.c doet wat hij altijd deed */
static int seq_button(int b)
{
    if (!su.page) {
        if (b == B_SEQ) {                           /* waar SEQ al iets deed, blijft dat zo */
            if (ui.page == P_DELAY || ui.page == P_ENV || ui.page == P_EDIT || ui.page == P_TUNE) return 0;
            seq_open(su.last);
            return 1;
        }
        if (b == B_PLAY && ui.page != P_DELAY && ui.page != P_REVERB) { seq_toggle_play(); return 1; }
        if (b == B_REC) { sq.want_play = 0; sq.stop_rev++; }    /* en daarna de gewone "alle noten uit" */
        return 0;
    }
    switch (b) {
    case B_SEQ: seq_open(su.page == SQ_SYNTH ? SQ_TRACKS : su.page + 1); break;
    case B_PLAY: seq_toggle_play(); break;
    case B_REC:
        if (su.page == SQ_TRACKS) { sq.want_play = 0; sq.stop_rev++; post(EV_PANIC, 0); }
        else su.rec = !su.rec;
        break;
    case B_SAVE: seq_save(); break;
    case B_OCTDN:
    case B_OCTUP: return 0;
    default: su.page = SQ_OFF; su.rec = 0; return 0;    /* een synthknop: terug naar die pagina */
    }
    ui.redraw = 1;
    return 1;
}

static void seq_encoder(int k, int d)
{
    if (k == EN_SELECT) {
        if (su.page == SQ_TRACKS) su.track = (uint8_t)((su.track + d + 80) % SEQ_TRACKS);
        else su.cursor = (uint8_t)((su.cursor + d + 160) % SEQ_STEPS);
    } else if (k == EN_ALGO) {
        if (su.page == SQ_TRACKS) su.track = (uint8_t)((su.track + d + 80) % SEQ_TRACKS);
        else if (su.page == SQ_DRUM) {
            su.inst = (uint8_t)((su.inst + d + 60) % D9_NINST);
            if (!sq.playing) sq.aud_drum[su.inst]++;
        } else su.track = (uint8_t)(1 + (su.track - 1 + d + 70) % SEQ_SYNTHS);
    } else seq_change(k - EN_K1, d);
    ui.redraw = 1;
}

static uint32_t seq_key_leds(uint32_t held)
{
    uint32_t m = held;
    int i;
    for (i = 0; i < SEQ_STEPS; i++) {
        int on;
        if (su.page == SQ_TRACKS) on = i < SEQ_TRACKS && !((sq.d.mute >> i) & 1);
        else {
            on = su.page == SQ_DRUM ? (sq.d.drum[su.inst] >> i) & 1 : sq.d.note[su.track - 1][i] != SEQ_REST;
            if (sq.playing && i == sq.step) on = !on;
        }
        if (on) m |= 1u << WHITE[i];
    }
    return m;
}

