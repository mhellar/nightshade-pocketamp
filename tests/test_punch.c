/* SPDX-License-Identifier: GPL-3.0-only */
/* PUNCH on the host: a 90 BPM MPC-style beat comes in live, the 36 effects are punched in over it.
 *   build/test_punch [WAV_DIR]    checks; with a directory, the renders (punch_tour.wav: every effect for a bar, in
 *                                 bank order; punch_stack.wav: a routine that stacks and latches) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../host/wav.h"
#include "pd_punch.h"

static int fails, checks;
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

static uint8_t pool[200 * 1024];

#define BPM 90
#define BEAT ((unsigned)(PD_FS * 60 / BPM))
#define LOOP (8 * BEAT)

static double frand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (double)(*s >> 8) / 8388608.0 - 1.0; }

/* two bars: kick, snare, hats and a bass line, at about the level an MPC's line out gives the Pocket AMP (-6 dBFS) */
static int16_t beat[LOOP];
static void make_beat(void)
{
    static double b[LOOP];
    uint32_t seed = 11;
    const double fs = PD_FS;
    static const double bass[8] = { 55, 55, 65.4, 55, 49, 49, 73.4, 65.4 };
    for (unsigned k = 0; k < 8; k++) {
        unsigned at = k * BEAT;
        if (k % 4 == 0 || k % 4 == 2 || k == 7)
            for (unsigned i = 0; i < 9000; i++) {
                double t = i / fs, f = 48 + 110 * exp(-t * 30);
                b[at + i] += 0.8 * sin(2 * M_PI * f * t) * exp(-t * 7);
            }
        if (k % 2 == 1)
            for (unsigned i = 0; i < 7000; i++) {
                double t = i / fs;
                b[at + i] += 0.45 * frand(&seed) * exp(-t * 18) + 0.3 * sin(2 * M_PI * 190 * t) * exp(-t * 25);
            }
        for (unsigned h = 0; h < 2; h++)
            for (unsigned i = 0; i < 1500; i++)
                b[at + h * BEAT / 2 + i] += 0.12 * frand(&seed) * exp(-(double)i / fs * 60);
        for (unsigned i = 0; i < BEAT; i++) {
            double t = i / fs, ph = fmod(bass[k] * t, 1.0);
            b[at + i] += 0.25 * (2 * ph - 1) * (1 - exp(-t * 200)) * exp(-t * 3);
        }
    }
    for (unsigned i = 0; i < LOOP; i++)
        beat[i] = (int16_t)lrint(16000 * tanh(b[i]));
}

static pd_node punch;
static uint32_t t_in;                  /* where the beat is */
static pd_wav wav;
static int wav_on;
static double cost_max;

/* n samples through PUNCH; returns the peak; sets *exact if the output was the input on both sides */
static int32_t run(unsigned n, int *exact)
{
    int32_t pk = 0;
    if (exact)
        *exact = 1;
    while (n) {
        unsigned k = n < PD_BLOCK ? n : PD_BLOCK, i;
        pd_sample in[PD_BLOCK], l[PD_BLOCK], r[PD_BLOCK];
        int16_t o[2 * PD_BLOCK];
        for (i = 0; i < k; i++)
            in[i] = beat[(t_in + i) % LOOP];
        clock_t c0 = clock();
        pd_punch_render(punch.state, in, l, r, k);
        double us = (double)(clock() - c0) * 1e6 / CLOCKS_PER_SEC;
        if (us > cost_max)
            cost_max = us;
        for (i = 0; i < k; i++) {
            if (exact && (l[i] != in[i] || r[i] != in[i]))
                *exact = 0;
            int32_t a = l[i] < 0 ? -l[i] : l[i], b = r[i] < 0 ? -r[i] : r[i];
            if (a > pk) pk = a;
            if (b > pk) pk = b;
            o[2 * i] = (int16_t)pd_sat16(l[i]);
            o[2 * i + 1] = (int16_t)pd_sat16(r[i]);
        }
        if (wav_on)
            pd_wav_write(&wav, o, k);
        t_in += k;
        n -= k;
    }
    return pk;
}

/* runs until the output is the input again (all tails over); returns the samples it took, or -1 */
static long settle(unsigned limit)
{
    int ex;
    unsigned n = 0, quiet = 0;
    while (n < limit) {
        run(PD_BLOCK, &ex);
        n += PD_BLOCK;
        quiet = ex ? quiet + PD_BLOCK : 0;
        if (quiet >= 4096u && !pd_punch_active(punch.state))
            return (long)(n - quiet);
    }
    return -1;
}

int main(int argc, char **argv)
{
    pd_arena a;
    const char *dir = argc > 1 ? argv[1] : NULL;
    char path[512], txt[16];
    int ex;
    make_beat();
    pd_arena_init(&a, pool, sizeof pool);
    CHECK(pd_node_make(&punch, &a, &PD_PUNCH, PD_FS) == 0, "made");
    printf("punch: %zu B of memory (state + lines)\n", a.used);
    CHECK(a.used < 150u * 1024u, "%zu B: more than planned", a.used);

    /* nothing on: the input, bit for bit */
    run(PD_FS, &ex);
    CHECK(ex, "bypass is not bit-exact");

    /* every effect alone: held a bar, at its default, its lowest and its highest amount */
    static const int32_t AMT[3] = { -1, 0, PD_PARAM_MAX };
    for (unsigned f = 0; f < PD_PUNCH_FX; f++) {
        for (unsigned v = 0; v < 3; v++) {
            if (AMT[v] >= 0)
                pd_punch_amount(punch.state, f, AMT[v]);
            else
                pd_punch_amount(punch.state, f, PD_PUNCH_DEF[f]);
            pd_punch_hold(punch.state, f, PD_PH_UNIT, 1);
            int32_t pk = run(4 * BEAT, &ex);
            CHECK(!ex || f == PD_P_SCRATCH, "%s at %d: changed nothing", PD_PUNCH_NAME[f], (int)AMT[v]);
            CHECK(pk > 1000 || f == PD_P_SCRATCH, "%s at %d: silent (peak %d)", PD_PUNCH_NAME[f], (int)AMT[v], (int)pk);
            CHECK(pk <= 32767, "%s: peak %d", PD_PUNCH_NAME[f], (int)pk);
            pd_punch_hold(punch.state, f, PD_PH_UNIT, 0);
            long s = settle(60u * PD_FS);
            CHECK(s >= 0, "%s at %d: never let go", PD_PUNCH_NAME[f], (int)AMT[v]);
            if (f < PD_P_ECHO || f > PD_P_SHIMMER) {
                if (f != PD_P_DUB)
                    CHECK(s >= 0 && s <= 2 * PD_BLOCK + 220, "%s: %ld samples to let go (no tail expected)", PD_PUNCH_NAME[f], s);
            }
            if (v == 0) {
                pd_punch_value_text(f, pd_punch_get_amount(punch.state, f), txt);
                printf("  %-10s %-10s tail %5.2f s\n", PD_PUNCH_NAME[f], txt, s < 0 ? -1.0 : (double)s / PD_FS);
            }
        }
        pd_punch_amount(punch.state, f, PD_PUNCH_DEF[f]);
    }

    /* everything at once, latched, then all let go */
    cost_max = 0;
    for (unsigned f = 0; f < PD_PUNCH_FX; f++)
        pd_punch_latch(punch.state, f, 1);
    int32_t pk = run(8 * BEAT, NULL);
    CHECK(pk <= 32767, "all on: peak %d", (int)pk);
    printf("all 36 on: worst block %.1f us on this host (the Pocket AMP's budget: %u us a 64-frame half)\n", cost_max,
           64u * 1000000u / PD_FS);
    pd_punch_unlatch_all(punch.state);
    CHECK(settle(90u * PD_FS) >= 0, "all on: never settled");
    run(PD_BLOCK * 8, &ex);
    CHECK(ex, "not bit-exact after everything");

    /* SCRATCH: the hand moves -> sound */
    pd_punch_amount(punch.state, PD_P_SCRATCH, 16384);
    pd_punch_hold(punch.state, PD_P_SCRATCH, PD_PH_MIDI, 1);
    run(BEAT, NULL);
    int32_t spk = 0;
    for (unsigned i = 0; i < 40; i++) {
        pd_punch_amount(punch.state, PD_P_SCRATCH, 16384 - (int32_t)(i % 10u) * 1500);
        int32_t q = run(BEAT / 20, NULL);
        if (q > spk) spk = q;
    }
    CHECK(spk > 1000, "SCRATCH: the hand moved, nothing sounded (%d)", (int)spk);
    /* two holders: the unit letting go does not take the MIDI pad's hold away */
    pd_punch_hold(punch.state, PD_P_SCRATCH, PD_PH_UNIT, 1);
    pd_punch_hold(punch.state, PD_P_SCRATCH, PD_PH_UNIT, 0);
    CHECK(pd_punch_is_on(punch.state, PD_P_SCRATCH), "the MIDI hold was lost");
    pd_punch_hold(punch.state, PD_P_SCRATCH, PD_PH_MIDI, 0);
    CHECK(settle(10u * PD_FS) >= 0, "SCRATCH never let go");
    /* played harder (a fader, a pad's pressure): LOWPASS goes from open to shut (the kick rings through it: its
     * peak rises); every effect driven hot stays in range; let go, it settles */
    {
        int32_t soft, hard;
        pd_punch_hold(punch.state, PD_P_LOWPASS, PD_PH_FADER, 1);
        pd_punch_drive(punch.state, PD_P_LOWPASS, 0);
        run(PD_FS / 2, &ex);
        soft = run(PD_FS, &ex);
        pd_punch_drive(punch.state, PD_P_LOWPASS, PD_PARAM_MAX);
        run(PD_FS / 2, &ex);
        hard = run(PD_FS, &ex);
        CHECK(hard > soft * 5 / 4 || hard < soft * 4 / 5, "LOWPASS driven: peak %d gentle, %d hot (no change)", (int)soft, (int)hard);
        pd_punch_hold(punch.state, PD_P_LOWPASS, PD_PH_FADER, 0);
        CHECK(settle(10u * PD_FS) >= 0, "LOWPASS driven never let go");
        for (unsigned f = 0; f < PD_PUNCH_FX; f++) {
            if (PD_PUNCH_RANGE[f][0] < 0)
                continue;
            pd_punch_hold(punch.state, f, PD_PH_FADER, 1);
            pd_punch_drive(punch.state, f, PD_PARAM_MAX);
            pk = run(PD_FS, &ex);
            CHECK(pk <= 32767 && (pk > 500 || f == PD_P_SCRATCH || f == PD_P_LOWPASS), "%s driven hot: peak %d", PD_PUNCH_NAME[f], (int)pk);
            pd_punch_hold(punch.state, f, PD_PH_FADER, 0);
            CHECK(settle(90u * PD_FS) >= 0, "%s driven: never let go", PD_PUNCH_NAME[f]);
        }
    }

    /* renders */
    if (dir) {
        snprintf(path, sizeof path, "%s/punch_tour.wav", dir);
        if (pd_wav_open(&wav, path, PD_FS, 2) == 0) {
            wav_on = 1;
            t_in = 0;
            run(LOOP, NULL);                           /* two bars dry */
            for (unsigned f = 0; f < PD_PUNCH_FX; f++) {
                run(2 * BEAT, NULL);                   /* half a bar dry, then the effect for a bar */
                pd_punch_hold(punch.state, f, PD_PH_UNIT, 1);
                if (f == PD_P_SCRATCH) {
                    for (unsigned i = 0; i < 32; i++) {
                        pd_punch_amount(punch.state, f, 16384 + (int32_t)((i & 3u) < 2u ? -4000 : 2000) * (int32_t)((i >> 2) % 3u));
                        run(BEAT / 8, NULL);
                    }
                } else {
                    run(4 * BEAT, NULL);
                }
                pd_punch_hold(punch.state, f, PD_PH_UNIT, 0);
                run(2 * BEAT, NULL);
            }
            settle(20u * PD_FS);
            wav_on = 0;
            pd_wav_close(&wav);
            printf("wrote %s\n", path);
        }
        snprintf(path, sizeof path, "%s/punch_stack.wav", dir);
        if (pd_wav_open(&wav, path, PD_FS, 2) == 0) {
            wav_on = 1;
            t_in = 0;
            run(LOOP, NULL);
            pd_punch_latch(punch.state, PD_P_LOWPASS, 1);       /* a filter latched in, a stutter on top, released */
            run(2 * BEAT, NULL);
            for (unsigned i = 0; i < 4; i++) {
                pd_punch_amount(punch.state, PD_P_LOWPASS, 6000 + (int32_t)i * 6000);
                run(BEAT, NULL);
            }
            pd_punch_amount(punch.state, PD_P_STUTTER, 9000);
            pd_punch_hold(punch.state, PD_P_STUTTER, PD_PH_MIDI, 1);
            run(2 * BEAT, NULL);
            pd_punch_hold(punch.state, PD_P_STUTTER, PD_PH_MIDI, 0);
            pd_punch_latch(punch.state, PD_P_LOWPASS, 0);
            pd_punch_hold(punch.state, PD_P_DUB, PD_PH_MIDI, 1);   /* a dub throw on the snare */
            run(BEAT, NULL);
            pd_punch_hold(punch.state, PD_P_DUB, PD_PH_MIDI, 0);
            run(4 * BEAT, NULL);
            pd_punch_hold(punch.state, PD_P_BUILD, PD_PH_MIDI, 1);  /* a build into a tape stop, then the drop */
            pd_punch_hold(punch.state, PD_P_HIGHPASS, PD_PH_MIDI, 1);
            for (unsigned i = 0; i < 8; i++) {
                pd_punch_amount(punch.state, PD_P_HIGHPASS, (int32_t)i * 3000);
                run(BEAT / 2, NULL);
            }
            pd_punch_hold(punch.state, PD_P_HIGHPASS, PD_PH_MIDI, 0);
            pd_punch_hold(punch.state, PD_P_TAPESTOP, PD_PH_MIDI, 1);
            run(2 * BEAT, NULL);
            pd_punch_hold(punch.state, PD_P_TAPESTOP, PD_PH_MIDI, 0);
            pd_punch_hold(punch.state, PD_P_BUILD, PD_PH_MIDI, 0);
            pd_punch_latch(punch.state, PD_P_REVERB, 1);
            pd_punch_latch(punch.state, PD_P_PHASER, 1);
            run(LOOP, NULL);
            pd_punch_unlatch_all(punch.state);
            pd_punch_hold(punch.state, PD_P_SPINBACK, PD_PH_MIDI, 1);
            run(BEAT, NULL);
            pd_punch_hold(punch.state, PD_P_SPINBACK, PD_PH_MIDI, 0);
            run(LOOP, NULL);
            settle(20u * PD_FS);
            wav_on = 0;
            pd_wav_close(&wav);
            printf("wrote %s\n", path);
        }
    }

    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
