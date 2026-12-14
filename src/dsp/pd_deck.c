/* SPDX-License-Identifier: GPL-3.0-only
 * Port of NU//METAL SKRATCHMASTER PRO 4.0's deck (FM-1) to Pendel; Pendel: Copyright (C) 2026 Leo Kuroshita
 * (@kurogedelic), Hügelton Instruments. */
#include "pd_deck.h"
#include "pd_adpcm.h"
#include "pd_looper.h"

#define DK_Q 12                                  /* the needle and its speed: Q12 samples (a 9 s record fits 31 bits) */
#define DK_ONE (1 << DK_Q)
#define DK_SLOTS 4                               /* decoded tape blocks kept: a scratch stays within a few */
#define DK_RELEASE (PD_FS * 70u / 1000u)         /* no jog click for 70 ms: the hand has let go */
#define DK_FLICK (PD_FS * 34u / 1000u)           /* the last click under 34 ms after the one before: thrown */
#define DK_FRZ_WIN 5600u                         /* the freeze's sliver: 127 ms */
#define DK_FADER_SH 3                            /* the crossfader's slew a sample: ~0.2 ms */
#define DK_HAND_MAX (PD_FS << DK_Q)              /* the hand leads the needle by at most a second */

typedef char dk_len_fits[(uint32_t)PD_FS * PD_LOOPER_SECONDS < 450000u ? 1 : -1];   /* Q12 positions stay in int32 */

static const char *const DECK_NAMES[PD_DECK_PARAMS] = { "Deck Level", "Reach", "Torque", "Drop", "Pitch", "Jog" };

const char *const PD_TECH_NAME[PD_TECHS] = { "BABY", "DRAG", "STAB", "FORWARD", "BACKWARD", "CHIRP", "TRANSFORM",
    "TEAR", "FLARE", "2-CLICK", "ORBIT", "CRAB", "TWIDDLE", "TAZER", "SCRIBBLE", "HYDROPLANE", "LASER", "COMBO" };
const char *const PD_LFX_NAME[PD_LFX_COUNT] = { "FREEZE", "GRAIN", "REVERSE", "HALF", "CHOP", "RISER" };
/* Q15 reciprocals 32768 / (n + 1) for fast box anti-aliasing (zero per-sample divides) */
static const uint16_t INV_BOX[26] = {
    32768, 16384, 10923, 8192, 6554, 5461, 4681, 4096, 3641, 3277, 2979, 2731, 2521,
    2341, 2185, 2048, 1928, 1820, 1725, 1638, 1560, 1489, 1425, 1365, 1311, 1260,
};

/* ------------------------------------------------------------------------------------------- the scores --- */
/* The record's motion as key points (tick, where in the REACH 0..100, how it gets there: e = eased like a hand,
 * l = linear, i = accelerating) and the crossfader's open stretches (from tick, to tick). 64 ticks a beat; a
 * technique is 1 or 2 beats and loops while held. As NU//METAL SKRATCHMASTER PRO 4.0. */
#define NTECH PD_TECH_COMBO
#define KP_END 255
static const uint8_t KP_BABY[] = { 0, 0, 'e', 16, 100, 'e', 32, 0, 'e', 48, 100, 'e', 64, 0, 'e', KP_END };
static const uint8_t KP_SLOW[] = { 0, 0, 'e', 32, 100, 'e', 64, 0, 'e', KP_END };
static const uint8_t KP_DRAG[] = { 0, 0, 'e', 64, 100, 'e', 128, 0, 'e', KP_END };
static const uint8_t KP_STAB[] = { 0, 0, 'e', 5, 70, 'l', 16, 70, 'e', 28, 0, 'e', 32, 0, 'e', 37, 70, 'l', 48, 70, 'e',
                                   60, 0, 'e', 64, 0, 'e', KP_END };
static const uint8_t KP_TEAR[] = { 0, 0, 'e', 22, 100, 'e', 34, 50, 'e', 42, 50, 'e', 56, 0, 'e', 64, 0, 'e', KP_END };
static const uint8_t KP_HYDRO[] = { 0, 0, 'l', 54, 90, 'l', 56, 90, 'e', 63, 0, 'e', 64, 0, 'e', KP_END };
static const uint8_t KP_LASER[] = { 0, 0, 'e', 14, 100, 'i', 16, 100, 'e', 30, 0, 'e', 32, 0, 'e', 46, 100, 'i', 48, 100,
                                    'e', 62, 0, 'e', 64, 0, 'e', KP_END };
#define OPEN_ALL ((const uint8_t *)0)
static const uint8_t FD_FWD[] = { 0, 16, 32, 48, KP_END };
static const uint8_t FD_BACK[] = { 16, 32, 48, 64, KP_END };
static const uint8_t FD_STAB[] = { 0, 6, 32, 38, KP_END };
static const uint8_t FD_CHIRP[] = { 0, 12, 20, 44, 52, 64, KP_END };
static const uint8_t FD_TRANS[] = { 0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, KP_END };
static const uint8_t FD_FLARE[] = { 0, 14, 18, 46, 50, 64, KP_END };
static const uint8_t FD_FLARE2[] = { 0, 9, 12, 20, 23, 41, 44, 52, 55, 64, KP_END };
static const uint8_t FD_ORBIT[] = { 0, 7, 9, 23, 25, 39, 41, 55, 57, 64, KP_END };
static const uint8_t FD_CRAB[] = { 2, 4, 5, 7, 8, 10, 11, 13, 18, 20, 21, 23, 24, 26, 27, 29,
                                   34, 36, 37, 39, 40, 42, 43, 45, 50, 52, 53, 55, 56, 58, 59, 61, KP_END };
static const uint8_t FD_TWID[] = { 2, 5, 7, 10, 18, 21, 23, 26, 34, 37, 39, 42, 50, 53, 55, 58, KP_END };
static const uint8_t FD_TAZER[] = { 1, 3, 4, 6, 7, 9, 23, 25, 26, 28, 29, 31, 43, 45, 46, 48, 49, 51, KP_END };
static const uint8_t FD_HYDRO[] = { 0, 55, KP_END };
static const uint8_t FD_LASER[] = { 0, 15, 32, 47, KP_END };
typedef struct { const uint8_t *kp, *fd; uint8_t beats, wig_n, wig_a; } tech_t;   /* wiggle: cycles a beat, % of reach */
static const tech_t TECH[NTECH] = {
    { KP_BABY, OPEN_ALL, 1, 0, 0 },  { KP_DRAG, OPEN_ALL, 2, 0, 0 },  { KP_STAB, FD_STAB, 1, 0, 0 },
    { KP_BABY, FD_FWD, 1, 0, 0 },    { KP_BABY, FD_BACK, 1, 0, 0 },   { KP_BABY, FD_CHIRP, 1, 0, 0 },
    { KP_SLOW, FD_TRANS, 1, 0, 0 },  { KP_TEAR, OPEN_ALL, 1, 0, 0 },  { KP_SLOW, FD_FLARE, 1, 0, 0 },
    { KP_SLOW, FD_FLARE2, 1, 0, 0 }, { KP_BABY, FD_ORBIT, 1, 0, 0 },  { KP_BABY, FD_CRAB, 1, 0, 0 },
    { KP_BABY, FD_TWID, 1, 0, 0 },   { KP_TEAR, FD_TAZER, 1, 0, 0 },  { KP_SLOW, OPEN_ALL, 1, 16, 9 },
    { KP_HYDRO, FD_HYDRO, 1, 24, 4 }, { KP_LASER, FD_LASER, 1, 0, 0 },
};
#define NPHRASE 8
static const uint8_t PHRASE[NPHRASE][4] = {     /* COMBO: routines of four, the last one the flourish */
    { PD_TECH_BABY, PD_TECH_CHIRP, PD_TECH_FLARE, PD_TECH_CRAB },
    { PD_TECH_STAB, PD_TECH_STAB, PD_TECH_TRANS, PD_TECH_TEAR },
    { PD_TECH_CHIRP, PD_TECH_FLARE2, PD_TECH_ORBIT, PD_TECH_TAZER },
    { PD_TECH_FWD, PD_TECH_BACK, PD_TECH_SCRIBBLE, PD_TECH_FLARE },
    { PD_TECH_TEAR, PD_TECH_CHIRP, PD_TECH_TWIDDLE, PD_TECH_LASER },
    { PD_TECH_DRAG, PD_TECH_ORBIT, PD_TECH_CRAB, PD_TECH_CRAB },
    { PD_TECH_HYDRO, PD_TECH_FWD, PD_TECH_FLARE2, PD_TECH_TWIDDLE },
    { PD_TECH_BABY, PD_TECH_TRANS, PD_TECH_CHIRP, PD_TECH_TAZER },
};

static uint32_t tech_fd[NTECH][4];              /* the fader as bits, a tick each (128 ticks = 2 beats) */
static uint8_t tech_clicks[NTECH];              /* 1: the fader moves (HAMSTER reverses it), 0: open throughout */
static uint8_t tech_built;

static void build_tech(void)
{
    for (unsigned k = 0; k < NTECH; k++) {
        const uint8_t *f = TECH[k].fd;
        tech_clicks[k] = f != OPEN_ALL;
        for (unsigned j = 0; j < 4u; j++)
            tech_fd[k][j] = f ? 0u : ~0u;
        if (f)
            for (; f[0] != KP_END; f += 2)
                for (unsigned a = f[0]; a < f[1] && a < 128u; a++)
                    tech_fd[k][a >> 5] |= 1u << (a & 31u);
        if (TECH[k].beats == 1u) {
            tech_fd[k][2] = tech_fd[k][0];
            tech_fd[k][3] = tech_fd[k][1];
        }
    }
    tech_built = 1;
}

static int32_t bump(int32_t u)                  /* 0..32767 -> 0..32767, (1 - cos) / 2: a hand's turn */
{
    return (32767 - pd_sine(((uint32_t)u << 16) + 0x40000000u)) >> 1;
}

unsigned pd_deck_tech_beats(unsigned t) { return t < NTECH ? TECH[t].beats : 1u; }

int32_t pd_deck_tech_pos(unsigned t, uint32_t ph)
{
    if (t >= NTECH)
        return 0;
    const uint8_t *k = TECH[t].kp;
    const int32_t tq = (int32_t)(ph >> 6);      /* ticks, Q4 */
    int32_t p;
    while (k[3] != KP_END && (int32_t)k[3] << 4 <= tq)
        k += 3;
    if (k[3] == KP_END)
        p = k[1] * 327;
    else {
        const int32_t t0 = (int32_t)k[0] << 4, t1 = (int32_t)k[3] << 4, p0 = k[1] * 327, p1 = k[4] * 327;
        int32_t u = t1 > t0 ? (tq - t0) * 32767 / (t1 - t0) : 32767;
        u = pd_clamp(u, 0, 32767);
        if (k[5] == 'e')
            u = bump(u);
        else if (k[5] == 'i')
            u = (u * u) >> 15;
        p = p0 + (((p1 - p0) * u) >> 15);
    }
    if (TECH[t].wig_n) {                        /* SCRIBBLE, HYDROPLANE: the tensed arm, the finger's judder */
        const uint32_t w = (ph * TECH[t].wig_n) & 0xFFFFu;
        const int32_t tri = w < 32768u ? (int32_t)w - 16384 : 49151 - (int32_t)w;
        p += tri * TECH[t].wig_a / 50;
    }
    return pd_clamp(p, 0, 32767);
}

unsigned pd_deck_tech_open(unsigned t, uint32_t ph, int hamster)
{
    if (t >= NTECH)
        return 1;
    if (!tech_built)
        build_tech();
    const uint32_t tick = (ph >> 10) & 127u, o = tech_fd[t][tick >> 5] >> (tick & 31u) & 1u;
    return tech_clicks[t] && hamster ? o ^ 1u : o;
}

/* ------------------------------------------------------------------------------------------- the deck --- */
static const uint16_t PITCH[25] = {   /* 2^(semitone / 12), 32768 = 1x */
    16384, 17358, 18390, 19484, 20643, 21870, 23170, 24548, 26008, 27554, 29193, 30929,
    32767, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65535 };
static const uint8_t TORQUE_SH[4] = { 10, 8, 6, 0 };   /* the motor pulling the record to speed, a block (0: at once) */
static const uint16_t BRAKE_MS[4] = { 1600, 1200, 900, 600 };

typedef struct {
    void *looper;
    int16_t cache[DK_SLOTS][PD_LOOPER_BLOCK];
    int32_t tag[DK_SLOTS];
    uint32_t last_slot, next_slot;
    uint32_t len, beat_set;
    int32_t pos, rate;                          /* Q12: the needle (0 .. len), its speed a frame */
    int32_t hand;                               /* Q12: how far the hand leads the needle */
    int32_t anchor;                             /* Q12: a technique's spot on the record */
    int32_t frz, frz_off;                       /* Q12: the freeze's start, the needle in it */
    int32_t gr_c, gr_p0, gr_p1;                 /* GRAIN: cloud center and two overlapping grain playheads (Q12) */
    uint32_t gr_ph, gr_len;                     /* GRAIN: phase (0..gr_len-1), grain length (samples) */
    uint32_t ch_left, ch_len;                   /* CHOP: slice countdown and length (samples) */
    int32_t ch_rate;                            /* CHOP: current slice rate (Q12) */
    uint32_t rs_len, rs_off, rs_rep;            /* RISER: shrinking repeat length, sample offset, repeat counter */
    int32_t rs_rate;                            /* RISER: climbing playback rate (Q12) */
    int32_t mot, brake_r;                       /* the motor's speed; the brake's speed in Q20 */
    uint32_t mode, sel, tech, phrase, pstep;
    uint32_t ph, phacc, pending, last16, bar_last;
    uint32_t since, flick_dt;
    int32_t flick;                              /* Q12: the record's speed at the last jog click */
    int32_t fader, tame1, tame2, tame_k, dcz;
    uint32_t angle, rng;
    int32_t level, motor, jog_gain;
    uint32_t reach, torque, drop;
    uint8_t cut, hamster, gate;
    /* the mailbox: the main loop writes these, the audio block takes them at its start (each one word) */
    volatile int32_t jog_total, scrub_total;
    volatile uint32_t spin_n, brake_n;
    volatile uint8_t scr_req, frz_req, lfx_id, cut_req;
    int32_t jog_seen, scrub_seen;
    uint32_t spin_seen, brake_seen, pend_n;
    uint8_t scr_on, frz_on, lfx_cur, cut_on;
    /* FLYWHEEL: SLICE, VARI, GRAIN still */
    uint32_t sl_pts[PD_DECK_SLICES + 1];        /* the cuts, and the record's length after the last */
    volatile uint32_t sl_n;                     /* (0: none set) */
    uint32_t sl_idx, sl_len, sl_left, sl_idle, sl_ratn, sl_rat_left, sl_rat_t;
    int32_t sl_start, vari;
    volatile int32_t slice_total, vari_req;
    volatile uint8_t rat_req, vari_on_req, gr_still;
    int32_t slice_seen;
    uint8_t rat_on, vari_on;
    /* the hand's moves: their level (Q12, the set and the one sounding), the speed the last block ended on */
    int32_t boost, boost_cur, rate_last;
    int32_t last_s, sl_tail;
    uint8_t sl_fade;
} deck_t;
static int32_t wrapq(int32_t p, int32_t L)
{
    while (p < 0)
        p += L;
    while (p >= L)
        p -= L;
    return p;
}

static int32_t shortest(int32_t d, int32_t L)   /* the shorter way round the loop */
{
    if (d > L / 2)
        d -= L;
    else if (d < -L / 2)
        d += L;
    return d;
}

/* the hand's moves made up to the loop's level: the cuts, the turnarounds and the fader's gaps cost 1..4 dB of it */
static const uint16_t BOOST_Q12[7] = { 4096, 4596, 5157, 5786, 6492, 7284, 8173 };   /* 0 .. +6 dB */

/* a soft knee over 3/4 of full scale: the made-up level rounds off instead of clipping */
static inline int32_t soft(int32_t x)
{
    const int32_t K = 24576, R = 32767 - K, a = x < 0 ? -x : x;
    if (a <= K)
        return x;
    const int32_t e = a - K, y = K + e * R / (e + R);
    return x < 0 ? -y : y;
}

static uint32_t rnd(deck_t *d, uint32_t n)
{
    d->rng = d->rng * 1664525u + 1013904223u;
    return (d->rng >> 8) % n;
}

/* decoded 256-sample block b from cache (decode on miss) */
static const int16_t *rd_blk(deck_t *d, const pd_loop_view *v, int32_t b)
{
    uint32_t s = d->last_slot;
    if (d->tag[s] != b) {
        for (s = 0; s < DK_SLOTS && d->tag[s] != b; s++)
            ;
        if (s == DK_SLOTS) {
            s = d->next_slot;
            d->next_slot = (s + 1u) & (DK_SLOTS - 1u);
            pd_adpcm a = { v->bpred[b], v->bidx[b] };
            const uint32_t n0 = (uint32_t)b * PD_LOOPER_BLOCK, n = v->len - n0 < PD_LOOPER_BLOCK ? v->len - n0 : PD_LOOPER_BLOCK;
            int16_t *dst = d->cache[s];
            uint32_t j = 0;
            for (; j < n; j++)
                dst[j] = (int16_t)pd_adpcm_step(&a, pd_adpcm_get(v->codes, n0 + j));
            for (; j < PD_LOOPER_BLOCK; j++)
                dst[j] = 0;
            d->tag[s] = b;
        }
        d->last_slot = s;
    }
    return d->cache[s];
}

/* sample i of the tape (i < len), from a decoded block */
static inline int32_t rd(deck_t *d, const pd_loop_view *v, uint32_t i)
{
    return rd_blk(d, v, (int32_t)(i >> 8))[i & (PD_LOOPER_BLOCK - 1u)];
}

/* linearly interpolated sample at Q12 position p (already wrapped in [0, len << DK_Q)) */
static inline int32_t rd_lerp(deck_t *d, const pd_loop_view *v, int32_t p, uint32_t len)
{
    const uint32_t ip = (uint32_t)(p >> DK_Q);
    const int32_t a = rd(d, v, ip), b = rd(d, v, ip + 1u < len ? ip + 1u : 0u);
    return a + (((b - a) * (p & (DK_ONE - 1))) >> DK_Q);
}

static void flush(deck_t *d)
{
    for (unsigned s = 0; s < DK_SLOTS; s++)
        d->tag[s] = -1;
}

static uint32_t beat_of(const deck_t *d)        /* the set beat, or the loop halved until it is a beat of 70..140 BPM */
{
    if (d->beat_set)
        return d->beat_set;
    uint32_t b = d->len;
    while (b > PD_FS * 6u / 7u)
        b >>= 1;
    return b < 64u ? 64u : b;
}

static uint32_t stroke(const deck_t *d) { return (2600u + d->reach * 800u) * 4u; }   /* REACH: 0.24 .. 0.75 s of record */

static void pick_tech(deck_t *d)
{
    if (d->sel == PD_TECH_COMBO) {
        d->phrase = rnd(d, NPHRASE);
        d->pstep = 0;
        d->tech = PHRASE[d->phrase][0];
    } else
        d->tech = d->sel;
}

/* the deck lets go of the record: GRID, the loop is where the beat is; FREE, the motor takes it from here */
static void let_go(deck_t *d)
{
    if (d->drop == PD_DROP_FREE) {
        d->mot = d->rate;
        d->mode = PD_DK_MOTOR;
    } else
        d->mode = d->cut ? PD_DK_FOLLOW : PD_DK_OFF;
}

static void deck_set(void *st, unsigned id, int32_t v)
{
    deck_t *d = st;
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    switch (id) {
    case PD_DECK_LEVEL: d->level = v; break;
    case PD_DECK_REACH: d->reach = (uint32_t)v * 8u / 32768u; break;
    case PD_DECK_TORQUE: d->torque = (uint32_t)v * 4u / 32768u; break;
    case PD_DECK_DROP: d->drop = v < 16384 ? PD_DROP_GRID : PD_DROP_FREE; break;
    case PD_DECK_PITCH: {
        const int32_t semi = (v * 24 + 16384) / 32768;   /* 0..24: -12..+12 */
        d->motor = (int32_t)(((uint32_t)PITCH[semi] * DK_ONE) >> 15);
        break;
    }
    case PD_DECK_JOG: d->jog_gain = 300 + v * 1200 / 32767; break;   /* samples a click: 300 .. 1500 */
    default: break;
    }
}

static void deck_reset(void *st)
{
    deck_t *d = st;
    flush(d);
    d->len = 0;
    d->mode = PD_DK_OFF;
    d->pos = d->rate = d->rate_last = d->hand = d->fader = d->tame1 = d->tame2 = d->dcz = 0;
    d->last_s = d->sl_tail = 0;
    d->sl_fade = 0;
    d->tame_k = 16384;
    d->boost_cur = DK_ONE;
    d->pending = 0;
    d->cut = 0;
    if (d->looper)
        pd_looper_hold(d->looper, 0);
}

static void deck_init(void *st, void *mem, uint32_t sr)
{
    deck_t *d = st;
    (void)mem;
    (void)sr;
    if (!tech_built)
        build_tech();
    d->rng = 0x13579BDFu;
    d->sel = d->tech = PD_TECH_BABY;
    deck_set(d, PD_DECK_LEVEL, PD_PARAM_MAX);
    deck_set(d, PD_DECK_REACH, 3 * 4096 + 2048);
    deck_set(d, PD_DECK_TORQUE, 2 * 8192 + 4096);
    deck_set(d, PD_DECK_DROP, 0);
    deck_set(d, PD_DECK_PITCH, 16384);
    deck_set(d, PD_DECK_JOG, 10000);
    d->boost = DK_ONE;
    deck_reset(d);
}

void pd_deck_attach(void *st, void *looper) { ((deck_t *)st)->looper = looper; }
void pd_deck_set_beat(void *st, uint32_t samples) { ((deck_t *)st)->beat_set = samples; }
uint32_t pd_deck_beat(const void *st)
{
    const deck_t *d = st;
    return d->len ? beat_of(d) : 0;
}

static void do_jog(deck_t *d, int32_t clicks)
{
    if (!clicks || !d->len)
        return;
    if (d->mode == PD_DK_GRAIN) {               /* jog shifts the grain cloud across the loop */
        const int32_t L = (int32_t)(d->len << DK_Q);
        d->gr_c = wrapq(d->gr_c + clicks * d->jog_gain * DK_ONE, L);
        return;
    }
    if (d->mode != PD_DK_HAND) {
        d->hand = 0;
        d->mode = PD_DK_HAND;
        d->pending = 0;
    }
    const uint32_t dt = d->since, fast = PD_FS / 10u;   /* a flick under 100 ms a click moves it up to 5x as far */
    int32_t g = d->jog_gain;
    if (dt < fast)
        g += (int32_t)((uint32_t)g * 4u * (fast - dt) / fast);
    const int32_t move = clicks * g;
    d->hand = pd_clamp(d->hand + move * DK_ONE, -(int32_t)DK_HAND_MAX, (int32_t)DK_HAND_MAX);
    d->flick = move * DK_ONE / (int32_t)(dt < 32u ? 32u : dt);
    d->flick_dt = dt;
    d->since = 0;
}

/* a hand on the record moved by so many samples (a fader whose travel is the loop): no flick boost, the hand may
 * lead by up to the whole record */
static void do_scrub(deck_t *d, int32_t samples)
{
    if (!samples || !d->len)
        return;
    if (d->mode == PD_DK_GRAIN) {               /* fader glides the grain cloud smoothly through the loop */
        const int32_t L = (int32_t)(d->len << DK_Q);
        d->gr_c = wrapq(d->gr_c + samples * DK_ONE, L);
        return;
    }
    if (d->mode != PD_DK_HAND) {
        d->hand = 0;
        d->mode = PD_DK_HAND;
        d->pending = 0;
    }
    const uint32_t dt = d->since;
    const int64_t lim = (int64_t)d->len << DK_Q;
    int64_t h = (int64_t)d->hand + (int64_t)samples * ((int64_t)1 << DK_Q);
    d->hand = (int32_t)(h < -lim ? -lim : h > lim ? lim : h);
    d->flick = pd_clamp(samples, -(int32_t)PD_FS, (int32_t)PD_FS) * DK_ONE / (int32_t)(dt < 32u ? 32u : dt);
    d->flick_dt = dt;
    d->since = 0;
}

static void do_scratch(deck_t *d, int on)
{
    if (on) {
        if (!d->len)
            return;
        d->mode = PD_DK_SCR;
        d->pending = 1;                         /* it rides the loop until the next 16th, then the technique */
        d->pend_n = 0;
        d->last16 = ~0u;
        pick_tech(d);
    } else if (d->mode == PD_DK_SCR)
        let_go(d);
}

void pd_deck_technique(void *st, unsigned t) { ((deck_t *)st)->sel = t < PD_TECHS ? t : PD_TECH_BABY; }
unsigned pd_deck_get_technique(const void *st) { return ((const deck_t *)st)->sel; }

static void do_backspin(deck_t *d)
{
    if (!d->len)
        return;
    d->mode = PD_DK_SPIN;
    d->rate = -14 * d->motor;
    d->pending = 0;
}

static void do_brake(deck_t *d)
{
    if (!d->len)
        return;
    if (d->mode == PD_DK_BRAKE || d->mode == PD_DK_WAIT) {   /* the power back on */
        d->rate = d->mode == PD_DK_BRAKE ? d->rate : 0;
        let_go(d);
        return;
    }
    if (d->mode == PD_DK_OFF || d->mode == PD_DK_FOLLOW)
        d->rate = d->motor;
    d->brake_r = (d->rate > 0 ? d->rate : 0) * 256;
    d->mode = PD_DK_BRAKE;
    d->pending = 0;
}

static int is_lfx_mode(uint32_t m)
{
    return m == PD_DK_FRZ || m == PD_DK_GRAIN || m == PD_DK_REV || m == PD_DK_HALF || m == PD_DK_CHOP || m == PD_DK_RISER;
}

static void do_loopfx(deck_t *d, unsigned lfx, int on)
{
    if (on) {
        if (!d->len)
            return;
        const uint32_t beat = beat_of(d);
        d->pending = 0;
        switch (lfx) {
        case PD_LFX_GRAIN: {
            /* NIGHTSHADE CLOUD (gr_still): longer ~135 ms lush window (no 26 Hz flutter on pads) */
            uint32_t gl = d->gr_still ? (4400u + d->reach * 500u) : (1600u + d->reach * 600u);
            if (gl > d->len)
                gl = d->len;
            if (gl < 256u)
                gl = 256u;
            d->gr_len = gl & ~1u;
            d->gr_ph = 0;
            d->gr_c = d->gr_p0 = d->gr_p1 = d->pos;
            d->mode = PD_DK_GRAIN;
            break;
        }
        case PD_LFX_REV:
            d->mode = PD_DK_REV;
            break;
        case PD_LFX_HALF:
            d->mode = PD_DK_HALF;
            break;
        case PD_LFX_CHOP:
            d->ch_len = beat >> (d->reach >= 4u ? 2u : 1u);
            if (d->ch_len < 512u)
                d->ch_len = 512u;
            if (d->ch_len > d->len)
                d->ch_len = d->len;
            d->ch_left = 0;
            d->ch_rate = d->motor;
            d->mode = PD_DK_CHOP;
            break;
        case PD_LFX_RISER:
            d->frz = d->pos;
            d->frz_off = 0;
            d->rs_len = beat >> 1;
            if (d->rs_len < 512u)
                d->rs_len = 512u;
            if (d->rs_len > d->len)
                d->rs_len = d->len;
            d->rs_off = 0;
            d->rs_rep = 0;
            d->rs_rate = d->motor;
            d->mode = PD_DK_RISER;
            break;
        default:                                /* PD_LFX_FREEZE */
            d->frz = d->pos;
            d->frz_off = 0;
            d->mode = PD_DK_FRZ;
            break;
        }
    } else if (is_lfx_mode(d->mode)) {
        d->rate = d->motor;
        let_go(d);
    }
}

static void do_cut(deck_t *d, int on)
{
    d->cut = (uint8_t)(on != 0);
    if (on && d->mode == PD_DK_OFF && d->len)
        d->mode = PD_DK_FOLLOW;
    else if (!on && d->mode == PD_DK_FOLLOW)
        d->mode = PD_DK_OFF;
}

void pd_deck_jog(void *st, int32_t clicks) { ((deck_t *)st)->jog_total += clicks; }
void pd_deck_scrub(void *st, int32_t samples) { ((deck_t *)st)->scrub_total += samples; }
void pd_deck_scratch(void *st, int on) { ((deck_t *)st)->scr_req = (uint8_t)(on != 0); }
void pd_deck_backspin(void *st) { ((deck_t *)st)->spin_n++; }
void pd_deck_brake(void *st) { ((deck_t *)st)->brake_n++; }
void pd_deck_loopfx(void *st, unsigned lfx, int on)
{
    deck_t *d = st;
    if (on)
        d->lfx_id = (uint8_t)(lfx < PD_LFX_COUNT ? lfx : PD_LFX_FREEZE);
    d->frz_req = (uint8_t)(on != 0);
}
void pd_deck_freeze(void *st, int on) { pd_deck_loopfx(st, PD_LFX_FREEZE, on); }
void pd_deck_cut(void *st, int on) { ((deck_t *)st)->cut_req = (uint8_t)(on != 0); }

/* the requests since the last block, in the order a player would make them */
static void do_slice(deck_t *d, int32_t steps, uint32_t beat);
static void do_ratchet(deck_t *d, unsigned div, uint32_t beat);

static void take_mail(deck_t *d)
{
    const int32_t j = d->jog_total;
    if (d->cut_req != d->cut_on) {
        d->cut_on = d->cut_req;
        do_cut(d, d->cut_on);
    }
    if (d->scr_req != d->scr_on) {
        d->scr_on = d->scr_req;
        do_scratch(d, d->scr_on);
    }
    if (d->frz_req != d->frz_on || (d->frz_req && d->lfx_id != d->lfx_cur)) {
        d->frz_on = d->frz_req;
        d->lfx_cur = d->lfx_id;
        do_loopfx(d, d->lfx_cur, d->frz_on);
    }
    if (d->spin_n != d->spin_seen) {
        d->spin_seen = d->spin_n;
        do_backspin(d);
    }
    if (d->brake_n != d->brake_seen) {
        d->brake_seen = d->brake_n;
        do_brake(d);
    }
    if (j != d->jog_seen) {
        do_jog(d, j - d->jog_seen);
        d->jog_seen = j;
    }
    {
        const uint32_t beat = beat_of(d);
        const int32_t sh = d->slice_total;
        if (sh != d->slice_seen) {
            do_slice(d, sh - d->slice_seen, beat);
            d->slice_seen = sh;
        }
        if (d->rat_req != d->rat_on) {
            d->rat_on = d->rat_req;
            do_ratchet(d, d->rat_on, beat);
        }
        d->vari = d->vari_req;
        if (d->vari_on_req != d->vari_on) {
            d->vari_on = d->vari_on_req;
            if (d->vari_on) {
                d->mode = PD_DK_VARI;
                d->pending = 0;
            } else if (d->mode == PD_DK_VARI) {
                d->rate = d->motor;
                let_go(d);
            }
        }
    }    {
        const int32_t sc = d->scrub_total;
        if (sc != d->scrub_seen) {
            do_scrub(d, sc - d->scrub_seen);
            d->scrub_seen = sc;
        }
    }
}

void pd_deck_hamster(void *st, int on) { ((deck_t *)st)->hamster = (uint8_t)(on != 0); }

/* ------------------------------------------------------------------------------- FLYWHEEL: SLICE, VARI --- */

void pd_deck_slices(void *st, const uint32_t *starts, unsigned n)
{
    deck_t *d = st;
    if (n > PD_DECK_SLICES)
        n = PD_DECK_SLICES;
    d->sl_n = 0;                                /* (the audio side reads none while they change) */
    for (unsigned i = 0; i < n; i++)
        d->sl_pts[i] = starts[i];
    d->sl_n = n;
}
void pd_deck_slice_hit(void *st, int32_t steps) { ((deck_t *)st)->slice_total += steps; }
void pd_deck_ratchet(void *st, unsigned div) { ((deck_t *)st)->rat_req = (uint8_t)(div == 32u ? 32u : div ? 16u : 0u); }
void pd_deck_vari(void *st, int on, int32_t rate)
{
    deck_t *d = st;
    d->vari_req = pd_clamp(rate, -2 * DK_ONE, 2 * DK_ONE);
    d->vari_on_req = (uint8_t)(on != 0);
}
void pd_deck_grain_still(void *st, int on) { ((deck_t *)st)->gr_still = (uint8_t)(on != 0); }
void pd_deck_boost(void *st, unsigned db) { ((deck_t *)st)->boost = BOOST_Q12[db > 6u ? 6u : db]; }

static unsigned slice_n(const deck_t *d)
{
    unsigned n = d->sl_n;
    while (n && d->sl_pts[n - 1u] >= d->len)    /* cuts set for a longer record: dropped */
        n--;
    return n;
}

static unsigned slice_at(const deck_t *d, unsigned n, uint32_t p)
{
    unsigned i = 0;
    while (i + 1u < n && d->sl_pts[i + 1u] <= p)
        i++;
    return i;
}

/* the slice in hand from its start (forward) or its end (backward), no longer than a beat */
static void slice_fire(deck_t *d, unsigned n, int dir, uint32_t most)
{
    const uint32_t a = d->sl_pts[d->sl_idx], b = d->sl_idx + 1u < n ? d->sl_pts[d->sl_idx + 1u] : d->len;
    uint32_t l = b > a ? b - a : 1u;
    if (l > most)
        l = most;
    if (d->mode == PD_DK_SLICE && d->last_s) {
        d->sl_tail = d->last_s;
        d->sl_fade = 32;
    }
    d->sl_len = d->sl_left = l;
    d->sl_start = (int32_t)((dir > 0 ? a : a + l - 1u) << DK_Q);
    d->pos = d->sl_start;
    d->rate = dir > 0 ? d->motor : -d->motor;
    d->sl_idle = 0;
}

static void do_slice(deck_t *d, int32_t steps, uint32_t beat)
{
    const unsigned n = slice_n(d);
    const int dir = steps > 0 ? 1 : -1;
    if (!steps || !d->len || !n)
        return;
    if (d->mode != PD_DK_SLICE) {
        d->sl_idx = slice_at(d, n, (uint32_t)(d->pos >> DK_Q));
        d->mode = PD_DK_SLICE;
        d->pending = 0;
        steps -= steps > 0 ? 1 : -1;            /* the first click plays the slice under the needle */
    }
    d->sl_idx = (uint32_t)(((int32_t)d->sl_idx + steps % (int32_t)n + (int32_t)n) % (int32_t)n);
    slice_fire(d, n, dir, beat);}

static void do_ratchet(deck_t *d, unsigned div, uint32_t beat)
{
    const unsigned n = slice_n(d);
    d->sl_ratn = div;
    if (!div || !d->len || !n)
        return;
    if (d->mode != PD_DK_SLICE) {
        d->sl_idx = slice_at(d, n, (uint32_t)(d->pos >> DK_Q));
        d->mode = PD_DK_SLICE;
        d->pending = 0;
        slice_fire(d, n, 1, beat);
    }
    d->sl_rat_left = (beat * 4u) / div;
    d->sl_rat_t = 0;
}
void pd_deck_get_info(const void *st, pd_deck_info *in)
{
    const deck_t *d = st;
    in->mode = (uint8_t)d->mode;
    in->tech = (uint8_t)d->tech;
    in->gate = d->gate;
    in->hamster = d->hamster;
    in->fader = (uint16_t)pd_clamp(d->fader, 0, 32767);
    in->speed = d->mode == PD_DK_OFF || d->mode == PD_DK_WAIT ? (d->len ? DK_ONE : 0) : d->rate;
    in->pos = (uint32_t)(d->pos >> DK_Q);
    in->len = d->len;
    in->angle = d->angle;
    in->tech_ph = d->mode == PD_DK_SCR && !d->pending ? d->ph : 0;
    in->slice = (uint8_t)d->sl_idx;
    in->nslice = (uint8_t)slice_n(d);
}
static void deck_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    deck_t *d = st;
    pd_loop_view v = { 0, 0, 0, 0, 0 };
    if (d->looper)
        pd_looper_view(d->looper, &v);
    if (v.len != d->len) {                      /* a new take (or none): the deck starts over on it */
        flush(d);
        d->len = v.len;
        d->mode = d->cut && v.len ? PD_DK_FOLLOW : PD_DK_OFF;
        d->pending = 0;
    }
    if (!d->len || !d->looper) {
        d->jog_seen = d->jog_total;             /* moves without a record are dropped, not kept for one */
        d->scrub_seen = d->scrub_total;
        d->spin_seen = d->spin_n;
        d->brake_seen = d->brake_n;
        d->slice_seen = d->slice_total;
        d->rat_on = d->rat_req;
        d->vari_on = d->vari_on_req;
        d->scr_on = d->scr_req;
        d->frz_on = d->frz_req;
        d->cut_on = d->cut_req;
        d->cut = d->cut_on;
        d->fader = 0;
        for (unsigned i = 0; i < frames; i++)
            out[i] = in[i];
        return;
    }
    if (d->mode != PD_DK_OFF && d->looper
        && (pd_looper_state(d->looper) == PD_LOOP_OVERDUB || pd_looper_rewriting(d->looper)))
        flush(d);                               /* the tape is being written under the needle */
    take_mail(d);

    const int32_t L = (int32_t)(d->len << DK_Q);
    const uint32_t beat = beat_of(d), bar = beat * 4u;
    const uint32_t start = (v.pos + d->len - frames % d->len) % d->len;   /* the loop's playhead at this block's start */
    const uint32_t in_beat = start % beat, gph = (in_beat << 8) / ((beat >> 8) + 1u);   /* where in the beat, Q16 */
    const uint32_t s16 = start / (beat / 4u + 1u);   /* the 16th the playhead is in */
    int32_t gate = 1;

    d->since += frames;
    if (d->mode == PD_DK_HAND && d->since > DK_RELEASE) {   /* the hand let go */
        if (d->flick_dt < DK_FLICK && (d->flick > DK_ONE / 2 || d->flick < -DK_ONE / 2)) {
            d->rate = pd_clamp(d->flick, -8 * DK_ONE, 8 * DK_ONE);
            d->mode = PD_DK_THROW;
        } else
            let_go(d);
    }

    /* the technique's clock, in beats */
    {
        d->phacc += frames << 16;
        const uint32_t inc = d->phacc / beat;
        d->phacc -= inc * beat;
        d->ph += inc;
    }

    switch (d->mode) {
    case PD_DK_OFF:
    case PD_DK_FOLLOW:                          /* the needle on the loop's playhead */
        d->pos = (int32_t)(start << DK_Q);
        d->rate = DK_ONE;
        gate = d->mode == PD_DK_FOLLOW;
        break;
    case PD_DK_SCR: {
        if (d->pending) {                       /* riding the loop until the 16th comes */
            d->pend_n += frames;                /* (a stopped loop's playhead does not move: then a 16th of time) */
            if ((s16 != d->last16 && d->last16 != ~0u) || d->pend_n > beat / 4u) {
                d->pending = 0;
                d->ph = 0;
                d->phacc = 0;
                d->anchor = (int32_t)(start << DK_Q);
            } else {
                d->pos = (int32_t)(start << DK_Q);
                d->rate = DK_ONE;
                break;
            }
        }
        const uint32_t tb = (uint32_t)TECH[d->tech].beats << 16;
        if (d->ph >= tb) {
            d->ph -= tb;
            if (d->sel == PD_TECH_COMBO) {      /* COMBO: the routine's next move */
                d->pstep = (d->pstep + 1u) & 3u;
                if (!d->pstep)
                    d->phrase = rnd(d, NPHRASE);
                d->tech = PHRASE[d->phrase][d->pstep];
            } else
                d->tech = d->sel;               /* turned while held: the next loop is the new one */
            if (d->ph >= (uint32_t)TECH[d->tech].beats << 16)
                d->ph = 0;
        }
        gate = (int32_t)pd_deck_tech_open(d->tech, d->ph, d->hamster);
        const int32_t off = (pd_deck_tech_pos(d->tech, d->ph) * (int32_t)stroke(d)) >> 15;   /* samples */
        const int32_t target = wrapq(d->anchor + (off << DK_Q), L);
        d->rate = shortest(target - d->pos, L) / (int32_t)frames;
        break;
    }
    case PD_DK_HAND: {                          /* the record follows the hand, an eighth of the way a block; the */
        const int32_t cap = 16 * d->motor;      /* speed eased half way there a block (a platter's mass: a click is */
        int32_t mv = d->hand >> 3;              /* a push, not a step), the hand debited what the samples moved */
        if (!mv && d->hand)
            mv = d->hand;
        const int32_t want = pd_clamp(mv / (int32_t)frames, -cap, cap);
        d->rate = d->rate_last + (want - d->rate_last) / 2;
        if (d->rate == d->rate_last && want != d->rate_last)
            d->rate = want;
        break;
    }
    case PD_DK_THROW:                           /* drifts back to the motor's speed */
        d->rate += (d->motor - d->rate) >> (9u - d->torque);
        if (d->rate - d->motor < (d->motor >> 4) && d->motor - d->rate < (d->motor >> 4)) {
            d->rate = d->motor;
            if (d->drop == PD_DROP_FREE)
                pd_looper_seek(d->looper, (uint32_t)(d->pos >> DK_Q));
            d->mode = d->cut ? PD_DK_FOLLOW : PD_DK_OFF;
        }
        break;
    case PD_DK_SPIN:                            /* the backspin slows down */
        d->rate -= d->rate >> 8;
        if (d->rate > -(d->motor >> 3)) {
            gate = 0;
            if (d->drop == PD_DROP_FREE) {
                d->mot = 0;
                d->mode = PD_DK_MOTOR;
            } else {
                d->mode = PD_DK_WAIT;
                d->bar_last = start % bar;
            }
        }
        break;
    case PD_DK_BRAKE: {                         /* the power off: slower and slower over BRAKE_MS */
        const int32_t dec = (int32_t)(((uint32_t)d->motor << 8) * frames / (PD_FS * BRAKE_MS[d->torque & 3u] / 1000u)) + 1;
        d->brake_r = d->brake_r > dec ? d->brake_r - dec : 0;
        d->rate = d->brake_r >> 8;
        if (!d->rate && d->drop == PD_DROP_GRID) {
            d->mode = PD_DK_WAIT;
            d->bar_last = start % bar;
        }
        break;
    }
    case PD_DK_FRZ:
    case PD_DK_GRAIN:
        d->rate = d->motor;
        break;
    case PD_DK_REV:
        d->rate = -d->motor;
        break;
    case PD_DK_HALF:
        d->rate = d->motor >> 1;
        break;
    case PD_DK_CHOP:
        d->rate = d->ch_rate;
        break;
    case PD_DK_RISER:
        d->rate = d->rs_rate;
        break;
    case PD_DK_VARI:
        d->rate = d->vari;
        break;
    case PD_DK_SLICE:
        if (d->sl_ratn) {                       /* the ratchet: the slice again every 1/16 (a beat on: 1/32) */
            d->sl_rat_t += frames;
            if (d->sl_ratn == 16u && d->sl_rat_t > beat * 2u)
                d->sl_ratn = 32u;
            if (d->sl_rat_left <= frames) {
                const unsigned n = slice_n(d);
                const uint32_t per = (beat * 4u) / d->sl_ratn;
                d->sl_rat_left += per;
                if (n)
                    slice_fire(d, n, d->rate >= 0 ? 1 : -1, per);
            }
            d->sl_rat_left -= frames;
        } else if ((d->sl_idle += frames) > beat * 2u) {   /* the wheel still for two beats: the loop again */
            d->rate = d->motor;
            let_go(d);
        }
        break;
    case PD_DK_MOTOR: {                         /* FREE: the motor winds the record up to speed, then the loop has it */
        const uint32_t ts = TORQUE_SH[d->torque & 3u];
        d->mot = ts ? d->mot + ((d->motor - d->mot) >> ts) + (d->motor > d->mot) - (d->motor < d->mot) : d->motor;
        d->rate = d->mot;
        if (d->mot == d->motor) {
            pd_looper_seek(d->looper, (uint32_t)(wrapq(d->pos + d->rate * (int32_t)frames, L) >> DK_Q));
            d->mode = d->cut ? PD_DK_FOLLOW : PD_DK_OFF;
        }
        break;
    }
    case PD_DK_WAIT:                            /* silent until the bar comes round; the needle back on the playhead */
        gate = 0;
        d->pos = (int32_t)(start << DK_Q);
        d->rate = DK_ONE;
        if (start % bar < d->bar_last)
            d->mode = d->cut ? PD_DK_FOLLOW : PD_DK_OFF;
        else
            d->bar_last = start % bar;
        break;
    default:
        break;
    }
    d->last16 = s16;
    if (d->cut && (gph >> 13) & 1u)             /* the transformer: every other 32nd shut */
        gate = 0;
    d->gate = (uint8_t)gate;
    pd_looper_hold(d->looper, d->mode != PD_DK_OFF);

    /* fast idle bypass: when off and settled, skip per-sample loop completely */
    if (d->mode == PD_DK_OFF && !gate && d->fader == 0 && d->dcz == 0) {
        d->pos = wrapq(d->pos + d->rate * (int32_t)frames, L);
        d->angle += (uint32_t)d->rate * 13u * frames;
        d->rate_last = d->rate;
        d->boost_cur = DK_ONE;
        if (in != out)
            for (unsigned i = 0; i < frames; i++)
                out[i] = in[i];
        return;
    }

    {   /* TAME: flat up to 2.5x, then the faster the record goes the darker (to ~3 kHz at 8x) */
        const int32_t ar = d->rate < 0 ? -d->rate : d->rate, x = (ar > 64 * DK_ONE ? 64 * DK_ONE : ar) >> 4;   /* Q8 */
        int32_t k = x <= 640 ? 16384 : 16384 * 640 / x;
        if (k < 5000)
            k = 5000;
        d->tame_k += (k - d->tame_k) >> 1;
    }

    {   /* the hand's moves made up to the loop's level (a throw: less the nearer the motor's speed it is) */
        int32_t tg = DK_ONE;
        if ((d->mode == PD_DK_SCR && !d->pending) || d->mode == PD_DK_HAND || d->mode == PD_DK_SPIN)
            tg = d->boost;
        else if (d->mode == PD_DK_THROW && d->motor) {
            int32_t off = d->rate - d->motor;
            off = off < 0 ? -off : off;
            tg = DK_ONE + (d->boost - DK_ONE) * (off > d->motor ? d->motor : off) / d->motor;   /* (<= 4077 * 8192) */
        }
        d->boost_cur += (tg - d->boost_cur) >> 3;
        if (d->boost_cur - tg < 8 && tg - d->boost_cur < 8)
            d->boost_cur = tg;
    }

    const int32_t ft = gate ? 32767 : 0, mode = (int32_t)d->mode, boost = d->boost_cur;
    /* the speed glides from where the last block left it (no step a block: no buzz at the block rate) */
    const int ramp = mode == PD_DK_HAND || mode == PD_DK_THROW || mode == PD_DK_SPIN || mode == PD_DK_BRAKE
                     || mode == PD_DK_MOTOR || mode == PD_DK_VARI;
    const int32_t r_step = ramp ? (d->rate - d->rate_last) / (int32_t)frames : 0;
    int32_t rate = ramp ? d->rate - r_step * (int32_t)frames : d->rate, moved = 0;
    int32_t pos = d->pos, fd = d->fader;
    const uint32_t gr_h = mode == PD_DK_GRAIN ? (d->gr_len >> 1) : 1u;
    /* Q8 step reaching exact 32767 at gr_h - 1 so w1 == 0 on p1 reset (zero grain clicks) */
    const uint32_t gr_winc = mode == PD_DK_GRAIN ? (gr_h > 1u ? ((32767u << 8) + gr_h - 2u) / (gr_h - 1u) : (32767u << 8)) : 0u;
    for (unsigned i = 0; i < frames; i++) {
        int32_t s = 0;
        rate += r_step;
        fd += (ft - fd) >> DK_FADER_SH;
        if (mode == PD_DK_CHOP && !d->ch_left) {
            uint32_t sl = beat >> (d->reach >= 4u ? 2u : 1u);
            if (sl < 512u)
                sl = 512u;
            if (sl > d->len)
                sl = d->len;
            d->ch_len = sl;
            uint32_t ns = d->len / sl;
            uint32_t pick = ns > 1u ? rnd(d, ns) : 0u;
            pos = (int32_t)((pick * sl) << DK_Q);
            uint32_t rv = rnd(d, 12u);
            d->ch_rate = rv < 3u ? -d->motor : rv == 3u ? d->motor * 2 : rv == 4u ? (d->motor >> 1) : d->motor;
            rate = d->ch_rate;
            d->ch_left = sl;
        }
        if (fd || ft) {
            if (mode == PD_DK_GRAIN) {
                /* dual overlapping triangle-windowed grains: w0 + w1 == 32767 (constant gain, click-free) */
                const uint32_t p0 = d->gr_ph, p1 = p0 < gr_h ? p0 + gr_h : p0 - gr_h;
                if (p0 == 0) {
                    int32_t sp = (int32_t)rnd(d, d->gr_len) - (int32_t)gr_h;
                    d->gr_p0 = wrapq(d->gr_c + sp * DK_ONE, L);
                }
                if (p1 == 0) {
                    int32_t sp = (int32_t)rnd(d, d->gr_len) - (int32_t)gr_h;
                    d->gr_p1 = wrapq(d->gr_c + sp * DK_ONE, L);
                }
                /* equal power (the grains are far apart on the tape, so unrelated): sin / cos of the ramp */
                uint32_t u = ((p0 < gr_h ? p0 : d->gr_len - 1u - p0) * gr_winc) >> 8;
                if (u > 32767u)
                    u = 32767u;
                const int32_t w0 = pd_sine(u << 15), w1 = pd_sine((32767u - u) << 15);
                int32_t s0 = rd_lerp(d, &v, d->gr_p0, d->len);
                int32_t s1 = rd_lerp(d, &v, d->gr_p1, d->len);
                if (rate > DK_ONE) {            /* 2-tap anti-alias when CLOUD is pitched up (+1..+12 st) */
                    const int32_t half = rate >> 1;
                    s0 = (s0 + rd_lerp(d, &v, wrapq(d->gr_p0 - half, L), d->len)) >> 1;
                    s1 = (s1 + rd_lerp(d, &v, wrapq(d->gr_p1 - half, L), d->len)) >> 1;
                }
                s = ((s0 * w0) + (s1 * w1)) >> 15;
            } else {
                const uint32_t ip = (uint32_t)(pos >> DK_Q);
                if (rate > DK_ONE || rate < -DK_ONE) {   /* a box over the samples it passed: no aliasing whine */
                    int32_t n = (rate < 0 ? -rate : rate) >> DK_Q, acc = 0;
                    if (n > 24)
                        n = 24;
                    int32_t lo_j = rate > 0 ? (int32_t)ip - n : (int32_t)ip;
                    int32_t hi_j = rate > 0 ? (int32_t)ip : (int32_t)ip + n;
                    if (lo_j >= 0 && hi_j < (int32_t)d->len && (lo_j >> 8) == (hi_j >> 8)) {
                        const int16_t *blk = rd_blk(d, &v, lo_j >> 8);
                        int32_t a = lo_j & (PD_LOOPER_BLOCK - 1), b = hi_j & (PD_LOOPER_BLOCK - 1);
                        for (int32_t k = a; k <= b; k++)
                            acc += blk[k];
                    } else {
                        for (int32_t k = 0; k <= n; k++) {
                            int32_t j = rate > 0 ? (int32_t)ip - k : (int32_t)ip + k;
                            if (j < 0)
                                j += (int32_t)d->len;
                            else if (j >= (int32_t)d->len)
                                j -= (int32_t)d->len;
                            acc += rd(d, &v, (uint32_t)j);
                        }
                    }
                    {   /* slid by the needle's fraction: the box of the interpolated tape (no drop-sample grit) */
                        int32_t ja = rate > 0 ? (int32_t)ip + 1 : (int32_t)ip + n + 1, jb = rate > 0 ? (int32_t)ip - n : (int32_t)ip;
                        ja = ja >= (int32_t)d->len ? ja - (int32_t)d->len : ja;
                        jb = jb < 0 ? jb + (int32_t)d->len : jb;
                        acc += ((rd(d, &v, (uint32_t)ja) - rd(d, &v, (uint32_t)jb)) * (pos & (DK_ONE - 1))) >> DK_Q;
                    }
                    s = (acc * (int32_t)INV_BOX[n]) >> 15;
                } else {
                    const int32_t a = rd(d, &v, ip), b = rd(d, &v, ip + 1u < d->len ? ip + 1u : 0u);
                    s = a + (((b - a) * (pos & (DK_ONE - 1))) >> DK_Q);
                }
                if (mode == PD_DK_FRZ) {        /* soft edges on the sliver (no divide: 32768/160 = 205) */
                    const int32_t e1 = d->frz_off >> DK_Q, e2 = (int32_t)DK_FRZ_WIN - e1, e = e1 < e2 ? e1 : e2;
                    if (e < 160)
                        s = (s * (e < 0 ? 0 : e) * 205) >> 15;
                } else if (mode == PD_DK_CHOP) {
                    const uint32_t el = d->ch_len - d->ch_left;
                    const uint32_t e = el < d->ch_left ? el : d->ch_left;
                    if (e < 64u)
                        s = (s * (int32_t)e) >> 6;
                } else if (mode == PD_DK_RISER) {
                    const uint32_t rem = d->rs_len - d->rs_off;
                    const uint32_t e = d->rs_off < rem ? d->rs_off : rem;
                    if (e < 48u)
                        s = (s * (int32_t)e * 683) >> 15;
                } else if (mode == PD_DK_SLICE) {   /* a hit: 64 samples in, 64 out, then silence */
                    const uint32_t el = d->sl_len - d->sl_left, e = el < d->sl_left ? el : d->sl_left;
                    if (e < 64u)
                        s = (s * (int32_t)e) >> 6;
                    if (d->sl_fade) {
                        s += (d->sl_tail * (int32_t)d->sl_fade) >> 5;
                        d->sl_fade--;
                    }
                }            }
            d->last_s = s;
            d->tame1 += ((s - d->tame1) * d->tame_k) >> 14;
            d->tame2 += ((d->tame1 - d->tame2) * d->tame_k) >> 14;
            s = (d->tame2 * fd) >> 15;
            if (boost != DK_ONE)
                s = soft((s * boost) >> DK_Q);
        }
        d->dcz += s - (d->dcz >> 10);           /* a still record is silence, not a step (Q10: it settles to 0) */
        out[i] = in[i] + pd_mulq15(pd_clamp(s - (d->dcz >> 10), -32767, 32767), d->level);
        if (mode == PD_DK_FRZ) {
            d->frz_off += rate;
            if (d->frz_off >= (int32_t)(DK_FRZ_WIN << DK_Q))
                d->frz_off -= (int32_t)(DK_FRZ_WIN << DK_Q);
            if (d->frz_off < 0)
                d->frz_off += (int32_t)(DK_FRZ_WIN << DK_Q);
            pos = wrapq(d->frz + d->frz_off, L);
        } else if (mode == PD_DK_GRAIN) {
            d->gr_p0 = wrapq(d->gr_p0 + rate, L);
            d->gr_p1 = wrapq(d->gr_p1 + rate, L);
            if (!d->gr_still)
                d->gr_c = wrapq(d->gr_c + (d->motor >> 2), L);   /* dreamy 1/4-speed drift across the loop */
            if (++d->gr_ph >= d->gr_len)
                d->gr_ph = 0;
            pos = d->gr_c;
        } else if (mode == PD_DK_RISER) {
            d->frz_off += d->rs_rate;
            if (++d->rs_off >= d->rs_len) {
                d->rs_off = 0;
                d->frz_off = 0;
                d->rs_rep++;
                uint32_t every = d->rs_len > 2400u ? 1u : d->rs_len > 700u ? 2u : 4u;
                if (d->rs_rep >= every) {
                    d->rs_rep = 0;
                    if (d->rs_len > 200u)
                        d->rs_len = (d->rs_len * 3u) >> 2;
                    int32_t cap = d->motor * 3;
                    int32_t step = d->rs_rate >> (5u - (d->reach >> 2));
                    d->rs_rate += step > 0 ? step : 1;
                    if (d->rs_rate > cap)
                        d->rs_rate = cap;
                    rate = d->rs_rate;
                }
            }
            pos = wrapq(d->frz + d->frz_off, L);
        } else if (mode == PD_DK_SLICE) {
            if (d->sl_left) {
                d->sl_left--;
                pos = wrapq(pos + rate, L);
            }
        } else {
            if (mode == PD_DK_CHOP && d->ch_left)
                d->ch_left--;
            pos = wrapq(pos + rate, L);
            moved += rate;
        }
    }
    if (mode == PD_DK_HAND)
        d->hand -= moved;
    d->rate_last = rate;
    d->pos = pos;
    d->fader = fd;
    d->angle += (uint32_t)(d->mode == PD_DK_WAIT ? 0 : rate) * 13u * frames;   /* 33 1/3 rpm at speed */
}

const PendelDSP PD_DECK = {
    "Deck", sizeof(deck_t), NULL, PD_DECK_PARAMS, DECK_NAMES,
    deck_init, deck_process, deck_reset, deck_set,
};
