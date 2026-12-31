/* 8 sporen, 16 stappen: spoor 1 = 909-drumkit, spoor 2..8 = zeven monofone CZ-101-sporen met elk een
 * eigen patch. De sporen en het live toetsenbord delen samen 8 stemmen.
 * De hoofdlus schrijft alleen in d en in de tellers onder "verzoeken"; al het andere is van de audio. */
#pragma once
#include "dsp/cz_multi.h"
#include "dsp/drum_909.h"

#define SEQ_STEPS 16
#define SEQ_SYNTHS 7
#define SEQ_TRACKS (1 + SEQ_SYNTHS)
#define SEQ_VOICES 8
#define SEQ_VOICES_MIN 4            /* ondergrens van het vangnet bij overbelasting */
#define SEQ_REST 0u
#define SEQ_HOLD 255u               /* vorige noot aanhouden */
#define SEQ_MAGIC 0x53455132u
#define SEQ_PRESETS 40

typedef struct {
    uint32_t magic;
    uint8_t bpm, rev_send, mute, dmute;             /* mute: bit 0 = drums, bit 1..7 = synth; dmute: per instrument */
    uint16_t drum[D9_NINST];
    uint8_t note[SEQ_SYNTHS][SEQ_STEPS];
    uint8_t preset[SEQ_SYNTHS], level[SEQ_SYNTHS];
    uint8_t dpar[D9_NGROUP][4];
} seq_data_t;

typedef struct {
    seq_data_t d;
    /* verzoeken van de hoofdlus */
    volatile uint8_t want_play;
    volatile uint8_t aud_drum[D9_NINST];            /* tellers: een verhoging = een slag */
    volatile uint8_t aud_syn[SEQ_SYNTHS], aud_note[SEQ_SYNTHS];
    volatile uint8_t par_rev, patch_rev, stop_rev;
    /* audio */
    volatile uint8_t playing, step;
    cz_synth_t syn[SEQ_SYNTHS];
    drum909_t drum;
    cz_synth_t *live;
    const uint8_t *(*patch_of)(int preset);
    uint32_t acc, len, order, age[SEQ_SYNTHS], aud_left[SEQ_SYNTHS];
    int32_t gain[SEQ_SYNTHS], send;
    uint8_t applied[SEQ_SYNTHS], seen_drum[D9_NINST], seen_syn[SEQ_SYNTHS];
    uint8_t seen_par, seen_patch, seen_stop, seen_bpm, seen_mute, gate, busy;
    uint8_t alive;                                  /* bit t: spoor t moet gerenderd worden */
    uint8_t live_alive;                             /* het live toetsenbord ook */
    uint8_t budget;                                 /* stemmen nu toegestaan: 8, bij overbelasting minder */
    uint16_t calm;                                  /* blokken sinds de laatste overbelasting */
} seq_t;

void    seq_defaults(seq_data_t *d);
int     seq_data_valid(const seq_data_t *d);
void    seq_init(seq_t *s, cz_synth_t *live, const uint8_t *(*patch_of)(int));
void    seq_reset(seq_t *s);                        /* direct stil en gestopt */
int     seq_block(seq_t *s);                        /* begin van elk audioblok; 1 = sequencer klinkt */
void    seq_tick(seq_t *s);                         /* per uitgangssample (44,1 kHz) */
int16_t seq_synth_sample(seq_t *s);                 /* live + sporen, op 40 kHz */
int     seq_voices(const seq_t *s);                 /* stemmen in gebruik, live + sporen */
void    seq_overload(seq_t *s);                     /* het audioblok was bijna te laat: sporen geven stemmen op */
