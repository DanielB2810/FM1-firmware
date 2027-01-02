/* 8 sporen, 16 stappen: spoor 1 = synthetische drumkit, spoor 2..8 = zeven monofone CZ-101-sporen met elk een
 * eigen patch. De sporen en het live toetsenbord delen samen 8 stemmen.
 * De hoofdlus schrijft alleen in d en in de tellers onder "verzoeken"; al het andere is van de audio. */
#pragma once
#include "dsp/cz_multi.h"
#include "dsp/drum_synth.h"

#define SEQ_STEPS 16
#define SEQ_SYNTHS 7
#define SEQ_TRACKS (1 + SEQ_SYNTHS)
#define SEQ_VOICES 8
#define SEQ_VOICES_FX 6            /* delay of reverb in gebruik: 6 stemmen, ook voor het toetsenbord */
#define SEQ_VOICES_MIN 4            /* ondergrens van het vangnet bij overbelasting */
#define SEQ_REST 0u
#define SEQ_HOLD 255u               /* vorige noot aanhouden */
#define SEQ_MAGIC 0x53455133u      /* v2.1: 8 patterns, sends per spoor, eigen spoorklank */
#define SEQ_MAGIC_V2 0x53455132u   /* v2.0.0: wordt bij het laden omgezet */
#define SEQ_PRESETS 40
#define SEQ_PATTERNS 8
#define SEQ_CLOCKS 6                /* MIDI clocks per 16e (24 ppqn) */
#define SEQ_CLOCK_LOST 22050u       /* zo lang geen clock: de externe clock is weg */

typedef struct {
    uint16_t drum[DRUM_NINST];
    uint8_t note[SEQ_SYNTHS][SEQ_STEPS];
} seq_pat_t;

typedef struct {
    uint32_t magic;
    uint8_t bpm, chain, mute, dmute;                /* mute: bit 0 = drums, bit 1..7 = synth; dmute: per instrument */
    uint8_t cur, own;                               /* own bit t: synthspoor t heeft een bewerkte klank (tpatch) */
    uint8_t preset[SEQ_SYNTHS];
    uint8_t level[SEQ_TRACKS];                      /* [0] = drums */
    uint8_t dly[SEQ_TRACKS], rev[SEQ_TRACKS];       /* send 0..100 % */
    int8_t timbre[SEQ_SYNTHS];
    uint8_t dpar[DRUM_NGROUP][4];
    seq_pat_t pat[SEQ_PATTERNS];
    uint8_t tpatch[SEQ_SYNTHS][128];
} seq_data_t;

typedef struct {                                    /* indeling van v2.0.0 */
    uint32_t magic;
    uint8_t bpm, rev_send, mute, dmute;
    uint16_t drum[DRUM_NINST];
    uint8_t note[SEQ_SYNTHS][SEQ_STEPS];
    uint8_t preset[SEQ_SYNTHS], level[SEQ_SYNTHS];
    uint8_t dpar[DRUM_NGROUP][4];
} seq_data_v2_t;

typedef struct {
    seq_data_t d;
    /* verzoeken van de hoofdlus */
    volatile uint8_t want_play;
    volatile uint8_t aud_drum[DRUM_NINST];            /* tellers: een verhoging = een slag */
    volatile uint8_t aud_syn[SEQ_SYNTHS], aud_note[SEQ_SYNTHS];
    volatile uint8_t par_rev, patch_rev, stop_rev;
    volatile int8_t queued;                         /* gekozen pattern dat nog moet ingaan; -1 = geen */
    volatile uint8_t metro;                         /* metronoom: REC staat aan */
    volatile uint8_t count_req;                     /* PLAY met REC aan: eerst 2 maten aftellen */
    volatile uint8_t held, mon;                     /* bit t: live-opname houdt spoor t vast; mon: je hoort het via dat spoor */
    volatile int8_t skip_t;                         /* net opgenomen noot: spoor en stap die niet nog eens aanslaan */
    volatile uint8_t skip_step, skip_mon;
    volatile int32_t live_d, live_r;                /* sends van het live toetsenbord, Q7 */
    /* audio */
    volatile uint8_t pat;                           /* klinkende pattern */
    volatile uint8_t ext;                           /* 1 = stappen volgen de MIDI clock */
    volatile uint16_t ext_bpm;
    uint32_t ext_len, now, mark, pos, stop_pos, clk_age, start_age;
    uint16_t mq[16];                                /* binnengekomen realtime: status | poort << 8 */
    uint8_t mq_n, port, marked, first, clk_got, clk_k, local_wait;
    uint8_t out_start, out_stop, out_clocks;        /* te versturen MIDI (de app haalt ze op) */
    int32_t dsend[SEQ_TRACKS], rsend[SEQ_TRACKS];   /* Q7 */
    int32_t dgain;                                  /* drumniveau, Q7 */
    uint32_t click_env, click_ph, click_inc;
    uint8_t bus_on;                                 /* iets stuurt naar delay of reverb */
    volatile uint8_t playing, step;
    volatile uint8_t counting;                      /* aftellen: 0 = niet, 1 of 2 = de maat */
    volatile uint32_t nstep;                        /* gespeelde stappen sinds de start */
    uint32_t c_acc, m_acc;                          /* klok van het aftellen en van de losse metronoom */
    uint8_t c_step, m_step, free_on;
    cz_synth_t syn[SEQ_SYNTHS];
    drum_t drum;
    cz_synth_t *live;
    const uint8_t *(*patch_of)(int preset);
    uint32_t acc, len, order, age[SEQ_SYNTHS], aud_left[SEQ_SYNTHS];
    int32_t gain[SEQ_SYNTHS], send;
    uint8_t applied[SEQ_SYNTHS], seen_drum[DRUM_NINST], seen_syn[SEQ_SYNTHS];
    uint8_t seen_par, seen_patch, seen_stop, seen_bpm, seen_mute, gate, busy;
    uint8_t alive;                                  /* bit t: spoor t moet gerenderd worden */
    uint8_t live_alive;                             /* het live toetsenbord ook */
    uint8_t budget;                                 /* vangnet: 8, bij overbelasting minder */
    uint8_t limit;                                  /* stemmen nu toegestaan: budget, met delay/reverb hooguit 6 */
    uint16_t calm;                                  /* blokken sinds de laatste overbelasting */
} seq_t;

void    seq_defaults(seq_data_t *d);
int     seq_data_valid(const seq_data_t *d);
void    seq_init(seq_t *s, cz_synth_t *live, const uint8_t *(*patch_of)(int));
void    seq_reset(seq_t *s);                        /* direct stil en gestopt */
int     seq_block(seq_t *s);                        /* begin van elk audioblok; 1 = sequencer klinkt */
void    seq_tick(seq_t *s);                         /* per uitgangssample (44,1 kHz) */
void    seq_synth_frame(seq_t *s, int32_t out[3]);  /* live + sporen op 40 kHz: droog, delay-bus, reverb-bus */
int32_t seq_click(seq_t *s);                        /* metronoom, per uitgangssample; hoort droog gemixt */
void    seq_midi(seq_t *s, uint8_t status, int port);       /* 0xF8 / FA / FB / FC, uit de audio-context */
void    seq_from_v2(seq_data_t *d, const seq_data_v2_t *o); /* v2.0.0-patroon wordt pattern 1 */
void    seq_record_pos(const seq_t *s, int *pat, int *step); /* dichtstbijzijnde stap (live opnemen) */
void    seq_metro(seq_t *s);                        /* per uitgangssample: metronoom terwijl de sequencer stilstaat */
int     seq_count_early(const seq_t *s);            /* 1 = laatste halve stap van het aftellen */
int     seq_next_pat(const seq_t *s);               /* het pattern na stap 16 */
int     seq_voices(const seq_t *s);                 /* stemmen in gebruik, live + sporen */
void    seq_overload(seq_t *s);                     /* het audioblok was bijna te laat: sporen geven stemmen op */
