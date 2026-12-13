/* SPDX-License-Identifier: GPL-3.0-only */
#include "pd_wob.h"
#include "pd_osc.h"

#define D(x) ((int16_t)((x) * 32767.0 + 0.5))
#define COMB_BITS 8
#define COMB_N    (1u << COMB_BITS)   /* 256 samples @ 44.1 kHz = 5.8 ms (172 Hz .. 2.5 kHz metallic comb!) */
#define COMB_MASK (COMB_N - 1u)

const char *const PD_WUB_PARAM_NAME[PD_WUB_PARAMS] = {
    "CUTOFF", "RESO", "DEPTH", "RATE", "SHAPE", "GROWL", "VOWEL", "SUB", "DETUNE", "GLIDE", "ROOT", "SCALE",
    "WARP", "MOD",
};
const int16_t PD_WUB_DEF[PD_WUB_PARAMS] = {
    D(0.22), D(0.45), D(0.62), D(0.0), D(0.05), D(0.35), D(0.45), D(0.6), D(0.35), D(0.2), D(5.5 / 12), D(0.25),
    0, 0,
};
const char *const PD_WUB_RATE_NAME[PD_WUB_RATES] = { "1/1", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/32" };
const char *const PD_WUB_SHAPE_NAME[PD_WUB_SHAPES] = { "SINE", "SAW", "RAMP", "SQUARE", "STEP", "BOUNCE" };
const char *const PD_WUB_MOD_NAME[PD_WUB_MODS] = { "CLASSIC", "TALK", "SCREAM", "WARP", "CHAOS" };
const char *const PD_WUB_NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char *const SCALE_NAME[PD_WUB_SCALES] = { "MINOR", "PHRYGIAN" };
const char *const PD_WUB_VOICE_NAME[PD_WUB_VOICES] = { "WOBBLE", "RIDDIM", "GROWL" };
/* four vowels for TALK morphing: U, O, A, E (pd_svf cutoff units) */
static const int16_t VOW_F1[4] = { 12802, 15836, 17006, 15492 };
static const int16_t VOW_F2[4] = { 17835, 17670, 18901, 21376 };
static const uint8_t CHAOS_MR[8] = { 2, 3, 4, 6, 4, 3, 8, 2 };   /* half-multiples: 1.0, 1.5, 2.0, 3.0, 4.0 */
/* RIDDIM bounces in triplets: the riff's rates, as RIDDIM plays them */
static const uint8_t RIDDIM_RATE[PD_WUB_RATES] = { 3, 3, 5, 3, 5, 5, 6, 6 };
static const int16_t VOICE_GAIN[PD_WUB_VOICES] = { 27500, 20200, 22400 };   /* balanced loudness across all 3 voices */

static const uint8_t RATE_U[PD_WUB_RATES] = { 96, 48, 24, 16, 12, 8, 6, 3 };   /* a cycle, in 1/24 beats */
/* the riff's notes: semitones over the root, weighted (root most) */
static const uint8_t NOTES[PD_WUB_SCALES][10] = {
    { 0, 0, 0, 0, 3, 7, 10, 8, 12, 5 },
    { 0, 0, 0, 0, 1, 3, 7, 8, 12, 1 },
};
/* Call-bar (bar 1) heavy rates vs Response-bar (bar 2) agile rates */
static const uint8_t CALL_RATES[8] = { 2, 2, 4, 4, 5, 5, 3, 1 };
static const uint8_t RESP_RATES[8] = { 4, 5, 5, 6, 6, 6, 7, 3 };
static const uint8_t LEN_PICK[8] = { 2, 2, 3, 4, 4, 4, 6, 8 };

enum { K_REST, K_START, K_HOLD };

typedef struct {
    int16_t p[PD_WUB_PARAMS];
    volatile int32_t level;
    volatile int8_t hold;                    /* a held rate, -1: none */
    volatile uint8_t hold_note;              /* the note held on (the riff counts on underneath) */
    volatile uint8_t want_dive;              /* momentary -12 st sub-dive */
    volatile uint8_t voice;                  /* WOBBLE, RIDDIM, GROWL */
    int32_t hv;                              /* RIDDIM's crush: the sample held, how many more */
    uint8_t hc;
    volatile uint8_t want_run, want_new, want_mut;
    uint8_t new_seen, mut_seen;
    int8_t oct;
    uint32_t sr, bpm10, rng;
    uint8_t kind[PD_WUB_STEPS], note[PD_WUB_STEPS], rate[PD_WUB_STEPS];
    uint8_t running, step, now, gate, cur_rate;
    uint32_t left;                           /* samples to the next step */
    int32_t pitch, target, dive_amt, zap_amt;/* 1/256 semitone (zap_amt = laser attack pitch transient!) */
    uint32_t ph1, ph2, ph3, syph, cph, mph, sph, lph, wph;
    int32_t m_prev;                          /* damped PM modulator self-feedback state */
    int32_t lfo, env;                        /* Q15 */
    int16_t sh_val, ch_vow, ch_bend;         /* STEP S&H and CHAOS stepped targets */
    uint8_t ch_ratio;
    /* Wildest-Combo Sculptors: Metallic Comb + 4-stage Allpass Disperser + Mini-OTT + DC blocker */
    int16_t comb[COMB_N];
    uint8_t cw;
    int32_t comb_lp;
    int32_t ap[4];                           /* 4-stage allpass disperser ("laser zap" phase smear) */
    int32_t dc;                              /* 1-pole DC blocker after asymmetric tube/wavefold */
    int32_t ott_lp, ott_env;                 /* 2-band Mini-OTT upward/downward high-band exciter */
    /* cached filter & clock coeffs so steady parameters skip div_q30 / 32-bit div */
    int32_t c_cut, c_reso, c_f1, c_f2, c_fres, c_nc, c_nres;
    uint32_t c_beat, c_linc, c_winc;
    int8_t c_r;
    pd_ladder lp;
    pd_svf f1, f2, nf;                       /* dual vowel formants + sweeping Neuro notch SVF */
} wob_t;

static uint32_t rnd(wob_t *w) { return w->rng = w->rng * 1664525u + 1013904223u; }
static unsigned choice(int32_t v, unsigned n) { return (unsigned)(pd_clamp(v, 0, PD_PARAM_MAX) * (int32_t)n) >> 15; }
static uint32_t sixteenth(const wob_t *w)
{
    uint32_t bpm = w->bpm10 < 300u ? 300u : w->bpm10 > 3000u ? 3000u : w->bpm10;
    return w->sr * 150u / bpm;
}

/* ------------------------------------------------------------------------------------------- the riff --- */
static void roll_note(wob_t *w, unsigned s)
{
    unsigned sc = choice(w->p[PD_WUB_SCALE], PD_WUB_SCALES);
    unsigned bar2 = s >= 16u;
    if (bar2 && (rnd(w) >> 16) % 100u < 65u)
        w->note[s] = NOTES[sc][4u + ((rnd(w) >> 16) % 6u)];   /* bar 2 answers with tension intervals */
    else
        w->note[s] = NOTES[sc][(rnd(w) >> 16) % 10u];
    w->rate[s] = bar2 ? RESP_RATES[(rnd(w) >> 16) % 8u] : CALL_RATES[(rnd(w) >> 16) % 8u];
}

/* Call-and-Response 2-bar dubstep phrasing:
 * Bar 1 = grounded heavy Call + dramatic breath before bar 2;
 * Bar 2 = higher Response + fast turnaround fill (1/16 or 1/32) slamming back into Bar 1's drop! */
static void riff_new(wob_t *w)
{
    /* Bar 1: heavy Call (steps 0..15) */
    unsigned s = 0;
    while (s < 16u) {
        unsigned len = (s == 0u) ? (4u + (((rnd(w) >> 16) & 1u) << 1)) : LEN_PICK[(rnd(w) >> 16) % 8u];
        int rest = (s >= 12u) ? ((rnd(w) >> 16) % 100u < 60u) : (s > 0u && (rnd(w) >> 16) % 100u < 20u);
        if (rest)
            len = 1u + ((rnd(w) >> 16) & 1u);
        if (s + len > 16u)
            len = 16u - s;
        for (unsigned i = 0; i < len; i++)
            w->kind[s + i] = rest ? K_REST : i ? K_HOLD : K_START;
        if (!rest)
            roll_note(w, s);
        s += len;
    }
    w->note[0] = 0;                          /* the drop: locked on the root */

    /* Bar 2: agile Response + turnaround fill (steps 16..31) */
    s = 16u;
    while (s < 28u) {
        unsigned len = LEN_PICK[(rnd(w) >> 16) % 8u];
        int rest = s > 16u && (rnd(w) >> 16) % 100u < 22u;
        if (rest)
            len = 1u + ((rnd(w) >> 16) & 1u);
        if (s + len > 28u)
            len = 28u - s;
        for (unsigned i = 0; i < len; i++)
            w->kind[s + i] = rest ? K_REST : i ? K_HOLD : K_START;
        if (!rest)
            roll_note(w, s);
        s += len;
    }
    /* Steps 28..31: turnaround fill into the drop (1/16 or 1/32 burst + optional 1-step breath) */
    unsigned fill_len = ((rnd(w) >> 16) % 100u < 55u) ? 3u : 4u;
    for (unsigned i = 0; i < 4u; i++)
        w->kind[28u + i] = (i < fill_len) ? (i ? K_HOLD : K_START) : K_REST;
    roll_note(w, 28u);
    w->rate[28u] = ((rnd(w) >> 16) & 1u) ? 6u : 7u;           /* 1/16 or 1/32 hype turnaround */
}

static void riff_mutate(wob_t *w)
{
    for (unsigned k = 0; k < 2u; k++) {
        unsigned s = (rnd(w) >> 16) % PD_WUB_STEPS;
        while (s && w->kind[s] != K_START)
            s--;
        if (w->kind[s] == K_START) {
            if (s)
                roll_note(w, s);
            else
                w->rate[0] = CALL_RATES[(rnd(w) >> 16) % 8u];
        }
    }
}

static int root_note(const wob_t *w) { return 36 + (int)choice(w->p[PD_WUB_ROOT], 12) + 12 * w->oct; }

static int32_t shape_at(const wob_t *w, unsigned sh, uint32_t ph)
{
    switch (sh) {
    case 1: return (int32_t)(32767u - (ph >> 17));                          /* SAW: open, then down */
    case 2: return (int32_t)(ph >> 17);                                     /* RAMP: reverse suck-in swell */
    case 3: return ph < 0x80000000u ? 32767 : 0;                            /* SQUARE: hard chop */
    case 4: return w->sh_val;                                               /* STEP: S&H chatter */
    case 5: {                                                               /* BOUNCE: double-pulse accent */
        int32_t b = (32767 - pd_sine((ph << 1) + 0x40000000u)) >> 1;
        int32_t e = 32767 - (int32_t)(ph >> 18);
        return (b * e) >> 15;
    }
    default: return (32767 - pd_sine(ph + 0x40000000u)) >> 1;               /* SINE: closed, open, closed */
    }
}

/* the movement's value at a phase: RIDDIM defaults to its snappy 5/8 gate on SINE, obeys any other chosen shape */
static int32_t lfo_at(const wob_t *w, uint32_t ph)
{
    unsigned sh = choice(w->p[PD_WUB_SHAPE], PD_WUB_SHAPES);
    if (w->voice == 1 && sh == 0)
        return ph < 0xA0000000u ? 32767 : 0;
    return shape_at(w, sh, ph);
}

static void step_lfo_events(wob_t *w)
{
    uint32_t r = rnd(w);
    w->sh_val = (int16_t)((r >> 17) & 32767u);
    w->ch_ratio = (uint8_t)((r >> 14) & 7u);
    w->ch_vow = (int16_t)((rnd(w) >> 17) & 32767u);
    unsigned br = (rnd(w) >> 24) & 15u;
    w->ch_bend = (int16_t)(br == 0 ? 3072 : br == 1 ? 1792 : br == 2 ? -1280 : 0);
}

static void do_step(wob_t *w)
{
    unsigned s = w->step % PD_WUB_STEPS;
    w->now = (uint8_t)s;
    w->left = sixteenth(w);
    if (w->hold_note) {                      /* HOLD: the note stays, the wobble runs on (a rest gives the root) */
        if (!w->gate) {
            w->target = w->pitch = (root_note(w) + (w->kind[s] == K_REST ? 0 : w->note[s])) << 8;
            w->gate = 1;
        }
    } else if (w->kind[s] == K_START) {
        w->target = (root_note(w) + w->note[s]) << 8;
        if (!w->gate)
            w->pitch = w->target;
        w->gate = 1;
        w->cur_rate = w->rate[s];
        w->lph = 0;                                                         /* the wobble starts again */
        /* Laser attack pitch-zap: punchy +6..+11 st transient that decays in ~18 ms! */
        if (w->p[PD_WUB_GROWL] > 1500 || w->voice == 1)
            w->zap_amt = (w->voice == 1) ? 2816 : 1536;
        step_lfo_events(w);
        w->lfo = lfo_at(w, 0);
    } else if (w->kind[s] == K_REST)
        w->gate = 0;
    w->step = (uint8_t)((s + 1u) % PD_WUB_STEPS);
}

/* ---------------------------------------------------------------------------------------- the sound --- */
/* cubic soft clip (x - 4/27 x^3 up to +-1.5, +-1.0 beyond): warm, zero divisions */
static int32_t sclip(int32_t x)
{
    if (x >= 49152)
        return 32767;
    if (x <= -49152)
        return -32767;
    int32_t h = x >> 1, x2 = (h * h) >> 13, x3 = ((x2 >> 2) * h) >> 12;
    return x - ((x3 * 4855) >> 15);
}

/* Asymmetric tube bias + smooth double wavefolder -> cubic soft clip (zero divisions, 32-bit safe) */
static int32_t fold_drive(int32_t x, int32_t dg, int32_t fold, int32_t bias)
{
    int32_t d = pd_clamp((x * dg >> 8) + bias, -96000, 96000);
    if (fold > 0) {
        int32_t f = d;
        if (f > 32767) f = 65534 - f;
        else if (f < -32767) f = -65534 - f;
        if (f > 32767) f = 65534 - f;
        else if (f < -32767) f = -65534 - f;
        d += ((f - d) * fold) >> 15;
    }
    return sclip(d);
}

static void vowel_morph(int32_t pos, int32_t *f1c, int32_t *f2c)
{
    uint32_t p3 = (uint32_t)pd_clamp(pos, 0, 32767) * 3u;
    unsigned idx = p3 >> 15;
    int32_t fr = (int32_t)(p3 & 32767u);
    if (idx >= 3u) {
        idx = 2u;
        fr = 32767;
    }
    *f1c = VOW_F1[idx] + (((VOW_F1[idx + 1] - VOW_F1[idx]) * fr) >> 15);
    *f2c = VOW_F2[idx] + (((VOW_F2[idx + 1] - VOW_F2[idx]) * fr) >> 15);
}

#define CHUNK 16
static void wob_process(void *st, const pd_sample *in, pd_sample *out, unsigned frames)
{
    wob_t *w = st;
    if (w->want_new != w->new_seen) {
        w->new_seen = w->want_new;
        riff_new(w);
    }
    if (w->want_mut != w->mut_seen) {
        w->mut_seen = w->want_mut;
        riff_mutate(w);
    }
    if (w->want_run != w->running) {
        w->running = w->want_run;
        w->step = 0;
        w->left = 0;
        w->wph = 0;
        if (!w->running)
            w->gate = 0;
    }
    /* fast bypass when stopped and envelope has settled: saves ~350 us on hardware */
    if (!w->running && !w->env) {
        if (in != out) {
            if (in)
                for (unsigned i = 0; i < frames; i++)
                    out[i] = in[i];
            else
                for (unsigned i = 0; i < frames; i++)
                    out[i] = 0;
        }
        return;
    }
    const unsigned vc = w->voice < PD_WUB_VOICES ? w->voice : 0u;
    const unsigned mod = choice(w->p[PD_WUB_MOD], PD_WUB_MODS);
    const unsigned sh = choice(w->p[PD_WUB_SHAPE], PD_WUB_SHAPES);
    const int32_t warp = w->p[PD_WUB_WARP];
    const int32_t mod_amt = mod ? (14000 + ((warp * 18767) >> 15)) : warp;  /* non-CLASSIC mods wake at ~43% even at WARP=0 */
    int32_t growl = w->p[PD_WUB_GROWL], vowel = w->p[PD_WUB_VOWEL], sub = w->p[PD_WUB_SUB], depth = w->p[PD_WUB_DEPTH];
    int32_t reso = w->p[PD_WUB_RESO] * 27 >> 5;
    int32_t dg = 256 + (growl * 7 >> 7);                                    /* drive 1 .. 8x (Q8) */
    if (vc == 1) {
        reso = reso * 5 >> 3;
        dg = 256 + (growl * 10 >> 7);                                       /* RIDDIM: 1 .. 11x */
        vowel = 0;
    } else if (vc == 2) {
        reso >>= 1;
        vowel = vowel > 26000 ? vowel : 26000;                              /* GROWL: the vowel is the sound */
    }
    if (mod == 1)                                                           /* TALK: force rich dual-formant vowel morph */
        vowel = vowel > (18000 + (mod_amt >> 2)) ? vowel : (18000 + (mod_amt >> 2));
    else if (mod == 2)                                                      /* SCREAM: push filter resonance & drive */
        reso = pd_clamp(reso + (mod_amt >> 2), 0, 30000);
    else if (mod == 4 && vc != 1)                                           /* CHAOS: lift vowel presence */
        vowel = vowel > (12000 + (mod_amt >> 2)) ? vowel : (12000 + (mod_amt >> 2));
    if (w->want_dive)
        dg += 512;                                                          /* DIVE roar */
    int32_t hold = 1 + (growl * 4 >> 15);                                   /* RIDDIM's crush: 1..5 held, 0..8 bits off */
    unsigned qsh = (unsigned)(growl * 8 >> 15);
    /* Wavefold & asymmetric tube bias amounts (wake smoothly with GROWL & MOD) */
    int32_t fold_amt = (growl > 6000) ? (((growl - 6000) * 24000) >> 15) : 0;
    if (vc == 1) fold_amt += 6000;                                          /* RIDDIM always bites into the comb */
    else if (vc == 2) fold_amt += 4500;                                     /* GROWL folds its vocal formants */
    if (mod == 2 || mod == 4) fold_amt += mod_amt >> 2;
    if (fold_amt > 26000) fold_amt = 26000;
    int32_t asym_bias = (growl >> 4) + (vc == 2 ? 1800 : vc == 1 ? 1200 : 0);
    /* Mini-OTT upward high-band presence (0 when WOBBLE is totally clean, huge on RIDDIM/GROWL/dirty WOBBLE) */
    int32_t ott_mix = (vc == 1) ? (19000 + (growl >> 2)) :
                      (vc == 2) ? (17000 + (growl >> 2)) :
                                  ((growl * 24000) >> 15);
    if (mod >= 1) ott_mix += 4000;
    if (ott_mix > 29000) ott_mix = 29000;

    uint32_t beat = sixteenth(w) * 4u;
    if (beat != w->c_beat) {
        uint32_t bar = beat * 4u;
        w->c_beat = beat;
        w->c_winc = 0xFFFFFFFFu / (bar ? bar : 1u);
        w->c_r = -1;
    }
    const unsigned rate_c = choice(w->p[PD_WUB_RATE], PD_WUB_RATES + 1);
    for (unsigned base = 0; base < frames; base += CHUNK) {
        unsigned n = frames - base < CHUNK ? frames - base : CHUNK;
        pd_sample raw[CHUNK], lo[CHUNK], b1[CHUNK], b2[CHUNK], nb[CHUNK];
        int32_t sb[CHUNK], ev[CHUNK];
        /* the movement, this chunk */
        int r = w->hold >= 0 ? w->hold : rate_c ? (int)rate_c - 1 : w->cur_rate;
        if (vc == 1 && w->hold < 0 && !rate_c)
            r = RIDDIM_RATE[r];
        if (r != w->c_r) {
            uint32_t period = beat * RATE_U[r] / 24u;
            w->c_linc = 0xFFFFFFFFu / (period ? period : 1u);
            w->c_r = (int8_t)r;
        }
        int32_t wlfo = pd_sine(w->wph);                                     /* secondary bar-synced modulator (-32767..32767) */
        uint32_t linc = w->c_linc;
        if (mod == 3) {                                                     /* WARP: elastic LFO-on-LFO rate bend (0.37x..2.2x) */
            int32_t mult = 256 + (((wlfo * mod_amt) >> 15) * 200 >> 15);
            if (mult < 96)
                mult = 96;
            linc = (linc >> 8) * (uint32_t)mult;
        } else if (mod == 0 && warp > 0) {                                  /* CLASSIC + WARP: gentle rate swing (+-35%) */
            int32_t mult = 256 + (((wlfo * warp) >> 15) * 90 >> 15);
            linc = (linc >> 8) * (uint32_t)mult;
        }
        int32_t v = lfo_at(w, w->lph);
        w->lfo += (v - w->lfo) >> (sh == 3 || sh == 4 ? 2 : 1);
        int32_t lf = w->lfo, cut, f1c = 0, f2c = 0, fres = 27000;
        if (vc == 0) {
            cut = w->p[PD_WUB_CUTOFF] + ((depth * lf >> 15) * 3 >> 2);
            if (mod == 0 && warp > 0)
                cut += ((wlfo * warp) >> 15) >> 3;                          /* subtle bar swell */
            f1c = 12845 + ((17192 - 12845) * lf >> 15);                     /* U .. A */
            f2c = 17897 + ((19614 - 17897) * lf >> 15);
        } else if (vc == 1) {
            cut = 15000 + (w->p[PD_WUB_CUTOFF] * 5 >> 3);                   /* RIDDIM: bright into metallic comb + gate */
            if (mod != 0)
                cut += ((depth * lf >> 15) * mod_amt >> 15) >> 2;
        } else {
            int32_t pos = 16384 + (((lf - 16384) * depth) >> 15);           /* GROWL: the vowel, U .. E, DEPTH wide */
            cut = w->p[PD_WUB_CUTOFF] + 11000;
            f1c = 12845 + ((17499 - 12845) * pos >> 15);
            f2c = 17897 + ((21339 - 17897) * pos >> 15);
            fres = 28000;
        }
        /* mod-specific filter & formant character */
        if (mod == 1) {                                                     /* TALK: 4-vowel morph U->O->A->E + bar shift */
            int32_t pos = pd_clamp(lf + (((wlfo * mod_amt) >> 15) >> 1), 0, 32767);
            vowel_morph(pos, &f1c, &f2c);
            fres = 29200;
        } else if (mod == 3 && vowel > 0) {                                 /* WARP: formant shifts with secondary LFO */
            int32_t shift = ((wlfo * mod_amt) >> 15) >> 3;
            f1c = pd_clamp(f1c + shift, 11000, 22000);
            f2c = pd_clamp(f2c + shift, 15000, 25000);
        } else if (mod == 4 && vowel > 0) {                                 /* CHAOS: stepped random vowel targets */
            int32_t pos = lf + (((w->ch_vow - lf) * mod_amt) >> 15);
            vowel_morph(pos, &f1c, &f2c);
            fres = 28800;
        }
        cut = pd_clamp(cut, 0, PD_PARAM_MAX);
        if (cut != w->c_cut || reso != w->c_reso) {
            pd_ladder_set(&w->lp, cut, reso);
            w->c_cut = cut;
            w->c_reso = reso;
        }
        const int use_vow = vowel > 0 && (vc != 1 || mod == 1);
        if (use_vow && (f1c != w->c_f1 || f2c != w->c_f2 || fres != w->c_fres)) {
            pd_svf_set(&w->f1, f1c, fres);
            pd_svf_set(&w->f2, f2c, fres);
            w->c_f1 = f1c;
            w->c_f2 = f2c;
            w->c_fres = fres;
        }
        /* Sweeping Neuro Notch SVF: counter-sweeps opposite LFO for ripping Noisia/Serum hollowness! */
        const int use_notch = (vc == 2) || (vc == 0 && (growl > 5000 || mod == 2 || mod == 3));
        if (use_notch) {
            int32_t nc = 22800 - ((lf * 9200) >> 15) + (((wlfo * (8000 + (warp >> 1))) >> 15) >> 2);
            nc = pd_clamp(nc, 11500, 25500);
            int32_t nres = (vc == 2) ? 27800 : 25500;
            if (nc != w->c_nc || nres != w->c_nres) {
                pd_svf_set(&w->nf, nc, nres);
                w->c_nc = nc;
                w->c_nres = nres;
            }
        }

        /* Glide, Dive, Laser Pitch-Zap, and Pitch Mod */
        int32_t gl = w->p[PD_WUB_GLIDE];
        if (w->pitch != w->target) {
            int32_t d = w->target - w->pitch, stp = 64 + ((32767 - gl) >> 4);
            w->pitch += d > stp ? stp : d < -stp ? -stp : d;
        }
        int32_t dtgt = w->want_dive ? 3072 : 0;                             /* -12 semitones while diving */
        w->dive_amt += (dtgt - w->dive_amt) >> 3;
        if (!dtgt && w->dive_amt < 8)
            w->dive_amt = 0;
        /* Laser pitch-zap transient decays exponentially (~18 ms punch) */
        w->zap_amt -= w->zap_amt >> 2;
        if (w->zap_amt < 12)
            w->zap_amt = 0;

        int32_t peff = w->pitch - w->dive_amt + w->zap_amt;
        if (mod == 2)                                                       /* SCREAM: wobble-synced pitch rise up to +3 st */
            peff += ((lf * mod_amt) >> 15) * 768 >> 15;
        else if (mod == 4)                                                  /* CHAOS: stepped pitch flicks */
            peff += (w->ch_bend * mod_amt) >> 15;
        uint32_t inc = pd_pitch_inc(peff), det = (inc >> 12) * (uint32_t)(w->p[PD_WUB_DETUNE] >> 9);
        /* Clean sub stays anchored to true pitch (with dive + subtle 1/4 zap punch, never detuned!) */
        uint32_t sub_inc = pd_pitch_inc(w->pitch - w->dive_amt + (w->zap_amt >> 2)) >> 1;

        /* True Phase-Modulation index + LFO-driven modulator self-feedback! */
        int32_t pm_idx, pm_fb;
        uint32_t mr = inc * 2u;                                             /* WOBBLE PM ratio 2:1 */
        if (vc == 2) {
            det *= 3u;                                                      /* GROWL: massive Reese underneath */
            mr = inc + (inc >> 1);                                          /* 1.5:1 / sub-harmonic monster throat */
            if (mod == 2) mr = inc * 2u;                                    /* SCREAM: 2:1 shriek */
            pm_idx = ((growl + 8000) * (14000 + (lf >> 1))) >> 14;
            pm_fb  = 4500 + ((growl * (11000 + (lf >> 1))) >> 15);          /* tearing vocal feedback! */
        } else if (vc == 1) {
            mr = inc * 3u;                                                  /* RIDDIM: metallic 3:1 clang */
            pm_idx = 6000 + ((growl * (12000 + (lf >> 1))) >> 15);
            pm_fb  = 5000 + ((growl * 9000) >> 15);
        } else {
            pm_idx = (growl * (18000 + (lf >> 1))) >> 14;
            pm_fb  = (growl * (9500 + (lf >> 2))) >> 15;
        }
        if (mod == 2) {                                                     /* SCREAM: crank PM index & feedback */
            pm_idx += (mod_amt * (14000 + (lf >> 1))) >> 14;
            pm_fb  += mod_amt >> 2;
        } else if (mod == 4) {                                              /* CHAOS: stepped PM harmonic ratios */
            mr = (inc >> 1) * CHAOS_MR[w->ch_ratio];
            pm_idx += (mod_amt * 20000) >> 15;
            pm_fb  += mod_amt >> 2;
        }
        if (pm_idx > 58000) pm_idx = 58000;
        if (pm_fb  > 24000) pm_fb  = 24000;

        /* Hard-Sync laser slave multiplier (1.0x .. 7.0x swept by LFO + GROWL on WOBBLE & SCREAM!) */
        uint32_t sync_q3 = 8u + (uint32_t)(((lf >> 10) * (8 + (growl >> 11))) >> 5);
        if (mod == 2) sync_q3 += 12u;
        uint32_t sy_inc = (inc >> 3) * sync_q3;
        int32_t sync_mix = (vc == 0) ? ((growl * 16000) >> 15) : (mod == 2 ? (mod_amt >> 2) : 0);

        for (unsigned i = 0; i < n; i++) {
            if (w->running) {
                if (!w->left)
                    do_step(w);
                w->left--;
            }
            int32_t s1 = (int32_t)(w->ph1 >> 16) - 32768, s2 = (int32_t)(w->ph2 >> 16) - 32768;
            /* True Phase Modulation with 1-pole damped self-feedback (UB-safe unsigned shifts) */
            uint32_t fb_off = (uint32_t)(w->m_prev * pm_fb) << 1;
            int32_t m = pd_sine(w->mph + fb_off);
            w->m_prev = (w->m_prev + m) >> 1;
            uint32_t pm_off = (uint32_t)(m * pm_idx) << 1;
            int32_t g = pd_sine(w->cph + pm_off);

            /* Hard-sync slave oscillator (windowed by master phase for liquid, alias-clean laser rip) */
            int32_t sy = 0;
            if (sync_mix > 0) {
                int32_t win = 32767 - (int32_t)(w->ph3 >> 17);              /* ramps 1->0 across master cycle */
                sy = (pd_sine(w->syph) * win) >> 15;
            }

            if (vc == 1) {
                int32_t sq = w->ph3 < 0x60000000u ? 22000 : -22000;         /* razor narrow pulse for metallic comb */
                raw[i] = (sq * 7 >> 4) + (s1 * 5 >> 5) + ((g * 7) >> 4);
            } else if (vc == 2) {
                raw[i] = (g * 10 >> 4) + ((s1 + s2) * 3 >> 5);              /* monster PM throat + fat Reese */
            } else {
                int32_t sq = w->ph3 < 0x80000000u ? 22000 : -22000;
                raw[i] = ((s1 + s2) * 5 >> 5) + (sq >> 3) + ((g * growl >> 15) * 3 >> 4)
                       + ((sy * sync_mix) >> 16);
            }
            uint32_t prev_ph3 = w->ph3;
            w->ph1 += inc + det;
            w->ph2 += inc - det;
            w->ph3 += inc;
            if (w->ph3 < prev_ph3)                                          /* hard-sync reset on master wrap */
                w->syph = 0;
            else
                w->syph += sy_inc;
            w->mph += mr;
            w->cph += inc;
            w->sph += sub_inc;
            /* Clean phase-locked sub + subtle 2nd-harmonic warmth so it hits on big subs AND small speakers */
            sb[i] = pd_sine(w->sph) + (pd_sine(w->sph << 1) >> 4);
            if (w->gate)
                w->env += (32767 - w->env) >> 5;
            else {
                w->env -= w->env >> 9;
                if (w->env < 4)
                    w->env = 0;
            }
            ev[i] = w->env;
        }
        {
            uint32_t old_lph = w->lph;
            w->lph += linc * n;
            if ((old_lph ^ w->lph) & 0x80000000u)                           /* every half-cycle: STEP / CHAOS tick */
                step_lfo_events(w);
            /* RIDDIM laser micro-zap on each fresh LFO cycle wrap! */
            if (vc == 1 && w->lph < old_lph && depth > 8000 && !w->hold_note)
                w->zap_amt = 1280;
            w->wph += w->c_winc * n;
        }

        pd_ladder_process(&w->lp, raw, lo, n);
        if (use_vow) {
            pd_svf_process(&w->f1, raw, b1, n);
            pd_svf_process(&w->f2, raw, b2, n);
        }
        if (use_notch)
            pd_svf_process(&w->nf, raw, nb, n);

        /* Tuned Metallic Comb parameters (Star of RIDDIM + metallic sheen on SCREAM/CHAOS!) */
        const int use_comb = (vc == 1) || (mod == 2 && growl > 5000) || (mod == 4 && growl > 5000);
        int32_t cdel_q8 = 0, cfb = 0, cmix = 0, cneg = 0;
        if (use_comb) {
            /* Delay sweeps smoothly 24..224 samples (196 Hz .. 1.84 kHz) with CUTOFF, LFO, and WARP! */
            int32_t base_d = 176 - ((w->p[PD_WUB_CUTOFF] * 116) >> 15);     /* 60..176 samples */
            int32_t lfo_d  = -(((lf * (24 + (depth >> 9))) >> 15));         /* LFO pulls comb pitch UP on crest! */
            int32_t wrp_d  = ((wlfo * (warp >> 1)) >> 15) >> 9;
            int32_t d_s    = pd_clamp(base_d + lfo_d + wrp_d, 22, 236);
            int32_t d_fr   = (lf >> 7) & 255;                               /* smooth sub-sample glide */
            cdel_q8 = (d_s << 8) + d_fr;
            if (vc == 1) {
                cfb  = 23500 + ((w->p[PD_WUB_RESO] * 4800) >> 15);          /* high metallic ring 0.72..0.86 */
                cmix = 23000 + (growl >> 2);                                /* strong liquid-metal riddim voice */
                cneg = 1;                                                   /* hollow odd-harmonic YOY tube! */
            } else {
                cfb  = 20000 + ((mod_amt * 5500) >> 15);
                cmix = 12000 + (mod_amt >> 2);
                cneg = 0;
            }
            if (cmix > 31000) cmix = 31000;
        }

        /* 4-stage Allpass Disperser ("laser zap" phase smear) coefficient tracks LFO! */
        const int use_ap = (vc == 1) || (growl > 4000) || (mod >= 2);
        int32_t ap_a = 12000 + ((lf * 13500) >> 15);                        /* 0.37 .. 0.78 Q15 */
        int32_t ap_mix = (vc == 1) ? 24000 : ((growl * 18000) >> 15);
        if (ap_mix > 26000) ap_mix = 26000;

        int32_t ga = 32767 - ((depth * (32767 - lf)) >> 15);                /* RIDDIM's gate, DEPTH deep */
        int32_t notch_amt = (vc == 2) ? 24000 : ((growl * 20000) >> 15);

        for (unsigned i = 0; i < n; i++) {
            int32_t l = pd_clamp(lo[i], -32767, 32767), y;

            /* 1) Blend Formants + Carve Moving Neuro Notch BEFORE Distortion */
            if (vc == 1) {
                if (use_vow) {
                    int32_t f = pd_clamp((b1[i] + (b2[i] * 3 >> 2)) * 5 >> 3, -32767, 32767);
                    l += ((f - l) * vowel) >> 15;
                }
                y = l;
            } else {
                if (use_vow) {
                    int32_t f = pd_clamp((b1[i] + (b2[i] * 3 >> 2)) * 5 >> 3, -32767, 32767);
                    y = l + (((f - l) * vowel) >> 15);
                } else
                    y = l;
                if (use_notch)
                    y = pd_clamp(y - ((pd_clamp(nb[i], -32767, 32767) * notch_amt) >> 15), -32767, 32767);
            }

            /* 2) Tuned Metallic Comb Filter (PRE-distortion so wavefold + drive explode the harmonics!) */
            if (use_comb) {
                uint32_t ci = (uint32_t)(cdel_q8 >> 8);
                int32_t cf = cdel_q8 & 255;
                int32_t c0 = w->comb[(w->cw - ci) & COMB_MASK];
                int32_t c1 = w->comb[(w->cw - ci - 1u) & COMB_MASK];
                int32_t ct = c0 + (((c1 - c0) * cf) >> 8);
                w->comb_lp += (ct - w->comb_lp) >> 1;                       /* warm metallic damping */
                int32_t fb = (w->comb_lp * cfb) >> 15;
                int32_t cwr = sclip(y + (cneg ? -fb : fb));
                w->comb[w->cw] = (int16_t)cwr;
                w->cw = (w->cw + 1u) & COMB_MASK;
                y = pd_clamp(y + (((cwr - y) * cmix) >> 15), -32767, 32767);
            }

            /* 3) 4-Stage Allpass Disperser ("Kilohearts Disperser" liquid laser phase smear!) */
            if (use_ap) {
                int32_t ax = y;
                for (int s = 0; s < 4; s++) {
                    int32_t ay = ((ap_a * ax) >> 15) + w->ap[s];
                    ay = pd_clamp(ay, -32767, 32767);
                    w->ap[s] = pd_clamp(ax - ((ap_a * ay) >> 15), -32767, 32767);
                    ax = ay;
                }
                y += ((ax - y) * ap_mix) >> 15;
            }

            /* 4) Asymmetric Tube Bias + Double Wavefolder + Cubic Soft Clip + DC Blocker */
            y = fold_drive(y, dg, fold_amt, asym_bias);
            w->dc += (y - w->dc) >> 8;
            y = pd_clamp(y - w->dc, -32767, 32767);

            /* 5) RIDDIM Sample-Hold Bitcrush + Rhythmic Gate */
            if (vc == 1) {
                if (!w->hc) {
                    uint32_t qm = ~((1u << qsh) - 1u);
                    w->hv = qsh ? (y < 0 ? -(int32_t)((uint32_t)(-y) & qm) : (int32_t)((uint32_t)y & qm)) : y;
                    w->hc = (uint8_t)hold;
                }
                w->hc--;
                y = (w->hv * ga) >> 15;
            }

            /* 6) Mini-OTT 2-Band Upward Presence Exciter (pulls metallic/vocal textures forward!) */
            if (ott_mix > 0) {
                w->ott_lp += (y - w->ott_lp) >> 3;                          /* ~1.1 kHz split */
                int32_t hi = y - w->ott_lp;
                int32_t ah = hi < 0 ? -hi : hi;
                w->ott_env += (ah - w->ott_env) >> (ah > w->ott_env ? 4 : 8);
                int32_t og = 580 - (w->ott_env >> 5);                       /* Q8: 2.26x quiet -> 0.75x loud */
                if (og < 192) og = 192;
                if (og > 580) og = 580;
                int32_t hi_ott = pd_clamp((hi * og) >> 8, -32767, 32767);
                y = sclip(w->ott_lp + hi + (((hi_ott - hi) * ott_mix) >> 15));
            }

            /* 7) Voice leveling + Clean Phase-Locked Sub + Envelope */
            y = (y * VOICE_GAIN[vc]) >> 15;
            y = (y * 20316 >> 15) + ((sb[i] * sub >> 15) * 15 >> 5);       /* 0.62 mid/growl + clean sub */
            y = (y * ev[i]) >> 15;
            y = (y * w->level) >> 15;
            if (in)
                y += in[base + i];
            out[base + i] = pd_clamp(y, -32767, 32767);
        }
    }
}

/* ------------------------------------------------------------------------------------ the interface --- */
static void wob_set(void *st, unsigned id, int32_t v)
{
    wob_t *w = st;
    if (id < PD_WUB_PARAMS)
        w->p[id] = (int16_t)pd_clamp(v, 0, PD_PARAM_MAX);
}

static void wob_reset(void *st)
{
    wob_t *w = st;
    w->running = w->want_run = 0;
    w->gate = 0;
    w->env = 0;
    w->dive_amt = 0;
    w->zap_amt = 0;
    w->m_prev = 0;
    w->comb_lp = 0;
    w->cw = 0;
    for (unsigned i = 0; i < COMB_N; i++)
        w->comb[i] = 0;
    for (int i = 0; i < 4; i++)
        w->ap[i] = 0;
    w->dc = 0;
    w->ott_lp = 0;
    w->ott_env = 0;
    w->step = 0;
    w->left = 0;
    w->c_cut = w->c_reso = w->c_f1 = w->c_f2 = w->c_fres = w->c_nc = w->c_nres = -1;
    w->c_beat = 0;
    w->c_r = -1;
}

static void wob_init(void *st, void *mem, uint32_t sr)
{
    wob_t *w = st;
    (void)mem;
    for (unsigned i = 0; i < PD_WUB_PARAMS; i++)
        w->p[i] = PD_WUB_DEF[i];
    w->sr = sr;
    w->bpm10 = 1200;
    w->level = 32767;
    w->hold = -1;
    w->rng = 0xD0B5u;
    w->f1.mode = w->f2.mode = w->nf.mode = PD_SVF_BP;
    step_lfo_events(w);
    riff_new(w);
    wob_reset(w);
}

const PendelDSP PD_WUB = {
    "Wob", sizeof(wob_t), NULL, PD_WUB_PARAMS, PD_WUB_PARAM_NAME, wob_init, wob_process, wob_reset, wob_set,
};

void pd_wob_tempo(void *w, uint32_t bpm10) { ((wob_t *)w)->bpm10 = bpm10; }
void pd_wob_run(void *w, int on) { ((wob_t *)w)->want_run = (uint8_t)(on != 0); }
int pd_wob_running(const void *w) { return ((const wob_t *)w)->want_run; }
void pd_wob_new(void *w) { ((wob_t *)w)->want_new++; }
void pd_wob_mutate(void *w) { ((wob_t *)w)->want_mut++; }
void pd_wob_octave(void *wp, int dir)
{
    wob_t *w = wp;
    w->oct = (int8_t)pd_clamp(w->oct + dir, -2, 1);
}
int pd_wob_get_octave(const void *w) { return ((const wob_t *)w)->oct; }
void pd_wob_level(void *w, int32_t v) { ((wob_t *)w)->level = pd_clamp(v, 0, PD_PARAM_MAX); }
int32_t pd_wob_get_level(const void *w) { return ((const wob_t *)w)->level; }
void pd_wob_hold_rate(void *w, int rate) { ((wob_t *)w)->hold = (int8_t)(rate >= 0 && rate < PD_WUB_RATES ? rate : -1); }
int32_t pd_wob_get(const void *w, unsigned id) { return id < PD_WUB_PARAMS ? ((const wob_t *)w)->p[id] : 0; }
int pd_wob_rate_now(const void *wp)
{
    const wob_t *w = wp;
    unsigned c = choice(w->p[PD_WUB_RATE], PD_WUB_RATES + 1);
    return w->hold >= 0 ? w->hold : c ? (int)c - 1 : w->cur_rate;
}

uint32_t pd_wob_bar(const void *wp, uint32_t *since)
{
    const wob_t *w = wp;
    uint32_t s = sixteenth(w);
    if (since)
        *since = w->running ? (w->now % 16u) * s + (s > w->left ? s - w->left : 0u) : 0u;
    return s * 16u;
}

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

void pd_wob_value_text(unsigned id, int32_t v, char *o)
{
    v = pd_clamp(v, 0, PD_PARAM_MAX);
    switch (id) {
    case PD_WUB_RATE: {
        unsigned c = choice(v, PD_WUB_RATES + 1);
        put_s(o, c ? PD_WUB_RATE_NAME[c - 1] : "AUTO");
        break;
    }
    case PD_WUB_SHAPE: put_s(o, PD_WUB_SHAPE_NAME[choice(v, PD_WUB_SHAPES)]); break;
    case PD_WUB_MOD: put_s(o, PD_WUB_MOD_NAME[choice(v, PD_WUB_MODS)]); break;
    case PD_WUB_ROOT: put_s(o, PD_WUB_NOTE_NAME[choice(v, 12)]); break;
    case PD_WUB_SCALE: put_s(o, SCALE_NAME[choice(v, PD_WUB_SCALES)]); break;
    default: put_s(put_u(o, ((uint32_t)v * 100u + 16383u) / 32767u), "%"); break;
    }
}

void pd_wob_hold_note(void *w, int on) { ((wob_t *)w)->hold_note = (uint8_t)(on != 0); }
int pd_wob_holding(const void *w) { return ((const wob_t *)w)->hold_note; }
void pd_wob_dive(void *w, int on) { ((wob_t *)w)->want_dive = (uint8_t)(on != 0); }
int pd_wob_diving(const void *w) { return ((const wob_t *)w)->want_dive; }
void pd_wob_voice(void *w, unsigned v) { ((wob_t *)w)->voice = (uint8_t)(v < PD_WUB_VOICES ? v : 0u); }
unsigned pd_wob_get_voice(const void *w) { return ((const wob_t *)w)->voice; }
