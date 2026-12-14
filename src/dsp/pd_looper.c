/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "pd_looper.h"
#include "pd_adpcm.h"

static const char *const LOOP_NAMES[PD_LOOP_PARAMS] = { "Loop Level" };

/* IMA ADPCM, 4 bits a sample, in blocks of PD_LOOPER_BLOCK: each block starts from a stored predictor and step
 * index, so playback can start at any block and an overdub re-encodes the block it passes through in place (the
 * decoder reads a sample before the encoder writes it). Re-encoding a decoded sample gives the same code back, so
 * an overdub of silence leaves the loop as it was. */
typedef pd_adpcm adpcm_t;

typedef struct {
    uint8_t *codes;            /* two samples a byte, the earlier in the low nibble */
    int16_t *bpred;            /* each block's starting predictor */
    uint8_t *bidx;             /* and step index */
    uint8_t *peaks;            /* each block's peak, for drawing: |sample| >> 6, at most 255 */
    uint32_t cap, len, pos, peak;
    adpcm_t dec, enc;
    int32_t level;             /* Q15 */
    int32_t gain, target;      /* playback gain, ramped by PD_UNIT / PD_LOOPER_FADE a sample */
    uint8_t state;
    uint8_t held;              /* the deck has the record: playback fades out, the loop runs on underneath */
    /* the tape rewritten as it plays: the switches (the app writes them), and what the audio keeps */
    volatile uint8_t wear, evolve;
    volatile uint32_t slice_req;
    uint8_t rw;                /* rewriting this block (taken at a block's start, so the encoder is in step) */
    int32_t lp;                /* WEAR: the top lost, a one-pole lowpass */
    int32_t fg, flake;         /* the flake: its gain (Q15), samples left */
    uint32_t rng;
    adpcm_t src;               /* EVOLVE: a second decoder, reading the slice moved in */
    uint32_t slice, spos, sleft;
    uint8_t smove;             /* this slice is moved in */
    /* GRAB: the ring is the back half [rbeg, rend) */
    uint32_t rbeg, rend, rpos, rfill;
    adpcm_t renc;
    volatile uint8_t roll;
    volatile uint8_t greq;     /* asked (the app), taken by the audio */
    uint8_t gstate;            /* 0 none, 1 fading the old loop out, 2 copying */
    volatile uint32_t gn, gback, grpos;
    uint32_t gsrc, gi, gel;    /* the copy: where it reads, how far, samples since asked */
    adpcm_t gdec, genc;
    /* ARM / fixed-length quantized recording */
    volatile uint8_t arm_req;
    volatile uint32_t arm_len, arm_delay;
    uint8_t armed;
    uint32_t rec_target, arm_left;
} looper_t;

static uint32_t blocks(uint32_t sr) { return (sr * PD_LOOPER_SECONDS + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK; }

static size_t loop_mem(uint32_t sr)
{
    return (size_t)(sr * PD_LOOPER_SECONDS + 1u) / 2u + blocks(sr) * (sizeof(int16_t) + 2u) + 4u;
}

#define adpcm_step pd_adpcm_step
#define adpcm_code pd_adpcm_code
static unsigned get_code(const looper_t *l, uint32_t i) { return pd_adpcm_get(l->codes, i); }

static void put_code(looper_t *l, uint32_t i, unsigned c)
{
    uint8_t *b = &l->codes[i >> 1];
    *b = i & 1u ? (uint8_t)((*b & 0x0F) | c << 4) : (uint8_t)((*b & 0xF0) | c);
}

/* the encoder at l->pos: a block's first sample stores its state; it returns what the decoder will read back */
static int32_t encode(looper_t *l, int32_t x)
{
    if (l->pos % PD_LOOPER_BLOCK == 0) {
        l->bpred[l->pos / PD_LOOPER_BLOCK] = (int16_t)l->enc.pred;
        l->bidx[l->pos / PD_LOOPER_BLOCK] = (uint8_t)l->enc.idx;
    }
    unsigned c = adpcm_code(&l->enc, pd_sat16(x));
    put_code(l, l->pos, c);
    return adpcm_step(&l->enc, c);
}

/* the decoder at l->pos; at a block's start an overdub takes the block's state too, so silence re-encodes the same */
static int32_t decode(looper_t *l)
{
    if (l->pos % PD_LOOPER_BLOCK == 0) {
        l->dec.pred = l->bpred[l->pos / PD_LOOPER_BLOCK];
        l->dec.idx = l->bidx[l->pos / PD_LOOPER_BLOCK];
        l->rw = (uint8_t)(l->state == PD_LOOP_PLAY && (l->wear || l->evolve));
        if (l->state == PD_LOOP_OVERDUB || l->rw)
            l->enc = l->dec;
    }
    return adpcm_step(&l->dec, get_code(l, l->pos));
}

/* keep the block's peak; at its end (or the loop's), store it */
static void track_peak(looper_t *l, int32_t y, uint32_t end)
{
    uint32_t v = (uint32_t)(y < 0 ? -y : y) >> 6;
    if (v > l->peak)
        l->peak = v;
    if ((l->pos + 1u) % PD_LOOPER_BLOCK == 0 || l->pos + 1u == end) {
        l->peaks[l->pos / PD_LOOPER_BLOCK] = (uint8_t)(l->peak > 255u ? 255u : l->peak);
        l->peak = 0;
    }
}

static void loop_set(void *st, unsigned id, int32_t v)
{
    if (id == PD_LOOP_LEVEL)
        ((looper_t *)st)->level = pd_clamp(v, 0, PD_PARAM_MAX);
}

static void loop_reset(void *st)
{
    looper_t *l = st;
    l->len = l->pos = l->peak = 0;
    l->gain = l->target = 0;
    l->held = 0;
    l->state = PD_LOOP_EMPTY;
    l->wear = l->evolve = l->rw = l->smove = 0;
    l->lp = l->flake = 0;
    l->fg = 32767;
    l->slice = l->sleft = 0;
    l->rfill = 0;
    l->rpos = l->rbeg;
    l->renc.pred = l->renc.idx = 0;
    l->greq = l->gstate = 0;
    l->arm_req = l->armed = 0;
    l->rec_target = l->arm_left = 0;
    if (!l->rng)
        l->rng = 0x5EEDu;
}

static void loop_init(void *st, void *mem, uint32_t sr)
{
    looper_t *l = st;
    uint32_t nb = blocks(sr);
    l->cap = sr * PD_LOOPER_SECONDS;
    l->bpred = mem;                                       /* (the arena aligns mem) */
    l->codes = (uint8_t *)(l->bpred + nb);
    l->bidx = l->codes + (l->cap + 1u) / 2u;
    l->peaks = l->bidx + nb;
    l->level = PD_PARAM_MAX;
    l->rbeg = l->cap / 2u / PD_LOOPER_BLOCK * PD_LOOPER_BLOCK;
    l->rend = l->rbeg + (l->cap - l->rbeg) / PD_LOOPER_BLOCK * PD_LOOPER_BLOCK;
    loop_reset(l);
}

void pd_looper_press(void *st)
{
    looper_t *l = st;
    if (l->gstate || l->greq)
        return;                               /* (a grab under way) */
    if (l->armed || l->arm_req) {             /* armed: second press starts recording immediately */
        l->arm_req = l->armed = 0;
        l->arm_left = 0;
        l->len = l->pos = l->peak = 0;
        l->enc.pred = l->enc.idx = 0;
        l->state = PD_LOOP_RECORD;
        return;
    }
    switch (l->state) {
    case PD_LOOP_EMPTY:
        l->len = l->pos = l->peak = 0;
        l->rec_target = 0;
        l->enc.pred = l->enc.idx = 0;
        l->state = PD_LOOP_RECORD;
        break;
    case PD_LOOP_RECORD:
        l->rec_target = 0;
        l->len = l->pos;
        if (!l->len) {
            l->state = PD_LOOP_EMPTY;
            break;
        }
        if (l->len % PD_LOOPER_BLOCK)                     /* the last block's peak, so far */
            l->peaks[(l->len - 1u) / PD_LOOPER_BLOCK] = (uint8_t)(l->peak > 255u ? 255u : l->peak);
        l->pos = l->peak = 0;
        l->gain = 0;
        l->target = PD_UNIT;
        l->state = PD_LOOP_PLAY;
        break;
    case PD_LOOP_PLAY:
        l->enc = l->dec;                                  /* the overdub carries on from the decoder */
        l->state = PD_LOOP_OVERDUB;
        break;
    case PD_LOOP_OVERDUB:
        l->state = PD_LOOP_PLAY;
        break;
    default:                                  /* stopped: play from the top */
        l->pos = l->peak = 0;
        l->target = PD_UNIT;
        l->state = PD_LOOP_PLAY;
        break;
    }
}

void pd_looper_stop(void *st)
{
    looper_t *l = st;
    if (l->armed || l->arm_req) {
        l->arm_req = l->armed = 0;
        l->rec_target = l->arm_left = 0;
        return;
    }
    if (l->state == PD_LOOP_RECORD)
        pd_looper_press(l);                   /* close the loop first, then stop it */
    if (l->state != PD_LOOP_EMPTY) {
        l->target = 0;
        l->state = PD_LOOP_STOP;
    }
}

void pd_looper_clear(void *st)
{
    looper_t *l = st;
    uint32_t rf = l->rfill, rp = l->rpos;
    adpcm_t re = l->renc;
    loop_reset(st);
    l->rfill = rf;                            /* (the ring rolls on: what it has is still there) */
    l->rpos = rp;
    l->renc = re;
}
int pd_looper_state(const void *st) { return ((const looper_t *)st)->state; }
uint32_t pd_looper_length(const void *st)
{
    const looper_t *l = st;
    return l->state == PD_LOOP_EMPTY || l->state == PD_LOOP_RECORD ? 0 : l->len;
}

void pd_looper_view(const void *st, pd_loop_view *v)
{
    const looper_t *l = st;
    v->codes = l->codes;
    v->bpred = l->bpred;
    v->bidx = l->bidx;
    v->len = pd_looper_length(l);
    v->pos = l->pos;
}

void pd_looper_hold(void *st, int on) { ((looper_t *)st)->held = (uint8_t)(on != 0); }

void pd_looper_seek(void *st, uint32_t pos)
{
    looper_t *l = st;
    if (!l->len || l->state == PD_LOOP_RECORD)
        return;
    pos %= l->len;
    uint32_t b = pos / PD_LOOPER_BLOCK;
    l->dec.pred = l->bpred[b];                /* the decoder primed from its block's start up to pos */
    l->dec.idx = l->bidx[b];
    for (uint32_t i = b * PD_LOOPER_BLOCK; i < pos; i++)
        adpcm_step(&l->dec, get_code(l, i));
    if (l->state == PD_LOOP_OVERDUB)
        l->enc = l->dec;
    l->pos = pos;
    l->peak = 0;
}

const uint8_t *pd_looper_peek(const void *st, uint32_t *len, uint32_t *pos, uint32_t *cap)
{
    const looper_t *l = st;
    *len = l->state == PD_LOOP_RECORD ? l->pos : l->len;
    *pos = l->pos;
    *cap = (l->state == PD_LOOP_RECORD && l->rec_target && l->rec_target < l->cap) ? l->rec_target : l->cap;
    return l->peaks;
}

void pd_looper_wear(void *st, int on) { ((looper_t *)st)->wear = (uint8_t)(on != 0); }
void pd_looper_evolve(void *st, int on, uint32_t slice)
{
    looper_t *l = st;
    l->slice_req = slice;
    l->evolve = (uint8_t)(on != 0);
}
int pd_looper_wearing(const void *st) { return ((const looper_t *)st)->wear; }
int pd_looper_evolving(const void *st) { return ((const looper_t *)st)->evolve; }
int pd_looper_rewriting(const void *st) { return ((const looper_t *)st)->rw; }

void pd_looper_roll(void *st, int on) { ((looper_t *)st)->roll = (uint8_t)(on != 0); }
int pd_looper_grabbing(const void *st) { const looper_t *l = st; return l->greq || l->gstate; }

void pd_looper_arm(void *st, uint32_t len, uint32_t delay)
{
    looper_t *l = st;
    if (l->greq || l->gstate)
        return;
    if (len > l->cap)
        len = l->cap;
    l->arm_len = len;
    l->arm_delay = delay;
    l->arm_req = 1;
}

int pd_looper_armed(const void *st)
{
    const looper_t *l = st;
    return l->arm_req || l->armed;
}

uint32_t pd_looper_roll_room(const void *st)
{
    const looper_t *l = st;
    uint32_t r = l->rend - l->rbeg - 2u * PD_LOOPER_BLOCK;     /* (the block being written, and one spare) */
    return l->rfill < r ? l->rfill : r;
}

int pd_looper_grab(void *st, uint32_t n, uint32_t back)
{
    looper_t *l = st;
    if (l->greq || l->gstate || n < 2u * PD_LOOPER_BLOCK || n + back > pd_looper_roll_room(l))
        return -1;
    l->gn = n;
    l->gback = back;
    l->grpos = l->rpos;
    l->greq = 1;
    return 0;
}

/* the ring, a sample: written where it is, block states kept, round from rend to rbeg */
static void roll_write(looper_t *l, int32_t x)
{
    uint32_t p = l->rpos;
    if ((p - l->rbeg) % PD_LOOPER_BLOCK == 0) {
        l->bpred[p / PD_LOOPER_BLOCK] = (int16_t)l->renc.pred;
        l->bidx[p / PD_LOOPER_BLOCK] = (uint8_t)l->renc.idx;
    }
    unsigned c = adpcm_code(&l->renc, pd_sat16(x));
    put_code(l, p, c);
    (void)adpcm_step(&l->renc, c);
    l->rpos = p + 1u == l->rend ? l->rbeg : p + 1u;
    if (l->rfill < l->rend - l->rbeg)
        l->rfill++;
}

/* the copy starts: the decoder primed at the grab's first sample, in the ring */
static void grab_start(looper_t *l)
{
    uint32_t rn = l->rend - l->rbeg, off = l->gn + l->gback;
    uint32_t s = l->grpos - l->rbeg;
    s = (s + rn - off % rn) % rn + l->rbeg;
    uint32_t b = l->rbeg + (s - l->rbeg) / PD_LOOPER_BLOCK * PD_LOOPER_BLOCK;
    l->gdec.pred = l->bpred[b / PD_LOOPER_BLOCK];
    l->gdec.idx = l->bidx[b / PD_LOOPER_BLOCK];
    for (uint32_t i = b; i < s; i++)
        adpcm_step(&l->gdec, get_code(l, i));
    l->gsrc = s;
    l->gi = 0;
    l->genc.pred = l->genc.idx = 0;
    l->peak = 0;
    l->len = 0;                               /* the front half is the copy's now: nobody reads it */
    l->state = PD_LOOP_EMPTY;
    l->gstate = 2;
}

/* some of the copy; done: the loop plays from where it would be now */
static void grab_copy(looper_t *l, uint32_t k)
{
    uint32_t i = l->gi, gn = l->gn, gsrc = l->gsrc, rbeg = l->rbeg, rend = l->rend, peak = l->peak;
    pd_adpcm gdec = l->gdec, genc = l->genc;
    uint8_t *codes = l->codes;
    while (k-- && i < gn) {
        int32_t y = adpcm_step(&gdec, (codes[gsrc >> 1] >> ((gsrc & 1u) << 2)) & 15u);
        if (++gsrc == rend)
            gsrc = rbeg;
        if ((i & (PD_LOOPER_BLOCK - 1u)) == 0) {
            uint32_t blk = i / PD_LOOPER_BLOCK;
            l->bpred[blk] = (int16_t)genc.pred;
            l->bidx[blk] = (uint8_t)genc.idx;
        }
        unsigned c = adpcm_code(&genc, pd_sat16(y));
        put_code(l, i, c);
        y = adpcm_step(&genc, c);
        uint32_t v = (uint32_t)(y < 0 ? -y : y) >> 6;
        if (v > peak)
            peak = v;
        i++;
        if ((i & (PD_LOOPER_BLOCK - 1u)) == 0 || i == gn) {
            l->peaks[(i - 1u) / PD_LOOPER_BLOCK] = (uint8_t)(peak > 255u ? 255u : peak);
            peak = 0;
        }
    }
    l->gi = i;
    l->gsrc = gsrc;
    l->peak = peak;
    l->gdec = gdec;
    l->genc = genc;
    if (i < gn)
        return;
    l->len = gn;
    l->state = PD_LOOP_PLAY;
    l->gstate = 0;
    l->gain = 0;
    l->target = PD_UNIT;
    l->slice = 0;
    pd_looper_seek(l, l->gback + l->gel);
}

static uint32_t rnd(looper_t *l) { return l->rng = l->rng * 1664525u + 1013904223u; }

/* EVOLVE, at a slice's start: now and then (1 in 8) the slice one or two either side moves in, its decoder primed
 * from its block's start (the tape there is whole: the moved slice is never the block being written) */
static void evolve_slice(looper_t *l)
{
    uint32_t r = rnd(l) >> 8, n = l->len / l->slice;
    l->smove = 0;
    l->sleft = l->slice - l->pos % l->slice;           /* (switched on mid-slice: the rest of it) */
    if (n < 4u || (r & 7u))
        return;
    if (l->sleft != l->slice)
        return;
    uint32_t k = l->pos / l->slice, by = 1u + ((r >> 3) & 1u);
    k = (r >> 4) & 1u ? (k + by) % n : (k + n - by) % n;
    l->spos = k * l->slice;
    uint32_t b = l->spos / PD_LOOPER_BLOCK;
    l->src.pred = l->bpred[b];
    l->src.idx = l->bidx[b];
    for (uint32_t i = b * PD_LOOPER_BLOCK; i < l->spos; i++)
        adpcm_step(&l->src, get_code(l, i));
    l->smove = 1;
}

/* the sample to write back where the head is: y as it played, worn and / or evolved */
static int32_t rewrite(looper_t *l, int32_t y)
{
    if (l->evolve && l->slice) {
        if (l->pos % l->slice == 0 || !l->sleft)
            evolve_slice(l);
        if (l->smove) {                                   /* the moved slice, faded in and out over 64 samples */
            if (l->spos % PD_LOOPER_BLOCK == 0) {
                l->src.pred = l->bpred[l->spos / PD_LOOPER_BLOCK];
                l->src.idx = l->bidx[l->spos / PD_LOOPER_BLOCK];
            }
            int32_t s = adpcm_step(&l->src, get_code(l, l->spos));
            uint32_t in = l->slice - l->sleft, w = in < 64u ? in : l->sleft <= 64u ? l->sleft - 1u : 64u;
            y += ((s - y) * (int32_t)w) >> 6;
            if (++l->spos >= l->len)
                l->spos = 0;
        }
        l->sleft--;
    }
    if (l->wear) {
        l->lp += ((y - l->lp) * 24576) >> 15;             /* the top: about 10 kHz a pass, compounding */
        y = (l->lp * 32112) >> 15;                         /* 2 % a pass (-0.18 dB) */
        if (l->pos % PD_LOOPER_BLOCK == 0 && !l->flake && (rnd(l) >> 24) < 3u)
            l->flake = PD_LOOPER_BLOCK * (1u + ((rnd(l) >> 24) & 3u));   /* a flake: 6 .. 23 ms */
        int32_t tg = l->flake ? 9830 : 32767;              /* down to 30 % */
        l->fg += (tg - l->fg) >> 6;
        if (l->flake)
            l->flake--;
        y = (y * l->fg) >> 15;
    }
    return y;
}

/* the loop's ends fade in and out over PD_LOOPER_FADE samples, so its seam does not click */
static int32_t seam(const looper_t *l, int32_t y)
{
    uint32_t n = l->len < 2 * PD_LOOPER_FADE ? l->len / 2 : PD_LOOPER_FADE, i = l->pos;
    if (i >= n && i < l->len - n)
        return y;
    if (i >= n)
        i = l->len - 1u - i;
    return pd_mulq15(y, (int32_t)((i * PD_UNIT) / n));
}

static void loop_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    looper_t *l = st;
    const int32_t step = PD_UNIT / PD_LOOPER_FADE;
    if (l->greq && !l->gstate) {              /* a grab: the old loop fades out first */
        l->greq = 0;
        l->gel = 0;
        l->gstate = 1;
        l->target = 0;
    }
    if (l->gstate == 1 && (l->gain == 0 || !l->len || l->state == PD_LOOP_RECORD))
        grab_start(l);
    if (l->gstate == 2) {
        grab_copy(l, PD_LOOPER_GRAB_RATE);
    }
    if (l->arm_req) {
        l->arm_req = 0;
        l->rec_target = l->arm_len;
        l->arm_left = l->arm_delay;
        l->armed = 1;
        l->target = 0;
    }
    /* the ring rolls while the front half is free; a long loop (into the back half) wipes it */
    int rolling = l->roll && !l->gstate && l->state != PD_LOOP_RECORD && l->len <= l->rbeg;
    if (l->len > l->rbeg || (l->state == PD_LOOP_RECORD && l->pos >= l->rbeg))
        l->rfill = 0;
    for (unsigned i = 0; i < frames; i++) {
        int32_t x = in[i];
        if (l->gstate)
            l->gel++;
        if (l->armed) {
            if (l->arm_left == 0) {
                l->armed = 0;
                l->len = l->pos = l->peak = 0;
                l->enc.pred = l->enc.idx = 0;
                l->state = PD_LOOP_RECORD;
                rolling = 0;
            } else {
                l->arm_left--;
            }
        }
        if (rolling)
            roll_write(l, x);
        if (l->state == PD_LOOP_RECORD) {
            uint32_t end = l->rec_target && l->rec_target < l->cap ? l->rec_target : l->cap;
            track_peak(l, encode(l, x), end);
            if (++l->pos >= end)              /* full or fixed-bar end: auto-close into PLAY */
                pd_looper_press(l);
            out[i] = x;
            continue;
        }
        int32_t tg = l->held ? 0 : l->target;
        if (l->gain < tg)
            l->gain = l->gain + step > tg ? tg : l->gain + step;
        else if (l->gain > tg)
            l->gain = l->gain - step < tg ? tg : l->gain - step;
        if (!l->len || (l->gain == 0 && l->state == PD_LOOP_STOP)) {
            out[i] = x;
            continue;
        }
        int32_t y = decode(l);
        if (l->rw) {
            if (l->pos == 0 || !l->slice)
                l->slice = l->slice_req >= PD_LOOPER_BLOCK && l->slice_req <= l->len / 4u ? l->slice_req : l->len / 16u;
            track_peak(l, encode(l, rewrite(l, y)), l->len);
        } else
            track_peak(l, l->state == PD_LOOP_OVERDUB ? encode(l, y + x) : y, l->len);
        out[i] = x + pd_mulq15(pd_mulq15(seam(l, y), l->gain >> 1) * 2, l->level);
        if (++l->pos >= l->len)
            l->pos = 0;
    }
}

const PendelDSP PD_LOOPER = {
    "Looper", sizeof(looper_t), loop_mem, PD_LOOP_PARAMS, LOOP_NAMES,
    loop_init, loop_process, loop_reset, loop_set,
};
