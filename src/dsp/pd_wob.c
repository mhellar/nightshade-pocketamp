/* SPDX-License-Identifier: GPL-3.0-only */
#include "pd_wob.h"
#include "pd_osc.h"

#define D(x) ((int16_t)((x) * 32767.0 + 0.5))

const char *const PD_WUB_PARAM_NAME[PD_WUB_PARAMS] = {
    "CUTOFF", "RESO", "DEPTH", "RATE", "SHAPE", "GROWL", "VOWEL", "SUB", "DETUNE", "GLIDE", "ROOT", "SCALE",
    "WARP", "MOD",
};
const int16_t PD_WUB_DEF[PD_WUB_PARAMS] = {
    D(0.22), D(0.45), D(0.62), D(0.0), D(0.05), D(0.3), D(0.45), D(0.6), D(0.35), D(0.2), D(5.5 / 12), D(0.25),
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
static const int16_t VOICE_GAIN[PD_WUB_VOICES] = { 32767, 22100, 14600 };   /* level on a small speaker, over six settings */

static const uint8_t RATE_U[PD_WUB_RATES] = { 96, 48, 24, 16, 12, 8, 6, 3 };   /* a cycle, in 1/24 beats */
/* the riff's notes: semitones over the root, weighted (root most) */
static const uint8_t NOTES[PD_WUB_SCALES][10] = {
    { 0, 0, 0, 0, 3, 7, 10, 8, 12, 5 },
    { 0, 0, 0, 0, 1, 3, 7, 8, 12, 1 },
};
static const uint8_t RATE_PICK[16] = { 4, 4, 4, 4, 6, 6, 6, 5, 5, 2, 2, 3, 3, 7, 1, 1 };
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
    int32_t pitch, target, dive_amt;         /* 1/256 semitone */
    uint32_t ph1, ph2, ph3, cph, mph, sph, lph, wph;
    int32_t lfo, env;                        /* Q15 */
    int16_t sh_val, ch_vow, ch_bend;         /* STEP S&H and CHAOS stepped targets */
    uint8_t ch_ratio;
    /* cached filter & clock coeffs so steady parameters skip div_q30 / 32-bit div */
    int32_t c_cut, c_reso, c_f1, c_f2, c_fres;
    uint32_t c_beat, c_linc, c_winc;
    int8_t c_r;
    pd_ladder lp;
    pd_svf f1, f2;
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
    w->note[s] = NOTES[sc][(rnd(w) >> 16) % 10u];
    w->rate[s] = RATE_PICK[(rnd(w) >> 16) % 16u];
}

static void riff_new(wob_t *w)
{
    unsigned s = 0;
    while (s < PD_WUB_STEPS) {
        unsigned len = LEN_PICK[(rnd(w) >> 16) % 8u];
        int rest = s > 0 && (rnd(w) >> 16) % 100u < 22u;
        if (rest)
            len = 1u + (rnd(w) >> 16) % 2u;
        if (s + len > PD_WUB_STEPS)
            len = PD_WUB_STEPS - s;
        for (unsigned i = 0; i < len; i++)
            w->kind[s + i] = rest ? K_REST : i ? K_HOLD : K_START;
        if (!rest)
            roll_note(w, s);
        s += len;
    }
    w->note[0] = 0;                          /* the drop: the root */
    if (w->kind[16] == K_HOLD) {                 /* the second bar starts on a note or a rest */
        w->kind[16] = K_START;
        roll_note(w, 16);
    }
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
                w->rate[0] = RATE_PICK[(rnd(w) >> 16) % 16u];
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

/* the movement's value at a phase: RIDDIM defaults to its 5/8 gate on SINE, but obeys any other chosen shape */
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
    int32_t reso = w->p[PD_WUB_RESO] * 27 >> 5;                             /* (short of a scream) */
    int32_t dg = 256 + (growl * 7 >> 7);                                    /* drive 1 .. 8x (Q8) */
    if (vc == 1) {
        reso = reso * 5 >> 3;
        dg = 256 + (growl * 11 >> 7);                                       /* RIDDIM: 1 .. 12x */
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
    int32_t hold = 1 + (growl * 5 >> 15);                                   /* RIDDIM's crush: 1..6 held, 0..9 bits off */
    unsigned qsh = (unsigned)(growl * 9 >> 15);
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
        pd_sample raw[CHUNK], lo[CHUNK], b1[CHUNK], b2[CHUNK];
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
            cut = 14000 + (w->p[PD_WUB_CUTOFF] * 5 >> 3);                   /* RIDDIM: open (300 Hz .. 7 kHz); the gate moves */
            if (mod != 0)
                cut += ((depth * lf >> 15) * mod_amt >> 15) >> 2;
        } else {
            int32_t pos = 16384 + (((lf - 16384) * depth) >> 15);           /* GROWL: the vowel, U .. E, DEPTH wide */
            cut = w->p[PD_WUB_CUTOFF] + 10000;
            f1c = 12845 + ((17499 - 12845) * pos >> 15);
            f2c = 17897 + ((21339 - 17897) * pos >> 15);
            fres = 27500;
        }
        /* mod-specific filter & formant character */
        if (mod == 1) {                                                     /* TALK: 4-vowel morph U->O->A->E + bar shift */
            int32_t pos = pd_clamp(lf + (((wlfo * mod_amt) >> 15) >> 1), 0, 32767);
            vowel_morph(pos, &f1c, &f2c);
            fres = 29000;
        } else if (mod == 3 && vowel > 0) {                                 /* WARP: formant shifts with secondary LFO */
            int32_t shift = ((wlfo * mod_amt) >> 15) >> 3;
            f1c = pd_clamp(f1c + shift, 11000, 22000);
            f2c = pd_clamp(f2c + shift, 15000, 25000);
        } else if (mod == 4 && vowel > 0) {                                 /* CHAOS: stepped random vowel targets */
            int32_t pos = lf + (((w->ch_vow - lf) * mod_amt) >> 15);
            vowel_morph(pos, &f1c, &f2c);
            fres = 28500;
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
        /* the glide, dive and pitch mod, this chunk */
        int32_t gl = w->p[PD_WUB_GLIDE];
        if (w->pitch != w->target) {
            int32_t d = w->target - w->pitch, stp = 64 + ((32767 - gl) >> 4);  /* 1/256 st a chunk */
            w->pitch += d > stp ? stp : d < -stp ? -stp : d;
        }
        int32_t dtgt = w->want_dive ? 3072 : 0;                             /* -12 semitones while diving */
        w->dive_amt += (dtgt - w->dive_amt) >> 3;
        if (!dtgt && w->dive_amt < 8)
            w->dive_amt = 0;
        int32_t peff = w->pitch - w->dive_amt;
        if (mod == 2)                                                       /* SCREAM: wobble-synced pitch rise up to +3 st */
            peff += ((lf * mod_amt) >> 15) * 768 >> 15;
        else if (mod == 4)                                                  /* CHAOS: stepped pitch flicks */
            peff += (w->ch_bend * mod_amt) >> 15;
        uint32_t inc = pd_pitch_inc(peff), det = (inc >> 12) * (uint32_t)(w->p[PD_WUB_DETUNE] >> 9);
        int32_t gidx;
        uint32_t mr = inc * 2u;                                             /* the growl's modulator: 2:1 */
        if (vc == 2) {
            det *= 3u;                                                      /* GROWL: a Reese under it */
            mr = inc;                                                       /* 1:1, a harder growl */
            gidx = ((growl + 6000) * (12288 + (lf >> 1))) >> 14;
            gidx = gidx > 60000 ? 60000 : gidx;
        } else
            gidx = vc == 1 ? growl >> 2 : (growl * (16384 + (lf >> 1))) >> 14;
        if (mod == 2) {                                                     /* SCREAM: crank FM index */
            gidx += (mod_amt * (12288 + (lf >> 1))) >> 14;
            if (gidx > 62000)
                gidx = 62000;
        } else if (mod == 4) {                                              /* CHAOS: stepped FM harmonic ratios */
            mr = (inc >> 1) * CHAOS_MR[w->ch_ratio];
            gidx += (mod_amt * 20000) >> 15;
            if (gidx > 62000)
                gidx = 62000;
        }
        for (unsigned i = 0; i < n; i++) {
            if (w->running) {
                if (!w->left)
                    do_step(w);
                w->left--;
            }
            int32_t s1 = (int32_t)(w->ph1 >> 16) - 32768, s2 = (int32_t)(w->ph2 >> 16) - 32768;
            int32_t m = pd_sine(w->mph);
            int32_t g = pd_sine(w->cph);
            if (vc == 1) {
                int32_t sq = w->ph3 < 0x70000000u ? 22000 : -22000;        /* a narrow pulse */
                raw[i] = (sq * 9 >> 4) + (s1 * 5 >> 5) + ((g * growl >> 15) >> 3);
            } else if (vc == 2)
                raw[i] = (g * 9 >> 4) + ((s1 + s2) * 3 >> 5);
            else {
                int32_t sq = w->ph3 < 0x80000000u ? 22000 : -22000;
                raw[i] = ((s1 + s2) * 5 >> 5) + (sq >> 3) + ((g * growl >> 15) * 3 >> 4);   /* about half scale */
            }
            w->ph1 += inc + det;
            w->ph2 += inc - det;
            w->ph3 += inc;
            w->mph += mr;
            w->cph += inc + (uint32_t)(m * gidx);
            w->sph += inc >> 1;
            sb[i] = pd_sine(w->sph);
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
            w->wph += w->c_winc * n;
        }
        pd_ladder_process(&w->lp, raw, lo, n);
        if (use_vow) {
            pd_svf_process(&w->f1, raw, b1, n);
            pd_svf_process(&w->f2, raw, b2, n);
        }
        int32_t ga = 32767 - ((depth * (32767 - lf)) >> 15);                /* RIDDIM's gate, DEPTH deep */
        for (unsigned i = 0; i < n; i++) {
            int32_t l = pd_clamp(lo[i], -32767, 32767), y;
            if (vc == 1) {
                if (use_vow) {
                    int32_t f = pd_clamp((b1[i] + (b2[i] * 3 >> 2)) * 5 >> 3, -32767, 32767);
                    l += ((f - l) * vowel) >> 15;
                }
                y = sclip(l * dg >> 8);
                if (!w->hc) {                                               /* the crush (power-of-2 mask, no divide) */
                    uint32_t qm = ~((1u << qsh) - 1u);
                    w->hv = qsh ? (y < 0 ? -(int32_t)((uint32_t)(-y) & qm) : (int32_t)((uint32_t)y & qm)) : y;
                    w->hc = (uint8_t)hold;
                }
                w->hc--;
                y = (w->hv * ga) >> 15;
            } else {
                if (use_vow) {
                    int32_t f = pd_clamp((b1[i] + (b2[i] * 3 >> 2)) * 5 >> 3, -32767, 32767);
                    y = l + (((f - l) * vowel) >> 15);
                } else
                    y = l;
                y = sclip(y * dg >> 8);
            }
            y = (y * VOICE_GAIN[vc]) >> 15;
            y = (y * 20316 >> 15) + ((sb[i] * sub >> 15) * 15 >> 5);       /* 0.62 the bass, up to 0.47 the sub */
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
    w->step = 0;
    w->left = 0;
    w->c_cut = w->c_reso = w->c_f1 = w->c_f2 = w->c_fres = -1;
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
    w->f1.mode = w->f2.mode = PD_SVF_BP;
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
