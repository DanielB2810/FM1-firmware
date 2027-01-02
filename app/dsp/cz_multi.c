/* upd933.c en cz_synth.c blijven ongewijzigd: ze worden hier nog eens ingelezen (met andere namen
 * voor de publieke functies) om bij voice_sample(), tick() en service_irq() te kunnen.
 * De ongebruikte kopieën haalt de linker weg (-ffunction-sections). */
#include "cz_multi.h"
#include "cz_libc.h"

#define upd933_init   czm_u_init
#define upd933_write  czm_u_write
#define upd933_render czm_u_render
#include "upd933.c"
#undef upd933_init
#undef upd933_write
#undef upd933_render

#define cz_init           czm_init
#define cz_set_patch      czm_set_patch
#define cz_apply_waves    czm_apply_waves
#define cz_note_on        czm_note_on
#define cz_note_off       czm_note_off
#define cz_pitch_bend     czm_pitch_bend
#define cz_set_bend_range czm_set_bend_range
#define cz_pedal          czm_pedal
#define cz_all_off        czm_all_off
#define cz_render         czm_render
#include "cz_synth.c"

/* een stem waar niets meer beweegt: overslaan geeft dezelfde uitgang als uitrekenen */
static inline int settled(const cz_cvoice_t *v)
{
    const cz_cenv_t *a = &v->env[0], *w = &v->env[1], *o = &v->env[2];
    return !(a->current | a->target) && a->sustain
           && w->sustain && w->current == w->target
           && o->sustain && o->current == o->target && !v->mute_other && (v->pitch_mod & 3) != 2;
}

/* wat een stille stem toch nog doet: de gedeelde ruisgenerator doorschuiven (ruismodulatie) */
static inline void idle_voice(upd933_t *u, int n)
{
    cz_cvoice_t *v = &u->v[n];
    u->last_sample = 0;
    if (!(u->sample_count & 7)) {
        int16_t pm = 0;
        if ((v->pitch_mod & 3) == 3) {
            u->lfsr = (uint16_t)((u->lfsr >> 1) ^ (-(u->lfsr & 1) & 0xB400));
            pm = (u->lfsr & 1) ? (32 << 9) : 0;
        }
        if (pm != v->pm_level) { v->pm_level = pm; update_pitch_step(u, n); }
    }
    v->position += v->step;
}

int cz_multi_quiet(const cz_synth_t *s, uint32_t voice_mask)
{
    int n;
    for (n = 0; n < 8; n++)
        if ((voice_mask & (1u << n)) && (s->voice[n].active || s->voice[n].held || !settled(&s->chip.v[n]))) return 0;
    return 1;
}

int16_t cz_multi_sample(cz_synth_t *s, uint32_t voice_mask)
{
    static const uint8_t order[8] = {5, 0, 7, 2, 1, 4, 3, 6};
    const int count = voice_mask == 0x21u ? 2 : 8;     /* een spoor: alleen de eerste twee van de rij */
    upd933_t *c = &s->chip;
    int32_t mix = 0;
    int i;
    s->tick_acc += 1000;
    if (s->tick_acc >= TICK_PERIOD) { s->tick_acc -= TICK_PERIOD; tick(s); }
    for (i = 0; i < count; i++) {
        const int n = order[i];
        if (!(voice_mask & (1u << n))) c->last_sample = 0;     /* nooit gebruikt (spoor: monofoon) */
        else if (settled(&c->v[n])) idle_voice(c, n);
        else mix += voice_sample(c, n);
    }
    ++c->sample_count;
    if (mix > 32767) mix = 32767;
    if (mix < -32768) mix = -32768;
    if (c->irq) service_irq(s);
    return (int16_t)mix;
}
