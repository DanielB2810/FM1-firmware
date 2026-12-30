#include "fx_engine.h"
#include "cz_libc.h"

/* Hulpfuncties in de audiolus altijd inlinen, ook in een debug-build. */
#define FX_HOT static inline __attribute__((always_inline))

/* Q8. Kleine CROSS: open en breed zonder tegenfase. */
#define HALL_SAME 560
#define HALL_CROSS 30
/* Wet-limiter: houdt de galm onder de knie van fx_soft (24576). */
#define WET_CEIL (20000 * 16) /* Q4 */
#define SEND_SHIFT 13
#define SEND_MAX 24000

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

FX_HOT void glide(int32_t *x, int32_t to)
{
    const int32_t d = to - *x;
    *x += d > 16 ? 16 : d < -16 ? -16 : d;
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
    v->shim = mem;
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
    v->hall_g = v->hall_g_to = v->keep = v->keep_to = 32767;
    v->rnd = 0x2545F491u;
}

void fx_reverb_set(fx_reverb_t *v, const fx_reverb_par_t *p, int shimmer)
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
    {
        /* SHIMMER 0..100. k in Q15; k2 geeft een rustig begin en een sterk eind. */
        const int32_t s = !p->on || shimmer < 0 ? 0 : shimmer > 100 ? 100 : shimmer;
        const int32_t k = s * 327, k2 = (k * k) >> 15;
        v->shim_amt = k;
        v->hall_g_to = 32767 - ((k2 * 27) >> 5);  /* gewone hall wijkt: tot -16 dB */
        v->dir_g_to = k + k2;                     /* octaaf in de uitgang: tot 2x */
        v->keep_to = 32767 - (k >> 5);      /* deel van de tankfeedback wordt octaaf */
        v->send_to = (int32_t)(((int64_t)k * (32768 - v->fb + 2500)) >> SEND_SHIFT);
        if (v->send_to > SEND_MAX) v->send_to = SEND_MAX;
        v->send_to = (v->send_to * 225) >> 8; /* 12% minder shimmer-feedback */
    }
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

FX_HOT int32_t biquad(fx_biquad_t *f, int32_t x, const int16_t *c)
{
    const int64_t acc = (int64_t)c[0] * x + (int64_t)c[1] * f->x1 + (int64_t)c[2] * f->x2
                      - (int64_t)c[3] * f->y1 - (int64_t)c[4] * f->y2 + f->err;
    const int32_t y = sat_q4((int32_t)(acc >> 14));
    f->err = acc & 16383;
    f->x2 = f->x1; f->x1 = x;
    f->y2 = f->y1; f->y1 = y;
    return y;
}

/* Twee coherente octaaflezingen uit dezelfde ring: rechts een kleine
 * vertraging in het bronmateriaal. Geen extra ringbuffer nodig. */
FX_HOT int32_t shimmer_step(fx_reverb_t *v, int32_t in, int32_t *right)
{
    const uint32_t w = v->shim_w;
    int32_t out_l = 0, out_r = 0;
    int k;
    v->shim[w] = pack(in);
    for (k = 0; k < 2; k++) {
        uint32_t ph = w + (uint32_t)k * (FX_SHIM_LEN / 2), delay, tri, i, ir;
        int32_t t, sm;
        if (ph >= FX_SHIM_LEN) ph -= FX_SHIM_LEN;
        delay = FX_SHIM_LEN - ph;
        tri = delay < FX_SHIM_LEN / 2 ? delay : FX_SHIM_LEN - delay;
        t = (int32_t)((tri * 23831u) >> 10);
        sm = (((t * t) >> 15) * ((3 * 32768 - 2 * t) >> 2)) >> 13;
        i = w + FX_SHIM_LEN - delay;
        if (i >= FX_SHIM_LEN) i -= FX_SHIM_LEN;
        ir = i + FX_SHIM_LEN - 397u; /* ~9 ms stereo spreiding bij 44,1 kHz */
        if (ir >= FX_SHIM_LEN) ir -= FX_SHIM_LEN;
        out_l += qm(unpack(v->shim[i]), sm);
        out_r += qm(unpack(v->shim[ir]), sm);
    }
    v->shim_w = w + 1 == FX_SHIM_LEN ? 0 : w + 1;
    *right = out_r;
    return out_l;
}

/* Kleine stereo diffusie uitsluitend in het shimmerpad.
 * De bestaande hall-tank en delay blijven byte-voor-byte hetzelfde. */
FX_HOT int32_t shimmer_diffuse(int16_t *buf, uint16_t *pos,
                                      uint16_t len, int32_t x)
{
    const int32_t delayed = unpack(buf[*pos]);
    const int32_t g = 24576; /* allpass 0,75 */
    const int32_t write = sat_q4(x + qm(delayed, g));
    buf[*pos] = pack(write);
    if (++*pos == len) *pos = 0;
    return delayed - qm(write, g);
}

/* Sinusachtige LFO (smoothstep over de driehoek), in Q8 samples. Diepte 20
 * samples rond hetzelfde midden (16) als voorheen: 6..26, binnen FX_MOD_ROOM. */
FX_HOT uint32_t hall_lfo(uint32_t tri)
{
    const uint32_t s = (tri * tri) >> 13;
    const uint32_t y = (s * (3u * 8192u - 2u * tri)) >> 13;
    return 1536u + ((y * 5u) >> 3);
}

/* Drie allpasses in serie smeren losse taps uit tot een dichte wolk. */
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
    static const int16_t AA[2][5] = {{1880, 3761, 1880, -11328, 2465}, {2503, 5007, 2503, -15080, 8709}};
    fx_half_t *a = &v->half[0], *b = &v->half[1];
    int32_t in, wl, wr, hl, hr, outl, outr, fed[2];
    int i;
    ramp(&v->mix, v->mix_to);
    glide(&v->hall_g, v->hall_g_to);
    glide(&v->dir_g, v->dir_g_to);
    glide(&v->keep, v->keep_to);
    glide(&v->send, v->send_to);

    in = ago(&v->pre, v->pre.len);
    /* Intern Q4 (audio x 16). */
    push(&v->pre, v->on ? (sat16((*l + *r) / 2) * v->in_gain) >> 6 : 0);
    in -= lp8(&v->in_hp, in, 165); /* low cut ~35 Hz */
    for (i = 0; i < 4; i++) in = allpass(&v->ap[i], in, ago(&v->ap[i], v->ap[i].len), IG[i]);

    wl = ago(&b->d1, 394) + ago(&b->d1, 4156) - ago(&b->ap2, 2835) + ago(&b->d2, 2958)
       - ago(&a->d1, 2949) - ago(&a->ap2, 277) - ago(&a->d2, 1580);
    wr = ago(&a->d1, 523) + ago(&a->d1, 4533) - ago(&a->ap2, 1820) + ago(&a->d2, 3700)
       - ago(&b->d1, 3128) - ago(&b->ap2, 496) - ago(&b->d2, 179);
    /* De hall-uitgang gebruikt de vroege taps (394 en 523) niet. wl/wr
     * houden ze wel: dat is de ongewijzigde bron van de shimmer. */
    hl = wl - ago(&b->d1, 394);
    hr = wr - ago(&a->d1, 523);
    /* Zachte aanzwelling (1/4, dan 1/2 niveau) vóór de volle taps; de
     * diffusers hieronder smeren ze uit, zodat er geen losse tik ontstaat. */
    hl += ago(&b->d1, 1151) / 4 + ago(&b->d1, 2053) / 2;
    hr += ago(&a->d1, 1307) / 4 + ago(&a->d1, 2239) / 2;
    wl = wl * 3 / 4;
    wr = wr * 3 / 4;
    hl = hl * 3 / 4;
    hr = hr * 3 / 4;

    fed[0] = qm(qm(ago(&b->d2, b->d2.len), v->fb), v->keep);
    fed[1] = qm(qm(ago(&a->d2, a->d2.len), v->fb), v->keep);
    for (i = 0; i < 2; i++) {
        fx_half_t *h = &v->half[i];
        const uint32_t m = h->phase += RATE[i];
        const uint32_t tri = ((m >> 31) ? ~m << 1 : m << 1) >> 19;
        const uint32_t off = hall_lfo(tri);
        const uint32_t back = h->ap1.len - (off >> 8) - 1u;
        int32_t d0 = read_mod(&h->ap1, back, (int32_t)(off & 255)), x;
        /* Shimmer: links in de ene tankhelft, rechts in de andere. */
        x = allpass(&h->ap1, in + fed[i] + qm(i ? v->shim_out_r : v->shim_out, v->send), d0, -22938);
        d0 = ago(&h->d1, h->d1.len);
        push(&h->d1, x);
        x = lp8(&h->lp, d0, v->damp);
        x -= lp8(&h->hp, x, 140);
        x = qm(x, v->fb);
        x = allpass(&h->ap2, x, ago(&h->ap2, h->ap2.len), 16384);
        push(&h->d2, x);
    }

    if (v->shim_amt) {
        int32_t s = biquad(&v->aa[0], sat_q4((wl + wr) / 2), AA[0]);
        s = biquad(&v->aa[1], s, AA[1]);
        s -= lp8(&v->shim_hp, s, 165); /* low cut ~35 Hz */
        /* Post-pitch high cut ~8 kHz. De octaaf gaat de tank in en ook,
         * stereo en gediffundeerd, naar de uitgang. */
        {
            int32_t raw_r;
            int32_t raw_l = shimmer_step(v, s, &raw_r);
            /* Zelfde filtering voor beide kanalen; alleen tijdsdecorrelatie. */
            int32_t warm_l = lp8(&v->shim_warm, raw_l, 22300);
            int32_t warm_r = lp8(&v->shim_warm_r, raw_r, 22300);
            int32_t wide_l = shimmer_diffuse(v->shim_diff_l,
                                &v->shim_diff_pos_l, 149u, warm_l);
            int32_t wide_r = shimmer_diffuse(v->shim_diff_r,
                                &v->shim_diff_pos_r, 211u, warm_r);
            v->shim_out = sat_q4(wide_l);
            v->shim_out_r = sat_q4(wide_r);
        }
    } else {
        v->shim_out = 0;
        v->shim_out_r = 0;
        v->shim_warm = 0;
        v->shim_warm_r = 0;
        /* Diffuserbuffers mogen uitklinken wanneer de intensiteit nul wordt;
         * ze worden opnieuw gevuld bij de volgende activatie. */
    }

    /* Hall wijkt naarmate SHIMMER opengaat; de octaaf (L en R apart) komt
     * erbij vóór de uitgangsdiffusers. */
    hl = qm(hl, v->hall_g) + qm(v->shim_out, v->dir_g);
    hr = qm(hr, v->hall_g) + qm(v->shim_out_r, v->dir_g);
    hl = hall_diffuse(v->hd[0], hl);
    hr = hall_diffuse(v->hd[1], hr);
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
        else if (want < v->gain) v->gain = want;
        else v->gain += (want - v->gain) / 32;
        outl = (int32_t)(((int64_t)outl * v->gain) >> 14);
        outr = (int32_t)(((int64_t)outr * v->gain) >> 14);
    }
    *l += to_audio(&v->rnd, (int32_t)(((int64_t)outl * v->mix) >> 8));
    *r += to_audio(&v->rnd, (int32_t)(((int64_t)outr * v->mix) >> 8));
}
