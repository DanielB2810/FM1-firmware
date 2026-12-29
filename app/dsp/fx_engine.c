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

/* ---------------------------------------------------------------- ambient hall
 * pre-delay -> 4 allpass-diffusers -> netwerk van 8 lijnen (Hadamard) met per lijn high-cut en
 * low-cut, 4 lijnen traag gemoduleerd. Shimmer: octaaf hoger, terug de diffusers in. */
void fx_reverb_init(fx_reverb_t *v, int16_t *mem)
{
    static const uint16_t AP[4] = {142, 107, 379, 277};
    static const uint16_t T[8] = {1801, 2099, 2399, 2687, 3001, 3299, 3607, 3907};
    int i;
    memset(v, 0, sizeof *v);
    memset(mem, 0, FX_REVERB_LEN * 2);
    v->pre.buf = mem; v->pre.len = FX_PRE_LEN; mem += FX_PRE_LEN;
    for (i = 0; i < 4; i++) { v->ap[i].buf = mem; v->ap[i].len = AP[i]; mem += AP[i]; }
    for (i = 0; i < 8; i++) {
        v->tank[i].buf = mem;
        v->tank[i].len = T[i] + ((i & 1) ? 0u : FX_MOD_ROOM);
        mem += v->tank[i].len;
    }
    v->shim = mem;
    for (i = 0; i < 4; i++) v->mod[i] = (uint32_t)i << 30;      /* kwart golf uit elkaar */
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer)
{
    int32_t g = 24576 + p->size * 74;          /* 0,75 .. 0,975 (Q15) */
    v->on = p->on;
    v->fb = (g * 23170) >> 15;                 /* x 0,7071: Hadamard/2 * 0,7071 = orthogonaal */
    v->damp = 27000 - p->damp * 220;           /* high-cut */
    v->mix_to = p->on ? p->mix * 256 / 100 : 0;
    v->shim_amt = p->on ? shimmer * 85 : 0;    /* hooguit 0,26 */
}

/* één-polige low-pass met toestand in Q8 (geen vastlopende resten) */
static inline int32_t lp8(int32_t *state, int32_t x, int32_t coef)
{
    *state += ((((x * 256) - *state) >> 7) * coef) >> 8;
    return *state >> 8;
}

static inline int32_t line_step(fx_line_t *l, int32_t in)
{
    const int32_t y = l->buf[l->pos];
    l->buf[l->pos] = (int16_t)sat16(in);
    if (++l->pos == l->len) l->pos = 0;
    return y;
}

/* twee leeskoppen op dubbele snelheid, een halve ring uit elkaar; het venster is 0 op het
 * moment dat een kop verspringt en de twee vensters tellen samen altijd op tot 1. De koppen
 * staan steeds op hele samples, dus interpoleren is hier niet nodig. */
static inline int32_t shimmer_step(fx_reverb_t *v, int32_t in)
{
    const uint32_t w = v->shim_w & (FX_SHIM_LEN - 1);
    int32_t out = 0;
    int k;
    v->shim[w] = (int16_t)sat16(in);
    for (k = 0; k < 2; k++) {
        const uint32_t ph = (v->shim_w + (uint32_t)k * (FX_SHIM_LEN / 2)) & (FX_SHIM_LEN - 1);
        const uint32_t delay = FX_SHIM_LEN - ph;                       /* 2048 .. 1 */
        const uint32_t tri = delay < FX_SHIM_LEN / 2 ? delay : FX_SHIM_LEN - delay;    /* 0 .. 1024 */
        const int32_t t = (int32_t)tri * 32;                           /* Q15 */
        const int32_t sm = (((t * t) >> 15) * ((3 * 32768 - 2 * t) >> 2)) >> 13;       /* smoothstep */
        out += (v->shim[(w - delay) & (FX_SHIM_LEN - 1)] * sm) >> 15;
    }
    v->shim_w++;
    return out;
}

void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r)
{
    static const uint32_t RATE[4] = {30200, 45800, 59400, 71100};     /* 0,31 .. 0,73 Hz */
    int32_t x[8], in, wl, wr;
    int i, step;
    ramp(&v->mix, v->mix_to);

    in = line_step(&v->pre, v->on ? sat16((*l + *r) / 2) / 4 : 0);
    in -= lp8(&v->in_hp, in, 700);                         /* low-cut ~150 Hz vóór de galm: niet modderig */
    in += q15(v->shim_out, v->shim_amt);
    for (i = 0; i < 4; i++) {                              /* diffusie */
        fx_line_t *a = &v->ap[i];
        const int32_t d = a->buf[a->pos];
        const int32_t y = sat16(in + d * 5 / 8);
        a->buf[a->pos] = (int16_t)y;
        if (++a->pos == a->len) a->pos = 0;
        in = d - y * 5 / 8;
    }

    for (i = 0; i < 8; i++) {                              /* uitgangen van de tank */
        fx_line_t *t = &v->tank[i];
        int32_t y;
        if (i & 1) y = t->buf[t->pos];
        else {                                             /* gemoduleerde aftap, lineair geinterpoleerd */
            const uint32_t m = v->mod[i >> 1] += RATE[i >> 1];
            const uint32_t tri = (m >> 31) ? ~m << 1 : m << 1;
            const uint32_t off = tri >> 20;                /* 0 .. 4095: Q8, 0..16 samples */
            uint32_t a = t->pos + (off >> 8), b;
            if (a >= t->len) a -= t->len;
            b = a + 1 == t->len ? 0 : a + 1;
            y = t->buf[a] + (((t->buf[b] - t->buf[a]) * (int32_t)(off & 255)) >> 8);
        }
        y = lp8(&v->lp[i], y, v->damp);                    /* high-cut */
        x[i] = y - lp8(&v->hp[i], y, 180);                 /* lichte low-cut (~40 Hz) in de lus */
    }

    wl = (x[0] - x[1] + x[2] - x[3] + x[4] - x[5] + x[6] - x[7]) / 2;
    wr = (x[0] + x[1] - x[2] - x[3] + x[4] + x[5] - x[6] - x[7]) / 2;

    if (v->shim_amt) {
        const int32_t s = lp8(&v->shim_in, (x[0] + x[2] + x[5] + x[7]) / 2, 18000);
        v->shim_out = shimmer_step(v, s);
    } else v->shim_out = 0;

    for (step = 1; step < 8; step <<= 1)                   /* snelle Hadamard: alleen optellen */
        for (i = 0; i < 8; i++)
            if (!(i & step)) {
                const int32_t a = x[i], b = x[i + step];
                x[i] = a + b;
                x[i + step] = a - b;
            }
    for (i = 0; i < 8; i++) {
        int32_t y = x[i] >> 1;
        y = y > 65535 ? 65535 : y < -65535 ? -65535 : y;
        line_step(&v->tank[i], q15(y, v->fb) + ((i & 2) ? -in : in));
    }

    *l += (sat16(wl) * v->mix) >> 8;                       /* droog blijft op 100 % */
    *r += (sat16(wr) * v->mix) >> 8;
}
