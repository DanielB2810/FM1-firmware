/* Patch-indeling: de 128 bytes van CZ-101 ROM, RAM en SysEx. Alleen uint8_t, dus zonder padding. */
#pragma once
#include <stdint.h>
typedef struct { uint8_t rate, level; } cz_step_t;       /* bit7: omlaag resp. sustain */
typedef struct { uint8_t end; cz_step_t step[8]; } cz_env_t;
typedef struct { uint8_t value, scale; } cz_kf_t;        /* paneelwaarde 0..9 en tabelwaarde */
typedef struct {
    uint8_t wave[2];                                     /* golfvormregister MSB, LSB */
    cz_kf_t dca_kf, dcw_kf;
    cz_env_t env[3];                                     /* DCA, DCW, DCO */
} cz_line_t;
typedef struct {
    uint8_t pflag, detune_negative, detune_fine, detune_semi;
    uint8_t vib_wave, vib_delay[3], vib_rate[3], vib_depth[3];   /* [0] paneel, [1..2] woord LE */
    cz_line_t line[2];
} cz_patch_t;
_Static_assert(sizeof(cz_patch_t) == 128, "patch = 128 bytes");
enum { CZ_DCA, CZ_DCW, CZ_DCO };
enum { CZ_LINE_1, CZ_LINE_2, CZ_LINE_1_1, CZ_LINE_1_2 };
