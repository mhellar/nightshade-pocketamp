/* SPDX-License-Identifier: GPL-3.0-only
 * FLYWHEEL: a wheel-first firmware for the Pocket AMP and its tall clear wheel. Built on Pendel: Copyright (C) 2026
 * Leo Kuroshita (@kurogedelic), Hügelton Instruments; the deck and the punch-in effects are ports of Mark Hellar's
 * NU//METAL and FX//MASTER. Same app interface as src/app/app.c (app.h), so the BSP, the simulator and the tests
 * drive it unchanged.
 *
 * Five wheel modes on the one big wheel (the PARAM knob), < and > to change them:
 *   DECK   the loop is a record: spin it (flicks coast), PUSH tap = backspin, PUSH hold = a scratch technique
 *          (turn while held: which one), HOME + PUSH = brake, HOME + spin = pitch
 *   CLOUD  PUSH tap freezes the loop into a grain cloud (no loop: grabs one first); spin = walk through it, a hard
 *          flick throws grains into the shimmer; PUSH hold + spin = the cloud's pitch, -12 .. +12 st
 *   ECHO   a tape echo on everything: spin = its time (the echoes bend as it moves, then settle on the beat),
 *          PUSH hold = DUB THROW (runaway feedback), HOME + spin = the space (reverb)
 *   MORPH  ten one-knob scenes (DJ FILTER, TAPE MELT, CRYSTAL, TALK BOX, JET, CRUSH, RING MOD, WAH, SUB QUAKE,
 *          SWIRL): spin = the amount, PUSH tap = dry,
 *          PUSH hold = full on, PUSH hold + spin = the scene
 *   SLICE  the loop cut at its hits: every wheel click plays the next one (back: the one before, backwards); PUSH
 *          hold = ratchet (1/16, then 1/32), PUSH hold + spin = varispeed -2x .. +2x
 * Always: VOL+ the looper (record, close, overdub, play), VOL- stop (stopped: play; held 2 s: clear); HOME tap =
 * GRAB (the last bar played becomes the loop); HOME held = the drawer (amp, tape wear, evolve, drop, tempo, demo
 * beat, input gain, colours); in the drawer < > pick a row and the wheel sets it, HOME closes it. */
#include "app.h"

#include "pd_deck.h"
#include "pd_effects.h"
#include "pd_looper.h"
#include "pd_metro.h"
#include "pd_modules.h"
#include "pd_punch.h"
#include "pd_rack.h"
#include "ui_icons.h"

#ifndef APP_POOL
#define APP_POOL __attribute__((section(".pool")))
#endif
#define ARENA_BYTES (336u * 1024u)

#ifndef WHEEL_DETENTS
#define WHEEL_DETENTS 20u        /* the PARAM encoder's detents a turn: the picture turns 1:1 with the wheel */
#endif
#define HOLD_MS 220u             /* PUSH held this long: a hold, not a tap */
#define DRAWER_MS 700u           /* HOME held this long: the drawer */
#define CLEAR_MS 2000u           /* VOL- held this long: clear the loop */
#define TOAST_MS 1400u
#define ECHO_SETTLE_MS 450u      /* the wheel still this long: the echo settles on the beat */
#define FLICK 28                 /* detents a second: a flick (CLOUD's shimmer) */

enum { M_DECK, M_CLOUD, M_ECHO, M_MORPH, M_SLICE, M_COUNT };
enum { S_DJ, S_MELT, S_CRYSTAL, S_TALK, S_JET, S_CRUSH, S_RING, S_WAH, S_SUB, S_SWIRL, S_COUNT };
static const char *const SCENE[S_COUNT] = { "DJ FILTER", "TAPE MELT", "CRYSTAL", "TALK BOX", "JET", "CRUSH",
                                           "RING MOD", "WAH", "SUB QUAKE", "SWIRL" };

/* ------------------------------------------------------------- state --- */

static uint8_t pool[ARENA_BYTES] APP_POOL;
static pd_arena arena;
static pd_engine eng;
static ui_model_t mdl;
static pd_node amp;
static pd_metro metro;
static uint32_t metro_bpm10;
static uint8_t metro_following;

static volatile uint16_t peak_in, peak_out;
static volatile uint32_t clock_s;           /* samples since start */

/* the drawer's rows (12 = UI_ROWS) */
enum { D_AMP, D_SKR, D_WEAR, D_EVOLVE, D_DROP, D_TEMPO, D_LOOPLEN, D_DEMO, D_GAIN, D_LOOK, D_COLOR, D_VERSION, D_ROWS };
static const char *const DRAWER_LABEL[D_ROWS] = { "AMP", "SKRATCH LVL", "TAPE WEAR", "EVOLVE", "DROP", "TEMPO",
                                                  "LOOP LEN", "DEMO BEAT", "INPUT GAIN", "LOOK", "COLOR", "VERSION" };
static const char *const LOOPLEN_NAME[3] = { "FREE", "1 BAR", "2 BARS" };
static const char *const LOOK_NAME[] = { "ORBIT", "VFD 89" };
static const char *const AMP_NAME[PD_AMP_MODELS] = { "OFF", "CLEAN", "CRUNCH", "LEAD" };
static const char *const COLOR_NAME[] = { "PURPLE", "ROTOR", "VFD 89", "NUCLEAR", "AMBER", "ICE", "MONO" };
#define NCOLORS (sizeof COLOR_NAME / sizeof COLOR_NAME[0])

static struct {
    uint8_t mode, drawer, drow, look;
    int32_t master;
    uint32_t bpm10, loop_len, loop_beats;
    uint8_t amp_model, wear, evolve, drop, demo, color;
    uint8_t skr_db;                          /* the hand's moves over the loop, 0..6 dB */
    int32_t gain;                            /* the input's, 4096 = 1x */
    /* the wheel */
    uint16_t wangle;                         /* its turn, 65536 a turn */
    uint32_t turn_t;                         /* when it last moved (ms) */
    int32_t speed;                           /* detents a second, smoothed, falling when still */
    /* DECK */
    int8_t deck_semi;
    /* CLOUD */
    uint8_t frozen, grab_wait, shimmer;
    int8_t cloud_semi;
    int32_t cloud_space;
    /* ECHO */
    int32_t echo_amt, space;
    uint8_t throw_on, settled;
    uint16_t ripple;
    /* MIDI clock (24 PPQN) & quantized loop length (0 FREE, 1 = 1 BAR, 2 = 2 BARS) */
    uint8_t clk_lock, clk_run, clk_tick, loop_bars;
    uint32_t clk_last_s, clk_beat_t0, clk_bar_t0, clk_beat_s;
    /* MORPH */
    uint8_t scene, dry, full;
    int32_t morph[S_COUNT];
    int32_t scene_acc;
    /* SLICE */
    uint32_t sliced_len;
    uint8_t ratchet, vari_on;
    int32_t vari;
    /* the toast */
    const char *toast;
    uint32_t toast_t;
    /* the show: the ignition's start, the last touch, the wheel's way, the sound's level (for its hits) */
    uint32_t intro_t, touch_t, hit_t;
    uint8_t intro_on;
    int8_t dir;
    uint32_t level_avg;
} fw;
#define INTRO_MS 2600u
#define IDLE_MS 20000u

/* the keys */
static struct {
    uint8_t down;
    uint32_t push_t0, home_t0, stop_t0;
    uint8_t push_hold, push_used;            /* PUSH: held long enough (a hold, not a tap); turned or used with HOME */
    uint8_t home_used, stop_acted, stop_held;
} k;

static uint32_t frame_now;

/* ------------------------------------------------------------ helpers --- */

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
static char *put_i(char *d, int32_t v)
{
    if (v > 0)
        *d++ = '+';
    else if (v < 0) {
        *d++ = '-';
        v = -v;
    }
    return put_u(d, (uint32_t)v);
}
static uint32_t pct(int32_t v) { return ((uint32_t)(v < 0 ? -v : v) * 100u + 16383u) / 32767u; }
static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

static void toast(const char *t)
{
    fw.toast = t;
    fw.toast_t = frame_now;
}

static void node_set(pd_node *n, unsigned id, int32_t v)
{
    if (n->dsp)
        n->dsp->set_param(n->state, id, v);
}

static int deck_ready(void)
{
    int st = pd_looper_state(eng.looper.state);
    return (st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB || st == PD_LOOP_STOP) && !pd_looper_grabbing(eng.looper.state);
}

static uint32_t beat_len(void)
{
    if (fw.clk_lock && fw.clk_beat_s)
        return fw.clk_beat_s;
    return (uint32_t)PD_FS * 600u / (fw.bpm10 ? fw.bpm10 : 1200u);
}

static void *punch(void) { return eng.punch.dsp ? eng.punch.state : NULL; }
static void p_on(unsigned fx, int on)
{
    if (punch())
        pd_punch_latch(punch(), fx, on);
}
static void p_amt(unsigned fx, int32_t v)
{
    if (punch())
        pd_punch_amount(punch(), fx, v);
}
static void p_drive(unsigned fx, int32_t v)
{
    if (punch())
        pd_punch_drive(punch(), fx, v);
}

/* GRAB: the last completed bar (aligned to MIDI clock when locked, or exact fixed-BPM bars) */
static int grab_now(void)
{
    uint32_t beat = beat_len(), bar = beat * 4u, want = fw.loop_bars == 2u ? bar * 2u : bar;
    uint32_t room = pd_looper_roll_room(eng.looper.state), back = 0;
    if (fw.clk_lock && fw.clk_beat_s && fw.clk_bar_t0) {
        uint32_t el = clock_s - fw.clk_bar_t0;
        if (el < bar)
            back = el;
    }
    for (uint32_t n = want; n >= beat && n > 0; n /= 2u) {
        if (back && n + back <= room && !pd_looper_grab(eng.looper.state, n, back))
            return 0;
        if (n <= room && !pd_looper_grab(eng.looper.state, n, 0))
            return 0;
    }
    return -1;
}

/* ----------------------------------------------------- the demo beat --- */
/* A boom-bap kit mixed into the input (so it can be grabbed, sliced, scratched): kick, snare, hat, 16 steps. */
static struct {
    uint32_t step_left, step;
    uint32_t kph, kinc;
    int32_t kenv, senv, henv, hp;
    uint32_t rng, sph;
} drum;
static const uint8_t KICK = 1, SNARE = 2, HAT = 4, OPEN = 8;
static const uint8_t PATTERN[16] = { 1 | 4, 4, 4, 1, 2 | 4, 4, 1 | 4, 4, 4, 1 | 4, 1, 4 | 8, 2 | 4, 4, 4, 1 | 4 };

static int32_t drum_tick(void)
{
    int32_t s, n;
    if (!drum.step_left) {
        uint8_t p = PATTERN[drum.step & 15u];
        drum.step_left = beat_len() / 4u;
        if (p & KICK) {
            drum.kenv = 32767;
            drum.kinc = 15000000u;                           /* ~154 Hz, falling */
            drum.kph = 0;
        }
        if (p & SNARE)
            drum.senv = 30000;
        if (p & HAT)
            drum.henv = p & OPEN ? -26000 : (drum.step & 1u ? 9000 : 15000);   /* negative: open (longer) */
        drum.step++;
    }
    drum.step_left--;
    drum.rng = drum.rng * 1664525u + 1013904223u;
    n = (int32_t)(drum.rng >> 17) - 16384;
    s = 0;
    if (drum.kenv > 40) {
        s += (pd_sine(drum.kph) * drum.kenv) >> 15;
        drum.kph += drum.kinc;
        drum.kinc -= drum.kinc >> 10;
        if (drum.kinc < 4700000u)
            drum.kinc = 4700000u;                            /* ~48 Hz */
        drum.kenv -= (drum.kenv >> 12) + 1;
    }
    if (drum.senv > 40) {
        drum.sph += 17500000u;                               /* ~180 Hz body */
        s += ((n * 2 + (pd_sine(drum.sph) >> 1)) * drum.senv) >> 16;
        drum.senv -= (drum.senv >> 10) + 1;
    }
    {
        int32_t he = drum.henv < 0 ? -drum.henv : drum.henv;
        if (he > 40) {
            int32_t h = n - drum.hp;                         /* noise, high-passed */
            drum.hp = n;
            s += (h * he) >> 16;
            he -= (he >> (drum.henv < 0 ? 11 : 8)) + 1;
            drum.henv = drum.henv < 0 ? -he : he;
        }
    }
    return s * 7 / 16;
}

/* ------------------------------------------------------------- modes --- */

static void deck_pitch(int semi) { node_set(&eng.deck, PD_DECK_PITCH, clampi((semi + 12) * 1366, 0, 32767)); }

static void morph_apply(void);

static void echo_settle(void)
{
    /* the nearest of the beat's divisions to the time now, 60 .. 740 ms */
    static const uint8_t DIV16[] = { 1, 2, 3, 4, 6, 8, 12, 16 };   /* in 16ths: 1/16 .. 1 beat .. */
    uint32_t b16 = beat_len() / 4u, best = 0, bd = 0xFFFFFFFFu;
    /* the amount for a time: amount = log2(t / 2647) * 4096 * 32768 / 14846, found by bisection on the same map */
    uint32_t now_t, i;
    int32_t lo = 0, hi = 32767;
    {   /* the time for the amount now (as pd_punch's xmap) */
        int32_t e = (fw.echo_amt * 14846) >> 15;
        uint32_t r = 2647u << (e >> 12), f = (uint32_t)(e & 4095);
        now_t = r + (uint32_t)(((uint64_t)r * f * (2u * 4096u + f) / 3u) >> 25);   /* 2^x ~ 1 + x(2 + x)/3 */
    }
    for (i = 0; i < sizeof DIV16; i++) {
        uint32_t t = b16 * DIV16[i], d = t > now_t ? t - now_t : now_t - t;
        if (t >= 2647u && t <= 32600u && d < bd) {
            bd = d;
            best = t;
        }
    }
    if (!best)
        return;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2, e = (mid * 14846) >> 15;
        uint32_t r = 2647u << (e >> 12), f = (uint32_t)(e & 4095);
        uint32_t t = r + (uint32_t)(((uint64_t)r * f * (2u * 4096u + f) / 3u) >> 25);
        if (t < best)
            lo = mid + 1;
        else
            hi = mid;
    }
    fw.echo_amt = lo;
    p_amt(PD_P_ECHO, fw.echo_amt);
    fw.settled = 1;
}

static uint32_t echo_ms(void)
{
    int32_t e = (fw.echo_amt * 14846) >> 15;
    uint32_t r = 2647u << (e >> 12), f = (uint32_t)(e & 4095);
    uint32_t t = r + (uint32_t)(((uint64_t)r * f * (2u * 4096u + f) / 3u) >> 25);
    return t * 1000u / PD_FS;
}

/* cut the loop at its hits: 16 even slices (8 for a short loop), each moved to the sharpest rise in the peaks
 * nearby (the looper's block peaks: no extra memory) */
static void slice_loop(void)
{
    uint32_t len, pos, cap, nb, n, per, i;
    uint32_t pts[PD_DECK_SLICES];
    const uint8_t *pk = pd_looper_peek(eng.looper.state, &len, &pos, &cap);
    fw.sliced_len = len;
    if (!len)
        return;
    nb = (len + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK;
    n = nb >= 16u * 6u ? 16u : 8u;
    per = nb / n;
    pts[0] = 0;
    for (i = 1; i < n; i++) {
        uint32_t g = i * nb / n, a = g > per / 3u ? g - per / 3u : 1u, e = g + per / 3u, j, bj = g;
        int32_t best = 6;
        if (e >= nb)
            e = nb - 1u;
        for (j = a; j <= e; j++) {
            int32_t rise = (int32_t)pk[j] - (int32_t)pk[j - 1u];
            if (rise > best) {
                best = rise;
                bj = j;
            }
        }
        if (bj * PD_LOOPER_BLOCK <= pts[i - 1u] + PD_LOOPER_BLOCK)
            bj = g;
        pts[i] = bj * PD_LOOPER_BLOCK;
        if (pts[i] <= pts[i - 1u])
            pts[i] = pts[i - 1u] + PD_LOOPER_BLOCK;
    }
    pd_deck_slices(eng.deck.state, pts, n);
}

static void mode_leave(void)
{
    void *d = eng.deck.state;
    pd_deck_scratch(d, 0);
    pd_deck_loopfx(d, PD_LFX_GRAIN, 0);
    pd_deck_grain_still(d, 0);
    pd_deck_ratchet(d, 0);
    pd_deck_vari(d, 0, 4096);
    node_set(&eng.deck, PD_DECK_JOG, 10000);
    deck_pitch(fw.deck_semi);
    if (punch()) {
        pd_punch_unlatch_all(punch());
        pd_punch_echo_fb(punch(), 18022);
    }
    fw.frozen = fw.grab_wait = fw.shimmer = 0;
    fw.throw_on = 0;
    fw.ratchet = fw.vari_on = 0;
    fw.full = 0;
}

static void mode_enter(void)
{
    switch (fw.mode) {
    case M_DECK:
        deck_pitch(fw.deck_semi);
        break;
    case M_CLOUD:
        node_set(&eng.deck, PD_DECK_JOG, 0);                 /* fine: 300 samples a click */
        if (fw.cloud_space) {
            p_amt(PD_P_REVERB, fw.cloud_space);
            p_on(PD_P_REVERB, 1);
        }
        break;
    case M_ECHO:
        p_amt(PD_P_ECHO, fw.echo_amt);
        p_on(PD_P_ECHO, 1);
        if (fw.space) {
            p_amt(PD_P_REVERB, fw.space);
            p_on(PD_P_REVERB, 1);
        }
        fw.settled = 0;
        break;
    case M_MORPH:
        morph_apply();
        break;
    case M_SLICE:
        slice_loop();
        break;
    default:
        break;
    }
}

static void mode_go(int dir)
{
    mode_leave();
    fw.mode = (uint8_t)((fw.mode + M_COUNT + (unsigned)(dir > 0 ? 1 : M_COUNT - 1)) % M_COUNT);
    mode_enter();
}

/* CLOUD: the freeze, on the loop (or on a grab when there is none) */
static void cloud_freeze(int on)
{
    void *d = eng.deck.state;
    if (on && !deck_ready()) {
        if (!grab_now()) {
            fw.grab_wait = 1;                                /* frozen when the grab is in */
            toast("GRABBED");
        } else
            toast("NOTHING YET");
        return;
    }
    fw.frozen = (uint8_t)on;
    pd_deck_grain_still(d, on);
    pd_deck_loopfx(d, PD_LFX_GRAIN, on);
    if (!on && fw.shimmer) {
        if (punch())
            pd_punch_hold(punch(), PD_P_SHIMMER, PD_PH_UNIT, 0);
        fw.shimmer = 0;
    }
}

/* MORPH: the scene's effects as the amount sets them (all off: dry) */
static void morph_off(void)
{
    static const uint8_t ALL[] = { PD_P_LOWPASS, PD_P_HIGHPASS, PD_P_WIDE, PD_P_LOFI, PD_P_REVERB, PD_P_SHIMMER,
                                   PD_P_CHORUS, PD_P_VOWEL, PD_P_DRIVE, PD_P_FLANGER, PD_P_PHASER, PD_P_CRUSH,
                                   PD_P_DECIMATE, PD_P_RING, PD_P_WAH, PD_P_SUB, PD_P_AUTOPAN };
    for (unsigned i = 0; i < sizeof ALL; i++) {
        p_on(ALL[i], 0);
        p_drive(ALL[i], -1);
    }
}

static void morph_apply(void)
{
    int32_t v = fw.morph[fw.scene];
    morph_off();
    if (fw.dry)
        return;
    if (fw.full)
        v = fw.scene == S_DJ ? (v < 0 ? -32767 : 32767) : 32767;
    switch (fw.scene) {
    case S_DJ:                                               /* left: a warm low-pass; right: a high-pass, wide */
        if (v < -1200) {
            p_on(PD_P_LOWPASS, 1);
            p_drive(PD_P_LOWPASS, -v);
        } else if (v > 1200) {
            p_on(PD_P_HIGHPASS, 1);
            p_drive(PD_P_HIGHPASS, v);
            p_on(PD_P_WIDE, 1);
            p_drive(PD_P_WIDE, v);
        }
        break;
    case S_MELT:                                             /* wow and flutter, the top rolled off, crackle, a room */
        if (v > 600) {
            p_on(PD_P_LOFI, 1);
            p_drive(PD_P_LOFI, v);
            p_amt(PD_P_REVERB, v / 3);
            p_on(PD_P_REVERB, 1);
        }
        break;
    case S_CRYSTAL:                                          /* an octave up in a big hall, chorused */
        if (v > 600) {
            p_on(PD_P_SHIMMER, 1);
            p_drive(PD_P_SHIMMER, v);
            p_on(PD_P_CHORUS, 1);
            p_drive(PD_P_CHORUS, v / 2);
            p_amt(PD_P_REVERB, 14000 + v / 2);
            p_on(PD_P_REVERB, 1);
        }
        break;
    case S_TALK:                                             /* the vowels U O A E I, a little drive under them */
        p_on(PD_P_VOWEL, 1);
        p_amt(PD_P_VOWEL, v);
        p_on(PD_P_DRIVE, 1);
        p_drive(PD_P_DRIVE, 5000);
        break;
    case S_JET:                                              /* the flanger's sweep, feedback up with the wheel, wide */
        if (v > 600) {
            p_on(PD_P_FLANGER, 1);
            p_drive(PD_P_FLANGER, v * 3 / 4);                /* (full feedback rings 4 dB over the dry) */
            p_on(PD_P_WIDE, 1);
            p_drive(PD_P_WIDE, v / 2);
        }
        break;
    case S_CRUSH:                                            /* bits off, then the sample rate, a little drive */
        if (v > 600) {
            p_on(PD_P_CRUSH, 1);
            p_drive(PD_P_CRUSH, v);
            if (v > 12000) {
                p_on(PD_P_DECIMATE, 1);
                p_drive(PD_P_DECIMATE, (v - 12000) * 32 / 21);
            }
            p_on(PD_P_DRIVE, 1);
            p_drive(PD_P_DRIVE, v / 10);
        }
        break;
    case S_RING:                                             /* the wheel is the ring's pitch: 30 Hz wobble .. bells */
        if (v > 600) {
            p_on(PD_P_RING, 1);
            p_drive(PD_P_RING, v);
            p_on(PD_P_CHORUS, 1);
            p_drive(PD_P_CHORUS, 6000);
        }
        break;
    case S_WAH:                                              /* the wheel is the pedal, heel to toe */
        p_on(PD_P_WAH, 1);
        p_amt(PD_P_WAH, v);
        p_on(PD_P_DRIVE, 1);
        p_drive(PD_P_DRIVE, 4000);
        break;
    case S_SUB:                                              /* an octave under, then pushed into drive */
        if (v > 600) {
            p_on(PD_P_SUB, 1);
            p_drive(PD_P_SUB, v * 5 / 8);                    /* (all of it: 9 dB over the dry) */
            p_on(PD_P_DRIVE, 1);
            p_drive(PD_P_DRIVE, v / 6);
        }
        break;
    case S_SWIRL:                                            /* a phaser and the sound circling the head */
        if (v > 600) {
            p_on(PD_P_PHASER, 1);
            p_drive(PD_P_PHASER, v);
            p_on(PD_P_AUTOPAN, 1);
            p_drive(PD_P_AUTOPAN, v / 2);
            p_on(PD_P_WIDE, 1);
            p_drive(PD_P_WIDE, 16000);
        }
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------- keys --- */

static void push_tap(void)
{
    void *d = eng.deck.state;
    switch (fw.mode) {
    case M_DECK:
        if (deck_ready())
            pd_deck_backspin(d);
        else
            toast("GRAB OR REC");
        break;
    case M_CLOUD:
        cloud_freeze(!fw.frozen && !fw.grab_wait);
        fw.grab_wait = fw.grab_wait && !fw.frozen;
        break;
    case M_ECHO:
        fw.settled = 0;
        echo_settle();                                       /* a tap: on the beat now */
        toast("ON THE BEAT");
        break;
    case M_MORPH:
        fw.dry = (uint8_t)!fw.dry;
        morph_apply();
        break;
    case M_SLICE:
        slice_loop();                                        /* a tap: cut again (after an overdub) */
        toast("RESLICED");
        break;
    default:
        break;
    }
}

static void push_hold(int on)
{
    void *d = eng.deck.state;
    switch (fw.mode) {
    case M_DECK:
        pd_deck_scratch(d, on);
        break;
    case M_ECHO:
        fw.throw_on = (uint8_t)on;
        if (punch())
            pd_punch_echo_fb(punch(), on ? 36000 : 18022);
        break;
    case M_MORPH:
        fw.full = (uint8_t)on;
        morph_apply();
        break;
    case M_SLICE:
        if (on) {
            fw.ratchet = 1;
            pd_deck_ratchet(d, 16);
        } else {
            fw.ratchet = 0;
            pd_deck_ratchet(d, 0);
            if (fw.vari_on) {
                fw.vari_on = 0;
                pd_deck_vari(d, 0, 4096);
            }
        }
        break;
    default:
        break;
    }
}

/* the wheel turned with PUSH held */
static void push_spin(int32_t det)
{
    void *d = eng.deck.state;
    switch (fw.mode) {
    case M_DECK: {
        int32_t t = (int32_t)pd_deck_get_technique(d) + det;
        pd_deck_technique(d, (unsigned)(((t % PD_TECHS) + PD_TECHS) % PD_TECHS));
        break;
    }
    case M_CLOUD:
        fw.cloud_semi = (int8_t)clampi(fw.cloud_semi + det, -12, 12);
        deck_pitch(fw.cloud_semi);
        break;
    case M_ECHO:                                             /* the throw goes on; the time still whips */
        fw.echo_amt = clampi(fw.echo_amt + det * (300 + fw.speed * 24), 0, 32767);
        p_amt(PD_P_ECHO, fw.echo_amt);
        fw.settled = 0;
        break;
    case M_MORPH:
        fw.scene_acc += det;
        if (fw.scene_acc >= 2 || fw.scene_acc <= -2) {
            fw.scene = (uint8_t)((fw.scene + S_COUNT + (fw.scene_acc > 0 ? 1u : S_COUNT - 1u)) % S_COUNT);
            fw.scene_acc = 0;
            fw.full = 0;
            morph_apply();
            toast(SCENE[fw.scene]);
        }
        break;
    case M_SLICE:
        if (!fw.vari_on) {
            fw.vari_on = 1;
            fw.vari = 4096;
            fw.ratchet = 0;
            pd_deck_ratchet(d, 0);
        }
        fw.vari = clampi(fw.vari + det * 205, -8192, 8192);   /* 0.05x a click */
        pd_deck_vari(d, 1, fw.vari);
        break;
    default:
        break;
    }
}

/* the wheel turned with HOME held */
static void home_spin(int32_t det)
{
    switch (fw.mode) {
    case M_DECK:
        fw.deck_semi = (int8_t)clampi(fw.deck_semi + det, -12, 12);
        deck_pitch(fw.deck_semi);
        break;
    case M_CLOUD:
        fw.cloud_space = clampi(fw.cloud_space + det * 900, 0, 32767);
        p_amt(PD_P_REVERB, fw.cloud_space);
        p_on(PD_P_REVERB, fw.cloud_space > 0);
        break;
    case M_ECHO:
        fw.space = clampi(fw.space + det * 900, 0, 32767);
        p_amt(PD_P_REVERB, fw.space);
        p_on(PD_P_REVERB, fw.space > 0);
        break;
    default:
        break;
    }
}

/* the wheel turned, nothing held */
static void spin(int32_t det)
{
    void *d = eng.deck.state;
    switch (fw.mode) {
    case M_DECK:
        pd_deck_jog(d, det);
        break;
    case M_CLOUD:
        if (!fw.frozen && deck_ready())
            cloud_freeze(1);                                 /* a turn on a live loop: frozen where it is */
        pd_deck_jog(d, det);
        break;
    case M_ECHO:
        fw.echo_amt = clampi(fw.echo_amt + det * (300 + fw.speed * 24), 0, 32767);
        p_amt(PD_P_ECHO, fw.echo_amt);
        fw.settled = 0;
        break;
    case M_MORPH: {
        int32_t lo = fw.scene == S_DJ ? -32767 : 0;
        int32_t step = 500 + fw.speed * 30;
        int32_t v = fw.morph[fw.scene], nv = clampi(v + det * step, lo, 32767);
        if (fw.scene == S_DJ && ((v < 0 && nv > 0) || (v > 0 && nv < 0)))
            nv = 0;                                          /* a stop at the middle: dry */
        fw.morph[fw.scene] = nv;
        if (fw.dry) {
            fw.dry = 0;
        }
        morph_apply();
        break;
    }
    case M_SLICE:
        if (fw.sliced_len != pd_looper_length(eng.looper.state))
            slice_loop();
        pd_deck_slice_hit(d, det);
        break;
    default:
        break;
    }
}

/* the drawer: a row's value moved */
static void drawer_adjust(int32_t det)
{
    int dir = det > 0 ? 1 : -1;
    switch (fw.drow) {
    case D_AMP:
        fw.amp_model = (uint8_t)clampi(fw.amp_model + dir, 0, PD_AMP_MODELS - 1);
        node_set(&amp, PD_AMP_MODEL, fw.amp_model);
        break;
    case D_SKR:
        fw.skr_db = (uint8_t)clampi(fw.skr_db + dir, 0, 6);
        pd_deck_boost(eng.deck.state, fw.skr_db);
        break;
    case D_WEAR:
        fw.wear = dir > 0;
        pd_looper_wear(eng.looper.state, fw.wear);
        break;
    case D_EVOLVE:
        fw.evolve = dir > 0;
        pd_looper_evolve(eng.looper.state, fw.evolve, beat_len() / 2u);
        break;
    case D_DROP:
        fw.drop = dir > 0;
        node_set(&eng.deck, PD_DECK_DROP, fw.drop ? 32767 : 0);
        break;
    case D_TEMPO:
        if (!fw.clk_lock && (fw.loop_bars || pd_looper_state(eng.looper.state) == PD_LOOP_EMPTY))
            fw.bpm10 = (uint32_t)clampi((int32_t)fw.bpm10 + det * 10, 600, 2000);
        break;
    case D_LOOPLEN:
        fw.loop_bars = (uint8_t)clampi((int32_t)fw.loop_bars + dir, 0, 2);
        break;
    case D_DEMO:
        fw.demo = dir > 0;
        drum.step = 0;
        drum.step_left = 0;
        break;
    case D_GAIN:
        fw.gain = clampi(fw.gain + det * 256, 1024, 32767);
        node_set(&eng.buffer, PD_IN_GAIN, fw.gain);
        break;
    case D_LOOK:
        fw.look ^= 1u;
        ui_redraw_all();
        break;
    case D_COLOR: {
        fw.color = (uint8_t)((fw.color + NCOLORS + (unsigned)(dir > 0 ? 1 : NCOLORS - 1)) % NCOLORS);
        for (uint32_t i = 0; i < ui_palette_count(); i++) {
            const char *n = ui_palette_name(i), *c = COLOR_NAME[fw.color];
            while (*n && *n == *c)
                n++, c++;
            if (!*n && !*c) {
                ui_palette(i);
                ui_redraw_all();
                break;
            }
        }
        break;
    }
    default:
        break;
    }
}

static void looper_keys(uint8_t pressed, uint8_t released, uint8_t down, uint32_t now)
{
    if (pressed & APP_K_LOOP) {                              /* VOL+: record, close, overdub, play (on the press) */
        int st = pd_looper_state(eng.looper.state);
        if (st == PD_LOOP_EMPTY && !pd_looper_armed(eng.looper.state) && fw.loop_bars) {
            uint32_t bar = beat_len() * 4u, target = bar * fw.loop_bars, delay = 0;
            if (fw.clk_lock && fw.clk_beat_s && bar) {
                uint32_t el = (clock_s - fw.clk_bar_t0) % bar;
                delay = el < PD_BLOCK * 2u ? 0u : (bar - el);
            }
            pd_looper_arm(eng.looper.state, target, delay);
            toast(delay ? "ARMED" : fw.loop_bars == 2u ? "REC 2 BARS" : "REC 1 BAR");
        } else {
            pd_looper_press(eng.looper.state);
        }
    }
    if (pressed & APP_K_STOP) {                              /* VOL-: a sounding tape stops at once */
        int st = pd_looper_state(eng.looper.state);
        k.stop_t0 = now;
        k.stop_held = 0;
        k.stop_acted = pd_looper_armed(eng.looper.state) || st == PD_LOOP_RECORD || st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB;
        if (k.stop_acted)
            pd_looper_stop(eng.looper.state);
    }
    if ((down & APP_K_STOP) && !k.stop_held && now - k.stop_t0 >= CLEAR_MS) {
        k.stop_held = 1;                                     /* held 2 s: clear */
        mode_leave();
        pd_looper_clear(eng.looper.state);
        mode_enter();
        toast("CLEARED");
    }
    if ((released & APP_K_STOP) && !k.stop_acted && !k.stop_held && pd_looper_state(eng.looper.state) == PD_LOOP_STOP)
        pd_looper_press(eng.looper.state);                   /* stopped: a tap plays from the top */
}

void app_keys(uint8_t down, uint32_t now)
{
    uint8_t pressed = down & (uint8_t)~k.down, released = k.down & (uint8_t)~down;
    frame_now = now;
    if (down) {
        fw.touch_t = now;
        if (pressed)
            fw.intro_on = 0;                                 /* any key: the show is over */
    }
    looper_keys(pressed, released, down, now);

    /* HOME: tap = GRAB (in the drawer: close it), held = the drawer; with PUSH = brake, with the wheel = a trim */
    if (pressed & APP_K_HOME) {
        k.home_t0 = now;
        k.home_used = 0;
    }
    if ((down & APP_K_HOME) && !k.home_used && now - k.home_t0 >= DRAWER_MS) {
        k.home_used = 1;
        fw.drawer = (uint8_t)!fw.drawer;
        ui_redraw_all();
    }
    if ((released & APP_K_HOME) && !k.home_used) {
        if (fw.drawer) {
            fw.drawer = 0;
            ui_redraw_all();
        } else {
            mode_leave();
            if (!grab_now())
                toast("GRABBED");
            else
                toast("NOTHING YET");
            mode_enter();
        }
    }

    if (fw.drawer) {                                         /* the drawer: < > the row */
        if (pressed & APP_K_UP)
            fw.drow = (uint8_t)((fw.drow + D_ROWS - 1u) % D_ROWS);
        if (pressed & APP_K_DN)
            fw.drow = (uint8_t)((fw.drow + 1u) % D_ROWS);
        k.down = down;
        return;
    }

    /* PUSH: tap, hold, hold + spin; with HOME held: the brake (DECK) */
    if (pressed & APP_K_SEL) {
        k.push_t0 = now;
        k.push_hold = 0;
        k.push_used = 0;
        if (down & APP_K_HOME) {
            k.home_used = 1;
            k.push_used = 1;
            if (fw.mode == M_DECK && deck_ready())
                pd_deck_brake(eng.deck.state);
        }
    }
    if ((down & APP_K_SEL) && !k.push_used && !k.push_hold && now - k.push_t0 >= HOLD_MS) {
        k.push_hold = 1;
        push_hold(1);
    }
    if (released & APP_K_SEL) {
        if (k.push_hold)
            push_hold(0);
        else if (!k.push_used)
            push_tap();
        k.push_hold = 0;
    }

    /* < >: the mode (DECK with PUSH held: the technique) */
    if (pressed & (APP_K_UP | APP_K_DN)) {
        int dir = pressed & APP_K_DN ? 1 : -1;
        if ((down & APP_K_SEL) && fw.mode == M_DECK) {
            push_spin(dir);
            if (!k.push_hold) {
                k.push_hold = 1;
                push_hold(1);
            }
        } else
            mode_go(dir);
    }
    k.down = down;
}

void app_master_step(int dir)
{
    fw.master = clampi(fw.master + dir * 1024, 0, 32767);
    eng.master = fw.master;
}

void app_knob(int32_t det, uint32_t now)
{
    uint32_t dt = now - fw.turn_t;
    int32_t a = det < 0 ? -det : det, inst = (int32_t)((uint32_t)a * 1000u / (dt < 8u ? 8u : dt));
    frame_now = now;
    fw.wangle = (uint16_t)(fw.wangle + det * (int32_t)(65536u / WHEEL_DETENTS));
    fw.dir = (int8_t)(det > 0 ? 1 : -1);
    fw.touch_t = now;
    fw.intro_on = 0;
    if (inst > fw.speed)
        fw.speed = (fw.speed + inst * 3) / 4;
    fw.turn_t = now;
    if (fw.drawer) {
        drawer_adjust(det);
        return;
    }
    if (k.down & APP_K_HOME) {
        k.home_used = 1;
        home_spin(det);
        return;
    }
    if (k.down & APP_K_SEL) {
        k.push_used = 1;                                     /* a turn with PUSH held: not a tap */
        if (!k.push_hold && fw.mode != M_DECK && fw.mode != M_SLICE) {
            /* (DECK and SLICE: the hold itself plays; elsewhere the hold + spin is its own gesture) */
        }
        if (!k.push_hold && (fw.mode == M_DECK || fw.mode == M_MORPH || fw.mode == M_ECHO)) {
            k.push_hold = 1;
            push_hold(1);
        }
        if (!k.push_hold)
            k.push_hold = 1;
        push_spin(det);
        return;
    }
    spin(det);
}

void app_power(int32_t level, int usb) { mdl.batt = (uint8_t)(usb ? 4 : level < 0 ? 0xFF : level > 3 ? 3 : level); }

void app_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    (void)d1;
    (void)d2;
    if (st == 0xFAu) {                                       /* MIDI Start: bar phase to 0 */
        fw.clk_run = 1;
        fw.clk_tick = 0;
        fw.clk_beat_t0 = fw.clk_bar_t0 = fw.clk_last_s = clock_s;
        return;
    }
    if (st == 0xFBu) {                                       /* MIDI Continue */
        fw.clk_run = 1;
        fw.clk_last_s = clock_s;
        return;
    }
    if (st == 0xFCu) {                                       /* MIDI Stop */
        fw.clk_run = 0;
        return;
    }
    if (st == 0xF8u) {                                       /* MIDI Clock (24 PPQN) */
        uint32_t now_s = clock_s;
        if (!fw.clk_lock && (!fw.clk_last_s || now_s - fw.clk_last_s > (uint32_t)PD_FS * 2u)) {
            fw.clk_tick = 0;
            fw.clk_beat_t0 = fw.clk_bar_t0 = now_s;
        }
        fw.clk_last_s = now_s;
        if (fw.clk_tick % 24u == 0u && fw.clk_beat_t0 && now_s > fw.clk_beat_t0) {
            uint32_t dt = now_s - fw.clk_beat_t0;
            if (dt >= 8824u && dt <= 52942u) {               /* 50 .. 300 BPM */
                fw.clk_beat_s = fw.clk_beat_s ? (fw.clk_beat_s * 3u + dt) / 4u : dt;
                fw.clk_lock = 1;
                fw.bpm10 = (uint32_t)PD_FS * 600u / fw.clk_beat_s;
                if (fw.bpm10 < 500u) fw.bpm10 = 500u;
                if (fw.bpm10 > 3000u) fw.bpm10 = 3000u;
                pd_deck_set_beat(eng.deck.state, fw.clk_beat_s);
                if (fw.evolve)
                    pd_looper_evolve(eng.looper.state, 1, fw.clk_beat_s / 2u);
            }
            fw.clk_beat_t0 = now_s;
        }
        if (fw.clk_tick == 0u)
            fw.clk_bar_t0 = now_s;
        fw.clk_tick = (uint8_t)((fw.clk_tick + 1u) % 96u);
    }
}
int app_led_next(uint8_t *cc, uint8_t *val)
{
    (void)cc;
    (void)val;
    return 0;
}
void app_led_refresh(void) {}

/* -------------------------------------------------------------- audio --- */

static void metro_block(int16_t *out, unsigned n)
{
    pd_sample c[PD_BLOCK];
    int st = pd_looper_state(eng.looper.state);
    uint32_t len = fw.loop_len, beats = fw.loop_beats;
    if (fw.clk_lock && fw.clk_beat_s) {
        pd_metro_follow(&metro, clock_s - fw.clk_bar_t0, fw.clk_beat_s);
        metro_following = 1;
    } else if ((st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB) && len && beats && len / beats) {
        uint32_t l, pos, cap;
        pd_looper_peek(eng.looper.state, &l, &pos, &cap);
        pd_metro_follow(&metro, pos, len / beats);
        metro_following = 1;
    } else if (metro_following || fw.bpm10 != metro_bpm10) {
        metro_following = 0;
        metro_bpm10 = fw.bpm10;
        pd_metro_tempo(&metro, metro_bpm10);
    }
    pd_metro_process(&metro, c, n);
    if (metro.on)
        for (unsigned i = 0; i < n; i++)
            out[2 * i] = out[2 * i + 1] = (int16_t)pd_sat16(out[2 * i] + c[i]);
}

void app_audio(const int16_t *in, int16_t *out, unsigned frames)
{
    uint32_t pi = 0, po = 0;
    int16_t mix[PD_BLOCK];
    while (frames) {
        unsigned n = frames < PD_BLOCK ? frames : PD_BLOCK, i;
        const int16_t *src = in;
        if (fw.demo) {                                       /* the demo beat, as if it came in */
            for (i = 0; i < n; i++)
                mix[i] = (int16_t)pd_sat16((in ? in[i] : 0) + drum_tick());
            src = mix;
        }
        pd_engine_process(&eng, src, out, n);
        metro_block(out, n);
        for (i = 0; i < n; i++) {
            uint32_t a = (uint32_t)(src ? (src[i] < 0 ? -src[i] : src[i]) : 0);
            uint32_t b = (uint32_t)(out[2 * i] < 0 ? -out[2 * i] : out[2 * i]);
            if (a > pi) pi = a;
            if (b > po) po = b;
        }
        clock_s += n;
        if (in)
            in += n;
        out += 2 * n;
        frames -= n;
    }
    if (pi > peak_in) peak_in = (uint16_t)(pi > 32767u ? 32767u : pi);
    if (po > peak_out) peak_out = (uint16_t)(po > 32767u ? 32767u : po);
}

/* -------------------------------------------------------------- model --- */

static uint32_t frac16(uint32_t a, uint32_t b)
{
    unsigned s = 0;
    if (!b)
        return 0;
    while ((b >> s) > 0xFFFFu)
        s++;
    a >>= s;
    b >>= s;
    return a >= b ? 65535u : (a << 16) / b;
}

static void fill_loop(void)
{
    uint32_t len, pos, cap, span, b;
    const uint8_t *pk = pd_looper_peek(eng.looper.state, &len, &pos, &cap);
    int st = pd_looper_state(eng.looper.state);
    mdl.loop_state = (uint8_t)st;
    mdl.loop_len_ms = len * 1000u / PD_FS;
    mdl.loop_cap_ms = cap * 1000u / PD_FS;
    mdl.loop_level = 32767;
    span = st == PD_LOOP_RECORD ? cap : len;
    mdl.loop_pos = (uint16_t)frac16(pos, span);
    mdl.wave_n = st == PD_LOOP_EMPTY || !span ? 0 : (uint16_t)(len * UI_WAVE / span);
    for (b = 0; b < mdl.wave_n; b++) {
        uint32_t a = b * span / UI_WAVE / PD_LOOPER_BLOCK, j, m = 0;
        uint32_t e = ((b + 1u) * span / UI_WAVE + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK;
        if (e > (len + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK)
            e = (len + PD_LOOPER_BLOCK - 1u) / PD_LOOPER_BLOCK;
        for (j = a; j < e; j++)
            if (pk[j] > m)
                m = pk[j];
        mdl.wave[b] = (uint8_t)m;
    }
}

static void fill_tempo(void)
{
    uint32_t len, pos, cap;
    int st = pd_looper_state(eng.looper.state);
    pd_looper_peek(eng.looper.state, &len, &pos, &cap);
    if (st != PD_LOOP_EMPTY && st != PD_LOOP_RECORD && len && len != fw.loop_len && !pd_looper_grabbing(eng.looper.state)) {
        uint32_t n = 1;
        while (n < 64u && n * 600u * PD_FS / len < 700u)
            n <<= 1;
        fw.loop_len = len;
        fw.loop_beats = n;
        if (!fw.clk_lock && !fw.loop_bars)
            fw.bpm10 = n * 600u * PD_FS / len;
        pd_deck_set_beat(eng.deck.state, fw.clk_lock && fw.clk_beat_s ? fw.clk_beat_s : (fw.loop_bars ? beat_len() : len / n));
        if (fw.evolve)
            pd_looper_evolve(eng.looper.state, 1, beat_len() / 2u);
        if (fw.mode == M_SLICE)
            slice_loop();
    }
    if (st == PD_LOOP_EMPTY)
        fw.loop_len = 0;
    mdl.bpm10 = (uint16_t)fw.bpm10;
    mdl.beat = metro.beat;
    mdl.beat_frac = pd_metro_frac(&metro);
    mdl.beats = metro.beats;
    mdl.metro_on = metro.on;
}

static void hint(unsigned i, uint8_t key, const char *w)
{
    mdl.whint_key[i] = key;
    mdl.whint[i] = w;
}

static void fill_wheel(uint32_t now)
{
    pd_deck_info di;
    char *v = mdl.wvalue;
    int ready = deck_ready();
    pd_deck_get_info(eng.deck.state, &di);
    mdl.page = UI_PAGE_WHEEL;
    mdl.wmode = fw.mode;
    mdl.wflags = 0;
    mdl.wlabel = 0;
    mdl.wnote = 0;
    v[0] = 0;
    mdl.wangle = fw.wangle;
    mdl.wspeed = clampi(fw.speed * 4, 0, 255);
    mdl.wphase = (uint16_t)(now * 40u);
    mdl.wgauge = 0;
    if ((k.down & APP_K_SEL) || fw.speed > 2)
        mdl.wflags |= UI_WF_HOT;
    if (fw.clk_lock)
        mdl.wflags |= UI_WF_CLK;
    if (pd_looper_armed(eng.looper.state))
        mdl.wflags |= UI_WF_ARM;
    hint(0, UI_KEY_SEL, 0);
    hint(1, UI_KEY_HOME, "GRAB");
    switch (fw.mode) {
    case M_DECK: {
        static const char *const WORD[PD_DK_MODES] = { "", "CUT", "HAND", "", "THROW", "BACKSPIN", "BRAKE", "FREEZE",
                                                       "MOTOR", "WAIT", "GRAIN", "REV", "HALF", "CHOP", "RISER", "SLICE",
                                                       "VARI" };
        mdl.wlabel = "TECHNIQUE";
        put_s(v, PD_TECH_NAME[pd_deck_get_technique(eng.deck.state)]);
        mdl.wnote = di.mode == PD_DK_SCR ? PD_TECH_NAME[di.tech] : WORD[di.mode < PD_DK_MODES ? di.mode : 0];
        if (!mdl.wnote[0])
            mdl.wnote = fw.deck_semi ? 0 : "33 RPM";
        if (fw.deck_semi && (!mdl.wnote || !mdl.wnote[0])) {
            static char st[8];
            put_s(put_i(st, fw.deck_semi), " ST");
            mdl.wnote = st;
        }
        if (di.mode != PD_DK_OFF && di.mode != PD_DK_WAIT)
            mdl.wflags |= UI_WF_LIT | UI_WF_HOT;
        if (di.len)                                          /* the record turns as the needle moves through it */
            mdl.wangle = (uint16_t)(UI_WHEEL_NEEDLE - frac16(di.pos, di.len));
        hint(0, UI_KEY_SEL, "CUTS");
        break;
    }
    case M_CLOUD:
        mdl.wlabel = "PITCH";
        put_s(put_i(v, fw.cloud_semi), " ST");
        mdl.wnote = fw.frozen ? "FROZEN" : fw.grab_wait ? "GRABBING" : "TAP: FREEZE";
        if (fw.frozen) {
            mdl.wflags |= UI_WF_LIT;
            if (di.len)
                mdl.wangle = (uint16_t)(UI_WHEEL_NEEDLE - frac16(di.pos, di.len));
        }
        hint(0, UI_KEY_SEL, fw.frozen ? "MELT" : "FREEZE");
        break;
    case M_ECHO:
        mdl.wlabel = "TIME";
        put_s(put_u(v, echo_ms()), " MS");
        mdl.wnote = fw.throw_on ? "DUB THROW" : fw.space ? "SPACE" : fw.settled ? "ON THE BEAT" : 0;
        mdl.wgauge = fw.echo_amt;
        mdl.wphase = (uint16_t)(clock_s * (uint32_t)(9 + fw.echo_amt / 1400) / (echo_ms() * 44u / 1000u + 1u) * 12u);
        if (fw.throw_on)
            mdl.wflags |= UI_WF_LIT;
        hint(0, UI_KEY_SEL, "THROW");
        break;
    case M_MORPH: {
        int32_t m = fw.morph[fw.scene];
        mdl.wlabel = SCENE[fw.scene];
        if (fw.dry)
            put_s(v, "DRY");
        else if (fw.scene == S_DJ)
            put_s(put_u(put_s(v, m < -1200 ? "LP " : m > 1200 ? "HP " : ""), m < -1200 || m > 1200 ? pct(m) : 0u),
                  m < -1200 || m > 1200 ? "%" : "");
        else if (fw.scene == S_TALK) {
            static const char *const VOW[5] = { "U", "O", "A", "E", "I" };
            put_s(v, VOW[clampi(m * 5 / 32768, 0, 4)]);
        } else if (fw.scene == S_WAH)
            pd_punch_value_text(PD_P_WAH, m, v);
        else
            put_s(put_u(v, pct(m)), "%");
        if (fw.scene == S_DJ && !fw.dry && m >= -1200 && m <= 1200)
            put_s(v, "CENTER");
        mdl.wnote = fw.dry ? "BYPASS" : fw.full ? "FULL" : 0;
        mdl.wgauge = fw.full ? (fw.scene == S_DJ && m < 0 ? -32767 : 32767) : m;
        if (fw.scene == S_DJ)
            mdl.wflags |= UI_WF_BIPOLAR;
        if (fw.dry)
            mdl.wflags |= UI_WF_DRY;
        if (fw.full)
            mdl.wflags |= UI_WF_LIT;
        hint(0, UI_KEY_SEL, fw.dry ? "WET" : "DRY");
        break;
    }
    case M_SLICE: {
        mdl.wlabel = "SLICE";
        mdl.wslice = di.slice;
        mdl.wnslice = di.nslice;
        put_s(put_u(put_s(put_u(v, di.nslice ? di.slice + 1u : 0u), "/"), di.nslice), "");
        if (fw.vari_on) {
            static char vs[12];
            int32_t x100 = fw.vari * 100 / 4096;
            char *p = put_s(vs, x100 < 0 ? "-" : "");
            x100 = x100 < 0 ? -x100 : x100;
            p = put_u(p, (uint32_t)x100 / 100u);
            *p++ = '.';
            *p++ = (char)('0' + (x100 / 10) % 10);
            *p++ = (char)('0' + x100 % 10);
            put_s(p, "X");
            mdl.wnote = vs;
        } else
            mdl.wnote = fw.ratchet ? "RATCHET" : di.mode == PD_DK_SLICE ? "CUTTING" : 0;
        if (di.mode == PD_DK_SLICE || di.mode == PD_DK_VARI)
            mdl.wflags |= UI_WF_LIT;
        mdl.wangle = (uint16_t)(UI_WHEEL_NEEDLE - di.slice * (65536u / (di.nslice ? di.nslice : 16u)) - (32768u / (di.nslice ? di.nslice : 16u)));
        hint(0, UI_KEY_SEL, "RATCHET");
        break;
    }
    default:
        break;
    }
    if (!ready && fw.mode != M_ECHO && fw.mode != M_MORPH) {
        hint(0, UI_KEY_LOOP, "REC");
        if (pd_looper_armed(eng.looper.state))
            mdl.wnote = "ARMED";
        else if (!fw.grab_wait)
            mdl.wnote = "NO LOOP";
    }
}

static void fill_drawer(void)
{
    unsigned i;
    mdl.page = UI_PAGE_LIST;
    mdl.title = "DRAWER";
    mdl.title_icon = 0;
    mdl.head_slot = 0;
    mdl.graph = UI_G_NONE;
    mdl.nrows = D_ROWS;
    mdl.focus = fw.drow;
    mdl.nhints = 0;
    for (i = 0; i < D_ROWS; i++) {
        ui_row_t *r = &mdl.rows[i];
        r->label = DRAWER_LABEL[i];
        r->bar = -1;
        r->dim = 0;
        r->icon = 0;
        r->vicon = 0;
        r->kind = UI_ROW_VALUE;
        r->value[0] = 0;
    }
    put_s(mdl.rows[D_AMP].value, AMP_NAME[fw.amp_model]);
    put_s(put_u(put_s(mdl.rows[D_SKR].value, "+"), fw.skr_db), " DB");
    mdl.rows[D_SKR].bar = (int32_t)(fw.skr_db * 32767u / 6u);
    put_s(mdl.rows[D_WEAR].value, fw.wear ? "ON" : "OFF");
    mdl.rows[D_WEAR].kind = UI_ROW_SWITCH;
    put_s(mdl.rows[D_EVOLVE].value, fw.evolve ? "ON" : "OFF");
    mdl.rows[D_EVOLVE].kind = UI_ROW_SWITCH;
    put_s(mdl.rows[D_DROP].value, fw.drop ? "FREE" : "GRID");
    put_s(put_u(mdl.rows[D_TEMPO].value, (fw.bpm10 + 5u) / 10u), fw.clk_lock ? " CLK" : " BPM");
    mdl.rows[D_TEMPO].dim = fw.clk_lock || (!fw.loop_bars && pd_looper_state(eng.looper.state) != PD_LOOP_EMPTY);
    put_s(mdl.rows[D_LOOPLEN].value, LOOPLEN_NAME[fw.loop_bars]);
    put_s(mdl.rows[D_DEMO].value, fw.demo ? "ON" : "OFF");
    mdl.rows[D_DEMO].kind = UI_ROW_SWITCH;
    {
        char *p = put_u(mdl.rows[D_GAIN].value, (uint32_t)fw.gain / 4096u);
        *p++ = '.';
        *p++ = (char)('0' + ((uint32_t)fw.gain % 4096u) * 10u / 4096u);
        put_s(p, "X");
    }
    put_s(mdl.rows[D_LOOK].value, LOOK_NAME[fw.look & 1u]);
    put_s(mdl.rows[D_COLOR].value, COLOR_NAME[fw.color]);
    mdl.rows[D_COLOR].kind = UI_ROW_COLOR;
    put_s(mdl.rows[D_VERSION].value, PENDEL_VERSION);
    mdl.rows[D_VERSION].dim = 1;
}

/* the frame: what the audio side did since the last one, the modes' own timing, the screen */
void app_frame(uint32_t now)
{
    frame_now = now;
    if (fw.clk_lock && clock_s - fw.clk_last_s > (uint32_t)PD_FS * 3u / 2u) {
        fw.clk_lock = fw.clk_run = 0;
        fw.clk_beat_s = 0;
    }
    fill_loop();
    fill_tempo();
    {   /* a hit in the sound: the frame's peak well over its running level */
        uint32_t p = peak_out;
        mdl.wpulse = 0;
        if (p > 5000u && p * 2u > fw.level_avg * 3u && now - fw.hit_t > 110u) {
            mdl.wpulse = (uint8_t)(p > 32000u ? 255u : p * 255u / 32000u);
            fw.hit_t = now;
        }
        fw.level_avg = (fw.level_avg * 7u + p) / 8u;
    }
    mdl.in_level = peak_in > mdl.in_level ? peak_in : (uint16_t)(mdl.in_level - (mdl.in_level >> 3));
    mdl.out_level = peak_out > mdl.out_level ? peak_out : (uint16_t)(mdl.out_level - (mdl.out_level >> 3));
    peak_in = peak_out = 0;
    mdl.master = (uint16_t)fw.master;
    if (now - fw.turn_t > 60u)                               /* the wheel's speed falls when it is still */
        fw.speed -= (fw.speed >> 2) + (fw.speed > 0);

    /* CLOUD: the grab came in, so freeze it; a hard flick throws grains into the shimmer */
    if (fw.mode == M_CLOUD) {
        if (fw.grab_wait && deck_ready()) {
            fw.grab_wait = 0;
            cloud_freeze(1);
        }
        if (fw.frozen && punch()) {
            if (fw.speed > FLICK && !fw.shimmer) {
                fw.shimmer = 1;
                pd_punch_hold(punch(), PD_P_SHIMMER, PD_PH_UNIT, 1);
            }
            if (fw.shimmer)
                pd_punch_drive(punch(), PD_P_SHIMMER, clampi(fw.speed * 500, 6000, 32767));
            if (fw.shimmer && fw.speed < FLICK / 3) {
                fw.shimmer = 0;
                pd_punch_hold(punch(), PD_P_SHIMMER, PD_PH_UNIT, 0);   /* (its tail rings on) */
            }
        }
    }
    /* ECHO: the wheel let go of, the time settles on the beat */
    if (fw.mode == M_ECHO && !fw.settled && !fw.throw_on && now - fw.turn_t > ECHO_SETTLE_MS)
        echo_settle();

    mdl.batt = mdl.batt;
    mdl.hold_to = 0;
    if ((k.down & APP_K_STOP) && !k.stop_held && pd_looper_state(eng.looper.state) != PD_LOOP_EMPTY
        && now - k.stop_t0 > 300u) {
        mdl.hold_to = "CLEAR";
        mdl.hold_frac = (uint8_t)clampi((int32_t)((now - k.stop_t0) * 255u / CLEAR_MS), 0, 255);
    } else if ((k.down & APP_K_HOME) && !k.home_used && now - k.home_t0 > 200u) {
        mdl.hold_to = fw.drawer ? "CLOSE" : "DRAWER";
        mdl.hold_frac = (uint8_t)clampi((int32_t)((now - k.home_t0) * 255u / DRAWER_MS), 0, 255);
    }
    if (fw.drawer)
        fill_drawer();
    else
        fill_wheel(now);
    if (!fw.intro_t)
        fw.intro_t = now ? now : 1u;
    mdl.wlook = (fw.look & 1u) == 0u;                       /* ORBIT first */
    mdl.wintro = 0;
    if (fw.intro_on && now - fw.intro_t < INTRO_MS)
        mdl.wintro = (uint8_t)(1u + (now - fw.intro_t) * 254u / INTRO_MS);
    else
        fw.intro_on = 0;
    mdl.widle = now - fw.touch_t > IDLE_MS && !fw.intro_on;
    mdl.wdir = fw.dir ? fw.dir : 1;
    {   /* the tachometer: the wheel's own turns a minute; DECK at rest, the platter's 33 */
        uint32_t rpm10 = (uint32_t)fw.speed * 600u / WHEEL_DETENTS;
        mdl.wrpm10 = (uint16_t)(fw.mode == M_DECK && rpm10 < 20u ? 333u : rpm10);
    }
    mdl.toast = fw.toast && now - fw.toast_t < TOAST_MS ? fw.toast : NULL;
    if (fw.drawer && mdl.toast)
        mdl.toast = NULL;
    ui_draw(&mdl);
}

const ui_model_t *app_model(void) { return &mdl; }

/* --------------------------------------------------------------- init --- */

static void zero(void *p, unsigned n)
{
    uint8_t *b = p;
    while (n--)
        *b++ = 0;
}

void app_init(uint32_t palette)
{
    uint32_t i;
    (void)palette;
    zero(&eng, sizeof eng);
    zero(&fw, sizeof fw);
    zero(&k, sizeof k);
    zero(&mdl, sizeof mdl);
    zero(&drum, sizeof drum);
    drum.rng = 0x2545F491u;
    pd_metro_init(&metro);
    metro_bpm10 = 0;
    metro_following = 0;
    clock_s = 0;
    pd_arena_init(&arena, pool, sizeof pool);
    pd_engine_init(&eng, &arena, PD_FS);
    pd_engine_select(&eng, PD_SRC_INPUT);
    fw.gain = 4096;
    node_set(&eng.buffer, PD_IN_GAIN, fw.gain);
    node_set(&eng.buffer, PD_IN_GATE, 0);
    node_set(&eng.buffer, PD_IN_LOWCUT, 0);
    {   /* the amp: the rack's one slot, OFF (a sampler's line is the record), a push away in the drawer */
        int s = pd_rack_add(&eng.fx, &arena, &PD_FX_AMP, PD_FS);
        if (s >= 0) {
            amp = eng.fx.slot[s].node;
            node_set(&amp, PD_AMP_GAIN, 12000);
            node_set(&amp, PD_AMP_BASS, 16384);
            node_set(&amp, PD_AMP_MID, 16384);
            node_set(&amp, PD_AMP_TREBLE, 16384);
            node_set(&amp, PD_AMP_LEVEL, 16384);
            node_set(&amp, PD_AMP_CAB, 1);
            node_set(&amp, PD_AMP_MODEL, PD_AMP_OFF);
        }
    }
    if (pd_node_make(&eng.punch, &arena, &PD_PUNCH, PD_FS))
        eng.punch.dsp = NULL;
    fw.skr_db = 3;                                           /* scratches just over the loop (they lose 1..4 dB) */
    pd_deck_boost(eng.deck.state, fw.skr_db);
    pd_looper_roll(eng.looper.state, 1);                     /* GRAB: the rolling half */
    fw.master = eng.master = 26214;
    fw.bpm10 = 900;                                          /* the demo beat's boom bap, until a loop or clock sets it */
    fw.cloud_space = 12000;                                  /* subtle lush stereo hall in CLOUD (HOME+spin adjusts) */
    fw.echo_amt = 16000;
    fw.morph[S_DJ] = 0;
    fw.morph[S_MELT] = 18000;
    fw.morph[S_CRYSTAL] = 18000;
    fw.morph[S_TALK] = 16384;
    fw.morph[S_JET] = fw.morph[S_CRUSH] = fw.morph[S_RING] = fw.morph[S_SUB] = fw.morph[S_SWIRL] = 16000;
    fw.morph[S_WAH] = 12000;
    fw.mode = M_DECK;
    for (i = 0; i < ui_palette_count(); i++) {               /* PURPLE: the wheel's hub (was ROTOR, the orange one) */
        const char *n = ui_palette_name(i), *c = "PURPLE";
        while (*n && *n == *c)
            n++, c++;
        if (!*n && !*c)
            break;
    }
    fw.intro_on = 1;                                         /* the ignition, at the first frame */
    mdl.batt = 0xFF;
    mdl.palette = (uint8_t)(i < ui_palette_count() ? i : 0u);
    ui_init(mdl.palette);
    mode_enter();
}
