#include "fx_engine.h"
#include "cz_libc.h"

/* Hulpfuncties in de audiolus altijd inlinen, ook in een debug-build. */
#define FX_HOT static inline __attribute__((always_inline))

/* Q8. Kleine CROSS: open en breed zonder tegenfase. */
#define HALL_SAME 560
#define HALL_CROSS 30
/* Wet-limiter: houdt de galm onder de knie van fx_soft (24576). */
#define WET_CEIL (20000 * 16) /* Q4 */
/* Vaste factor net onder 1 (Q15): zo blijft de klank sample-exact gelijk. */
#define HALL_UNITY 32767

static inline int32_t sat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
static inline int32_t q15(int32_t a, int32_t b) { return (a * b) / 32768; }
static inline void ramp(int32_t *x, int32_t to) { if (*x < to) ++*x; else if (*x > to) --*x; }

void fx_delay_init(fx_delay_t *d, int16_t *left, int16_t *right)
{
    memset(d, 0, sizeof *d);
    d->l = left; d->r = right;
    memset(left, 0, FX_DELAY_LEN * 2);
    memset(right, 0, FX_DELAY_LEN * 2);
    d->cur_q8 = d->target_q8 = 11025u << 8;
}

void fx_delay_set(fx_delay_t *d, const fx_delay_par_t *p, uint32_t rate, uint32_t beat_samples)
{
    static const uint8_t NUM[5] = {0, 4, 3, 2, 1};
    uint32_t n = p->sync ? beat_samples / 4u * NUM[p->sync] : p->time10 * (rate / 100u);
    while (n > FX_DELAY_LEN - 2u) n >>= 1;
    if (n < 64u) n = 64u;
    d->target_q8 = n << 8;
    d->on = p->on;
    d->fb = p->feedback * 295;
    d->coef = 26000 - p->damp * 220;
    d->mix_to = p->on ? p->mix * 256 / 100 : 0;
}

static inline int32_t tap(const int16_t *b, uint32_t w, uint32_t delay_q8)
{
    const uint32_t i = w - (delay_q8 >> 8), f = delay_q8 & 255;
    const int32_t a = b[i & (FX_DELAY_LEN - 1)], c = b[(i - 1) & (FX_DELAY_LEN - 1)];
    return a + (((c - a) * (int32_t)f) >> 8);
}

void fx_delay_run(fx_delay_t *d, int32_t *l, int32_t *r)
{
    const uint32_t w = d->w & (FX_DELAY_LEN - 1);
    int32_t yl, yr, in = (*l + *r) / 2;
    if (d->cur_q8 < d->target_q8) d->cur_q8 += d->target_q8 - d->cur_q8 > 64 ? 64 : d->target_q8 - d->cur_q8;
    else d->cur_q8 -= d->cur_q8 - d->target_q8 > 64 ? 64 : d->cur_q8 - d->target_q8;
    yl = tap(d->l, w, d->cur_q8);
    yr = tap(d->r, w, d->cur_q8);
    d->lp_l += q15(yl - d->lp_l, d->coef);
    d->lp_r += q15(yr - d->lp_r, d->coef);
    d->l[w] = (int16_t)(d->on ? sat16(in + q15(d->lp_r, d->fb)) : 0);
    d->r[w] = (int16_t)(d->on ? sat16(q15(d->lp_l, d->fb)) : 0);
    d->w++;
    ramp(&d->mix, d->mix_to);
    *l += (yl * d->mix) >> 8;
    *r += (yr * d->mix) >> 8;
}

/* De reverb rekent intern in Q4 met veel headroom. In de int16-buffers staat
 * een drijvende-komma-achtige code: stappen van 1 bij kleine signalen (16x
 * fijner dan 16-bit PCM), 12 bit precisie bij grote. Afkappen gaat altijd
 * richting nul, zodat de staart niet kan blijven hangen. */
#define Q4_MAX (4095 << 10)
FX_HOT int32_t sat_q4(int32_t x) { return x > Q4_MAX ? Q4_MAX : x < -Q4_MAX ? -Q4_MAX : x; }
FX_HOT int32_t qm(int32_t a, int32_t g) { return (int32_t)(((int64_t)a * g) / 32768); }

/* Zonder sprongen: dit draait tientallen keren per sample. */
FX_HOT int16_t pack(int32_t x)
{
    const uint32_t neg = (uint32_t)(x >> 31);
    uint32_t a = ((uint32_t)x ^ neg) - neg, e;
    a = a > Q4_MAX ? Q4_MAX : a;
    e = 20u - (uint32_t)__builtin_clz(a | 2048u);
    return (int16_t)(uint16_t)(((e << 11) + (a >> e)) | (neg & 0x8000u));
}

FX_HOT int32_t unpack(int16_t s)
{
    const uint32_t c = (uint16_t)s, e = (c >> 11) & 15u, n = (e + 15u) >> 4; /* n = (e != 0) */
    const uint32_t a = ((c & 2047u) | (n << 11)) << (e - n);
    const uint32_t neg = 0u - (c >> 15);
    return (int32_t)((a ^ neg) - neg);
}

/* (WET_CEIL << 14) / env met alleen een 32-bit deling. Een 64-bit deling is
 * op een 32-bit CPU een trage bibliotheekaanroep. Geldig voor env > WET_CEIL. */
FX_HOT int32_t limit_gain(int32_t env)
{
    const uint32_t n = (uint32_t)WET_CEIL << 13, d = (uint32_t)env;
    const uint32_t q = n / d, r = n - q * d;
    return (int32_t)(2u * q + (2u * r >= d));
}

/* Q4 naar audio met TPDF-dither van 1 LSB. Echte stilte blijft stil. */
FX_HOT int32_t to_audio(uint32_t *rnd, int32_t x)
{
    uint32_t n = *rnd;
    if (!x) return 0;
    n ^= n << 13; n ^= n >> 17; n ^= n << 5;
    *rnd = n;
    return fx_soft((x + (int32_t)(n & 15u) - (int32_t)((n >> 8) & 15u) + 8) >> 4);
}

void fx_reverb_init(fx_reverb_t *v, int16_t *mem)
{
    static const uint16_t IN[4] = {347, 521, 787, 1063};
    static const uint16_t T[2][4] = {{1327, 4637, 2663, 3943}, {1481, 4391, 2999, 3559}};
    int i;
    memset(v, 0, sizeof *v);
    memset(mem, 0, FX_REVERB_LEN * 2);
#define TAKE(line, n) do { (line).buf = mem; (line).len = (n); mem += (n); } while (0)
    TAKE(v->pre, FX_PRE_LEN);
    for (i = 0; i < 4; i++) TAKE(v->ap[i], IN[i]);
    for (i = 0; i < 2; i++) {
        TAKE(v->half[i].ap1, T[i][0] + FX_MOD_ROOM);
        TAKE(v->half[i].d1, T[i][1]);
        TAKE(v->half[i].ap2, T[i][2]);
        TAKE(v->half[i].d2, T[i][3]);
    }
    {
        static const uint16_t HD[2][3] = {{149, 397, 1051}, {193, 461, 1187}};
        int k;
        for (k = 0; k < 2; k++) {
            mem = k ? v->hall_r : v->hall_l;
            for (i = 0; i < 3; i++) TAKE(v->hd[k][i], HD[k][i]);
        }
    }
#undef TAKE
    v->half[1].phase = 1u << 30;
    v->gain = 16384;
    v->rnd = 0x2545F491u;
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p)
{
    v->on = p->on;
    /* 75..100: ongeveer 8 tot ruim 12 s galmtijd. */
    if (p->size <= 75) v->fb = 14746 + p->size * 196;
    else {
        static const uint16_t LONG[6] = {29446, 29950, 30400, 30800, 31150, 31450};
        const uint32_t x = p->size - 75u, i = x / 5u, f = x % 5u;
        v->fb = i >= 5u ? LONG[5] : LONG[i] + (int32_t)(f * (LONG[i + 1] - LONG[i]) / 5u);
    }
    v->in_gain = 640 - (int32_t)(p->size > 100 ? 100 : p->size) * 4;
    v->damp = 31500 - p->damp * 150; /* "bright": weinig demping */
    v->mix_to = p->on ? p->mix * 256 / 100 : 0;
}

FX_HOT int32_t lp8(int32_t *state, int32_t x, int32_t coef)
{
    *state += (int32_t)((((int64_t)x * 256 - *state) * coef) / 32768);
    return *state / 256;
}

FX_HOT void push(fx_line_t *l, int32_t in)
{
    l->buf[l->pos] = pack(in);
    if (++l->pos == l->len) l->pos = 0;
}

FX_HOT int32_t ago(const fx_line_t *l, uint32_t k)
{
    const uint32_t i = l->pos + l->len - k;
    return unpack(l->buf[i >= l->len ? i - l->len : i]);
}

FX_HOT int32_t allpass(fx_line_t *l, int32_t x, int32_t d, int32_t g)
{
    const int32_t w = sat_q4(x + qm(d, g));
    push(l, w);
    return d - qm(w, g);
}

/* 4-punts (Catmull-Rom) lezing: houdt het hoog open in lange staarten,
 * waar lineaire interpolatie elke ronde hoog wegneemt. */
FX_HOT int32_t read_mod(const fx_line_t *l, uint32_t back, int32_t t)
{
    const int32_t y0 = ago(l, back + 1u), y1 = ago(l, back);
    const int32_t y2 = ago(l, back - 1u), y3 = ago(l, back - 2u);
    int32_t a = 3 * (y1 - y2) + y3 - y0;
    a = 2 * y0 - 5 * y1 + 4 * y2 - y3 + (int32_t)(((int64_t)a * t) / 256);
    a = y2 - y0 + (int32_t)(((int64_t)a * t) / 256);
    return y1 + (int32_t)(((int64_t)a * t) / 512);
}

/* Sinusachtige LFO (smoothstep over de driehoek), in Q8 samples. Diepte 20
 * samples rond hetzelfde midden (16) als voorheen: 6..26, binnen FX_MOD_ROOM. */
FX_HOT uint32_t hall_lfo(uint32_t tri)
{
    const uint32_t s = (tri * tri) >> 13;
    const uint32_t y = (s * (3u * 8192u - 2u * tri)) >> 13;
    return 1536u + ((y * 5u) >> 3);
}

FX_HOT int32_t hall_diffuse(fx_line_t *d, int32_t x)
{
    int i;
    for (i = 0; i < 3; i++) x = allpass(&d[i], x, ago(&d[i], d[i].len), 20480);
    return x;
}

void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r)
{
    static const int16_t IG[4] = {24576, 24576, 20480, 20480};
    static const uint32_t RATE[2] = {51600, 69200};
    fx_half_t *a = &v->half[0], *b = &v->half[1];
    int32_t in, hl, hr, outl, outr, fed[2];
    int i;
    ramp(&v->mix, v->mix_to);

    in = ago(&v->pre, v->pre.len);
    /* Intern Q4 (audio x 16). */
    push(&v->pre, v->on ? (sat16((*l + *r) / 2) * v->in_gain) >> 6 : 0);
    in -= lp8(&v->in_hp, in, 165); /* low cut ~35 Hz */
    for (i = 0; i < 4; i++) in = allpass(&v->ap[i], in, ago(&v->ap[i], v->ap[i].len), IG[i]);

    /* Uitgangstaps; de twee per kanaal op 1/4 en 1/2 laten de galm zacht aanzwellen. */
    hl = ago(&b->d1, 4156) - ago(&b->ap2, 2835) + ago(&b->d2, 2958)
       - ago(&a->d1, 2949) - ago(&a->ap2, 277) - ago(&a->d2, 1580);
    hr = ago(&a->d1, 4533) - ago(&a->ap2, 1820) + ago(&a->d2, 3700)
       - ago(&b->d1, 3128) - ago(&b->ap2, 496) - ago(&b->d2, 179);
    hl += ago(&b->d1, 1151) / 4 + ago(&b->d1, 2053) / 2;
    hr += ago(&a->d1, 1307) / 4 + ago(&a->d1, 2239) / 2;
    hl = hl * 3 / 4;
    hr = hr * 3 / 4;

    fed[0] = qm(qm(ago(&b->d2, b->d2.len), v->fb), HALL_UNITY);
    fed[1] = qm(qm(ago(&a->d2, a->d2.len), v->fb), HALL_UNITY);
    for (i = 0; i < 2; i++) {
        fx_half_t *h = &v->half[i];
        const uint32_t m = h->phase += RATE[i];
        const uint32_t tri = ((m >> 31) ? ~m << 1 : m << 1) >> 19;
        const uint32_t off = hall_lfo(tri);
        const uint32_t back = h->ap1.len - (off >> 8) - 1u;
        int32_t d0 = read_mod(&h->ap1, back, (int32_t)(off & 255)), x;
        x = allpass(&h->ap1, in + fed[i], d0, -22938);
        d0 = ago(&h->d1, h->d1.len);
        push(&h->d1, x);
        x = lp8(&h->lp, d0, v->damp);
        x -= lp8(&h->hp, x, 140);
        x = qm(x, v->fb);
        x = allpass(&h->ap2, x, ago(&h->ap2, h->ap2.len), 16384);
        push(&h->d2, x);
    }

    hl = hall_diffuse(v->hd[0], qm(hl, HALL_UNITY));
    hr = hall_diffuse(v->hd[1], qm(hr, HALL_UNITY));
    outl = (int32_t)(((int64_t)hl * HALL_SAME - (int64_t)hr * HALL_CROSS) / 256);
    outr = (int32_t)(((int64_t)hr * HALL_SAME - (int64_t)hl * HALL_CROSS) / 256);
    {
        /* Stereo gekoppelde limiter: in ~1 ms omlaag, rustig herstellen. */
        const int32_t al = outl < 0 ? -outl : outl, ar = outr < 0 ? -outr : outr;
        const int32_t pk = al > ar ? al : ar;
        int32_t want = 16384;
        v->env -= (v->env + 8191) >> 13;
        if (pk > v->env) v->env = pk;
        if (v->env > WET_CEIL) want = limit_gain(v->env);
        if (want < v->gain) v->gain = want;
        else v->gain += (want - v->gain) / 32;
        outl = (int32_t)(((int64_t)outl * v->gain) >> 14);
        outr = (int32_t)(((int64_t)outr * v->gain) >> 14);
    }
    *l += to_audio(&v->rnd, (int32_t)(((int64_t)outl * v->mix) >> 8));
    *r += to_audio(&v->rnd, (int32_t)(((int64_t)outr * v->mix) >> 8));
}

/* ------------------------------------------------------------ stereo chorus */
#define CHORUS_BASE_Q8 (353 << 8)       /* 8 ms; de LFO zwaait hier tot +-4 ms omheen */

static void chorus_clear(fx_chorus_t *c)
{
    memset(c->l, 0, FX_CHORUS_LEN * 2);
    memset(c->r, 0, FX_CHORUS_LEN * 2);
    c->lp_l = c->lp_r = 0;
}

void fx_chorus_init(fx_chorus_t *c, int16_t *left, int16_t *right)
{
    memset(c, 0, sizeof *c);
    c->l = left; c->r = right;
    chorus_clear(c);
}

void fx_chorus_set(fx_chorus_t *c, const fx_chorus_par_t *p)
{
    const int32_t to = p->on ? p->mix * 256 / 100 : 0;
    c->inc = 9739u + (uint32_t)p->rate * p->rate * 59u;     /* ~0,1 .. 6 Hz */
    c->depth_to = p->depth * 450;
    c->coef = 48 + p->tone * 208 / 99;                      /* donker (~1,5 kHz) .. open */
    if (!c->mix && !c->mix_to && to) { chorus_clear(c); c->depth = c->depth_to; }   /* geen oude klank */
    c->mix_to = to;
}

/* y = vertraagd signaal, lineair tussen twee samples; de lijn bewaart halve waarden (6 dB ruimte) */
FX_HOT int32_t chorus_tap(const int16_t *b, uint32_t w, int32_t delay_q8)
{
    const uint32_t i = w - (uint32_t)(delay_q8 >> 8);
    const int32_t f = delay_q8 & 255;
    const int32_t a = b[i & (FX_CHORUS_LEN - 1)], d = b[(i - 1) & (FX_CHORUS_LEN - 1)];
    return (a * (256 - f) + d * f) >> 7;
}

void fx_chorus_run(fx_chorus_t *c, int32_t *l, int32_t *r)
{
    uint32_t w, p;
    int32_t sweep, m, wl, wr;
    if (!c->mix && !c->mix_to) return;
    ramp(&c->mix, c->mix_to);
    if (c->depth < c->depth_to) c->depth += c->depth_to - c->depth > 4 ? 4 : c->depth_to - c->depth;
    else c->depth -= c->depth - c->depth_to > 4 ? 4 : c->depth - c->depth_to;
    w = c->w++ & (FX_CHORUS_LEN - 1);
    c->l[w] = (int16_t)sat16(*l >> 1);
    c->r[w] = (int16_t)sat16(*r >> 1);
    c->phase += c->inc;
    p = c->phase >> 16;
    sweep = (int32_t)(p < 32768u ? p : 65535u - p) - 16384;        /* driehoek, +-16384 */
    m = (c->depth * sweep) >> 14;
    wl = chorus_tap(c->l, w, CHORUS_BASE_Q8 + m);
    wr = chorus_tap(c->r, w, CHORUS_BASE_Q8 - m);                  /* tegenfase: breed */
    c->lp_l += ((wl * 16 - c->lp_l) * c->coef) >> 8;
    c->lp_r += ((wr * 16 - c->lp_r) * c->coef) >> 8;
    *l += (((c->lp_l >> 4) - *l) * c->mix) >> 8;
    *r += (((c->lp_r >> 4) - *r) * c->mix) >> 8;
}
