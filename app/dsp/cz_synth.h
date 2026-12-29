/* Stemlaag: port van de CZ-101 v2-firmwareroutines (envelopes, key follow, LFO, portamento, bend). */
#pragma once
#include "cz_patch.h"
#include "upd933.h"
typedef struct {
    uint8_t note, pending_note, step[3], sustain_pending, sustained, target_note, dca_kf, dcw_kf, line;
    uint8_t active, held, retrigger, paired, pedal, played, gliding, glide_down;
    int32_t target, current, from;          /* toonhoogte in 8.8 halve tonen */
    uint32_t glide_acc, glide_inc, glide_dist, age;
    uint16_t written;                       /* laatst naar de chip geschreven */
} cz_voice_t;
typedef struct {
    upd933_t chip;
    cz_patch_t patch;
    cz_voice_t voice[8];
    uint16_t wave_reg[8];
    uint32_t clock, tick_acc;
    /* uitvoering (niet in de patch) */
    uint8_t bend_range, porta_on, porta_time, solo, vib_on, pedal;
    int32_t bend;                           /* 8.8, met teken */
    uint8_t bend_mag, bend_neg;
    /* LFO */
    uint16_t lfo_delay, lfo_phase, lfo_out;
    uint8_t lfo_neg, lfo_used;
    uint8_t stack[8], stack_n;              /* solo: ingedrukte noten */
} cz_synth_t;
void    cz_init(cz_synth_t *s);
void    cz_set_patch(cz_synth_t *s, const uint8_t bytes[128]);
void    cz_apply_waves(cz_synth_t *s);      /* na het bewerken van golfvorm of ring/noise */
void    cz_note_on(cz_synth_t *s, uint8_t note);
void    cz_note_off(cz_synth_t *s, uint8_t note);
void    cz_pitch_bend(cz_synth_t *s, uint32_t value14);
void    cz_set_bend_range(cz_synth_t *s, int semitones);
void    cz_pedal(cz_synth_t *s, int down);
void    cz_all_off(cz_synth_t *s);
int16_t cz_render(cz_synth_t *s);           /* één sample op 40 kHz */
