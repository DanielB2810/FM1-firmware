/* Paneelwaarden (0..99) <-> patchbytes, met de formules van de CZ-101-firmware. */
#pragma once
#include "cz_patch.h"
int      cz_rate_byte(int env, int v);       /* zonder richtingsbit */
int      cz_level_byte(int env, int v);      /* zonder sustainbit */
int      cz_rate_value(int env, int b);
int      cz_level_value(int env, int b);
void     cz_env_directions(cz_env_t *e);     /* richtingsbits opnieuw uit de niveaus */
int      cz_wave_get(const cz_line_t *l, int second);        /* 1..8, 0 = geen tweede */
void     cz_wave_set(cz_line_t *l, int w1, int w2);
void     cz_kf_set(cz_kf_t *k, int which, int v);            /* which: CZ_DCA / CZ_DCW */
void     cz_vib_set(cz_patch_t *p, int delay, int rate, int depth);
int      cz_syx_parse(const uint8_t *d, uint32_t n, uint8_t out[128]);   /* 1 = gelukt */
