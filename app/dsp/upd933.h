/* NEC uPD933 kern, naar MAME upd933.cpp. license:BSD-3-Clause, copyright-holders: Devin Acker */
#pragma once
#include <stdint.h>
#define CZ_CHIP_RATE 40000u
typedef struct { uint32_t rate, target, current; uint8_t direction, sustain; } cz_cenv_t;
typedef struct {
    uint32_t position, step;
    uint16_t pitch, dcw_limit;
    int16_t pm_level;
    uint8_t wave[2], window, ring_mod, pitch_mod, mute_other;
    cz_cenv_t env[3];                       /* DCA, DCW, DCO */
} cz_cvoice_t;
typedef struct {
    cz_cvoice_t v[8];
    uint32_t irq;                           /* DCA 0..7, DCW 8..15, DCO 16..23 */
    uint32_t sample_count;
    uint16_t lfsr;
    int16_t last_sample;
    int16_t dcw_bias;                       /* knop "timbre" (niet op de CZ-101); 0 = origineel */
} upd933_t;
void    upd933_init(upd933_t *c);
void    upd933_write(upd933_t *c, uint8_t reg, uint16_t value);
int16_t upd933_render(upd933_t *c);
