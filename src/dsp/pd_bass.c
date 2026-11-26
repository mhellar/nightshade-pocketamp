/* SPDX-License-Identifier: GPL-3.0-only */
/* TUBE BASS (pd_bass.h): integer only, Q15 samples; the filter is pd_tb, the chops are read off the looper's
 * ADPCM tape (each 256-sample block restarts its decoder, so a slice can start at any block). */
#include "pd_bass.h"
#include "pd_adpcm.h"
#include "pd_looper.h"
#include "pd_osc.h"

const char *const PD_BASS_PARAM_NAME[PD_BASS_PARAMS] = {
    "WAVE", "TUNE", "CUTOFF", "RESONANCE", "ENV MOD", "DECAY", "ACCENT",
    "SATURATE", "DRIVE", "TONE", "SUB", "ATTACK", "SLIDE TIME", "LFO RATE", "LFO DEPTH",
    "DENSITY", "RANGE", "SLIDES", "ACCENTS", "ROOT", "SCALE", "LENGTH", "SWING",
    "CHOPS", "THRESHOLD", "CHOP GATE", "CHOP PITCH", "CHOP LEVEL", "INPUT",
};
#define D(x) ((int16_t)((x) * 32767.0 + 0.5))
const int16_t PD_BASS_DEF[PD_BASS_PARAMS] = {
    D(0.0), D(0.5), D(0.3), D(0.6), D(0.5), D(0.3), D(0.6),                     /* the 303 */
    D(0.0), D(0.1), D(1.0), D(0.0), D(0.0), D(0.29), D(0.35), D(0.0),           /* the tube: none (but 60 ms) */
    D(0.55), D(0.25), D(0.2), D(0.25), D(1.0 / 24), D(1.0 / 14), D(1.0), D(0.0),
    D(0.3), D(0.4), D(0.13), D(0.0), D(0.8), D(0.8),
};
#undef D
const char *const PD_BASS_SCALE_NAME[PD_BASS_SCALES] = { "MINOR", "PHRYGIAN", "DORIAN", "PENTA", "BLUES", "MAJOR", "CHROMA" };
const char *const PD_BASS_NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

static const uint8_t SCALE_N[PD_BASS_SCALES] = { 7, 7, 7, 5, 6, 7, 12 };
static const uint8_t SCALE[PD_BASS_SCALES][12] = {
    { 0, 2, 3, 5, 7, 8, 10 }, { 0, 1, 3, 5, 7, 8, 10 }, { 0, 2, 3, 5, 7, 9, 10 }, { 0, 3, 5, 7, 10 },
    { 0, 3, 5, 6, 7, 10 }, { 0, 2, 4, 5, 7, 9, 11 }, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },
};
static const uint16_t SEMI_Q14[49] = {        /* 2^(k / 12), k = -24 .. +24 */
    4096, 4340, 4598, 4871, 5161, 5468, 5793, 6137, 6502, 6889, 7298, 7732, 8192, 8679, 9195, 9742, 10321,
    10935, 11585, 12274, 13004, 13777, 14596, 15464, 16384, 17358, 18390, 19484, 20643, 21870, 23170, 24548,
    26008, 27554, 29193, 30929, 32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386,
    61858, 65535,
};
#define CHOP_GATE_SLICE 31000                 /* CHOP GATE from here on: the whole slice */
#define TAIL_SH 5                             /* a cut chop's last sample dies away over ~1 ms (no click) */

typedef struct {
    /* controls (the app writes, the audio reads at a block's start) */
    volatile int16_t p[PD_BASS_PARAMS];
    volatile uint32_t bpm10;
    volatile uint32_t new_n, mut_n, shuf_n;
    volatile uint8_t run_req, auto_on, mute, cmute;
    volatile int8_t oct;
    const void *volatile tape;

    uint32_t sr, new_seen, mut_seen, shuf_seen, rng, lfo_k;
    /* each step's rolls: what the knobs make of them is decided as the step comes */
    uint16_t rg[PD_BASS_STEPS], rd[PD_BASS_STEPS], ro[PD_BASS_STEPS], ra[PD_BASS_STEPS], rs[PD_BASS_STEPS],
        rc[PD_BASS_STEPS], rcs[PD_BASS_STEPS];

    /* the sequencer */
    volatile int32_t level;                   /* the 303's own level (Q15), before the chops and the input */
    uint8_t running, step, now_step, gate, slid, acc;
    uint32_t left, gleft;                     /* samples to the next step; to the gate's end (0: none due) */

    /* the voice */
    int32_t pitch, target;                    /* 1/256 semitone */
    int32_t aenv, fenv, wow;                  /* Q15: the amp, the filter's envelope, the accent's capacitor */
    int32_t dc;                               /* the output's DC, Q8 */
    uint32_t lph;                             /* the LFO's phase */
    uint8_t attack;
    pd_osc saw, sq, sub;
    pd_tb filt;
    pd_svf tone;

    /* the tape and its slices */
    pd_loop_view tv;                          /* as it stands this block (len 0: none) */
    uint32_t clen;                            /* the length the slices were cut for */
    int16_t cthr;                             /* the THRESHOLD they were cut at */
    uint8_t cn;
    uint32_t cstart[PD_BASS_SLICES];
    /* the chop playing */
    int8_t ccur;
    uint8_t cfade;                            /* fading out */
    pd_adpcm dec;
    uint32_t cpos, cend, crem, cph, crate;    /* the next sample to decode, the slice's end; output samples left;
                                               * the phase and rate between decoded samples (Q16) */
    int32_t c0, c1, cg, tail;                 /* the two decoded samples; the gain (Q15); a cut one's tail (Q8) */
} bass_t;

static uint32_t rnd(bass_t *b) { return b->rng = b->rng * 1664525u + 1013904223u; }

static void roll(bass_t *b, unsigned i)
{
    b->rg[i] = (uint16_t)(rnd(b) >> 16);
    b->rd[i] = (uint16_t)(rnd(b) >> 16);
    b->ro[i] = (uint16_t)(rnd(b) >> 16);
    b->ra[i] = (uint16_t)(rnd(b) >> 16);
    b->rs[i] = (uint16_t)(rnd(b) >> 16);
    b->rc[i] = (uint16_t)(rnd(b) >> 16);
    b->rcs[i] = (uint16_t)(rnd(b) >> 16);
}

static unsigned choice(int32_t v, unsigned n) { return (unsigned)(pd_clamp(v, 0, PD_PARAM_MAX) * (int32_t)n) >> 15; }
static unsigned length_of(const bass_t *b) { return 4u + ((unsigned)pd_clamp(b->p[PD_BASS_LENGTH], 0, PD_PARAM_MAX) * 13u >> 15); }
static uint32_t ms(const bass_t *b, uint32_t m) { return b->sr / 1000u * m; }
static int32_t sq15(int32_t v) { return (v * (v >> 1)) >> 14; }          /* v^2, Q15 */

/* 2^(e / 32768) for e >= 0, Q15 (a quadratic between the octaves: within 0.2 %) */
static uint32_t exp2_q15(uint32_t e)
{
    uint32_t f = e & 32767u, m = 32768u + ((f * (21512u + ((11256u * f) >> 15))) >> 15);
    return m << (e >> 15);
}
static uint32_t lfo_hz_q8(int32_t v) { return 13u * exp2_q15((uint32_t)pd_clamp(v, 0, PD_PARAM_MAX) * 250478u / 32767u) >> 15; }

/* --------------------------------------------------------------------------------- the line, as set now --- */
static int weighted(unsigned i, int32_t d, uint16_t r)   /* the beats first, then the 8ths, then the rest */
{
    if (i == 0)
        return d > 1600;                      /* the one: there whenever there is anything */
    int32_t thr = i % 4u == 0 ? d * 3 / 2 : i % 2u == 0 ? d : d * 3 / 4;
    return (int32_t)(r >> 1) < thr;
}
static int gate_of(const bass_t *b, unsigned i) { return weighted(i, b->p[PD_BASS_DENSITY], b->rg[i]); }
static int chop_of(const bass_t *b, unsigned i) { return weighted(i, b->p[PD_BASS_CHOPS], b->rc[i]); }
static int root_of(const bass_t *b) { return 36 + (int)choice(b->p[PD_BASS_ROOT], 12) + 12 * b->oct; }

static int note_of(const bass_t *b, unsigned i)
{
    unsigned sc = choice(b->p[PD_BASS_SCALE], PD_BASS_SCALES), n = SCALE_N[sc], deg;
    uint32_t r = b->rd[i];
    if (r < 22938u)                           /* 35 %: the root */
        deg = 0;
    else if (r < 32768u) {                    /* 15 %: the fifth, or the scale's middle */
        deg = n / 2u;
        for (unsigned k = 0; k < n; k++)
            if (SCALE[sc][k] == 7)
                deg = k;
    } else
        deg = (unsigned)((r - 32768u) * n >> 15);
    int note = root_of(b) + SCALE[sc][deg];
    int32_t range = b->p[PD_BASS_RANGE], o = b->ro[i] >> 1;
    if (o < range / 6)
        note += 24;
    else if (o < range * 3 / 5)
        note += 12;
    return pd_clamp(note, 12, 96);
}

void pd_bass_get_info(const void *st, pd_bass_info *in)
{
    const bass_t *b = st;
    unsigned len = length_of(b);
    in->step = b->now_step;
    in->length = (uint8_t)len;
    in->running = b->running;
    in->slice = b->ccur;
    in->slices = b->cn;
    in->gates = in->accents = in->slides = in->chops = 0;
    for (unsigned i = 0; i < PD_BASS_STEPS; i++) {
        in->note[i] = (uint8_t)note_of(b, i);
        if (i >= len)
            continue;
        if (b->cn && chop_of(b, i))
            in->chops |= (uint16_t)(1u << i);
        if (!gate_of(b, i))
            continue;
        in->gates |= (uint16_t)(1u << i);
        if ((int32_t)(b->ra[i] >> 1) < b->p[PD_BASS_ACCENTS])
            in->accents |= (uint16_t)(1u << i);
        if ((int32_t)(b->rs[i] >> 1) < b->p[PD_BASS_SLIDES] && gate_of(b, (i + 1u) % len))
            in->slides |= (uint16_t)(1u << i);
    }
}

/* --------------------------------------------------------------------------------------------- the tape --- */
static void chop_scan(bass_t *b)              /* the slices: where the level rises through THRESHOLD */
{
    uint32_t plen, pos, cap, nb = (b->tv.len + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK, top = 0;
    const uint8_t *pk = pd_looper_peek(b->tape, &plen, &pos, &cap);
    b->clen = b->tv.len;
    b->cthr = b->p[PD_BASS_THRESH];
    b->cn = 0;
    for (uint32_t k = 0; k < nb; k++)
        if (pk[k] > top)
            top = pk[k];
    if (top < 3u)                             /* a silent tape: nothing to cut */
        return;
    uint32_t thr = top * (2621u + (uint32_t)b->cthr * 27525u / 32767u) >> 15;   /* 8 % .. 92 % of the loudest */
    uint32_t gap = ms(b, 60u) / PD_LOOPER_BLOCK, last = 0;
    if (thr < 2u)
        thr = 2u;
    for (uint32_t k = 0; k < nb && b->cn < PD_BASS_SLICES; k++)
        if (pk[k] >= thr && (k == 0 || pk[k - 1] < thr) && (b->cn == 0 || k - last >= gap)) {
            b->cstart[b->cn++] = k * PD_LOOPER_BLOCK;
            last = k;
        }
    if (!b->cn)
        b->cstart[b->cn++] = 0;
}

static void chop_kill(bass_t *b)
{
    if (b->ccur >= 0)
        b->tail += (b->c0 * b->cg >> 15) * 256;
    b->ccur = -1;
}

static void chop_start(bass_t *b, unsigned k, unsigned i, uint32_t sl)
{
    const volatile int16_t *p = b->p;
    chop_kill(b);
    b->ccur = (int8_t)k;
    b->cfade = 0;
    b->cpos = b->cstart[k];
    b->cend = k + 1u < b->cn ? b->cstart[k + 1] : b->tv.len;
    b->c0 = b->c1 = 0;
    b->cg = 0;
    b->cph = 65536u;                          /* the first sample decoded at once */
    int semi = pd_clamp(note_of(b, i) - root_of(b), -24, 24);
    int64_t base = 65536, sung = (int64_t)SEMI_Q14[semi + 24] << 2;
    b->crate = (uint32_t)(base + (((sung - base) * p[PD_BASS_CHOP_PITCH]) >> 15));
    int32_t g = p[PD_BASS_CHOP_GATE];
    b->crem = g >= CHOP_GATE_SLICE ? 0xFFFFFFFFu : sl * (1u + (uint32_t)g * 15u / CHOP_GATE_SLICE);
}

/* one output sample of the chop playing (0 when none) */
static int32_t chop_next(bass_t *b)
{
    int32_t y = b->tail >> 8;
    b->tail -= b->tail >> TAIL_SH;
    if (b->ccur < 0)
        return y;
    while (b->cph >= 65536u) {
        b->cph -= 65536u;
        b->c0 = b->c1;
        if (b->cpos < b->cend) {
            if ((b->cpos & (PD_LOOPER_BLOCK - 1u)) == 0) {   /* each block from its own decoder state */
                uint32_t k = b->cpos / PD_LOOPER_BLOCK;
                b->dec.pred = b->tv.bpred[k];
                b->dec.idx = b->tv.bidx[k];
            }
            b->c1 = pd_adpcm_step(&b->dec, pd_adpcm_get(b->tv.codes, b->cpos));
            b->cpos++;
        }
    }
    int32_t v = b->c0 + (((b->c1 - b->c0) * (int32_t)(b->cph >> 1)) >> 15);
    b->cph += b->crate;
    if (!b->cfade && (b->crem <= 128u || b->cpos + ((128u * b->crate) >> 16) >= b->cend))
        b->cfade = 1;                         /* the gate or the slice ends: out over 128 samples */
    if (b->crem != 0xFFFFFFFFu && b->crem)
        b->crem--;
    if (b->cfade) {
        b->cg -= 256;
        if (b->cg <= 0) {
            b->cg = 0;
            b->ccur = -1;
        }
    } else if (b->cg < 32767)
        b->cg = b->cg + 512 > 32767 ? 32767 : b->cg + 512;   /* in over 64 */
    return y + ((v * b->cg) >> 15);
}

/* --------------------------------------------------------------------------------------- the sequencer --- */
static uint32_t step_len(const bass_t *b, unsigned i)
{
    uint32_t bpm = b->bpm10 < 300u ? 300u : b->bpm10 > 3000u ? 3000u : b->bpm10;
    uint32_t sps = b->sr * 150u / bpm;        /* a 16th: sr * 60 * 10 / bpm10 / 4 */
    uint32_t sw = sps * (uint32_t)pd_clamp(b->p[PD_BASS_SWING], 0, PD_PARAM_MAX) / 98301u;   /* up to a third */
    return i % 2u ? sps - sw : sps + sw;
}

static void mutate(bass_t *b, unsigned k)
{
    while (k--)
        roll(b, (rnd(b) >> 16) % PD_BASS_STEPS);
}

static void do_step(bass_t *b)
{
    unsigned len = length_of(b);
    if (b->step >= len)
        b->step = 0;
    unsigned i = b->step, nx = (i + 1u) % len;
    uint32_t sl = step_len(b, i);
    b->now_step = (uint8_t)i;
    b->left = sl;
    if (b->mute || !gate_of(b, i)) {
        b->gate = 0;
        b->slid = 0;
        b->gleft = 0;
    } else {
        b->target = note_of(b, i) << 8;
        if (!b->slid) {                       /* a new note: the envelopes start again; a slid one keeps them */
            b->pitch = b->target;
            b->acc = (uint8_t)((int32_t)(b->ra[i] >> 1) < b->p[PD_BASS_ACCENTS]);
            b->fenv = 32767;
            b->attack = 1;
        }
        b->gate = 1;
        b->slid = (uint8_t)((int32_t)(b->rs[i] >> 1) < b->p[PD_BASS_SLIDES] && gate_of(b, nx));
        b->gleft = b->slid ? 0 : sl / 2u;     /* the box's gate: half the step */
    }
    if (b->cn && !b->cmute && chop_of(b, i))
        chop_start(b, b->rcs[i] % b->cn, i, sl);
    b->step = (uint8_t)nx;
    if (nx == 0 && b->auto_on && (rnd(b) >> 31))   /* the bar: now and then a step changes */
        mutate(b, 1);
}

/* ------------------------------------------------------------------------------------------- the voice --- */
static int32_t sclip(int32_t x)               /* x - 4/27 x^3, Q15, |x| <= 1.5 -> |y| <= 1 */
{
    x = pd_clamp(x, -49151, 49151);
    int32_t x2 = (x * (x >> 1)) >> 14;        /* x^2, Q15 */
    return x - (((x2 * (x >> 1)) >> 14) * 4855 >> 15);   /* 4855 / 32768 = 4 / 27 */
}

static void render(bass_t *b, const pd_sample *in, pd_sample *out, unsigned n)
{
    const volatile int16_t *p = b->p;
    pd_sample s[PD_BLOCK], q[PD_BLOCK], u[PD_BLOCK];

    /* the pitch: a slide glides (an RC, as the box's), the rest jump; TUNE +-7 semitones */
    if (b->pitch != b->target) {
        int32_t tau = (int32_t)ms(b, 20u + (uint32_t)sq15(p[PD_BASS_SLIDE]) * 480u / 32767u), d = b->target - b->pitch;
        int32_t st = d * (int32_t)n / tau;
        b->pitch = st ? b->pitch + st : b->target;
    }
    int32_t pitch = b->pitch + (p[PD_BASS_TUNE] - 16384) * 1792 / 16384;
    b->saw.inc = b->sq.inc = pd_pitch_inc(pitch);
    b->sub.inc = pd_pitch_inc(pitch - (12 << 8));

    /* the amp: ATTACK (3 ms: the box), held decaying slowly, let go fast */
    int32_t a0 = b->aenv;
    if (b->gate && b->attack) {
        b->aenv += 32767 * (int32_t)n / (int32_t)ms(b, 3u + (uint32_t)sq15(p[PD_BASS_ATTACK]) * 297u / 32767u);
        if (b->aenv >= 32767) {
            b->aenv = 32767;
            b->attack = 0;
        }
    } else if (b->gate)
        b->aenv -= b->aenv * (int32_t)n / (int32_t)ms(b, 2000u);
    else {
        b->aenv -= b->aenv * (int32_t)n / (int32_t)ms(b, 4u);
        if (b->aenv < 8)
            b->aenv = 0;
    }

    /* the filter's envelope: DECAY 30 ms .. 2 s; an accented note's always short (200 ms) */
    int32_t tau = (int32_t)ms(b, 30u + (uint32_t)sq15(p[PD_BASS_DECAY]) * 1970u / 32767u);
    if (b->acc && tau > (int32_t)ms(b, 200u))
        tau = (int32_t)ms(b, 200u);
    b->fenv -= b->fenv * (int32_t)n / tau;

    /* the accent's "wow": a capacitor charged by the envelope on accented notes, slower with more resonance,
     * let go slower still, so accents in a row climb */
    int32_t src = b->acc ? b->fenv : 0, reso = p[PD_BASS_RESO];
    int32_t wt = (int32_t)(src > b->wow ? ms(b, 10u + (uint32_t)reso * 90u / 32767u) : ms(b, 120u + (uint32_t)reso * 380u / 32767u));
    b->wow += (src - b->wow) * (int32_t)n / wt;

    /* the LFO: a triangle on the cutoff */
    b->lph += lfo_hz_q8(p[PD_BASS_LFO_RATE]) * b->lfo_k * n;
    int32_t t = (int32_t)(b->lph >> 16), tri = (t < 32768 ? t : 65535 - t) * 2 - 32767;

    /* the cutoff, 3277 an octave: CUTOFF 60 Hz .. 5 kHz (ENV MOD pulls it down half an octave), the envelope up to
     * 4.5 octaves over it, the accent 2.5 more, the LFO +-2 */
    int32_t env = p[PD_BASS_ENVMOD], accent = b->acc ? p[PD_BASS_ACCENT] : 0;
    int32_t c = 5200 + p[PD_BASS_CUTOFF] * 20900 / 32767 - ((env * 1638) >> 15);
    c += ((env * b->fenv) >> 15) * 14745 >> 15;
    c += ((p[PD_BASS_ACCENT] * b->wow) >> 15) * 8192 >> 15;
    c += ((p[PD_BASS_LFO_DEPTH] * tri) >> 15) * 6554 >> 15;
    pd_tb_set(&b->filt, pd_clamp(c, 0, PD_PARAM_MAX), reso);

    /* the oscillator, through the tube (SATURATE: driven, biased for the even harmonics) */
    pd_osc_render(&b->saw, s, n);
    pd_osc_render(&b->sq, q, n);
    pd_osc_render(&b->sub, u, n);
    int32_t w = p[PD_BASS_WAVE], sat = p[PD_BASS_SATURATE];
    int32_t sg = 4096 + sat * 16384 / 32767, bias = (sat * 6554) >> 15, sb = sclip(bias);
    for (unsigned i = 0; i < n; i++) {
        int32_t x = s[i] + (((q[i] - s[i]) * w) >> 15);
        if (sat) {
            int32_t xs = sclip(((pd_clamp(x, -32767, 32767) * sg) >> 12) + bias) - sb;
            x += ((xs - x) * sat) >> 15;
        }
        s[i] = x;
    }
    pd_tb_process(&b->filt, s, s, n);

    /* the amp, the accent's level, the SUB, DRIVE, then TONE and the output */
    int32_t sub = p[PD_BASS_SUB] * 26214 >> 15, drv = 4096 + p[PD_BASS_DRIVE] * 16384 / 32767;   /* 1x .. 5x, Q12 */
    int32_t gain = 32767 + ((accent * 22937) >> 15);   /* the accent up to +4.6 dB */
    for (unsigned i = 0; i < n; i++) {
        int32_t y = pd_clamp(s[i], -65535, 65535) + ((u[i] * sub) >> 15);
        int32_t a = a0 + (b->aenv - a0) * (int32_t)i / (int32_t)n;
        y = (pd_clamp(y, -65535, 65535) * a) >> 15;
        y = (pd_clamp(y, -65535, 65535) * (gain >> 1)) >> 14;
        y = sclip((pd_clamp(y, -32767, 32767) * drv) >> 12);
        out[i] = (y * 3) >> 2;
    }
    if (p[PD_BASS_TONE] < 32000) {
        pd_svf_set(&b->tone, 16300 + p[PD_BASS_TONE] * 16467 / 32767, 0);   /* 1.2 kHz .. open */
        pd_svf_process(&b->tone, out, out, n);
    }

    /* the DC out, then the chops and the input beside the bass */
    int32_t cl = p[PD_BASS_CHOP_LEVEL], il = p[PD_BASS_INPUT];
    for (unsigned i = 0; i < n; i++) {
        int32_t y = out[i];
        b->dc += (y * 256 - b->dc) >> 9;
        y -= b->dc >> 8;
        y = (y * b->level) >> 15;
        y += (chop_next(b) * cl) >> 15;
        if (in)
            y += (in[i] * il) >> 15;
        out[i] = pd_clamp(y, -32767, 32767);
    }
}

/* -------------------------------------------------------------------------------------- the interface --- */
static void take_mail(bass_t *b)
{
    if (b->new_n != b->new_seen) {
        b->new_seen = b->new_n;
        for (unsigned i = 0; i < PD_BASS_STEPS; i++)
            roll(b, i);
    }
    if (b->mut_n != b->mut_seen) {
        b->mut_seen = b->mut_n;
        mutate(b, 2);
    }
    if (b->shuf_n != b->shuf_seen) {
        b->shuf_seen = b->shuf_n;
        for (unsigned i = 0; i < PD_BASS_STEPS; i++)
            b->rcs[i] = (uint16_t)(rnd(b) >> 16);
    }
    if (b->run_req && !b->running) {
        b->running = 1;
        b->step = 0;
        b->left = 0;
        b->slid = 0;
    } else if (!b->run_req && b->running) {
        b->running = 0;
        b->gate = 0;
        b->slid = 0;
        b->gleft = 0;
        chop_kill(b);
    }
    /* the tape: gone (cleared, or recording again) stops the chop; a new length or THRESHOLD cuts it again */
    const void *tape = b->tape;
    b->tv.len = 0;
    if (tape)
        pd_looper_view(tape, &b->tv);
    if (!b->tv.len) {
        b->cn = 0;
        b->clen = 0;
        if (b->ccur >= 0)
            chop_kill(b);
    } else if (b->tv.len != b->clen || b->p[PD_BASS_THRESH] - b->cthr > 200 || b->cthr - b->p[PD_BASS_THRESH] > 200) {
        if (b->tv.len != b->clen)
            chop_kill(b);
        chop_scan(b);
    }
    if (b->cmute && b->ccur >= 0 && !b->cfade)
        b->cfade = 1;
}

static void bass_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    bass_t *b = st;
    take_mail(b);
    unsigned i = 0;
    while (i < frames) {
        if (b->running && b->left == 0)
            do_step(b);
        unsigned n = frames - i;
        if (b->running && b->left < n)
            n = b->left;
        if (b->gleft && b->gleft < n)
            n = b->gleft;
        render(b, in ? in + i : 0, out + i, n);
        i += n;
        if (b->running)
            b->left -= n;
        if (b->gleft) {
            b->gleft -= n;
            if (!b->gleft)
                b->gate = 0;                  /* the note's end: the release */
        }
    }
}

static void bass_reset(void *st)
{
    bass_t *b = st;
    b->running = b->run_req = 0;
    b->gate = b->slid = b->acc = b->attack = 0;
    b->aenv = b->fenv = b->wow = b->dc = 0;
    b->left = b->gleft = 0;
    b->step = b->now_step = 0;
    b->pitch = b->target = 36 << 8;
    b->ccur = -1;
    b->tail = 0;
    b->cn = 0;
    b->clen = 0;
}

static void bass_init(void *st, void *mem, uint32_t sr)
{
    bass_t *b = st;
    (void)mem;
    b->sr = sr;
    b->lfo_k = (1u << 24) / sr;               /* the LFO's phase a sample: Hz (Q8) * 2^24 / sr */
    for (unsigned i = 0; i < PD_BASS_PARAMS; i++)
        b->p[i] = PD_BASS_DEF[i];
    b->bpm10 = 1200;
    b->level = 32767;
    b->rng = 0xBA55u;
    for (unsigned i = 0; i < PD_BASS_STEPS; i++)
        roll(b, i);
    b->saw.wave = PD_WAVE_SAW;
    b->sq.wave = PD_WAVE_SQUARE;
    b->sub.wave = PD_WAVE_SINE;
    b->tone.mode = PD_SVF_LP;
    bass_reset(b);
}

static void bass_set(void *st, unsigned id, int32_t v)
{
    if (id < PD_BASS_PARAMS)
        ((bass_t *)st)->p[id] = (int16_t)pd_clamp(v, 0, PD_PARAM_MAX);
}

void pd_bass_tape(void *st, const void *looper) { ((bass_t *)st)->tape = looper; }
void pd_bass_shuffle(void *st) { ((bass_t *)st)->shuf_n++; }
void pd_bass_chop_mute(void *st, int on) { ((bass_t *)st)->cmute = (uint8_t)(on != 0); }
int pd_bass_chop_muted(const void *st) { return ((const bass_t *)st)->cmute; }
void pd_bass_tempo(void *st, uint32_t bpm10) { ((bass_t *)st)->bpm10 = bpm10; }
void pd_bass_run(void *st, int on) { ((bass_t *)st)->run_req = (uint8_t)(on != 0); }
int pd_bass_running(const void *st) { return ((const bass_t *)st)->run_req; }
void pd_bass_new(void *st) { ((bass_t *)st)->new_n++; }
void pd_bass_mutate(void *st) { ((bass_t *)st)->mut_n++; }
void pd_bass_auto(void *st, int on) { ((bass_t *)st)->auto_on = (uint8_t)(on != 0); }
int pd_bass_auto_on(const void *st) { return ((const bass_t *)st)->auto_on; }
void pd_bass_mute(void *st, int on) { ((bass_t *)st)->mute = (uint8_t)(on != 0); }
int pd_bass_muted(const void *st) { return ((const bass_t *)st)->mute; }
void pd_bass_octave(void *st, int dir)
{
    bass_t *b = st;
    b->oct = (int8_t)pd_clamp(b->oct + dir, -2, 1);
}
int pd_bass_get_octave(const void *st) { return ((const bass_t *)st)->oct; }
int32_t pd_bass_get(const void *st, unsigned id) { return id < PD_BASS_PARAMS ? ((const bass_t *)st)->p[id] : 0; }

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
    int n = 0;
    do {
        t[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n)
        *d++ = t[--n];
    *d = 0;
    return d;
}
static void put_ms(char *o, uint32_t lo, uint32_t span, int32_t v) { put_s(put_u(o, lo + (uint32_t)sq15(v) * span / 32767u), " MS"); }

void pd_bass_value_text(unsigned id, int32_t v, char *o)
{
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    switch (id) {
    case PD_BASS_ROOT: put_s(o, PD_BASS_NOTE_NAME[choice(v, 12)]); break;
    case PD_BASS_SCALE: put_s(o, PD_BASS_SCALE_NAME[choice(v, PD_BASS_SCALES)]); break;
    case PD_BASS_LENGTH: put_s(put_u(o, 4u + ((uint32_t)v * 13u >> 15)), " STEPS"); break;
    case PD_BASS_WAVE: put_s(o, v < 6000 ? "SAW" : v > 26767 ? "SQUARE" : "SAW+SQR"); break;
    case PD_BASS_TUNE: {
        int32_t st = ((v - 16384) * 7 + (v >= 16384 ? 8192 : -8192)) / 16384;
        put_s(put_u(put_s(o, st > 0 ? "+" : st < 0 ? "-" : ""), (uint32_t)(st < 0 ? -st : st)), " ST");
        break;
    }
    case PD_BASS_DECAY: put_ms(o, 30u, 1970u, v); break;
    case PD_BASS_ATTACK: put_ms(o, 3u, 297u, v); break;
    case PD_BASS_SLIDE: put_ms(o, 20u, 480u, v); break;
    case PD_BASS_LFO_RATE: {
        uint32_t h = lfo_hz_q8(v) * 100u / 256u;          /* 1/100 Hz */
        char *d = put_u(o, h / 100u);
        if (h < 1000u)
            d = put_u(put_s(d, "."), h % 100u / 10u);
        put_s(d, " HZ");
        break;
    }
    case PD_BASS_CHOP_GATE:
        if (v >= CHOP_GATE_SLICE)
            put_s(o, "SLICE");
        else {
            uint32_t k = 1u + (uint32_t)v * 15u / CHOP_GATE_SLICE;
            put_s(put_u(o, k), k == 1u ? " STEP" : " STEPS");
        }
        break;
    default: put_s(put_u(o, ((uint32_t)v * 100u + 16383u) / 32767u), "%"); break;
    }
}

const PendelDSP PD_BASS = {
    "Tube Bass", sizeof(bass_t), 0, PD_BASS_PARAMS, PD_BASS_PARAM_NAME,
    bass_init, bass_process, bass_reset, bass_set,
};

void pd_bass_level(void *bp, int32_t v) { ((bass_t *)bp)->level = pd_clamp(v, 0, PD_PARAM_MAX); }
int32_t pd_bass_get_level(const void *bp) { return ((const bass_t *)bp)->level; }

uint32_t pd_bass_bar(const void *bp, uint32_t *since)
{
    const bass_t *b = bp;
    unsigned len = length_of(b), now = b->now_step < len ? b->now_step : 0u;
    uint32_t bar = 0, at = 0;
    for (unsigned i = 0; i < len; i++) {
        if (i == now)
            at = bar + (step_len(b, i) > b->left ? step_len(b, i) - b->left : 0u);
        bar += step_len(b, i);
    }
    if (since)
        *since = b->running ? at : 0u;
    return bar;
}
