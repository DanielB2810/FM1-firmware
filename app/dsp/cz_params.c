#include "cz_params.h"
int cz_rate_byte(int env, int v)
{
    if (env == CZ_DCA) return v * 119 / 99;
    if (env == CZ_DCW) return v * 119 / 99 + 8;
    return v * 127 / 99;
}
int cz_level_byte(int env, int v)
{
    if (env == CZ_DCA) return v ? v + 28 : 0;
    if (env == CZ_DCW) return v * 127 / 99;
    return v < 64 ? v : v + 4;
}
static int to99(int b) { return b <= 0 ? 0 : b >= 127 ? 99 : b * 99 / 127 + 1; }
int cz_rate_value(int env, int b)
{
    b &= 0x7f;
    if (env == CZ_DCO) return to99(b);
    if (env == CZ_DCW) b -= 8;
    if (b <= 0) return 0;
    return b >= 119 ? 99 : b * 99 / 119 + 1;
}
int cz_level_value(int env, int b)
{
    b &= 0x7f;
    if (env == CZ_DCA) return b > 28 ? b - 28 : 0;
    if (env == CZ_DCW) return to99(b);
    return b < 64 ? b : b - 4;
}
void cz_env_directions(cz_env_t *e)
{
    int prev = 0, i;
    for (i = 0; i < 8; i++) {
        int l = e->step[i].level & 0x7f;
        e->step[i].rate = (uint8_t)((e->step[i].rate & 0x7f) | (l < prev ? 0x80 : 0));
        prev = l;
    }
}
static const uint8_t CODE[8] = {0, 1, 2, 4, 5, 6, 6, 6}, WIN[8] = {0, 0, 0, 0, 0, 1, 2, 3};
static int panel(int code, int win)
{
    static const uint8_t P[8] = {1, 2, 3, 1, 4, 5, 6, 3};
    if (code == 6) return win >= 1 && win <= 3 ? 5 + win : 6;
    return P[code];
}
int cz_wave_get(const cz_line_t *l, int second)
{
    uint32_t w = (uint32_t)l->wave[0] << 8 | l->wave[1];
    int win = (w >> 6) & 7;
    if (!second) return panel((w >> 13) & 7, win);
    return (w & 0x200) ? panel((w >> 10) & 7, win) : 0;
}
void cz_wave_set(cz_line_t *l, int w1, int w2)
{
    uint32_t w = (uint32_t)CODE[w1 - 1] << 13, win = WIN[w1 - 1];
    if (w2) {
        w |= (uint32_t)CODE[w2 - 1] << 10 | 0x200;
        if (!win) win = WIN[w2 - 1];
    }
    w |= win << 6 | (l->wave[1] & 0x3C);                /* ring / noise blijven staan */
    l->wave[0] = (uint8_t)(w >> 8);
    l->wave[1] = (uint8_t)w;
}
void cz_kf_set(cz_kf_t *k, int which, int v)
{
    static const uint8_t A[10] = {0x00,0x08,0x11,0x1A,0x24,0x2F,0x3A,0x45,0x52,0x5F};
    static const uint8_t W[10] = {0x00,0x1F,0x2C,0x39,0x46,0x53,0x60,0x6E,0x92,0xFF};
    k->value = (uint8_t)v;
    k->scale = which == CZ_DCA ? A[v] : W[v];
}
static uint32_t exp_word(uint32_t x)                    /* ROM $2CED */
{
    uint32_t c = x & 15, b = x & 0x70;
    if (!b) return c;
    for (c |= 16; b != 16; b -= 16) c = c << 1 | 1;
    return c & 0xffff;
}
static void put(uint8_t *f, int raw, uint32_t w) { f[0] = (uint8_t)raw; f[1] = (uint8_t)w; f[2] = (uint8_t)(w >> 8); }
void cz_vib_set(cz_patch_t *p, int delay, int rate, int depth)
{
    /* een diepte zonder golfvorm bestaat niet op de CZ-101: dan triangle */
    if (depth > 0 && !(p->vib_wave & 0x2E)) p->vib_wave |= 0x08;
    put(p->vib_delay, delay, exp_word((uint32_t)delay));
    put(p->vib_rate, rate, exp_word((uint32_t)rate + 1) << 5);
    put(p->vib_depth, depth, depth >= 99 ? 0x300 : exp_word((uint32_t)depth + 1));
}
/* d: het SysEx-frame tussen F0 en F7: 44 00 00 7n .. [256 nibbles, lage eerst] */
int cz_syx_parse(const uint8_t *d, uint32_t n, uint8_t out[128])
{
    uint32_t i, at;
    if (n < 261u || n > 264u || d[0] != 0x44 || d[1] || d[2] || (d[3] & 0xF0) != 0x70) return 0;
    at = n - 256u;
    for (i = at; i < n; i++)
        if (d[i] > 15) return 0;
    for (i = 0; i < 128u; i++)
        out[i] = (uint8_t)(d[at + 2 * i] | d[at + 2 * i + 1] << 4);
    return 1;
}
