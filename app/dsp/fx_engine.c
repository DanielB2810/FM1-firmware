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
    d->coef = 32767 - p->damp * 290;           /* low-pass in de feedbacklus */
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
    *l += ((yl - *l) * d->mix) >> 8;
    *r += ((yr - *r) * d->mix) >> 8;
}

void fx_reverb_init(fx_reverb_t *v, int16_t *mem)
{
    static const uint16_t C[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};  /* Freeverb, 44,1 kHz */
    static const uint16_t A[4] = {556, 441, 341, 225};
    int ch, i;
    memset(v, 0, sizeof *v);
    memset(mem, 0, FX_REVERB_LEN * 2);
    for (ch = 0; ch < 2; ch++) {
        for (i = 0; i < 8; i++) { v->comb[ch][i].buf = mem; v->comb[ch][i].len = C[i] + ch * 23u; mem += v->comb[ch][i].len; }
        for (i = 0; i < 4; i++) { v->ap[ch][i].buf = mem; v->ap[ch][i].len = A[i] + ch * 23u; mem += v->ap[ch][i].len; }
    }
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p)
{
    v->on = p->on;
    v->fb = 22938 + p->size * 92;              /* 0,70 .. 0,98 */
    v->damp = p->damp * 131;                   /* 0 .. 0,40 */
    v->mix_to = p->on ? p->mix * 256 / 100 : 0;
}

void fx_reverb_run(fx_reverb_t *v, int32_t *l, int32_t *r)
{
    const int32_t in = v->on ? (*l + *r) / 32 : 0;
    int32_t out[2];
    int ch, i;
    ramp(&v->mix, v->mix_to);
    for (ch = 0; ch < 2; ch++) {
        int32_t sum = 0;
        for (i = 0; i < 8; i++) {
            fx_line_t *c = &v->comb[ch][i];
            const int32_t y = c->buf[c->pos];
            c->store = y + q15(c->store - y, v->damp);
            c->buf[c->pos] = (int16_t)sat16(in + q15(c->store, v->fb));
            if (++c->pos == c->len) c->pos = 0;
            sum += y;
        }
        for (i = 0; i < 4; i++) {
            fx_line_t *a = &v->ap[ch][i];
            const int32_t y = a->buf[a->pos];
            a->buf[a->pos] = (int16_t)sat16(sum + y / 2);
            if (++a->pos == a->len) a->pos = 0;
            sum = y - sum;
        }
        out[ch] = sat16(sum / 2);
    }
    *l += ((out[0] - *l) * v->mix) >> 8;
    *r += ((out[1] - *r) * v->mix) >> 8;
}
