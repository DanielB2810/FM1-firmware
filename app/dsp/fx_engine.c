#include "fx_engine.h"
#include "cz_libc.h"

static inline int32_t sat16(int32_t x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
/* deling i.p.v. shift: rondt naar nul af, zodat staarten niet op een DC-waarde blijven hangen */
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
    /* 0 = vrij, 1 = 1/4, 2 = 1/8 gepunteerd, 3 = 1/8, 4 = 1/16 */
    static const uint8_t NUM[5] = {0, 4, 3, 2, 1};
    uint32_t n = p->sync ? beat_samples / 4u * NUM[p->sync] : p->time10 * (rate / 100u);
    while (n > FX_DELAY_LEN - 2u) n >>= 1;
    if (n < 64u) n = 64u;
    d->target_q8 = n << 8;
    d->on = p->on;
    d->fb = p->feedback * 295;                 /* 100 -> 0,90 */
    d->coef = 26000 - p->damp * 220;           /* high-cut in de feedbacklus */
    d->mix_to = p->on ? p->mix * 256 / 100 : 0;
}

static inline int32_t tap(const int16_t *b, uint32_t w, uint32_t delay_q8)
{
    const uint32_t i = w - (delay_q8 >> 8), f = delay_q8 & 255;
    const int32_t a = b[i & (FX_DELAY_LEN - 1)], c = b[(i - 1) & (FX_DELAY_LEN - 1)];
    return a + (((c - a) * (int32_t)f) >> 8);
}

/* ping-pong: de mono-ingang gaat links naar binnen en kaatst naar rechts */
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
    *l += (yl * d->mix) >> 8;               /* droog blijft op 100 %, echo's komen erbij */
    *r += (yr * d->mix) >> 8;
}

/* ---------------------------------------------------------------- hall
 * Figure-8-tank naar J. Dattorro, "Effect Design, Part 1" (JAES 1997), met eigen lengtes:
 * pre-delay -> low-cut -> 4 diffusers -> twee helften die elkaar voeden. Elke helft:
 * gemoduleerde allpass -> delay -> high-cut -> allpass -> delay. */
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
#undef TAKE
    v->shim = mem;
    v->half[1].phase = 1u << 30;            /* kwart golf verschoven */
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer)
{
    v->on = p->on;
    if (p->size <= 75) v->fb = 14746 + p->size * 154;       /* 0,45 .. 0,80 */
    else {                                                  /* 75..100: lange ambient-staart */
        static const uint16_t LONG[6] = {26296, 28400, 29700, 30550, 31100, 31500};   /* per 5 stappen */
        const uint32_t x = p->size - 75u, i = x / 5u, f = x % 5u;
        v->fb = i >= 5u ? LONG[5] : LONG[i] + (int32_t)(f * (LONG[i + 1] - LONG[i]) / 5u);
    }
    v->damp = 31000 - p->damp * 250;        /* high-cut */
    v->mix_to = p->on ? p->mix * 256 / 100 : 0;
    /* terugkoppeling van het octaaf; bij grote ruimtes minder, anders loopt de lus vol */
    v->shim_amt = p->on ? shimmer * (230 - p->size) : 0;
    /* boven size 75 is de tank veel langer: daar minder terugkoppelen, anders zingt hij eindeloos door */
    v->shim_fb = p->size <= 75 ? v->shim_amt : v->shim_amt * (100 - (p->size - 75) * 2) / 100;
}

/* een-polige low-pass met toestand in Q8 (geen vastlopende resten) */
static inline int32_t lp8(int32_t *state, int32_t x, int32_t coef)
{
    *state += ((((x * 256) - *state) >> 7) * coef) >> 8;
    return *state >> 8;
}

static inline void push(fx_line_t *l, int32_t in)
{
    l->buf[l->pos] = (int16_t)sat16(in);
    if (++l->pos == l->len) l->pos = 0;
}

static inline int32_t ago(const fx_line_t *l, uint32_t k)     /* het sample van k stappen geleden */
{
    const uint32_t i = l->pos + l->len - k;
    return l->buf[i >= l->len ? i - l->len : i];
}

/* allpass met coefficient g (Q15); d is de vertraagde waarde */
static inline int32_t allpass(fx_line_t *l, int32_t x, int32_t d, int32_t g)
{
    const int32_t w = sat16(x + q15(d, g));
    push(l, w);
    return d - q15(w, g);
}

static inline int32_t biquad(fx_biquad_t *f, int32_t x, const int16_t *c)
{
    const int32_t acc = c[0] * x + c[1] * f->x1 + c[2] * f->x2 - c[3] * f->y1 - c[4] * f->y2 + f->err;
    const int32_t y = sat16(acc >> 14);
    f->err = acc & 16383;                   /* foutterugkoppeling: geen vastlopende resten */
    f->x2 = f->x1; f->x1 = x;
    f->y2 = f->y1; f->y1 = y;
    return y;
}

/* twee leeskoppen op dubbele snelheid, een halve ring uit elkaar; het venster is 0 op het
 * moment dat een kop verspringt en de twee vensters tellen samen op tot 1. */
static inline int32_t shimmer_step(fx_reverb_t *v, int32_t in)
{
    const uint32_t w = v->shim_w;
    int32_t out = 0;
    int k;
    v->shim[w] = (int16_t)sat16(in);
    for (k = 0; k < 2; k++) {
        uint32_t ph = w + (uint32_t)k * (FX_SHIM_LEN / 2), delay, tri, i;
        int32_t t, sm;
        if (ph >= FX_SHIM_LEN) ph -= FX_SHIM_LEN;
        delay = FX_SHIM_LEN - ph;
        tri = delay < FX_SHIM_LEN / 2 ? delay : FX_SHIM_LEN - delay;           /* 0 .. 1408 */
        t = (int32_t)((tri * 23831u) >> 10);                                   /* Q15 */
        sm = (((t * t) >> 15) * ((3 * 32768 - 2 * t) >> 2)) >> 13;             /* smoothstep */
        i = w + FX_SHIM_LEN - delay;
        if (i >= FX_SHIM_LEN) i -= FX_SHIM_LEN;
        out += (v->shim[i] * sm) >> 15;
    }
    v->shim_w = w + 1 == FX_SHIM_LEN ? 0 : w + 1;
    return out;
}

void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r)
{
    static const int16_t IG[4] = {24576, 24576, 20480, 20480};          /* 0,75 0,75 0,625 0,625 */
    static const uint32_t RATE[2] = {51600, 69200};                      /* 0,53 en 0,71 Hz */
    static const int16_t AA[2][5] = {{1880, 3761, 1880, -11328, 2465}, {2503, 5007, 2503, -15080, 8709}};                    /* Butterworth 6,5 kHz, 4e orde */
    fx_half_t *a = &v->half[0], *b = &v->half[1];
    int32_t in, wl, wr, fed[2];
    int i;
    ramp(&v->mix, v->mix_to);

    in = ago(&v->pre, v->pre.len);
    push(&v->pre, v->on ? sat16((*l + *r) / 2) / 2 : 0);
    in -= lp8(&v->in_hp, in, 460);                                       /* low-cut ~100 Hz */
    in += q15(v->shim_out, v->shim_fb);                                 /* octaaf voor de diffusers */
    for (i = 0; i < 4; i++) in = allpass(&v->ap[i], in, ago(&v->ap[i], v->ap[i].len), IG[i]);

    /* uitgangen: aftakkingen op verschillende plekken in beide helften */
    wl = ago(&b->d1, 394) + ago(&b->d1, 4156) - ago(&b->ap2, 2835) + ago(&b->d2, 2958)
       - ago(&a->d1, 2949) - ago(&a->ap2, 277) - ago(&a->d2, 1580);
    wr = ago(&a->d1, 523) + ago(&a->d1, 4533) - ago(&a->ap2, 1820) + ago(&a->d2, 3700)
       - ago(&b->d1, 3128) - ago(&b->ap2, 496) - ago(&b->d2, 179);
    wl = wl * 3 / 4;                        /* nog niet begrenzen: dat gebeurt aan de uitgang */
    wr = wr * 3 / 4;

    fed[0] = q15(ago(&b->d2, b->d2.len), v->fb);                          /* kruiskoppeling */
    fed[1] = q15(ago(&a->d2, a->d2.len), v->fb);
    for (i = 0; i < 2; i++) {
        fx_half_t *h = &v->half[i];
        const uint32_t m = h->phase += RATE[i];
        const uint32_t off = ((m >> 31) ? ~m << 1 : m << 1) >> 19;       /* Q8: 0..32 samples */
        const uint32_t back = h->ap1.len - (off >> 8) - 1u;
        int32_t d0 = ago(&h->ap1, back), x;
        d0 += ((ago(&h->ap1, back - 1u) - d0) * (int32_t)(off & 255)) >> 8;
        x = allpass(&h->ap1, in + fed[i], d0, -22938);                   /* -0,70 */
        d0 = ago(&h->d1, h->d1.len);
        push(&h->d1, x);
        x = lp8(&h->lp, d0, v->damp);
        x -= lp8(&h->hp, x, 140);                                        /* ~30 Hz: geen opbouw */
        x = q15(x, v->fb);
        x = allpass(&h->ap2, x, ago(&h->ap2, h->ap2.len), 16384);        /* 0,50 */
        push(&h->d2, x);
    }

    if (v->shim_amt) {
        int32_t s = biquad(&v->aa[0], sat16((wl + wr) / 2), AA[0]);
        s = biquad(&v->aa[1], s, AA[1]);
        s -= lp8(&v->shim_hp, s, 1400);                                  /* ~300 Hz: geen laag-opbouw */
        v->shim_out = shimmer_step(v, s);
        wl += q15(v->shim_out, v->shim_amt) * 3 / 4;                  /* octaaf ook direct hoorbaar */
        wr += q15(v->shim_out, v->shim_amt) * 3 / 4;
    } else v->shim_out = 0;

    /* uitgang: 2x zo sterk (+6 dB) en verbreed (mid x 0,8, side x 1,2), zacht begrensd */
    *l += (fx_soft((wl * 10 - wr * 2) / 5) * v->mix) >> 8;               /* droog blijft onaangetast */
    *r += (fx_soft((wr * 10 - wl * 2) / 5) * v->mix) >> 8;
}
