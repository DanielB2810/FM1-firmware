/* Schermen en bediening van de sequencer en de drums. Onderdeel van app.c (gebruikt de functies daarvan).
 * Drie pagina's: TRACKS (mute), DRUMS (spoor 1) en SYNTH (spoor 2..8). */
#pragma once

enum { SQ_OFF, SQ_TRACKS, SQ_DRUM, SQ_SYNTH };

static const char *const INST[DRUM_NINST] = {"BD", "SD", "CP", "CH", "OH", "TM"};
static const uint8_t INST_GROUP[DRUM_NINST] = {DRUMG_BD, DRUMG_SD, DRUMG_CP, DRUMG_HH, DRUMG_HH, DRUMG_TM};
static const char *const DPAR_NAME[DRUM_NGROUP][4] = {
    {"TUNE", "PUNCH", "DECAY", "LEVEL"}, {"TUNE", "TONE", "SNAPPY", "LEVEL"}, {"TONE", "DECAY", "SPREAD", "LEVEL"},
    {"TONE", "CH DECAY", "OH DECAY", "LEVEL"}, {"TUNE", "DECAY", "PITCH", "LEVEL"}};
static const uint8_t WHITE[16] = PLAT_WHITE_KEYS;
static const uint8_t BLACK[11] = PLAT_BLACK_KEYS;

static struct {
    uint8_t page, last, track, inst, cursor, rec, dirty, lastnote, shown_step;
    uint8_t copy_arm;                   /* pattern (1..8) dat na nog eens REC overschreven wordt */
    uint32_t meter_t, shown_state, copy_t;
    uint8_t syn_last, shown_rec;        /* laatst gekozen synthspoor (1..7) */
    uint8_t rk, r_t, r_pat, r_step, r_n; /* vastgehouden opnametoets (+1), spoor, laatst geschreven stap, aantal HOLDs */
    uint32_t r_pos;
} su;

static void su_dirty(void) { su.dirty = 1; }

/* het pattern dat je ziet en bewerkt: het klinkende; gestopt meteen het gekozene */
static int view_pat(void) { return !sq.playing && sq.queued >= 0 ? sq.queued : sq.pat; }
static seq_pat_t *cur_pat(void) { return &sq.d.pat[view_pat()]; }

static uint32_t seq_shown_state(void)
{
    return (uint32_t)sq.pat | (uint32_t)(sq.queued + 1) << 4 | (uint32_t)sq.d.chain << 8
           | (uint32_t)sq.playing << 12 | (uint32_t)(sq.ext ? sq.ext_bpm : 0) << 16;
}

static void track_store(const uint8_t *p)
{
    memcpy(sq.d.tpatch[ed_t - 1], p, 128);
    sq.d.own |= (uint8_t)(1u << (ed_t - 1));
    su.dirty = 1;
}

static void track_preset(int t, int v)           /* andere preset: de eigen klank van het spoor vervalt */
{
    sq.d.own &= (uint8_t)~(1u << t);
    sq.d.preset[t] = (uint8_t)v;
    ui.has_undo = 0;
    su.dirty = 1;
    ui.redraw = 1;
}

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

static const uint8_t *seq_patch(int n) { return preset_patch(n); }

static const char *preset_name(int n)
{
    static char b[20];
    if (n < 32) return CZ_NAME[n];
    if (is_init(n)) return "INIT PATCH";
    b[0] = 0; cat(b, "USER "); cat(b, num(n - 31));
    return b;
}

static void seq_tempo_to_delay(void)
{
    if (sq.playing && sq.ext) return;               /* dan volgt de delay de MIDI clock */
    beat = RATE * 60u / sq.d.bpm;
    fx_dirty = 1;
}

static void seq_toggle_play(void)
{
    if (!sq.want_play) sq.count_req = su.rec && !sq.playing;    /* REC aan: eerst 2 maten aftellen */
    sq.want_play = !sq.want_play;
    if (sq.want_play) seq_tempo_to_delay();
    ui.redraw = 1;
}

_Static_assert(sizeof(seq_data_t) <= PLAT_STORE_MAX, "patronen passen in een object");

static void seq_load(void)
{
    const int n = plat_store_load(OBJ_SEQ, &sq.d, sizeof sq.d);
    if (n == (int)sizeof(seq_data_v2_t) && sq.d.magic == SEQ_MAGIC_V2) {       /* patroon van v2.0.0 */
        seq_data_v2_t old;
        memcpy(&old, &sq.d, sizeof old);
        seq_from_v2(&sq.d, &old);
        if (!seq_data_valid(&sq.d)) seq_defaults(&sq.d);
    } else if (n != (int)sizeof sq.d || !seq_data_valid(&sq.d))
        seq_defaults(&sq.d);
    su.track = 0; su.lastnote = 48; su.last = SQ_TRACKS; su.page = SQ_OFF; su.rec = su.dirty = 0;
    su.copy_arm = 0;
    su.syn_last = 1; su.rk = 0; su.shown_rec = 0;
}

static void seq_save(void)
{
    sq.d.cur = (uint8_t)view_pat();
    /* de chorus is globaal: een veranderde stand gaat ook mee */
    if (memcmp(&set.cho, &cho_stored, sizeof cho_stored) && plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0)
        cho_stored = set.cho;
    if (plat_store_save(OBJ_SEQ, &sq.d, sizeof sq.d) == 0) { su.dirty = 0; app_say("SEQ", "SAVED"); }
    else app_say("SAVE", "FAILED");
}

static void select_pat(int v)
{
    sq.queued = (int8_t)(sq.playing && v == sq.pat ? -1 : v);
    su.copy_arm = 0;
    ui.redraw = 1;
}

/* REC op TRACKS: huidig pattern naar het volgende. Staat daar al iets anders, dan eerst bevestigen. */
static void copy_pat(void)
{
    static const seq_pat_t EMPTY;
    const int from = view_pat(), to = from + 1;
    char m[12] = "P";
    if (to >= SEQ_PATTERNS) { app_say("P8", "IS DE LAATSTE"); return; }
    cat(m, num(to + 1));
    if (memcmp(&sq.d.pat[to], &EMPTY, sizeof EMPTY) && memcmp(&sq.d.pat[to], &sq.d.pat[from], sizeof EMPTY)
        && !(su.copy_arm == to + 1 && plat_ms() - su.copy_t < 2000u)) {
        su.copy_arm = (uint8_t)(to + 1);
        su.copy_t = plat_ms();
        cat(m, " BEZET");
        app_say(m, "NOG EENS REC");
        return;
    }
    memcpy(&sq.d.pat[to], &sq.d.pat[from], sizeof EMPTY);
    select_pat(to);                                 /* meteen verder werken aan de kopie */
    su.dirty = 1;
    app_say("COPY NAAR", m);
}

static void seq_open(int page)
{
    su.page = su.last = (uint8_t)page;
    ed_t = 0;                                       /* in de sequencer: PRESET hoort weer bij de live patch */
    ui.has_undo = 0;                                /* REC blijft aan, ook op TRACKS (daar is de knop COPY) */
    if (page == SQ_DRUM) su.track = 0;
    if (page == SQ_SYNTH && !su.track) su.track = 1;
    ui.redraw = 1;
}

/* noot in een stap zetten (stap-opname) en laten horen */
static void seq_put_note(int note)
{
    const int t = su.track - 1;
    int st = su.cursor, p = view_pat();
    if (sq.playing) seq_record_pos(&sq, &p, &st);   /* live opnemen: de dichtstbijzijnde stap */
    sq.d.pat[p].note[t][st] = (uint8_t)note;
    su.lastnote = (uint8_t)note;
    if (!sq.playing || st == sq.step) { sq.aud_note[t] = (uint8_t)note; sq.aud_syn[t]++; }
    if (!sq.playing) su.cursor = (uint8_t)((st + 1) % SEQ_STEPS);
    su.dirty = 1;
}

/* ------------------------------------------------------------ live opnemen */
static int rec_track(void) { return (su.track ? su.track : su.syn_last) - 1; }    /* synthspoor 0..6 */

/* Waar valt een noot die nu wordt gespeeld? 0 = niet opnemen. Telt ook de laatste halve stap van het aftellen mee
 * (een iets te vroege eerste noot komt op stap 1). pos loopt door over de patterns heen. */
static int rec_where(int *pat, int *st, uint32_t *pos)
{
    if (!su.rec) return 0;
    if (sq.playing) {
        uint32_t n;
        do {
            n = sq.nstep;
            seq_record_pos(&sq, pat, st);
            *pos = n + (sq.acc > sq.len / 2);
        } while (n != sq.nstep);
        return 1;
    }
    if (seq_count_early(&sq)) { *pat = view_pat(); *st = 0; *pos = 1; return 1; }
    return 0;
}

/* toets losgelaten (of vervangen): het spoor is weer vrij; een oude HOLD erachter zou de noot verlengen */
static void rec_release(void)
{
    if (!su.rk) return;
    su.rk = 0;
    sq.held = 0;
    {
        const int st = (su.r_step + 1) % SEQ_STEPS;
        const int p = st ? su.r_pat : (int32_t)(sq.nstep - su.r_pos) > 0 ? sq.pat : seq_next_pat(&sq);
        if (sq.d.pat[p].note[su.r_t][st] == SEQ_HOLD) sq.d.pat[p].note[su.r_t][st] = SEQ_REST;
    }
    if (su.page) ui.redraw = 1;
}

static void rec_cancel(void) { rec_release(); su.rec = 0; }

/* noot op spoor t opnemen; mon = je hoort hem via het spoor zelf (pagina SYNTH), anders via het live geluid */
static void rec_note(int t, int note, int key, int mon)
{
    int p, st;
    uint32_t pos;
    if (!su.rec) return;
    rec_release();                                  /* sporen zijn monofoon: de laatste toets telt */
    if (!rec_where(&p, &st, &pos)) return;
    sq.skip_t = -1;
    sq.mon = (uint8_t)(mon ? 1u << t : 0u);
    sq.held = (uint8_t)(1u << t);
    if (!sq.playing || (int32_t)(pos - sq.nstep) > 0) {    /* stap komt nog: niet dubbel laten aanslaan */
        sq.skip_step = (uint8_t)st;
        sq.skip_mon = (uint8_t)mon;
        sq.skip_t = (int8_t)t;
    }
    sq.d.pat[p].note[t][st] = (uint8_t)note;
    su.lastnote = (uint8_t)note;
    su.rk = (uint8_t)(key + 1);
    su.r_t = (uint8_t)t; su.r_pat = (uint8_t)p; su.r_step = (uint8_t)st; su.r_pos = pos; su.r_n = 0;
    su.dirty = 1;
    if (su.page) ui.redraw = 1;
}

/* elke ronde van de hoofdlus: zolang de toets vastzit komen er HOLD-stappen bij */
static void rec_update(uint32_t keys)
{
    int p, st;
    uint32_t pos;
    if (su.track) su.syn_last = su.track;
    if (!su.rk) return;
    if (!su.rec || !sq.want_play) { rec_release(); return; }
    if (sq.playing && rec_where(&p, &st, &pos))
        while (su.r_n < SEQ_STEPS - 1 && (int32_t)(pos - su.r_pos) > 1) {
            su.r_step = (uint8_t)((su.r_step + 1) % SEQ_STEPS);
            if (!su.r_step) su.r_pat = sq.pat;
            sq.d.pat[su.r_pat].note[su.r_t][su.r_step] = SEQ_HOLD;
            su.r_pos++; su.r_n++;
            su.dirty = 1;
            if (su.page) ui.redraw = 1;
        }
    if (!(keys & 1u << (su.rk - 1))) rec_release();
}

/* REC: opname aan of uit, op elke pagina behalve TRACKS */
static void rec_toggle(void)
{
    su.rec = !su.rec;
    sq.metro = su.rec;                              /* meteen, ook als PLAY in dezelfde ronde komt */
    if (su.rec) {
        if (!su.page) {                             /* synthpagina: nooit per ongeluk op de drums */
            char m[10] = "SPOOR ";
            if (!su.track) su.track = su.syn_last;
            cat(m, num(su.track + 1));
            app_say("REC >", m);
        }
    } else {
        rec_release();
        if (!sq.playing) {
            if (!su.page || sq.counting || sq.count_req) sq.want_play = 0;          /* ook: aftellen afbreken */
            if (!su.page) { sq.stop_rev++; post(EV_PANIC, 0); }     /* gestopt: REC uit = alle noten uit */
        }
    }
}

/* 1 = de sequencer gebruikt de toets; 0 = gewoon live spelen */
static int seq_key(int k)
{
    const int w = key_index(WHITE, 16, k), b = key_index(BLACK, 11, k);
    seq_pat_t *pat = cur_pat();
    if (su.page == SQ_TRACKS) {
        if (w < 0 || w >= SEQ_TRACKS) return 0;
        sq.d.mute ^= (uint8_t)(1u << w);
        su.track = (uint8_t)w;
    } else if (su.page == SQ_DRUM) {
        if (w >= 0) {
            pat->drum[su.inst] ^= (uint16_t)(1u << w);
            su.cursor = (uint8_t)w;
        } else if (b >= 0 && b < DRUM_NINST) {
            su.inst = (uint8_t)b;
            if (su.rec) {                           /* zwarte toets: slaan en opnemen */
                int st = su.cursor, p = view_pat();
                uint32_t pos;
                if (sq.want_play && !rec_where(&p, &st, &pos)) {    /* aftellen: alleen horen */
                    sq.aud_drum[b]++;
                    return 1;
                }
                sq.d.pat[p].drum[b] |= (uint16_t)(1u << st);
                if (!sq.want_play || (sq.playing && st == sq.step)) sq.aud_drum[b]++;
                if (!sq.want_play) su.cursor = (uint8_t)((st + 1) % SEQ_STEPS);
            } else
                sq.d.dmute ^= (uint8_t)(1u << b);
        } else return 0;
    } else {
        const int t = su.track - 1;
        if (su.rec && !sq.want_play) seq_put_note(53 + k + 12 * set.octave);     /* stap voor stap */
        else if (su.rec) {                          /* live: horen via het spoor */
            const int note = 53 + k + 12 * set.octave;
            rec_note(t, note, k, 1);
            sq.aud_note[t] = (uint8_t)note;
            sq.aud_syn[t]++;
        }
        else if (w >= 0) {
            su.cursor = (uint8_t)w;
            if (pat->note[t][w] == SEQ_REST) {
                pat->note[t][w] = su.lastnote;
                if (!sq.playing) { sq.aud_note[t] = su.lastnote; sq.aud_syn[t]++; }
            } else pat->note[t][w] = SEQ_REST;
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
        const int t = su.track;
        if (k == 0) p = sq.playing && sq.ext ? (param_t){"BPM (EXT)", sq.ext_bpm ? sq.ext_bpm : sq.d.bpm, 0, 255, 0}
                                             : (param_t){"BPM", sq.d.bpm, 60, 200, 0};
        else if (k == 1) p = (param_t){"TRK LEVEL", sq.d.level[t], 0, 99, 0};
        else if (k == 2) p = (param_t){"DLY SEND", sq.d.dly[t], 0, 100, send_text(sq.d.dly[t])};
        else p = (param_t){"REV SEND", sq.d.rev[t], 0, 100, send_text(sq.d.rev[t])};
    } else if (su.page == SQ_DRUM) {
        const int g = INST_GROUP[su.inst];
        p = (param_t){DPAR_NAME[g][k], sq.d.dpar[g][k], 0, 99, 0};
    } else {
        const int t = su.track - 1, n = cur_pat()->note[t][su.cursor];
        if (k == 0) {
            static char name[24];
            name[0] = 0; cat(name, preset_name(sq.d.preset[t]));
            if ((sq.d.own >> t) & 1) cat(name, "*");
            p = (param_t){"PRESET", sq.d.preset[t], 0, SEQ_PRESETS - 1, name};
        } else if (k == 1)                          /* -, HOLD, C1..C7 */
            p = (param_t){"NOTE", n == SEQ_REST ? 0 : n == SEQ_HOLD ? 1 : n - 22, 0, 74, note_name(n)};
        else if (k == 2) p = (param_t){"LEVEL", sq.d.level[su.track], 0, 99, 0};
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
        if (k == 0) {
            if (sq.playing && sq.ext) return;       /* het tempo komt van de DAW */
            sq.d.bpm = (uint8_t)v; seq_tempo_to_delay();
        }
        else if (k == 1) sq.d.level[su.track] = (uint8_t)v;
        else if (k == 2) sq.d.dly[su.track] = (uint8_t)v;
        else sq.d.rev[su.track] = (uint8_t)v;
    } else if (su.page == SQ_DRUM) {
        sq.d.dpar[INST_GROUP[su.inst]][k] = (uint8_t)v;
        sq.par_rev++;
        if (!sq.playing) sq.aud_drum[su.inst]++;    /* gestopt: meteen horen */
    } else {
        if (k == 0) track_preset(t, v);
        else if (k == 1) {
            const int n = v == 0 ? (int)SEQ_REST : v == 1 ? (int)SEQ_HOLD : v + 22;
            cur_pat()->note[t][su.cursor] = (uint8_t)n;
            if (v > 1) {
                su.lastnote = (uint8_t)n;
                if (!sq.playing) { sq.aud_note[t] = (uint8_t)n; sq.aud_syn[t]++; }
            }
        } else if (k == 2) sq.d.level[su.track] = (uint8_t)v;
        else su.cursor = (uint8_t)(v - 1);
    }
    if (!(su.page == SQ_SYNTH && k == 3)) su.dirty = 1;
    ui.redraw = 1;
}

/* 1 = knop afgehandeld; 0 = app.c doet wat hij altijd deed */
static int seq_button(int b)
{
    if (!su.page) {
        if (b == B_REC) { rec_toggle(); ui.redraw = 1; return 1; }
        if (b == B_SEQ) {                           /* waar SEQ al iets deed, blijft dat zo */
            if (ui.page == P_DELAY || ui.page == P_ENV || ui.page == P_EDIT || ui.page == P_TUNE) return 0;
            seq_open(su.last);
            return 1;
        }
        if (b == B_PLAY && ui.page != P_DELAY && ui.page != P_REVERB && ui.page != P_CHORUS) { seq_toggle_play(); return 1; }
        return 0;
    }
    switch (b) {
    case B_SEQ: seq_open(su.page == SQ_SYNTH ? SQ_TRACKS : su.page + 1); break;
    case B_PLAY: seq_toggle_play(); break;
    case B_REC:
        if (su.page == SQ_TRACKS) copy_pat();
        else rec_toggle();
        break;
    case B_SAVE: seq_save(); break;
    case B_OCTDN:
    case B_OCTUP:
        if (su.page != SQ_TRACKS) return 0;         /* op TRACKS: chain OFF, 1..8 */
        if (b == B_OCTUP && sq.d.chain < SEQ_PATTERNS) { sq.d.chain++; su.dirty = 1; }
        if (b == B_OCTDN && sq.d.chain) { sq.d.chain--; su.dirty = 1; }
        break;
    default:                                        /* een synthknop: terug naar die pagina */
        /* speelt de sequencer en is een synthspoor gekozen, dan werken de synthpagina's daarop */
        ed_t = sq.want_play ? su.track : 0;
        ui.has_undo = 0;
        su.page = SQ_OFF;
        return 0;
    }
    ui.redraw = 1;
    return 1;
}

static void seq_encoder(int k, int d)
{
    if (k == EN_SELECT) {
        if (su.page == SQ_TRACKS)
            select_pat(((sq.queued >= 0 ? sq.queued : sq.pat) + d + SEQ_PATTERNS * 16) % SEQ_PATTERNS);
        else su.cursor = (uint8_t)((su.cursor + d + 160) % SEQ_STEPS);
    } else if (k == EN_ALGO) {
        if (su.page == SQ_TRACKS) su.track = (uint8_t)((su.track + d + 80) % SEQ_TRACKS);
        else if (su.page == SQ_DRUM) {
            su.inst = (uint8_t)((su.inst + d + 60) % DRUM_NINST);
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
            on = su.page == SQ_DRUM ? (cur_pat()->drum[su.inst] >> i) & 1 : cur_pat()->note[su.track - 1][i] != SEQ_REST;
            if (sq.playing && i == sq.step) on = !on;
        }
        if (on) m |= 1u << WHITE[i];
    }
    return m;
}

