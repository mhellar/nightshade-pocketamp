/* SPDX-License-Identifier: GPL-3.0-only */
/* The deck on the host: an MPC-style loop recorded into the looper, then scratched by a script.
 *   build/test_deck [WAV_DIR]     checks; with a directory, the renders (deck_loop.wav, deck_routine.wav, ...) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../host/wav.h"
#include "pd_deck.h"
#include "pd_looper.h"

static int fails, checks;
static const char *wav_dir;
#define CHECK(cond, ...)                                                                     \
    do {                                                                                     \
        checks++;                                                                            \
        if (!(cond)) {                                                                       \
            fails++;                                                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                      \
            printf(__VA_ARGS__);                                                             \
            printf("\n");                                                                    \
        }                                                                                    \
    } while (0)

static uint8_t pool[360 * 1024];

#define BPM 90
#define BEAT ((unsigned)(PD_FS * 60 / BPM))  /* 29412 samples */
#define LOOP (8 * BEAT)                     /* two bars */

/* ------------------------------------------------------------------ the MPC loop (host maths is fine here) --- */
static double frand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (double)(*s >> 8) / 8388608.0 - 1.0; }

static void make_loop(int16_t *o)
{
    static double buf[LOOP];
    uint32_t seed = 7;
    memset(buf, 0, sizeof buf);
    const double fs = PD_FS;
    for (unsigned b = 0; b < 8; b++) {
        unsigned at = b * BEAT;
        if (b % 4 == 0 || b % 4 == 2 || b == 7)   /* kick: a falling sine */
            for (unsigned i = 0; i < 9000 && at + i < LOOP; i++) {
                double t = i / fs, f = 48 + 110 * exp(-t * 30);
                buf[at + i] += 0.8 * sin(2 * M_PI * f * t + 0) * exp(-t * 7);
            }
        if (b % 2 == 1)                         /* snare: noise and a 190 Hz body */
            for (unsigned i = 0; i < 7000 && at + i < LOOP; i++) {
                double t = i / fs;
                buf[at + i] += 0.45 * frand(&seed) * exp(-t * 18) + 0.3 * sin(2 * M_PI * 190 * t) * exp(-t * 25);
            }
        for (unsigned h = 0; h < 2; h++)        /* hats on the 8ths */
            for (unsigned i = 0; i < 1500; i++) {
                unsigned p = at + h * BEAT / 2 + i;
                double hp = frand(&seed) - 0.5 * frand(&seed);
                if (p < LOOP)
                    buf[p] += 0.12 * hp * exp(-(double)i / fs * 60);
            }
    }
    for (unsigned rep = 0; rep < 2; rep++) {    /* the stab to cut: an "ahh" (a saw through three formants), beats 0 and 4 */
        unsigned at = rep * 4 * BEAT + BEAT / 2;
        double y1[3] = {0}, y2[3] = {0};
        const double F[3] = {730, 1090, 2440}, A[3] = {1, 0.5, 0.25};
        for (unsigned i = 0; i < BEAT && at + i < LOOP; i++) {
            double t = i / fs, f0 = 140 * (1 - 0.15 * t), saw = 2 * fmod(f0 * t, 1.0) - 1, s = 0;
            for (int k = 0; k < 3; k++) {       /* two-pole resonators */
                double r = 0.995, w = 2 * M_PI * F[k] / fs, y = saw * (1 - r) * 4 + 2 * r * cos(w) * y1[k] - r * r * y2[k];
                y2[k] = y1[k];
                y1[k] = y;
                s += A[k] * y;
            }
            double env = (1 - exp(-t * 60)) * exp(-t * 2.2);
            buf[at + i] += 0.55 * s * env;
        }
    }
    for (unsigned i = 0; i < LOOP; i++) {
        double x = buf[i] * 0.85;
        x = x > 1 ? 1 : x < -1 ? -1 : x;
        o[i] = (int16_t)lrint(x * 30000);
    }
}

static void save(const char *name, const int16_t *s, unsigned frames)
{
    if (!wav_dir)
        return;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", wav_dir, name);
    pd_wav w;
    if (pd_wav_open(&w, path, PD_FS, 1)) {
        printf("cannot write %s\n", path);
        return;
    }
    pd_wav_write(&w, s, frames);
    pd_wav_close(&w);
    printf("  wrote %s\n", path);
}

/* ---------------------------------------------------------------------------------------------- a rig --- */
typedef struct {
    pd_arena a;
    pd_node looper, deck;
    const int16_t *src;                         /* the MPC: plays its loop into the input */
    unsigned src_on;
    uint32_t t, closed;                         /* samples run; when the take closed */
    uint32_t idle, idle_diff;                   /* samples with the deck off and its fader shut; of them, changed by it */
} rig;

static void rig_init(rig *r, const int16_t *src)
{
    memset(r, 0, sizeof *r);
    pd_arena_init(&r->a, pool, sizeof pool);
    if (pd_node_make(&r->looper, &r->a, &PD_LOOPER, PD_FS) || pd_node_make(&r->deck, &r->a, &PD_DECK, PD_FS)) {
        printf("arena full\n");
        exit(1);
    }
    pd_deck_attach(r->deck.state, r->looper.state);
    r->src = src;
}

/* n samples through the input -> looper -> deck chain; writes the output if o */
static void run(rig *r, unsigned n, int16_t *o)
{
    for (unsigned done = 0; done < n;) {
        unsigned m = n - done < PD_BLOCK ? n - done : PD_BLOCK;
        pd_sample b[PD_BLOCK];
        for (unsigned i = 0; i < m; i++)
            b[i] = r->src_on ? r->src[(r->t + i) % LOOP] : 0;
        r->looper.dsp->process(r->looper.state, b, b, m);
        pd_sample pre[PD_BLOCK];
        memcpy(pre, b, m * sizeof b[0]);
        r->deck.dsp->process(r->deck.state, b, b, m);
        pd_deck_info di;
        pd_deck_get_info(r->deck.state, &di);
        if (di.mode == PD_DK_OFF && di.fader == 0) {   /* off and shut: the deck must add nothing at all */
            for (unsigned i = 0; i < m; i++)
                r->idle_diff += b[i] != pre[i];
            r->idle += m;
        }
        for (unsigned i = 0; i < m; i++) {
            CHECK(b[i] > -200000 && b[i] < 200000, "runaway sample %d at %u", (int)b[i], r->t + i);
            if (o)
                o[done + i] = (int16_t)pd_sat16(b[i]);
        }
        r->t += m;
        done += m;
    }
}

/* the MPC plays one pass of its loop while the looper records it, then stops */
static void record(rig *r)
{
    r->src_on = 1;
    pd_looper_press(r->looper.state);
    run(r, LOOP, NULL);
    pd_looper_press(r->looper.state);
    r->closed = r->t;
    r->src_on = 0;
}

static uint32_t grid_pos(const rig *r) { return (r->t - r->closed) % LOOP; }
static uint32_t loop_pos(const rig *r)
{
    pd_loop_view v;
    pd_looper_view(r->looper.state, &v);
    return v.pos;
}
static int deck_mode(const rig *r)
{
    pd_deck_info in;
    pd_deck_get_info(r->deck.state, &in);
    return in.mode;
}

/* ---------------------------------------------------------------------------------------------- tests --- */
static int16_t loop_pcm[LOOP];

static void test_untouched(void)
{
    /* the deck untouched: the output is exactly the looper's */
    static int16_t a[3 * LOOP], b[3 * LOOP];
    rig r;
    rig_init(&r, loop_pcm);
    record(&r);
    run(&r, 3 * LOOP, a);
    pd_arena ar;
    pd_node lo;
    pd_arena_init(&ar, pool, sizeof pool);
    pd_node_make(&lo, &ar, &PD_LOOPER, PD_FS);
    pd_looper_press(lo.state);
    for (unsigned t = 0; t < LOOP; t += PD_BLOCK) {
        pd_sample x[PD_BLOCK];
        for (unsigned i = 0; i < PD_BLOCK; i++)
            x[i] = loop_pcm[(t + i) % LOOP];
        lo.dsp->process(lo.state, x, x, PD_BLOCK);
    }
    pd_looper_press(lo.state);
    for (unsigned t = 0; t < 3 * LOOP; t += PD_BLOCK) {
        pd_sample x[PD_BLOCK] = {0};
        lo.dsp->process(lo.state, x, x, PD_BLOCK);
        for (unsigned i = 0; i < PD_BLOCK; i++)
            b[t + i] = (int16_t)pd_sat16(x[i]);
    }
    unsigned diff = 0;
    for (unsigned i = 0; i < 3 * LOOP; i++)
        diff += a[i] != b[i];
    CHECK(diff == 0, "untouched deck changed %u samples of the loop", diff);
    CHECK(pd_deck_beat(r.deck.state) == LOOP / 8, "beat guessed %u, the loop's is %u", pd_deck_beat(r.deck.state), LOOP / 8);
    printf("deck untouched: bit-exact over %u samples; beat %u (%.1f BPM)\n", 3 * LOOP, pd_deck_beat(r.deck.state),
           60.0 * PD_FS / pd_deck_beat(r.deck.state));
}

static void test_grid(void)
{
    rig r;
    rig_init(&r, loop_pcm);
    record(&r);
    run(&r, LOOP / 2 + 1000, NULL);
    /* a technique held for two beats, then let go: the loop is where the beat is */
    pd_deck_technique(r.deck.state, PD_TECH_CHIRP);
    pd_deck_scratch(r.deck.state, 1);
    run(&r, 2 * BEAT, NULL);
    CHECK(deck_mode(&r) == PD_DK_SCR, "held: mode %d", deck_mode(&r));
    CHECK(loop_pos(&r) == grid_pos(&r), "the loop's playhead lost the beat while scratching: %u vs %u", loop_pos(&r), grid_pos(&r));
    pd_deck_scratch(r.deck.state, 0);
    run(&r, 64, NULL);
    CHECK(deck_mode(&r) == PD_DK_OFF, "let go: mode %d", deck_mode(&r));
    CHECK(loop_pos(&r) == grid_pos(&r), "GRID: back off the beat");

    /* the backspin drops on the next bar */
    run(&r, (8 * BEAT - grid_pos(&r)) % (4 * BEAT) + BEAT, NULL);   /* to beat 2 of a bar */
    pd_deck_backspin(r.deck.state);
    uint32_t drop = 0, from = r.t;
    for (unsigned k = 0; k < 4 * BEAT / PD_BLOCK && !drop; k++) {
        run(&r, PD_BLOCK, NULL);
        if (deck_mode(&r) == PD_DK_OFF)
            drop = r.t;
    }
    CHECK(drop, "the backspin never dropped back in");
    if (drop) {
        uint32_t at = (drop - r.closed) % (4 * BEAT);
        CHECK(at < 2 * PD_BLOCK, "the drop is %u samples after the bar", at);
        printf("backspin: %.2f s of spin and wait, dropped %u samples after the bar\n", (drop - from) / (double)PD_FS, at);
    }

    /* the brake: slower and slower, then the next bar */
    pd_deck_brake(r.deck.state);
    run(&r, BEAT / 4, NULL);
    pd_deck_info in;
    pd_deck_get_info(r.deck.state, &in);
    CHECK(in.mode == PD_DK_BRAKE && in.speed > 0 && in.speed < 4096, "braking: mode %d speed %d", in.mode, (int)in.speed);
    drop = 0;
    for (unsigned k = 0; k < 12 * BEAT / PD_BLOCK && !drop; k++) {
        run(&r, PD_BLOCK, NULL);
        if (deck_mode(&r) == PD_DK_OFF)
            drop = r.t;
    }
    CHECK(drop && (drop - r.closed) % (4 * BEAT) < 2 * PD_BLOCK, "the brake did not drop on a bar");

    /* the technique stays within its reach of where it started */
    run(&r, BEAT * 3 / 2, NULL);
    pd_deck_technique(r.deck.state, PD_TECH_BABY);
    pd_deck_scratch(r.deck.state, 1);
    uint32_t lo = ~0u, hi = 0, anchor = ~0u;
    for (unsigned k = 0; k < 2 * BEAT / PD_BLOCK; k++) {
        run(&r, PD_BLOCK, NULL);
        pd_deck_get_info(r.deck.state, &in);
        if (in.tech_ph && anchor == ~0u)
            anchor = in.pos;
        if (anchor != ~0u) {
            uint32_t d = (in.pos + LOOP - anchor) % LOOP;
            if (d > LOOP / 2)
                d = 0;
            lo = d < lo ? d : lo;
            hi = d > hi ? d : hi;
        }
    }
    pd_deck_scratch(r.deck.state, 0);
    CHECK(anchor != ~0u && hi > 15000 && hi < 21000, "BABY's stroke reached %u samples (REACH 3 = 20000)", hi);
    printf("BABY: the needle moved %u..%u samples from its anchor\n", lo, hi);
}

static void test_free(void)
{
    rig r;
    rig_init(&r, loop_pcm);
    pd_deck_info in;
    record(&r);
    r.deck.dsp->set_param(r.deck.state, PD_DECK_DROP, PD_PARAM_MAX);
    run(&r, BEAT, NULL);
    for (unsigned k = 0; k < 6; k++) {          /* the hand drags it back */
        pd_deck_jog(r.deck.state, -2);
        run(&r, 800, NULL);
    }
    run(&r, PD_FS / 5, NULL);                   /* let go: the motor winds it up, the loop takes over from there */
    for (unsigned k = 0; k < PD_FS / PD_BLOCK && deck_mode(&r) != PD_DK_OFF; k++)
        run(&r, PD_BLOCK, NULL);
    pd_deck_get_info(r.deck.state, &in);
    CHECK(in.mode == PD_DK_OFF, "FREE: the motor never handed back (mode %d)", in.mode);
    int32_t off = (int32_t)loop_pos(&r) - (int32_t)grid_pos(&r);
    CHECK(off != 0, "FREE: the loop should play on from where the hand left it");
    printf("FREE: the loop now runs %+.3f s off the old grid\n", off / (double)PD_FS);
}

/* --------------------------------------------------------------------------------- the routine (a WAV) --- */
typedef struct { double beat; char what; int arg; } cue;

static void test_routine(void)
{
    /* 2 bars as recorded, then a routine over 12 bars; the MPC stays stopped, the looper plays */
    static const cue CUES[] = {
        {8, 't', PD_TECH_BABY}, {8, 's', 1}, {12, 's', 0},
        {12, 't', PD_TECH_CHIRP}, {12, 's', 1}, {16, 's', 0},
        {16, 't', PD_TECH_FLARE}, {16, 's', 1}, {18, 's', 0},
        {18, 't', PD_TECH_TRANS}, {18, 's', 1}, {20, 's', 0},
        {20, 't', PD_TECH_COMBO}, {20, 's', 1}, {28, 's', 0},
        {28, 'j', 0},                               /* the hand: baby scratches with the jog, 2 beats */
        {30, 'h', 1}, {30, 't', PD_TECH_CRAB}, {30, 's', 1}, {32, 's', 0}, {32, 'h', 0},
        {34, 'b', 0},                               /* backspin on beat 3 -> drops on the bar */
        {36, 'c', 1}, {40, 'c', 0},                 /* the transformer cut over a bar */
        {42, 'k', 0},                               /* brake -> drops on the bar */
        {44, 'f', 1}, {46, 'f', 0},                 /* freeze two beats */
        {48, 't', PD_TECH_TEAR}, {48, 's', 1}, {50, 's', 0}, {50, 't', PD_TECH_LASER}, {50, 's', 1}, {52, 's', 0},
        {56, 'e', 0},
    };
    static int16_t out[60 * BEAT];
    rig r;
    rig_init(&r, loop_pcm);
    record(&r);
    unsigned w = 0, ci = 0, jog_t = 0;
    int jog_dir = 1;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        double beat = (r.t - r.closed) / (double)BEAT;
        while (ci < sizeof CUES / sizeof CUES[0] && CUES[ci].beat <= beat + 1e-9) {
            const cue *c = &CUES[ci++];
            switch (c->what) {
            case 't': pd_deck_technique(r.deck.state, (unsigned)c->arg); break;
            case 's': pd_deck_scratch(r.deck.state, c->arg); break;
            case 'h': pd_deck_hamster(r.deck.state, c->arg); break;
            case 'b': pd_deck_backspin(r.deck.state); break;
            case 'c': pd_deck_cut(r.deck.state, c->arg); break;
            case 'k': pd_deck_brake(r.deck.state); break;
            case 'f': pd_deck_freeze(r.deck.state, c->arg); break;
            case 'j': jog_t = 2 * BEAT; break;
            case 'e': goto done;
            default: break;
            }
        }
        if (jog_t) {                            /* a click every 12 ms, the hand turning back and forth on the 8ths */
            unsigned into = 2 * BEAT - jog_t;
            jog_dir = (into / (BEAT / 4)) % 2 ? -1 : 1;
            pd_deck_jog(r.deck.state, jog_dir);
            unsigned step = PD_FS * 12 / 1000;
            jog_t = jog_t > step ? jog_t - step : 0;
            run(&r, step, out + w);
            w += step;
            continue;
        }
        run(&r, PD_BLOCK, out + w);
        {
            static int last = -1;
            static const char *const MN[] = {"OFF", "FOLLOW", "HAND", "SCR", "THROW", "SPIN", "BRAKE", "FRZ", "MOTOR", "WAIT"};
            pd_deck_info in;
            pd_deck_get_info(r.deck.state, &in);
            if (getenv("DECK_TRACE") && in.mode != last)
                printf("  beat %6.2f  %-6s speed %+.2f  needle %u\n", (r.t - r.closed) / (double)BEAT, MN[in.mode],
                       in.speed / 4096.0, in.pos);
            last = in.mode;
        }
        w += PD_BLOCK;
        if (w + 64 > sizeof out / sizeof out[0])
            break;
    }
done:
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double secs = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("routine: %.1f s of audio rendered in %.3f s (host, ASan build)\n", w / (double)PD_FS, secs);
    unsigned clip = 0;
    for (unsigned i = 0; i < w; i++)
        clip += out[i] == 32767 || out[i] == -32768;
    CHECK(clip < 50, "the routine clips %u samples", clip);
    printf("routine: the deck off for %.1f s, of it %.3f s its DC blocker settling\n", r.idle / (double)PD_FS,
           r.idle_diff / (double)PD_FS);
    run(&r, PD_FS / 2, NULL);                   /* half a second after the last move: the deck adds exactly nothing */
    r.idle = r.idle_diff = 0;
    run(&r, PD_FS, NULL);
    CHECK(r.idle == PD_FS / PD_BLOCK * PD_BLOCK + PD_FS % PD_BLOCK && r.idle_diff == 0,
          "settled, the deck still changed %u of %u samples", r.idle_diff, r.idle);
    save("deck_routine.wav", out, w);
}

static double pass_rms(rig *r, int16_t *o)
{
    static int16_t tmp[LOOP];
    int16_t *b = o ? o : tmp;
    double e = 0;
    run(r, LOOP, b);
    for (unsigned i = 0; i < LOOP; i++)
        e += (double)b[i] * b[i];
    return sqrt(e / LOOP);
}

static void test_tape(void)
{
    /* WEAR: each pass a little quieter and duller, never silent at once, never louder; off: it holds */
    static int16_t ref[LOOP], cur[LOOP], render[12 * LOOP];
    rig r;
    rig_init(&r, loop_pcm);
    record(&r);
    double r0 = pass_rms(&r, ref), rn = r0, prev = r0;
    pd_looper_wear(r.looper.state, 1);
    int louder = 0;
    for (int n = 0; n < 20; n++) {
        rn = pass_rms(&r, NULL);
        louder += rn > prev * 1.01;
        prev = rn;
    }
    CHECK(rn < 0.8 * r0 && rn > 0.1 * r0, "WEAR 20 passes: rms %.0f of %.0f", rn, r0);
    CHECK(!louder, "WEAR: %d passes came out louder", louder);
    pd_looper_wear(r.looper.state, 0);
    double a1, a3;
    pass_rms(&r, NULL);                                 /* (the pass it was switched off in) */
    a1 = pass_rms(&r, NULL);
    pass_rms(&r, NULL);
    a3 = pass_rms(&r, NULL);
    CHECK(fabs(a3 - a1) < 0.01 * a1, "WEAR off: the tape still changes (%.0f -> %.0f)", a1, a3);
    printf("tape WEAR: rms %.0f -> %.0f over 20 passes, holds when off (%.0f, %.0f)\n", r0, rn, a1, a3);

    /* EVOLVE: slices move about, the level stays, the loop keeps going */
    rig_init(&r, loop_pcm);
    record(&r);
    r0 = pass_rms(&r, ref);
    pd_looper_evolve(r.looper.state, 1, BEAT / 2u);
    for (int n = 0; n < 10; n++)
        rn = pass_rms(&r, cur);
    unsigned diff = 0;
    for (unsigned i = 0; i < LOOP; i++)
        diff += abs(cur[i] - ref[i]) > 600;
    CHECK(diff > LOOP / 50, "EVOLVE 10 passes: only %u samples changed", diff);
    CHECK(rn > 0.6 * r0 && rn < 1.4 * r0, "EVOLVE: rms %.0f of %.0f", rn, r0);
    printf("tape EVOLVE: %u of %u samples moved after 10 passes, rms %.0f of %.0f\n", diff, LOOP, rn, r0);

    /* both, for the ear */
    rig_init(&r, loop_pcm);
    record(&r);
    pd_looper_wear(r.looper.state, 1);
    pd_looper_evolve(r.looper.state, 1, BEAT / 2u);
    for (int n = 0; n < 12; n++)
        pass_rms(&r, render + n * LOOP);
    save("tape_wear_evolve.wav", render, 12 * LOOP);

    /* the fader's hand: moved a quarter of the loop, the needle goes there; let go, the motor takes it again */
    rig_init(&r, loop_pcm);
    record(&r);
    run(&r, BEAT, NULL);
    pd_deck_info di;
    pd_deck_get_info(r.deck.state, &di);
    uint32_t p0 = loop_pos(&r);
    pd_deck_scrub(r.deck.state, (int32_t)(LOOP / 4));
    run(&r, PD_FS / 20, NULL);
    pd_deck_get_info(r.deck.state, &di);
    uint32_t moved = (di.pos + LOOP - p0) % LOOP;
    CHECK(di.mode == PD_DK_HAND, "scrub: the deck is not in hand (%d)", di.mode);
    CHECK(moved > LOOP / 8 && moved < LOOP / 2, "scrub a quarter: the needle moved %u of %u", moved, LOOP);
    run(&r, PD_FS / 2, NULL);
    CHECK(deck_mode(&r) != PD_DK_HAND, "scrub: never let go");
    printf("deck scrub: a quarter loop moved the needle %u of %u in 50 ms, let go after\n", moved, LOOP);
}

static void test_loopfx(void)
{
    static int16_t render[14 * BEAT];
    rig r;
    rig_init(&r, loop_pcm);
    record(&r);
    unsigned w = 0;
    run(&r, 2 * BEAT, render + w);
    w += 2 * BEAT;
    static const unsigned MODES[5] = { PD_LFX_GRAIN, PD_LFX_REV, PD_LFX_HALF, PD_LFX_CHOP, PD_LFX_RISER };
    static const uint32_t WANT[5] = { PD_DK_GRAIN, PD_DK_REV, PD_DK_HALF, PD_DK_CHOP, PD_DK_RISER };
    for (unsigned i = 0; i < 5u; i++) {
        pd_deck_loopfx(r.deck.state, MODES[i], 1);
        run(&r, BEAT, render + w);
        w += BEAT;
        pd_deck_info di;
        pd_deck_get_info(r.deck.state, &di);
        CHECK(di.mode == WANT[i], "lfx %s: mode %u want %u", PD_LFX_NAME[MODES[i]], di.mode, WANT[i]);
        if (MODES[i] == PD_LFX_GRAIN) {
            uint32_t gp0 = di.pos;
            pd_deck_scrub(r.deck.state, (int32_t)(LOOP / 4));
            run(&r, BEAT, render + w);
            w += BEAT;
            pd_deck_get_info(r.deck.state, &di);
            CHECK(di.mode == PD_DK_GRAIN && di.pos != gp0, "grain scrub stayed in GRAIN and moved");
        } else {
            run(&r, BEAT, render + w);
            w += BEAT;
        }
        pd_deck_loopfx(r.deck.state, MODES[i], 0);
        run(&r, PD_BLOCK * 2, NULL);
        CHECK(deck_mode(&r) == PD_DK_OFF, "lfx %s release: mode %u", PD_LFX_NAME[MODES[i]], deck_mode(&r));
        CHECK(loop_pos(&r) == grid_pos(&r), "lfx %s: grid drifted", PD_LFX_NAME[MODES[i]]);
    }
    run(&r, 2 * BEAT, render + w);
    w += 2 * BEAT;
    save("deck_loopfx.wav", render, w);
    printf("deck loopfx: GRAIN(+scrub), REVERSE, HALF, CHOP, RISER ok and grid-locked\n");
}

int main(int argc, char **argv)
{
    if (argc > 1)
        wav_dir = argv[1];
    make_loop(loop_pcm);
    save("deck_loop.wav", loop_pcm, LOOP);
    test_untouched();
    test_grid();
    test_free();
    test_routine();
    test_tape();
    test_loopfx();
    printf("%d of %d checks failed\n", fails, checks);
    return fails != 0;
}
