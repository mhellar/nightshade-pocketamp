/* SPDX-License-Identifier: GPL-3.0-only */
#include "pd_wob.h"
#include "pd_osc.h"

#define D(x) ((int16_t)((x) * 32767.0 + 0.5))

const char *const PD_WUB_PARAM_NAME[PD_WUB_PARAMS] = {
    "CUTOFF", "RESO", "DEPTH", "RATE", "SHAPE", "GROWL", "VOWEL", "SUB", "DETUNE", "GLIDE", "ROOT", "SCALE",
};
const int16_t PD_WUB_DEF[PD_WUB_PARAMS] = {
    D(0.22), D(0.45), D(0.62), D(0.0), D(0.1), D(0.3), D(0.45), D(0.6), D(0.35), D(0.2), D(5.5 / 12), D(0.25),
};
const char *const PD_WUB_RATE_NAME[PD_WUB_RATES] = { "1/1", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/32" };
const char *const PD_WUB_SHAPE_NAME[PD_WUB_SHAPES] = { "SINE", "SAW", "SQUARE" };
const char *const PD_WUB_NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char *const SCALE_NAME[PD_WUB_SCALES] = { "MINOR", "PHRYGIAN" };
const char *const PD_WUB_VOICE_NAME[PD_WUB_VOICES] = { "WOBBLE", "RIDDIM", "GROWL" };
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
    int32_t pitch, target;                   /* 1/256 semitone */
    uint32_t ph1, ph2, ph3, cph, mph, sph, lph;
    int32_t lfo, env;                        /* Q15 */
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

static uint32_t shape_at(const wob_t *w, uint32_t ph)
{
    switch (choice(w->p[PD_WUB_SHAPE], PD_WUB_SHAPES)) {
    case 1: return 32767u - (ph >> 17);                                     /* SAW: open, then down */
    case 2: return ph < 0x80000000u ? 32767u : 0u;                          /* SQUARE */
    default: return (uint32_t)(32767 - pd_sine(ph + 0x40000000u)) >> 1;     /* SINE: closed, open, closed */
    }
}

/* the movement's value at a phase, as the voice has it: WOBBLE its SHAPE; RIDDIM a gate, open 5/8 of the cycle;
 * GROWL a sine, from the closed vowel */
static int32_t lfo_at(const wob_t *w, uint32_t ph)
{
    if (w->voice == 1)
        return ph < 0xA0000000u ? 32767 : 0;
    if (w->voice == 2)
        return (32767 - pd_sine(ph + 0x40000000u)) >> 1;
    return (int32_t)shape_at(w, ph);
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
        w->lfo = lfo_at(w, 0);
    } else if (w->kind[s] == K_REST)
        w->gate = 0;
    w->step = (uint8_t)((s + 1u) % PD_WUB_STEPS);
}

/* ---------------------------------------------------------------------------------------- the sound --- */
/* a soft clip (rational tanh), x up to about 3x full scale */
static int32_t sclip(int32_t x)
{
    if (x > 98301)
        return 32767;
    if (x < -98301)
        return -32767;
    int32_t xs = x >> 3, x2 = xs * xs;                                      /* Q12-ish: 4096 is full scale */
    int32_t k = 27 * 4096 * 4096;
    int32_t r = (k + x2) / ((k + 9 * x2) >> 15);                            /* Q15 */
    return pd_clamp((xs * r) >> 12, -32767, 32767);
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
        if (!w->running)
            w->gate = 0;
    }
    const unsigned vc = w->voice < PD_WUB_VOICES ? w->voice : 0u;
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
    int32_t hold = 1 + (growl * 5 >> 15), q = 1 << (growl * 9 >> 15);       /* RIDDIM's crush: 1..6 held, 0..9 bits off */
    uint32_t beat = sixteenth(w) * 4u;
    for (unsigned base = 0; base < frames; base += CHUNK) {
        unsigned n = frames - base < CHUNK ? frames - base : CHUNK;
        pd_sample raw[CHUNK], lo[CHUNK], b1[CHUNK], b2[CHUNK];
        int32_t sb[CHUNK], ev[CHUNK];
        /* the movement, this chunk */
        int r = w->hold >= 0 ? w->hold : choice(w->p[PD_WUB_RATE], PD_WUB_RATES + 1) ? (int)choice(w->p[PD_WUB_RATE], PD_WUB_RATES + 1) - 1 : w->cur_rate;
        if (vc == 1 && w->hold < 0 && !choice(w->p[PD_WUB_RATE], PD_WUB_RATES + 1))
            r = RIDDIM_RATE[r];
        uint32_t period = beat * RATE_U[r] / 24u;
        uint32_t linc = 0xFFFFFFFFu / (period ? period : 1u);
        int32_t v = lfo_at(w, w->lph);
        w->lfo += (v - w->lfo) >> (vc == 0 && choice(w->p[PD_WUB_SHAPE], PD_WUB_SHAPES) == 2 ? 2 : 1);
        int32_t lf = w->lfo, cut;
        if (vc == 0) {
            cut = w->p[PD_WUB_CUTOFF] + ((depth * lf >> 15) * 3 >> 2);
            pd_svf_set(&w->f1, 12845 + ((17192 - 12845) * lf >> 15), 27000);      /* the vowel: U .. A */
            pd_svf_set(&w->f2, 17897 + ((19614 - 17897) * lf >> 15), 27000);
        } else if (vc == 1) {
            cut = 14000 + (w->p[PD_WUB_CUTOFF] * 5 >> 3);                     /* RIDDIM: open (300 Hz .. 7 kHz); the gate moves */
        } else {
            int32_t pos = 16384 + (((lf - 16384) * depth) >> 15);           /* GROWL: the vowel, U .. E, DEPTH wide */
            cut = w->p[PD_WUB_CUTOFF] + 10000;
            pd_svf_set(&w->f1, 12845 + ((17499 - 12845) * pos >> 15), 27500);
            pd_svf_set(&w->f2, 17897 + ((21339 - 17897) * pos >> 15), 27500);
        }
        pd_ladder_set(&w->lp, pd_clamp(cut, 0, PD_PARAM_MAX), reso);
        /* the glide, this chunk */
        int32_t gl = w->p[PD_WUB_GLIDE];
        if (w->pitch != w->target) {
            int32_t d = w->target - w->pitch, stp = 64 + ((32767 - gl) >> 4);  /* 1/256 st a chunk */
            w->pitch += d > stp ? stp : d < -stp ? -stp : d;
        }
        uint32_t inc = pd_pitch_inc(w->pitch), det = (inc >> 12) * (uint32_t)(w->p[PD_WUB_DETUNE] >> 9);
        int32_t gidx;
        uint32_t mr = inc * 2u;                                             /* the growl's modulator: 2:1 */
        if (vc == 2) {
            det *= 3u;                                                      /* GROWL: a Reese under it */
            mr = inc;                                                       /* 1:1, a harder growl */
            gidx = ((growl + 6000) * (12288 + (lf >> 1))) >> 14;
            gidx = gidx > 60000 ? 60000 : gidx;
        } else
            gidx = vc == 1 ? growl >> 2 : (growl * (16384 + (lf >> 1))) >> 14;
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
            else
                w->env -= w->env >> 9;
            ev[i] = w->env;
        }
        w->lph += linc * n;
        pd_ladder_process(&w->lp, raw, lo, n);
        if (vc != 1) {
            pd_svf_process(&w->f1, raw, b1, n);
            pd_svf_process(&w->f2, raw, b2, n);
        }
        int32_t ga = 32767 - ((depth * (32767 - lf)) >> 15);                /* RIDDIM's gate, DEPTH deep */
        for (unsigned i = 0; i < n; i++) {
            int32_t l = pd_clamp(lo[i], -32767, 32767), y;
            if (vc == 1) {
                y = sclip(l * dg >> 8);
                if (!w->hc) {                                               /* the crush */
                    w->hv = q > 1 ? y / q * q : y;
                    w->hc = (uint8_t)hold;
                }
                w->hc--;
                y = (w->hv * ga) >> 15;
            } else {
                int32_t f = pd_clamp((b1[i] + (b2[i] * 3 >> 2)) * 5 >> 3, -32767, 32767);
                y = l + (((f - l) * vowel) >> 15);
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
    w->step = 0;
    w->left = 0;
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
    case PD_WUB_ROOT: put_s(o, PD_WUB_NOTE_NAME[choice(v, 12)]); break;
    case PD_WUB_SCALE: put_s(o, SCALE_NAME[choice(v, PD_WUB_SCALES)]); break;
    default: put_s(put_u(o, ((uint32_t)v * 100u + 16383u) / 32767u), "%"); break;
    }
}

void pd_wob_hold_note(void *w, int on) { ((wob_t *)w)->hold_note = (uint8_t)(on != 0); }
int pd_wob_holding(const void *w) { return ((const wob_t *)w)->hold_note; }
void pd_wob_voice(void *w, unsigned v) { ((wob_t *)w)->voice = (uint8_t)(v < PD_WUB_VOICES ? v : 0u); }
unsigned pd_wob_get_voice(const void *w) { return ((const wob_t *)w)->voice; }
