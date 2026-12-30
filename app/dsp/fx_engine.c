#include "fx_engine.h"
#include "cz_libc.h"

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

/* ---- Ambient hall ---------------------------------------------------- */
#define HALL_SAME 560   /* Q8: stereo-breedte */
#define HALL_CROSS 30
#define WET_CEIL 20000
#define IN_TOP 560
#define IN_SLOPE 3
#define OUT_DIV 1792

#define FX_HOT static inline __attribute__((always_inline))

/* De reverb rekent intern in Q3 (audio x 8). In int16 staan waarden tot
 * +/-24576 exact; daarboven (zelden) in stappen van 32. Dat geeft een fijne
 * staart en veel headroom, met een enkele vergelijking per geheugentoegang. */
#define KNEE 24576
#define Q_MAX (KNEE + 8191 * 32)
FX_HOT int32_t clampq(int32_t x) { return x > Q_MAX ? Q_MAX : x < -Q_MAX ? -Q_MAX : x; }

/* Zonder sprongen: de grootte-vergelijking is per sample niet voorspelbaar. */
FX_HOT int16_t pack(int32_t x)
{
    const int32_t s = x >> 31;
    int32_t a = (x ^ s) - s, over;
    a = a > Q_MAX ? Q_MAX : a;
    over = a - KNEE;
    over &= ~(over >> 31);
    a -= over - (over >> 5);
    return (int16_t)((a ^ s) - s);
}

FX_HOT int32_t unpack(int16_t v)
{
    const int32_t s = v >> 15;
    int32_t a = (v ^ s) - s, over = a - KNEE;
    over &= ~(over >> 31);
    a += over * 31;
    return (a ^ s) - s;
}

/* >> 15 met afronding richting nul: een kale shift rondt negatieve waarden
 * omlaag af, waardoor een zachte staart kan blijven hangen. */
FX_HOT int32_t mul15(int32_t a, int32_t g)
{
    const int64_t x = (int64_t)a * g;
    return (int32_t)((x + ((x >> 63) & 32767)) >> 15);
}

void fx_reverb_init(fx_reverb_t *v, int16_t *mem)
{
    static const uint16_t IN[6] = {149, 347, 521, 787, 1063, 1479};
    static const uint16_t T[2][4] = {{1327, 4637, 2663, 3943}, {1481, 4391, 2999, 3559}};
    int i;
    memset(v, 0, sizeof *v);
    memset(mem, 0, FX_REVERB_LEN * 2);
#define TAKE(line, n) do { (line).buf = mem; (line).len = (n); mem += (n); } while (0)
    TAKE(v->pre, FX_PRE_LEN);
    for (i = 0; i < 6; i++) TAKE(v->ap[i], IN[i]);
    for (i = 0; i < 2; i++) {
        TAKE(v->half[i].ap1, T[i][0] + FX_MOD_ROOM);
        TAKE(v->half[i].d1, T[i][1]);
        TAKE(v->half[i].ap2, T[i][2]);
        TAKE(v->half[i].d2, T[i][3]);
    }
#undef TAKE
    v->half[1].phase = 1u << 30;
    v->gain = 32767;
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer)
{
    const int32_t size = p->size > 100 ? 100 : p->size;
    (void)shimmer;
    v->on = p->on;
    /* SIZE 0..50 als voorheen, daarboven vlakker: 100 is ongeveer 7 a 8 s. */
    v->fb = size <= 50 ? 14746 + size * 196 : 24546 + (size - 50) * 98;
    v->in_gain = IN_TOP - size * IN_SLOPE;
    v->damp = 32500 - p->damp * 150;
    v->mix_to = p->on ? p->mix * 256 / 100 : 0;
}

/* Eenpolige lowpass met 8 fractiebits. */
FX_HOT int32_t lp8(int32_t *state, int32_t x, int32_t coef)
{
    *state += mul15(x * 256 - *state, coef);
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

FX_HOT int32_t oldest(const fx_line_t *l) { return unpack(l->buf[l->pos]); }

FX_HOT int32_t allpass(fx_line_t *l, int32_t x, int32_t d, int32_t g)
{
    const int32_t w = clampq(x + mul15(d, g));
    push(l, w);
    return d - mul15(w, g);
}

/* Sinusachtige LFO, Q8 samples: 6..26. */
FX_HOT uint32_t hall_lfo(uint32_t tri)
{
    const uint32_t s = (tri * tri) >> 13;
    const uint32_t y = (s * (3u * 8192u - 2u * tri)) >> 13;
    return 1536u + ((y * 5u) >> 3);
}

void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r)
{
    static const int16_t IG[6] = {22938, 24576, 24576, 20480, 20480, 18022};
    static const uint32_t RATE[2] = {51600, 69200};
    fx_half_t *a = &v->half[0], *b = &v->half[1];
    int32_t in, wl, wr, outl, outr, pk, fed[2];
    int i;
    ramp(&v->mix, v->mix_to);

    in = oldest(&v->pre);
    push(&v->pre, v->on ? (sat16((*l + *r) / 2) * v->in_gain) / 128 : 0);
    in -= lp8(&v->in_hp, in, 165); /* low cut ~35 Hz */
    for (i = 0; i < 6; i++) in = allpass(&v->ap[i], in, oldest(&v->ap[i]), IG[i]);

    wl = ago(&b->d1, 4156) - ago(&b->ap2, 2835) + ago(&b->d2, 2958)
       - ago(&a->d1, 2949) - ago(&a->ap2, 277) - ago(&a->d2, 1580)
       + ago(&b->d1, 1151) / 4 + ago(&b->d1, 2053) / 2;
    wr = ago(&a->d1, 4533) - ago(&a->ap2, 1820) + ago(&a->d2, 3700)
       - ago(&b->d1, 3128) - ago(&b->ap2, 496) - ago(&b->d2, 179)
       + ago(&a->d1, 1307) / 4 + ago(&a->d1, 2239) / 2;

    fed[0] = mul15(oldest(&b->d2), v->fb);
    fed[1] = mul15(oldest(&a->d2), v->fb);
    for (i = 0; i < 2; i++) {
        fx_half_t *h = &v->half[i];
        const uint32_t m = h->phase += RATE[i];
        const uint32_t off = hall_lfo(((m >> 31) ? ~m << 1 : m << 1) >> 19);
        const uint32_t back = h->ap1.len - (off >> 8) - 1u;
        int32_t d0 = ago(&h->ap1, back), x;
        d0 += ((ago(&h->ap1, back - 1u) - d0) * (int32_t)(off & 255)) / 256;
        x = allpass(&h->ap1, in + fed[i], d0, -22938);
        d0 = oldest(&h->d1);
        push(&h->d1, x);
        x = lp8(&h->lp, d0, v->damp);
        x -= lp8(&h->hp, x, 140);
        x = mul15(x, v->fb);
        x = allpass(&h->ap2, x, oldest(&h->ap2), 16384);
        push(&h->d2, x);
    }

    /* 3/4 van de tapsom, stereo-matrix, terug van Q3 naar audioniveau. */
    wl = wl * 3 / 4;
    wr = wr * 3 / 4;
    outl = (wl * HALL_SAME - wr * HALL_CROSS) / OUT_DIV;
    outr = (wr * HALL_SAME - wl * HALL_CROSS) / OUT_DIV;

    /* Lichte limiter zonder deling: snel omlaag bij te hard, traag terug. */
    pk = outl < 0 ? -outl : outl;
    if ((outr < 0 ? -outr : outr) > pk) pk = outr < 0 ? -outr : outr;
    if (((pk >> 2) * v->gain) >> 13 > WET_CEIL) v->gain -= v->gain >> 5;
    else if (v->gain < 32767) v->gain++;
    outl = ((outl >> 2) * v->gain) >> 13;
    outr = ((outr >> 2) * v->gain) >> 13;

    *l += (fx_soft(outl) * v->mix) >> 8;
    *r += (fx_soft(outr) * v->mix) >> 8;
}
