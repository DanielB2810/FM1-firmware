/* Rendert een cz_synth_t en slaat stilgevallen stemmen over, zodat meerdere instanties
 * (een per sequencerspoor) samen niet meer kosten dan de 8 stemmen van een CZ-101. */
#pragma once
#include "cz_synth.h"
int16_t cz_multi_sample(cz_synth_t *s, uint32_t voice_mask);   /* een sample op 40 kHz */
int     cz_multi_quiet(const cz_synth_t *s, uint32_t voice_mask);  /* 1 = niets meer te rekenen */
