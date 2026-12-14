/* SPDX-License-Identifier: GPL-3.0-only
 * Port of FX//MASTER (tds3_keys, 2026-11-18) to Pendel; Pendel: Copyright (C) 2026 Leo Kuroshita (@kurogedelic),
 * Hügelton Instruments. */
#include "pd_punch.h"

#include "pd_osc.h"

/* ------------------------------------------------------------- tables --- */

const char *const PD_PUNCH_BANK_NAME[PD_PUNCH_BANKS] = { "TIME", "TONE", "SPACE" };
const char *const PD_PUNCH_NAME[PD_PUNCH_FX] = {
    "STUTTER", "REVERSE", "TAPE STOP", "GATE", "ROLL", "SCRATCH", "VARISPEED", "SHUFFLE", "FREEZE", "SPINBACK",
    "SLOW-MO", "BUILD",
    "LOWPASS", "HIGHPASS", "TELEPHONE", "WAH", "VOWEL", "BITCRUSH", "DECIMATE", "DRIVE", "RING MOD", "RESONATOR",
    "KILL", "LO-FI",
    "ECHO", "PING PONG", "REVERB", "SHIMMER", "FLANGER", "PHASER", "CHORUS", "AUTOPAN", "PITCH", "SUB", "DUB THROW",
    "WIDE",
};
const char *const PD_PUNCH_KNOB[PD_PUNCH_FX] = {
    "LENGTH", "SPEED", "TIME", "RATE", "START", "HAND", "SPEED", "SLICE", "GRAIN", "FORCE", "STRETCH", "START",
    "CUTOFF", "CUTOFF", "BAND", "PEDAL", "VOWEL", "BITS", "RATE", "DRIVE", "FREQ", "PITCH", "BAND", "AGE",
    "TIME", "FEEDBACK", "SIZE", "BLOOM", "FEEDBACK", "RATE", "DEPTH", "RATE", "SEMITONES", "MIX", "FEEDBACK", "WIDTH",
};
#define D(x) ((int16_t)((x) * 32767.0 + 0.5))
const int16_t PD_PUNCH_DEF[PD_PUNCH_FX] = {
    D(0.45), D(0.5), D(0.4), D(0.5), D(0.5), D(0.5), D(0.33), D(0.45), D(0.4), D(0.5), D(0.4), D(0.5),
    D(0.35), D(0.4), D(0.5), D(0.5), D(0.3), D(0.6), D(0.5), D(0.5), D(0.4), D(0.4), D(0.0), D(0.5),
    D(0.5), D(0.5), D(0.6), D(0.5), D(0.6), D(0.35), D(0.5), D(0.4), D(0.79), D(0.6), D(0.6), D(0.6),
};
const int16_t PD_PUNCH_RANGE[PD_PUNCH_FX][2] = {
    /* STUTTER        REVERSE        TAPE STOP      GATE           ROLL           SCRATCH */
    { D(0.75), D(0.04) }, { D(0.4), D(0.95) }, { D(0.75), D(0.12) }, { D(0.3), D(0.9) }, { D(0.8), D(0.08) }, { D(0.3), D(1.0) },
    /* VARISPEED      SHUFFLE        FREEZE         SPINBACK       SLOW-MO        BUILD */
    { D(0.6), D(0.0) }, { D(0.8), D(0.1) }, { D(0.8), D(0.08) }, { D(0.2), D(1.0) }, { D(0.2), D(1.0) }, { D(0.75), D(0.1) },
    /* LOWPASS        HIGHPASS       TELEPHONE      WAH            VOWEL          BITCRUSH */
    { D(0.8), D(0.05) }, { D(0.05), D(0.85) }, { D(0.2), D(0.85) }, { D(0.0), D(1.0) }, { D(0.0), D(1.0) }, { D(0.15), D(1.0) },
    /* DECIMATE       DRIVE          RING MOD       RESONATOR      KILL           LO-FI */
    { D(0.1), D(1.0) }, { D(0.1), D(1.0) }, { D(0.15), D(0.9) }, { D(0.15), D(0.85) }, { -1, -1 }, { D(0.1), D(1.0) },
    /* ECHO           PING PONG      REVERB         SHIMMER        FLANGER        PHASER */
    { -1, -1 }, { D(0.3), D(0.92) }, { D(0.3), D(1.0) }, { D(0.2), D(1.0) }, { D(0.2), D(1.0) }, { D(0.15), D(0.9) },
    /* CHORUS         AUTOPAN        PITCH          SUB            DUB THROW      WIDE */
    { D(0.15), D(1.0) }, { D(0.15), D(0.9) }, { -1, -1 }, { D(0.15), D(1.0) }, { D(0.4), D(0.92) }, { D(0.15), D(1.0) },
};
#undef D

/* the pitch shifter's ratios, -12 .. +12 semitones, Q16 */
static const int32_t SEMI_Q16[25] = {
    32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65536,
    69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072,
};

/* the vowels' formants A E I O U, as pd_svf cutoffs (20 Hz * 2^(10 c / 32768)) */
/* FLYWHEEL: the vowels in a talk box's order, dark to bright: U O A E I (were A E I O U) */
static const int16_t F1C[5] = { 12802, 15836, 17006, 15492, 12304 };
static const int16_t F2C[5] = { 17835, 17670, 18901, 21376, 22411 };

/* ------------------------------------------------------------ helpers --- */

/* 2^f - 1 for f in [0, 1) Q12, as Q15 (a cubic: within 1e-4) */
static int32_t exp2frac(int32_t f)
{
    int32_t x = f << 3, t;
    t = (x * 2575) >> 15;
    t = (x * (7415 + t)) >> 15;
    return (x * (22777 + t)) >> 15;
}

/* lo * 2^(p * oct): p 0..32767, oct = log2(hi / lo) in Q12. The hi end must fit 32 bits. */
static uint32_t xmap(int32_t p, uint32_t lo, int32_t oct)
{
    int32_t e = (pd_clamp(p, 0, PD_PARAM_MAX) * oct) >> 15;
    uint32_t r = lo << (e >> 12), m = (uint32_t)exp2frac(e & 4095);
    return r + (r >> 15) * m + (((r & 32767u) * m) >> 15);
}

/* soft clip: x - 4/27 x^3 up to +-1.5, +-1.0 beyond (Q15, any input) */
static int32_t sclip(int32_t x)
{
    if (x >= 49152)
        return 32767;
    if (x <= -49152)
        return -32767;
    int32_t h = x >> 1, x2 = (h * h) >> 13, x3 = ((x2 >> 2) * h) >> 12;
    return x - ((x3 * 4855) >> 15);
}

static int32_t lim(int32_t x) { return pd_clamp(x, -65535, 65535); }
static int32_t mulq(int32_t a, int32_t b) { return (lim(a) * b) >> 15; }    /* |b| <= 32768 */
static int16_t st16(int32_t x) { return (int16_t)pd_clamp(x >> 1, -32768, 32767); }   /* lines hold half */
static int32_t abs32(int32_t x) { return x < 0 ? -x : x; }

/* ------------------------------------------------------------- memory --- */

#define RING_N 32768u                  /* the slip buffer, half rate: 1.49 s */
#define RING_M (RING_N - 1u)
#define BUS_N 16384u                   /* the echoes' line, half rate: 743 ms */
#define BUS_M (BUS_N - 1u)
#define SH_N 2048u                     /* a pitch shifter's line */
#define SH_M (SH_N - 1u)
#define SH_WIN 2000                    /* its window, 45 ms */
#define CH_N 2048u
#define FL_N 512u
#define WD_N 1024u
#define CB_N 1024u
#define FDN_TOTAL (967u + 1187u + 1381u + 1543u + 1723u + 1949u + 2111u + 2341u)
static const uint16_t FDN_LEN[8] = { 967, 1187, 1381, 1543, 1723, 1949, 2111, 2341 };

#define MEM_WORDS (RING_N + BUS_N + 3u * SH_N + CH_N + 2u * FL_N + WD_N + CB_N + FDN_TOTAL)
size_t pd_punch_mem(void) { return MEM_WORDS * sizeof(int16_t); }
static size_t punch_mem(uint32_t sr) { (void)sr; return pd_punch_mem(); }

typedef struct {
    int16_t *b;
    uint32_t w;                        /* the next write */
    uint32_t ph;                       /* Q16 samples, 0 .. SH_WIN */
} shifter_t;

typedef struct {
    uint32_t pos, age, len, tinc, t;   /* pos Q14; t Q16 across the grain */
    uint8_t on;
} grain_t;

#define FADE 220                       /* 5 ms: the old read head out, the new one in */
#define TAIL_MIN 8                     /* a send's tail below this (Q15 peak) is over */

typedef struct {
    /* controls (the app writes these, the audio reads them at a block's start) */
    volatile uint8_t held[PD_PUNCH_FX], latched[PD_PUNCH_FX];
    volatile int16_t amount[PD_PUNCH_FX];
    volatile int16_t drive[PD_PUNCH_FX];  /* how hard it is played, -1: not driven */

    int32_t ps[PD_PUNCH_FX];           /* amounts, smoothed */
    uint8_t on[PD_PUNCH_FX], was[PD_PUNCH_FX];
    uint32_t order[PD_PUNCH_FX], ordc;
    uint32_t rng;

    /* the slip buffer and its read head */
    int16_t *ring;
    uint32_t wc;                       /* full-rate samples written */
    int32_t pend;                      /* the even sample, waiting for its pair */
    int head;                          /* the TIME effect that owns the head, -1: live */
    uint32_t hpos, anchor;             /* Q14, full rate */
    int32_t hrate;                     /* Q24, 1x = 2^24 */
    uint32_t hph, hlen, hcount;        /* loops: where in the slice, its length (samples); BUILD's repeats */
    int32_t hvel, hamp, hdec;          /* SCRATCH: the amount when it went down; its level; TAPE STOP's slowing */
    uint32_t opos;
    int32_t orate;
    int fade, olive;                   /* the old head fading out; it was the live sound */
    grain_t gr[4];
    int32_t gclock;
    uint32_t gcenter;
    uint32_t gph;
    int32_t gsm;

    /* TONE */
    pd_svf lp, hp, bp, wah, v1, v2, kl, kh, lo1, lo2, drv, sub;
    int16_t *cb;
    uint32_t cbw;
    int32_t cblp, dcnt, dhold, lofi_n;
    uint32_t ringph, lofiph;

    /* SPACE */
    shifter_t shp, shs, shm;
    int16_t *ch, *fll, *flr, *wd;
    uint32_t chw, flw, wdw;
    uint32_t lfo1, lfo2, lfo3, lfo4;
    int32_t flfbl, flfbr, apl[6], apr[6], phfbl, phfbr;
    /* the delay bus (ECHO, PING PONG, DUB THROW) */
    int16_t *bus;
    uint32_t bwc;
    int32_t bpend, blp, bhp, bband, btail, binlp, behp;
    int bmode;                         /* the newest of the three: its character goes on in the tail */
    int32_t echo_cur, echo_fb;         /* FLYWHEEL: ECHO's time as it glides (Q8: a moved time bends the pitch,
                                        * as a tape echo's speed knob), and its feedback (Q15, 18022 = 0.55) */
    /* the reverb (REVERB, SHIMMER) */
    int16_t *fdn;
    uint16_t fdn_off[8], fdn_pos[8];
    int32_t fdn_lp[8], shimfb, rtail, rhp;
} punch_t;

static uint32_t rnd(punch_t *p)
{
    p->rng ^= p->rng << 13;
    p->rng ^= p->rng >> 17;
    p->rng ^= p->rng << 5;
    return p->rng;
}

static void zero16(int16_t *b, uint32_t n)
{
    while (n--)
        *b++ = 0;
}

/* --------------------------------------------------------------- init --- */

static void punch_reset(void *state);

static void punch_init(void *state, void *mem, uint32_t sr)
{
    punch_t *p = state;
    int16_t *m = mem;
    (void)sr;
    p->ring = m; m += RING_N;
    p->bus = m; m += BUS_N;
    p->shp.b = m; m += SH_N;
    p->shs.b = m; m += SH_N;
    p->shm.b = m; m += SH_N;
    p->ch = m; m += CH_N;
    p->fll = m; m += FL_N;
    p->flr = m; m += FL_N;
    p->wd = m; m += WD_N;
    p->cb = m; m += CB_N;
    p->fdn = m;
    uint16_t off = 0;
    for (unsigned q = 0; q < 8u; q++) {
        p->fdn_off[q] = off;
        off = (uint16_t)(off + FDN_LEN[q]);
    }
    for (unsigned i = 0; i < PD_PUNCH_FX; i++)
        p->amount[i] = PD_PUNCH_DEF[i];
    p->rng = 0x2545F491u;
    p->lp.mode = PD_SVF_LP;
    p->hp.mode = PD_SVF_HP;
    p->bp.mode = p->wah.mode = p->v1.mode = p->v2.mode = PD_SVF_BP;
    p->kl.mode = PD_SVF_LP;
    p->kh.mode = PD_SVF_HP;
    p->lo1.mode = PD_SVF_HP;
    p->lo2.mode = PD_SVF_LP;
    p->drv.mode = PD_SVF_LP;
    p->sub.mode = PD_SVF_LP;
    pd_svf_set(&p->kl, 11336, 9855);
    pd_svf_set(&p->kh, 23361, 9855);
    pd_svf_set(&p->drv, 27343, 9855);
    pd_svf_set(&p->sub, 12802, 9855);
    punch_reset(state);
}

static void punch_reset(void *state)
{
    punch_t *p = state;
    for (unsigned i = 0; i < PD_PUNCH_FX; i++) {
        p->held[i] = p->latched[i] = 0;
        p->drive[i] = -1;
        p->on[i] = p->was[i] = 0;
        p->ps[i] = p->amount[i];
    }
    p->head = -1;
    p->fade = 0;
    p->btail = p->rtail = 0;
    p->binlp = p->behp = p->rhp = 0;
    p->bmode = PD_P_ECHO;
    p->echo_cur = 0;
    p->echo_fb = 18022;
}

void pd_punch_echo_fb(void *st, int32_t fb) { ((punch_t *)st)->echo_fb = pd_clamp(fb, 0, 39322); }   /* .. 1.2 */
/* ----------------------------------------------------------- controls --- */

void pd_punch_hold(void *st, unsigned fx, unsigned who, int on)
{
    punch_t *p = st;
    if (fx >= PD_PUNCH_FX)
        return;
    p->held[fx] = (uint8_t)(on ? p->held[fx] | who : p->held[fx] & ~who);
    if (!p->held[fx] && !p->latched[fx])
        p->drive[fx] = -1;
}
void pd_punch_latch(void *st, unsigned fx, int on)
{
    punch_t *p = st;
    if (fx < PD_PUNCH_FX) {
        p->latched[fx] = (uint8_t)(on != 0);
        if (!p->held[fx] && !p->latched[fx])
            p->drive[fx] = -1;
    }
}
void pd_punch_unlatch_all(void *st)
{
    punch_t *p = st;
    for (unsigned i = 0; i < PD_PUNCH_FX; i++)
        p->latched[i] = p->held[i] = 0, p->drive[i] = -1;
}
void pd_punch_amount(void *st, unsigned fx, int32_t v)
{
    punch_t *p = st;
    if (fx < PD_PUNCH_FX)
        p->amount[fx] = (int16_t)pd_clamp(v, 0, PD_PARAM_MAX);
}
void pd_punch_drive(void *st, unsigned fx, int32_t v)
{
    punch_t *p = st;
    if (fx < PD_PUNCH_FX)
        p->drive[fx] = (int16_t)(v < 0 ? -1 : pd_clamp(v, 0, PD_PARAM_MAX));
}
int32_t pd_punch_get_amount(const void *st, unsigned fx) { return fx < PD_PUNCH_FX ? ((const punch_t *)st)->amount[fx] : 0; }
int pd_punch_is_on(const void *st, unsigned fx)
{
    const punch_t *p = st;
    return fx < PD_PUNCH_FX && (p->held[fx] || p->latched[fx]);
}
int pd_punch_is_latched(const void *st, unsigned fx) { return fx < PD_PUNCH_FX && ((const punch_t *)st)->latched[fx]; }
int pd_punch_active(const void *st)
{
    const punch_t *p = st;
    for (unsigned i = 0; i < PD_PUNCH_FX; i++)
        if (p->on[i])
            return 1;
    return p->head >= 0 || p->fade > 0 || p->btail > TAIL_MIN || p->rtail > TAIL_MIN;
}

/* ------------------------------------------------------- the slip ring --- */

/* the newest and the oldest a read may use, Q14 full rate, for the sample written as number n */
#define NOW(n) ((uint32_t)((n) - 3u) << 14)
#define OLDEST(n) ((uint32_t)((n) - 2u * RING_N + 16u) << 14)

static int32_t ring_read(const punch_t *p, uint32_t pos)
{
    uint32_t i = (pos >> 15) & RING_M;
    int32_t f = (int32_t)((pos >> 7) & 255u), a = p->ring[i] * 2, b = p->ring[(i + 1u) & RING_M] * 2;
    return a + (((b - a) * f) >> 8);
}

static uint32_t clamp_pos(uint32_t pos, uint32_t now, uint32_t old)
{
    int32_t d = (int32_t)(pos - now), lo = (int32_t)(old - now);
    return d > 0 ? now : d < lo ? old : pos;
}

static void adv(uint32_t *pos, int32_t rate) { *pos += (uint32_t)(rate >> 10); }

static int32_t ms_len(int fx, int32_t a)        /* the loops' lengths, samples */
{
    switch (fx) {
    case PD_P_STUTTER: return (int32_t)xmap(a, 1103, 21798);           /* 25 .. 1000 ms */
    case PD_P_ROLL: case PD_P_SHUFFLE: return (int32_t)xmap(a, 2647, 13607);   /* 60 .. 600 ms */
    case PD_P_BUILD: return (int32_t)xmap(a, 2647, 18614);             /* 60 .. 1400 ms */
    case PD_P_FREEZE: return (int32_t)xmap(a, 1103, 16384);            /* 25 .. 400 ms */
    default: return 3971;                                              /* SLOW-MO's grains: 90 ms */
    }
}

static void head_start(punch_t *p, int h, uint32_t now)
{
    if (p->head < 0) {                                 /* the live sound fades out under it */
        p->olive = 1;
    } else {
        p->olive = 0;
        p->opos = p->hpos;
        p->orate = p->hrate;
    }
    p->fade = FADE;
    p->head = h;
    p->anchor = p->hpos = now;
    p->hrate = 1 << 24;
    p->hph = 0;
    p->hcount = 0;
    p->hamp = 32767;
    int32_t a = p->ps[h];
    switch (h) {
    case PD_P_STUTTER: case PD_P_ROLL: case PD_P_BUILD:
        p->hlen = (uint32_t)ms_len(h, a);
        break;
    case PD_P_SHUFFLE:
        p->hlen = (uint32_t)ms_len(h, a);
        p->hph = p->hlen;                              /* the first slice is a jump */
        break;
    case PD_P_SPINBACK:
        p->hrate = -(int32_t)((3u << 23) + (uint32_t)((a * 2560) >> 15) * 32768u);   /* 1.5 .. 6.5x backwards */
        break;
    case PD_P_SCRATCH:
        p->hvel = a;                                   /* the hand: where the amount was when it went down */
        p->hamp = 0;
        break;
    case PD_P_FREEZE: case PD_P_SLOWMO: {
        uint32_t gl = (uint32_t)ms_len(h, a);
        p->gcenter = now - (gl << 14);
        for (unsigned g = 0; g < 4u; g++)
            p->gr[g].on = 0;
        p->gclock = 0;
        break;
    }
    default:
        break;
    }
}

static void head_release(punch_t *p)
{
    p->olive = 0;
    p->opos = p->hpos;
    p->orate = p->hrate;
    p->fade = FADE;
    p->head = -1;
}

/* one sample of the head (n: the sample's number in the ring); live: the sound as it comes in */
static int32_t head_tick(punch_t *p, uint32_t n, int32_t live)
{
    uint32_t now = NOW(n), old = OLDEST(n);
    int32_t x = live;
    int h = p->head;
    switch (h) {
    case -1:
        break;
    case PD_P_STUTTER: case PD_P_ROLL: case PD_P_BUILD: case PD_P_SHUFFLE: {
        uint32_t len = h == PD_P_STUTTER ? (uint32_t)ms_len(h, p->ps[h]) : p->hlen;
        if (p->hph >= len) {
            p->hph -= len;
            if (h == PD_P_ROLL) {
                p->hlen = p->hlen * 7u / 8u;
                if (p->hlen < 794u) p->hlen = 794u;    /* 18 ms */
            } else if (h == PD_P_BUILD) {
                if (++p->hcount >= 2u) {
                    p->hcount = 0;
                    p->hlen >>= 1;
                    if (p->hlen < 529u) p->hlen = 529u;   /* 12 ms */
                }
            } else if (h == PD_P_SHUFFLE) {            /* a slice somewhere in the last few */
                p->hlen = (uint32_t)ms_len(h, p->ps[h]);
                uint32_t room = (2u * RING_N - 64u) / p->hlen, k = rnd(p) % (room < 8u ? room : 8u);
                p->anchor = now - ((k * p->hlen) << 14);
            }
            if (p->hph >= p->hlen && h != PD_P_STUTTER)
                p->hph = 0;
            len = h == PD_P_STUTTER ? len : p->hlen;
            if (p->hph >= len)
                p->hph = 0;
        }
        uint32_t e = p->hph < len - p->hph ? p->hph : len - p->hph;   /* 2 ms edges */
        int32_t g = e >= 88u ? 32767 : (int32_t)(e * 372u);
        p->hpos = clamp_pos(p->anchor + (p->hph << 14), now, old);
        x = mulq(ring_read(p, p->hpos), g);
        p->hph++;
        break;
    }
    case PD_P_REVERSE:
        x = ring_read(p, p->hpos);
        adv(&p->hpos, -(int32_t)xmap(p->ps[h], 8388608u, 8192));         /* 0.5 .. 2x backwards */
        if ((int32_t)(p->hpos - old) < 0)
            p->hpos = now;                             /* the ring's end: back to now */
        break;
    case PD_P_TAPESTOP:
        x = mulq(ring_read(p, p->hpos), (int32_t)pd_isqrt((uint32_t)p->hrate << 6));
        adv(&p->hpos, p->hrate);
        p->hrate = p->hrate > p->hdec ? p->hrate - p->hdec : 0;
        break;
    case PD_P_VARISPEED:
        x = ring_read(p, p->hpos);
        p->hrate += ((int32_t)xmap(p->ps[h], 4194304u, 12288) - p->hrate) >> 9;   /* 0.25 .. 2x */
        adv(&p->hpos, p->hrate);
        p->hpos = clamp_pos(p->hpos, now, old);
        break;
    case PD_P_SPINBACK: {
        int32_t g = abs32(p->hrate) >> 9;
        x = mulq(ring_read(p, p->hpos), g > 32767 ? 32767 : g);
        adv(&p->hpos, p->hrate);
        p->hpos = clamp_pos(p->hpos, now, old);
        p->hrate -= (p->hrate >> 14) + (p->hrate >> 16);
        break;
    }
    case PD_P_SCRATCH: {
        int32_t off = ((p->ps[h] - p->hvel) * 30882) >> 14;               /* the amount's range = 1.4 s of record */
        uint32_t target = clamp_pos(p->anchor + ((uint32_t)off << 14), now, old);
        int32_t v = pd_clamp((int32_t)(target - p->hpos) >> 8, -(4 << 14), 4 << 14);   /* the hand's mass */
        p->hpos = clamp_pos(p->hpos + (uint32_t)v, now, old);
        int32_t a = abs32(v) * 6;
        p->hamp += ((a > 32767 ? 32767 : a) - p->hamp) >> 7;
        x = mulq(ring_read(p, p->hpos), p->hamp);
        break;
    }
    case PD_P_FREEZE: case PD_P_SLOWMO: {
        uint32_t gl = (uint32_t)ms_len(h, p->ps[h]);
        if (h == PD_P_SLOWMO) {
            p->gcenter += xmap(PD_PARAM_MAX - p->ps[h], 2097152u, 9892) >> 10;   /* 1 / (1.5 .. 8) */
            if ((int32_t)(p->gcenter - (gl << 14) - old) < 0)
                p->gcenter = now - (gl << 14);         /* fell off the ring: skip to now */
        }
        if (--p->gclock <= 0) {
            p->gclock = (int32_t)(gl / 3u);
            for (unsigned g = 0; g < 4u; g++)
                if (!p->gr[g].on) {
                    grain_t *q = &p->gr[g];
                    int32_t j = (int32_t)(rnd(p) >> 17) - 16384;               /* -0.5 .. 0.5, Q15 */
                    int32_t jit = h == PD_P_FREEZE ? (j * (int32_t)(gl * 3u / 10u)) >> 15 : (j * 200) >> 15;
                    q->on = 1;
                    q->age = 0;
                    q->len = gl;
                    q->t = 0;
                    q->tinc = 65536u / gl;
                    q->pos = p->gcenter - ((gl >> 1) << 14) + ((uint32_t)jit << 14);
                    break;
                }
        }
        x = 0;
        for (unsigned g = 0; g < 4u; g++) {
            grain_t *q = &p->gr[g];
            if (!q->on)
                continue;
            int32_t t = (int32_t)(q->t >> 1), w = (t * (32768 - t)) >> 13;   /* 4 t (1 - t) */
            x += mulq(ring_read(p, clamp_pos(q->pos + (q->age << 14), now, old)), (w * 20316) >> 15);
            q->t += q->tinc;
            if (++q->age >= q->len)
                q->on = 0;
        }
        p->hpos = p->gcenter;
        break;
    }
    default:
        break;
    }
    if (p->fade > 0) {                                 /* the old head fades out */
        int32_t a = p->fade * 148, o;                  /* FADE * 148 ~ 32767 */
        if (p->olive) {
            o = live;
        } else {
            o = ring_read(p, p->opos);
            adv(&p->opos, p->orate);
            p->opos = clamp_pos(p->opos, now, old);
        }
        x = mulq(x, 32767 - a) + mulq(o, a);
        p->fade--;
    }
    return x;
}

/* --------------------------------------------------------------- TONE --- */

static int32_t fcut(int32_t a, int32_t lo, int32_t hi) { return lo + (((hi - lo) * a) >> 15); }

static void tone(punch_t *p, pd_sample *x, unsigned n)
{
    const uint8_t *on = p->on;
    const int32_t *ps = p->ps;
    pd_sample a[PD_BLOCK], b[PD_BLOCK];
    unsigned i;
    if (on[PD_P_KILL]) {                               /* a hole swept across low / mid / high */
        pd_svf_process(&p->kl, x, a, n);
        pd_svf_process(&p->kh, x, b, n);
        int32_t c = ps[PD_P_KILL] * 2;
        int32_t gl = ((abs32(c) >> 1) * 45875) >> 14, gm = ((abs32(c - 32768) >> 1) * 45875) >> 14,
                gh = ((abs32(c - 65536) >> 1) * 45875) >> 14;   /* x 1.4 */
        gl = gl > 32767 ? 32767 : gl;
        gm = gm > 32767 ? 32767 : gm;
        gh = gh > 32767 ? 32767 : gh;
        for (i = 0; i < n; i++)
            x[i] = mulq(a[i], gl) + mulq(x[i] - a[i] - b[i], gm) + mulq(b[i], gh);
    }
    if (on[PD_P_LOWPASS]) {
        pd_svf_set(&p->lp, fcut(ps[PD_P_LOWPASS], 5922, 30241), 26653);
        pd_svf_process(&p->lp, x, x, n);
    }
    if (on[PD_P_HIGHPASS]) {
        pd_svf_set(&p->hp, fcut(ps[PD_P_HIGHPASS], 3277, 26964), 24911);
        pd_svf_process(&p->hp, x, x, n);
    }
    if (on[PD_P_PHONE]) {
        pd_svf_set(&p->bp, fcut(ps[PD_P_PHONE], 12802, 24416), 28332);
        pd_svf_process(&p->bp, x, x, n);
        for (i = 0; i < n; i++)
            x[i] = sclip(lim(x[i]) * 9 / 4);
    }
    if (on[PD_P_WAH]) {                                /* in at a quarter: the band's peak is Q (6) */
        pd_svf_set(&p->wah, fcut(ps[PD_P_WAH], 13531, 23011), 31617);
        for (i = 0; i < n; i++)
            a[i] = x[i] >> 2;
        pd_svf_process(&p->wah, a, a, n);
        for (i = 0; i < n; i++)
            x[i] = sclip(lim(a[i]) * 5) + (x[i] >> 3);            /* soft-limited peak so resonant synths never clip */
    }
    if (on[PD_P_VOWEL]) {
        int32_t v = ps[PD_P_VOWEL] * 4, k = v >> 15, f;
        if (k > 3) k = 3;
        f = v - (k << 15);
        pd_svf_set(&p->v1, F1C[k] + (((F1C[k + 1] - F1C[k]) * f) >> 15), 32028);
        pd_svf_set(&p->v2, F2C[k] + (((F2C[k + 1] - F2C[k]) * f) >> 15), 32575);
        for (i = 0; i < n; i++)
            a[i] = b[i] = x[i] >> 2;
        pd_svf_process(&p->v1, a, a, n);
        pd_svf_process(&p->v2, b, b, n);
        for (i = 0; i < n; i++)
            x[i] = sclip(mulq(a[i], 21299) * 4 + mulq(b[i], 16384) * 4) + (x[i] >> 3);   /* tamed + soft-clipped formants */
    }
    if (on[PD_P_RESONATOR]) {                          /* a tuned comb, 50 .. 900 Hz */
        uint32_t d = xmap(PD_PARAM_MAX - ps[PD_P_RESONATOR], 12549u, 17080);   /* Q8 samples */
        for (i = 0; i < n; i++) {
            uint32_t r = p->cbw - (d >> 8);
            int32_t f = (int32_t)(d & 255u), y0 = p->cb[r & (CB_N - 1u)] * 2, y1 = p->cb[(r - 1u) & (CB_N - 1u)] * 2;
            int32_t y = y0 + (((y1 - y0) * f) >> 8);
            p->cblp += ((y - p->cblp) * 18022) >> 15;
            p->cb[p->cbw++ & (CB_N - 1u)] = st16(mulq(x[i], 11469) + mulq(p->cblp, 30474));
            x[i] = (x[i] >> 2) + sclip(lim(p->cblp) * 12 / 5);
        }
    }
    if (on[PD_P_RING]) {
        uint32_t inc = xmap(ps[PD_P_RING], 2920554u, 26136);   /* 30 .. 2500 Hz */
        for (i = 0; i < n; i++) {
            x[i] = mulq(x[i], pd_sine(p->ringph)) * 13 / 10;
            p->ringph += inc;
        }
    }
    if (on[PD_P_DRIVE]) {
        int32_t gd = (int32_t)xmap(ps[PD_P_DRIVE], 384u, 19403);   /* 1.5 .. 40x, Q8 */
        int32_t sq = (int32_t)pd_isqrt((uint32_t)gd << 8);         /* Q8 */
        int32_t mk = 4529848 / (154 + ((sq * 102) >> 8));          /* 0.54 / (0.6 + 0.4 sqrt(gd)), Q15 */
        for (i = 0; i < n; i++)
            x[i] = mulq(sclip((lim(x[i]) * gd) >> 8), mk);
        pd_svf_process(&p->drv, x, x, n);
    }
    if (on[PD_P_CRUSH]) {                              /* 12 .. 2 bits */
        int s = 4 + ((ps[PD_P_CRUSH] * 10) >> 15);
        int32_t h = 1 << (s - 1);
        for (i = 0; i < n; i++)
            x[i] = ((x[i] + h) >> s) * (1 << s);
    }
    if (on[PD_P_DECIMATE]) {
        int32_t hold = 1 + ((((ps[PD_P_DECIMATE] * ps[PD_P_DECIMATE]) >> 15) * 80) >> 15);   /* x2 for 44 kHz */
        for (i = 0; i < n; i++) {
            if (++p->dcnt >= hold) {
                p->dcnt = 0;
                p->dhold = x[i];
            }
            x[i] = p->dhold;
        }
    }
    if (on[PD_P_LOFI]) {
        int32_t a0 = ps[PD_P_LOFI];
        pd_svf_set(&p->lo1, fcut(a0, 12126, 17996), 12934);
        pd_svf_set(&p->lo2, fcut(PD_PARAM_MAX - a0, 21273, 26964), 12934);
        pd_svf_process(&p->lo1, x, x, n);
        pd_svf_process(&p->lo2, x, x, n);
        int32_t hiss = (655 * a0) >> 15, crk = (3355 * a0) >> 15, wow = (8192 * a0) >> 15;
        for (i = 0; i < n; i++) {
            uint32_t r = rnd(p);
            int32_t r16 = (int32_t)(r >> 16) - 32768, y = sclip(lim(x[i]) * 3) + ((r16 * hiss) >> 15);
            if ((r & 0xFFFFFFu) < (uint32_t)crk)
                y += (r16 * ((9830 * a0) >> 15)) >> 15;            /* a crackle */
            p->lofiph += 58411u;                                   /* 0.6 Hz */
            x[i] = mulq(y, 32767 - ((wow * (16384 + (pd_sine(p->lofiph) >> 1))) >> 15));
        }
    }
}

/* -------------------------------------------------------------- SPACE --- */

static int32_t line_tap(const int16_t *b, uint32_t mask, uint32_t w, uint32_t d16)   /* d16: Q16 samples back */
{
    uint32_t r = w - 1u - (d16 >> 16);
    int32_t f = (int32_t)((d16 >> 1) & 0x7FFFu), a = b[r & mask] * 2, c = b[(r - 1u) & mask] * 2;
    return a + (((c - a) * f) >> 15);
}

static int32_t shift_tick(shifter_t *s, int32_t x, int32_t ratio)   /* ratio Q16 */
{
    s->b[s->w++ & SH_M] = st16(x);
    int32_t ph = (int32_t)s->ph + 65536 - ratio, win = SH_WIN << 16;
    if (ph >= win) ph -= win;
    else if (ph < 0) ph += win;
    s->ph = (uint32_t)ph;
    uint32_t d2 = s->ph + (uint32_t)(win / 2);
    if (d2 >= (uint32_t)win) d2 -= (uint32_t)win;
    int32_t t = (int32_t)(((s->ph >> 7) * 2147u) >> 16);           /* ph / win, Q15 */
    int32_t g1 = 32767 - abs32(2 * t - 32768);
    if (g1 < 0) g1 = 0;
    return mulq(line_tap(s->b, SH_M, s->w, s->ph + (2u << 16)), g1)
         + mulq(line_tap(s->b, SH_M, s->w, d2 + (2u << 16)), 32767 - g1);
}

static int32_t uni(uint32_t ph) { return 16384 + (pd_sine(ph) >> 1); }   /* 0.5 + 0.5 sin, Q15 */

/* the delay bus: half rate */
static int32_t bus_tap(const punch_t *p, uint32_t d8)     /* d8: full-rate samples back, Q8 */
{
    uint32_t pos = (p->bwc << 8) - d8, i = (pos >> 9) & BUS_M;
    int32_t f = (int32_t)((pos >> 1) & 255u), a = p->bus[i] * 2, b = p->bus[(i + 1u) & BUS_M] * 2;
    return a + (((b - a) * f) >> 8);
}
static void bus_push(punch_t *p, int32_t v)
{
    if (p->bwc & 1u)
        p->bus[(p->bwc >> 1) & BUS_M] = st16((p->bpend + v) >> 1);
    else
        p->bpend = v;
    p->bwc++;
}

static void space(punch_t *p, pd_sample *x, pd_sample *L, pd_sample *R, unsigned n)
{
    const uint8_t *on = p->on;
    const int32_t *ps = p->ps;
    unsigned i;
    int bus_on = on[PD_P_ECHO] || on[PD_P_PINGPONG] || on[PD_P_DUB];
    int rv_on = on[PD_P_REVERB] || on[PD_P_SHIMMER];
    /* the sends wake up clean: what an idle line still held is old */
    if (bus_on && p->btail <= TAIL_MIN) {
        zero16(p->bus, BUS_N);
        p->blp = p->bhp = p->bband = p->binlp = p->behp = 0;
    }
    if (rv_on && p->rtail <= TAIL_MIN) {
        zero16(p->fdn, FDN_TOTAL);
        for (unsigned q = 0; q < 8u; q++)
            p->fdn_lp[q] = 0;
        p->shimfb = p->rhp = 0;
    }
    if (bus_on) {                                      /* the newest of the three sets the character */
        uint32_t best = 0;
        static const uint8_t B[3] = { PD_P_ECHO, PD_P_PINGPONG, PD_P_DUB };
        for (unsigned k = 0; k < 3u; k++)
            if (on[B[k]] && p->order[B[k]] >= best) {
                best = p->order[B[k]];
                p->bmode = B[k];
            }
    }
    int pitch = on[PD_P_PITCH] ? (ps[PD_P_PITCH] * 25) >> 15 : 12;
    int32_t echo_d = (bus_on || p->btail > TAIL_MIN) ? (int32_t)xmap(ps[PD_P_ECHO], 2647u, 14846) << 8 : 0;   /* 60 .. 740 ms */
    int32_t pp_fb = 6554 + ((23593 * ps[PD_P_PINGPONG]) >> 15);              /* 0.2 .. 0.92 */
    int32_t dub_fb = 16384 + ((18022 * ps[PD_P_DUB]) >> 15);                 /* 0.5 .. 1.05 */
    if (!on[PD_P_DUB]) dub_fb = 16384;              /* let go: the loop under 1 (0.5 x 1.6 x the band 0.8), it fades */
    int32_t size = ps[PD_P_REVERB];
    if (on[PD_P_SHIMMER]) {
        size = on[PD_P_REVERB] ? size : 0;
        size = size > 27853 ? size : 27853;
    }
    int32_t rfb = 22938 + ((9175 * size) >> 15);                             /* 0.7 .. 0.98 */
    int32_t rdamp = 16384 - ((6554 * size) >> 15);                           /* the damping's pole */
    int32_t shim_fb = 9830 + ((14746 * ps[PD_P_SHIMMER]) >> 15);
    uint32_t ph_inc = on[PD_P_PHASER] ? xmap(ps[PD_P_PHASER], 4868u, 25895) : 0u;
    uint32_t pan_inc = on[PD_P_AUTOPAN] ? xmap(ps[PD_P_AUTOPAN], 19470u, 24195) : 0u;
    int32_t chdep = 80 + ((520 * ps[PD_P_CHORUS]) >> 15), flfb = (30147 * ps[PD_P_FLANGER]) >> 15;
    int32_t wide = (19661 * ps[PD_P_WIDE]) >> 15, submix = ps[PD_P_SUB];
    int32_t btail = 0, rtail = 0;
    pd_sample sub_b[PD_BLOCK];
    if (on[PD_P_PITCH])
        for (i = 0; i < n; i++)
            x[i] = shift_tick(&p->shp, x[i], SEMI_Q16[pitch]);
    if (on[PD_P_SUB]) {
        for (i = 0; i < n; i++)
            sub_b[i] = shift_tick(&p->shs, x[i], 32768);
        pd_svf_process(&p->sub, sub_b, sub_b, n);
        for (i = 0; i < n; i++)
            x[i] = mulq(x[i], 32767 - (submix >> 1)) + 2 * mulq(sub_b[i], (submix * 29491) >> 15);
    }

    for (i = 0; i < n; i++) {
        int32_t m = x[i], l = m, r = m;
        if (on[PD_P_CHORUS]) {
            p->ch[p->chw++ & (CH_N - 1u)] = st16(m);
            p->lfo1 += 77881u;                                          /* 0.8 Hz */
            uint32_t dch_l = (520u << 16) + (uint32_t)chdep * ((uint32_t)uni(p->lfo1) << 1);
            uint32_t dch_r = (600u << 16) + (uint32_t)chdep * ((uint32_t)uni(p->lfo1 + 1431655765u) << 1);
            int32_t a = line_tap(p->ch, CH_N - 1u, p->chw, dch_l);
            int32_t b = line_tap(p->ch, CH_N - 1u, p->chw, dch_r);
            l = mulq(m, 19661) + mulq(a, 19661);
            r = mulq(m, 19661) + mulq(b, 19661);
        }
        if (on[PD_P_FLANGER]) {
            p->lfo2 += 21417u;                                          /* 0.22 Hz */
            p->fll[p->flw & (FL_N - 1u)] = st16(l + mulq(p->flfbl, flfb));
            p->flr[p->flw & (FL_N - 1u)] = st16(r + mulq(p->flfbr, flfb));
            p->flw++;
            uint32_t dl = (uint32_t)(24 << 16) + (uint32_t)uni(p->lfo2) * 480u;            /* 24 .. 264 samples */
            uint32_t dr = (uint32_t)(24 << 16) + (uint32_t)uni(p->lfo2 + 1073741824u) * 480u;
            int32_t a = line_tap(p->fll, FL_N - 1u, p->flw, dl), b = line_tap(p->flr, FL_N - 1u, p->flw, dr);
            p->flfbl = a;
            p->flfbr = b;
            l = mulq(l + a, 19661);
            r = mulq(r + b, 19661);
        }
        if (on[PD_P_PHASER]) {
            p->lfo3 += ph_inc;
            int32_t cl = 11469 + ((19661 * uni(p->lfo3)) >> 15), cr = 11469 + ((19661 * uni(p->lfo3 + 1073741824u)) >> 15);
            int32_t a = lim(l + mulq(p->phfbl, 18022)), b = lim(r + mulq(p->phfbr, 18022));
            for (unsigned k = 0; k < 6u; k++) {        /* first-order all-passes: y = -c x + s; s = x + c y */
                int32_t ya = lim(-mulq(a, cl) + p->apl[k]);
                p->apl[k] = lim(a + mulq(ya, cl));
                a = ya;
                int32_t yb = lim(-mulq(b, cr) + p->apr[k]);
                p->apr[k] = lim(b + mulq(yb, cr));
                b = yb;
            }
            p->phfbl = a;
            p->phfbr = b;
            l = mulq(l + a, 19661);
            r = mulq(r + b, 19661);
        }
        if (on[PD_P_AUTOPAN]) {
            p->lfo4 += pan_inc;
            int32_t s = (pd_sine(p->lfo4) * 29491) >> 15, mm = mulq((l + r) >> 1, 30123);   /* 0.9 swing, 0.92 level */
            l = 2 * mulq(mm, (32767 - s) >> 1);
            r = 2 * mulq(mm, (32767 + s) >> 1);
        }
        if (on[PD_P_WIDE]) {
            p->wd[p->wdw++ & (WD_N - 1u)] = st16((l + r) >> 1);
            int32_t d = 2 * mulq(line_tap(p->wd, WD_N - 1u, p->wdw, 600u << 16), wide);
            l += d;
            r -= d;
        }

        /* the sends */
        int32_t wl = 0, wr = 0, in = bus_on ? (l + r) >> 1 : 0;
        if (bus_on || p->btail > TAIL_MIN) {
            int32_t a, b;
            switch (p->bmode) {
            case PD_P_PINGPONG:                        /* L at 300 ms, R at 600, L at 900 ... */
                a = bus_tap(p, 13235u << 8);
                b = bus_tap(p, 26471u << 8);
                p->blp += ((b - p->blp) * 14746) >> 15;
                bus_push(p, in + mulq(p->blp, pp_fb));
                wl += mulq(a, 26214);
                wr += mulq(b, 26214);
                break;
            case PD_P_DUB: {                           /* 375 ms, a band in the loop, can run away while held */
                a = bus_tap(p, 16544u << 8);
                b = bus_tap(p, (16544u - 3000u) << 8);
                p->bhp += ((a - p->bhp) * 1815) >> 15;
                p->bband += ((a - p->bhp - p->bband) * 6303) >> 15;
                bus_push(p, sclip(in + ((lim(p->bband) * ((dub_fb * 26214) >> 15)) >> 14)));   /* 1.6 x fb */
                wl += mulq(a, 24576);
                wr += mulq(b, 19661);
                break;
            }
            default: {                                 /* ECHO: the time is the amount; R a hair later. The time
                                                        * glides to it (~25 ms): turned, the echoes bend in pitch.
                                                        * Pre-LP cuts half-rate foldback; feedback HPF keeps DUB THROW clean. */
                if (!p->echo_cur)
                    p->echo_cur = echo_d;
                p->echo_cur += (echo_d - p->echo_cur) >> 10;
                const int32_t ed = p->echo_cur;
                a = bus_tap(p, (uint32_t)ed);
                b = bus_tap(p, (uint32_t)pd_clamp(ed + (ed >> 6), 0, 32600 << 8));
                p->binlp = bus_on ? p->binlp + (((in - p->binlp) * 19661) >> 15) : 0;
                p->blp += ((a - p->blp) * 13107) >> 15;
                {
                    int32_t dh = p->blp - p->behp;
                    p->behp += (dh + (dh > 0 ? 63 : dh < 0 ? -63 : 0)) >> 6;
                }
                int32_t fb = p->blp - p->behp;
                bus_push(p, p->echo_fb > 24000 ? sclip(p->binlp + (((lim(fb) >> 1) * p->echo_fb) >> 14))
                                               : p->binlp + mulq(fb, p->echo_fb));
                wl += mulq(a, 22938);
                wr += mulq(b, 22938);
                break;
            }
            }
            int32_t e = abs32(a) > abs32(b) ? abs32(a) : abs32(b);
            if (e > btail) btail = e;
        }
        if (rv_on || p->rtail > TAIL_MIN) {
            int32_t rin = on[PD_P_REVERB] ? (l + r) >> 1 : 0;
            if (on[PD_P_SHIMMER])
                rin += shift_tick(&p->shm, mulq(l + r, 13107) + mulq(p->shimfb, shim_fb), 131072);
            int32_t rs = 0;
            if (rv_on) {
                int32_t dh = rin - p->rhp;
                p->rhp += (dh + (dh > 0 ? 63 : dh < 0 ? -63 : 0)) >> 6;
                rs = mulq(rin - p->rhp, 11469);        /* 0.35, subtle low-cut keeps long tails clear */
            }
            int32_t v[8], s = 0;
            for (unsigned q = 0; q < 8u; q++) {
                v[q] = p->fdn[p->fdn_off[q] + p->fdn_pos[q]] * 4;
                s += v[q];
            }
            s >>= 2;                                   /* Householder 8: y = x - (2/8) sum */
            for (unsigned q = 0; q < 8u; q++) {
                int32_t y = v[q] - s;
                p->fdn_lp[q] += (((y - p->fdn_lp[q]) >> 2) * rdamp) >> 13;
                int32_t w = mulq(p->fdn_lp[q], rfb) + ((q & 1u) ? -rs : rs);
                p->fdn[p->fdn_off[q] + p->fdn_pos[q]] = (int16_t)pd_clamp(w >> 2, -32000, 32000);
                if (++p->fdn_pos[q] >= FDN_LEN[q])
                    p->fdn_pos[q] = 0;
            }
            int32_t ol = (v[0] + v[2] + v[4] + v[6]) >> 1, orr = (v[1] + v[3] + v[5] + v[7]) >> 1;
            p->shimfb = (ol + orr) >> 1;
            wl += ol;
            wr += orr;
            int32_t e = abs32(ol) > abs32(orr) ? abs32(ol) : abs32(orr);
            if (e > rtail) rtail = e;
        }
        L[i] = sclip(l + wl);
        R[i] = sclip(r + wr);
    }
    /* a tail is over once a whole block stays under TAIL_MIN (the peak of what the lines give back) */
    p->btail = bus_on ? 32767 : btail;
    p->rtail = rv_on ? 32767 : rtail;
}

/* ------------------------------------------------------------- render --- */

void pd_punch_render(void *st, const pd_sample *in, pd_sample *L, pd_sample *R, unsigned n)
{
    punch_t *p = st;
    pd_sample x[PD_BLOCK];
    uint32_t n0 = p->wc;
    unsigned i;

    /* the slip ring takes everything that comes in, always */
    for (i = 0; i < n; i++) {
        int32_t v = lim(in[i]);
        if (p->wc & 1u)
            p->ring[(p->wc >> 1) & RING_M] = st16((p->pend + v) >> 1);
        else
            p->pend = v;
        p->wc++;
    }

    /* who is on, who just came on; the newest TIME effect (not GATE) owns the head */
    int nh = -1, any = 0;
    uint32_t best = 0;
    for (unsigned f = 0; f < PD_PUNCH_FX; f++) {
        uint8_t o = (uint8_t)((p->held[f] | p->latched[f]) != 0);
        if (o && !p->was[f]) {
            p->order[f] = ++p->ordc;
            switch (f) {                               /* fresh state for the ones with memory */
            case PD_P_RESONATOR: zero16(p->cb, CB_N); p->cblp = 0; break;
            case PD_P_FLANGER: p->flfbl = p->flfbr = 0; break;
            case PD_P_PHASER:
                for (unsigned k = 0; k < 6u; k++) p->apl[k] = p->apr[k] = 0;
                p->phfbl = p->phfbr = 0;
                break;
            case PD_P_GATE: p->gph = 0; p->gsm = 32767; break;
            case PD_P_LOWPASS: p->lp.low = p->lp.band = 0; break;
            case PD_P_HIGHPASS: p->hp.low = p->hp.band = 0; break;
            case PD_P_PHONE: p->bp.low = p->bp.band = 0; break;
            case PD_P_WAH: p->wah.low = p->wah.band = 0; break;
            case PD_P_VOWEL: p->v1.low = p->v1.band = p->v2.low = p->v2.band = 0; break;
            default: break;
            }
        }
        p->was[f] = p->on[f] = o;
        {
            int32_t d = p->drive[f], t = p->amount[f];
            if (o && d >= 0 && PD_PUNCH_RANGE[f][0] >= 0)
                t = PD_PUNCH_RANGE[f][0] + (((PD_PUNCH_RANGE[f][1] - PD_PUNCH_RANGE[f][0]) * d) >> 15);
            p->ps[f] += (t - p->ps[f]) >> 3;
        }
        any |= o;
        if (o && f < PD_PUNCH_BANK && f != PD_P_GATE && p->order[f] > best) {
            best = p->order[f];
            nh = (int)f;
        }
    }
    if (nh != p->head) {
        if (nh >= 0)
            head_start(p, nh, NOW(n0 + 1u));
        else
            head_release(p);
    }
    if (p->head == PD_P_TAPESTOP)
        p->hdec = (int32_t)((1u << 24) / xmap(p->ps[PD_P_TAPESTOP], 4412u, 20099));   /* 0.1 .. 3 s to a stop */

    if (!any && p->head < 0 && p->fade == 0 && p->btail <= TAIL_MIN && p->rtail <= TAIL_MIN) {
        for (i = 0; i < n; i++)                        /* nothing on: straight through */
            L[i] = R[i] = in[i];
        return;
    }

    for (i = 0; i < n; i++)
        x[i] = head_tick(p, n0 + i + 1u, lim(in[i]));
    if (p->on[PD_P_GATE]) {
        uint32_t inc = xmap(p->ps[PD_P_GATE], 194704u, 14684);     /* 2 .. 24 Hz */
        for (i = 0; i < n; i++) {
            p->gph += inc;
            p->gsm += (((p->gph < 0x80000000u) ? 32767 : 0) - p->gsm) >> 4;
            x[i] = mulq(x[i], p->gsm);
        }
    }
    tone(p, x, n);
    space(p, x, L, R, n);
}

static void punch_process(void *st, const pd_sample *in, pd_sample *out, unsigned n)
{
    pd_sample l[PD_BLOCK], r[PD_BLOCK];
    pd_punch_render(st, in, l, r, n);
    for (unsigned i = 0; i < n; i++)
        out[i] = (l[i] + r[i]) >> 1;
}

static void punch_set(void *st, unsigned id, int32_t v) { pd_punch_amount(st, id, v); }

static const char *const PUNCH_PARAM_NAMES[PD_PUNCH_FX] = { 0 };

const PendelDSP PD_PUNCH = {
    "Punch", sizeof(punch_t), punch_mem, PD_PUNCH_FX, PUNCH_PARAM_NAMES,
    punch_init, punch_process, punch_reset, punch_set,
};

/* --------------------------------------------------------------- text --- */

static char *put_s(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static char *put_u(char *d, uint32_t v)
{
    char t[10];
    int k = 0;
    do {
        t[k++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (k)
        *d++ = t[--k];
    *d = 0;
    return d;
}
static char *put_c(char *d, uint32_t v, unsigned dec)    /* v / 10^dec with dec decimals */
{
    uint32_t div = dec == 2 ? 100u : 10u;
    d = put_u(d, v / div);
    *d++ = '.';
    if (dec == 2)
        *d++ = (char)('0' + v / 10u % 10u);
    *d++ = (char)('0' + v % 10u);
    *d = 0;
    return d;
}

void pd_punch_value_text(unsigned fx, int32_t a, char *o)
{
    a = pd_clamp(a, 0, PD_PARAM_MAX);
    switch (fx) {
    case PD_P_STUTTER: put_s(put_u(o, xmap(a, 25, 21798)), " MS"); break;
    case PD_P_ROLL: case PD_P_SHUFFLE: put_s(put_u(o, xmap(a, 60, 13607)), " MS"); break;
    case PD_P_BUILD: put_s(put_u(o, xmap(a, 60, 18614)), " MS"); break;
    case PD_P_FREEZE: put_s(put_u(o, xmap(a, 25, 16384)), " MS"); break;
    case PD_P_REVERSE: put_s(put_c(o, xmap(a, 50, 8192), 2), "X"); break;
    case PD_P_VARISPEED: put_s(put_c(o, xmap(a, 25, 12288), 2), "X"); break;
    case PD_P_SLOWMO: put_s(put_c(o, xmap(a, 150, 9892), 2), "X"); break;
    case PD_P_SPINBACK: put_s(put_c(o, 150u + (uint32_t)((a * 500) >> 15), 2), "X"); break;
    case PD_P_TAPESTOP: put_s(put_c(o, xmap(a, 10, 20099), 2), " S"); break;
    case PD_P_GATE: put_s(put_c(o, xmap(a, 20, 14684), 1), " HZ"); break;
    case PD_P_SCRATCH: put_s(o, "HAND"); break;
    case PD_P_LOWPASS: put_s(put_u(o, xmap(a, 70, 30398)), " HZ"); break;
    case PD_P_HIGHPASS: put_s(put_u(o, xmap(a, 40, 29609)), " HZ"); break;
    case PD_P_PHONE: put_s(put_u(o, xmap(a, 300, 14518)), " HZ"); break;
    case PD_P_WAH: put_s(put_u(o, xmap(a, 350, 11850)), " HZ"); break;
    case PD_P_RING: put_s(put_u(o, xmap(a, 30, 26136)), " HZ"); break;
    case PD_P_RESONATOR: put_s(put_u(o, xmap(a, 50, 17080)), " HZ"); break;
    case PD_P_PHASER: put_s(put_c(o, xmap(a, 5, 25895), 2), " HZ"); break;
    case PD_P_AUTOPAN: put_s(put_c(o, xmap(a, 20, 24195), 2), " HZ"); break;
    case PD_P_ECHO: put_s(put_u(o, xmap(a, 60, 14846)), " MS"); break;
    case PD_P_VOWEL: { static const char *const V[5] = { "U", "O", "A", "E", "I" }; put_s(o, V[(a * 5) >> 15]); break; }
    case PD_P_KILL: { static const char *const K[3] = { "LOWS", "MIDS", "HIGHS" }; put_s(o, K[(a * 2 + 16384) >> 15]); break; }
    case PD_P_CRUSH: put_s(put_u(o, 12u - (uint32_t)((a * 10) >> 15)), " BIT"); break;
    case PD_P_DECIMATE: put_s(put_u(o, PD_FS / (uint32_t)(1 + ((((a * a) >> 15) * 80) >> 15))), " HZ"); break;
    case PD_P_DRIVE: put_s(put_u(o, 4u + (uint32_t)((a * 29) >> 15)), " DB"); break;
    case PD_P_PITCH: {
        int32_t s = ((a * 25) >> 15) - 12;
        if (s > 0) *o++ = '+';
        else if (s < 0) { *o++ = '-'; s = -s; }
        put_s(put_u(o, (uint32_t)s), " ST");
        break;
    }
    default: put_s(put_u(o, ((uint32_t)a * 100u + 16383u) / 32767u), "%"); break;
    }
}
