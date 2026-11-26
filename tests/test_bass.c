/* SPDX-License-Identifier: GPL-3.0-only */
/* TUBE BASS (pd_bass): checks, and renders in build/wav/ (bass_tour.wav, bass_chops.wav) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../host/wav.h"
#include "pd_bass.h"
#include "pd_looper.h"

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

#define FS 44118u
static uint8_t pool[200 * 1024];
static pd_node loop;
static pd_node bass;
static pd_wav wav;
static int wav_on;
static double cost_max;

static double run(unsigned n, int32_t *peak)
{
    double e = 0;
    int32_t pk = 0;
    while (n) {
        unsigned k = n < PD_BLOCK ? n : PD_BLOCK;
        pd_sample in[PD_BLOCK] = { 0 }, out[PD_BLOCK];
        int16_t w[2 * PD_BLOCK];
        clock_t t0 = clock();
        bass.dsp->process(bass.state, in, out, k);
        double c = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6;
        if (c > cost_max)
            cost_max = c;
        for (unsigned i = 0; i < k; i++) {
            int32_t a = out[i] < 0 ? -out[i] : out[i];
            if (a > pk)
                pk = a;
            e += (double)out[i] * out[i];
            w[2 * i] = w[2 * i + 1] = (int16_t)pd_sat16(out[i]);
        }
        if (wav_on)
            pd_wav_write(&wav, w, k);
        n -= k;
    }
    if (peak)
        *peak = pk;
    return e;
}

static unsigned bar(void) { return FS * 60u * 4u / 120u; }
static void set(unsigned id, double v) { bass.dsp->set_param(bass.state, id, (int32_t)(v * 32767.0 + 0.5)); }
static void defaults(void)
{
    for (unsigned i = 0; i < PD_BASS_PARAMS; i++)
        bass.dsp->set_param(bass.state, i, PD_BASS_DEF[i]);
}

int main(int argc, char **argv)
{
    pd_arena a;
    pd_arena_init(&a, pool, sizeof pool);
    CHECK(pd_node_make(&bass, &a, &PD_BASS, FS) == 0, "made");
    printf("TUBE BASS: %zu B of state\n", a.used);
    pd_bass_tempo(bass.state, 1200);

    int32_t pk;
    double e = run(bar(), &pk);
    CHECK(pk == 0, "stopped, yet it sounds (peak %d)", (int)pk);

    pd_bass_run(bass.state, 1);
    e = run(4 * bar(), &pk);
    double rms0 = sqrt(e / (4 * bar()));
    CHECK(pk > 4000 && pk <= 32767, "defaults: peak %d", (int)pk);
    printf("defaults: peak %d, rms %.0f\n", (int)pk, rms0);

    /* every parameter at its ends: in range, and sounding (but DENSITY 0) */
    for (unsigned id = 0; id < PD_BASS_PARAMS; id++)
        for (int end = 0; end < 2; end++) {
            defaults();
            set(id, end);
            e = run(2 * bar(), &pk);
            CHECK(pk <= 32767, "%s at %d: peak %d", PD_BASS_PARAM_NAME[id], end, (int)pk);
            if (!(id == PD_BASS_DENSITY && end == 0))
                CHECK(pk > 1500, "%s at %d: nearly silent (peak %d)", PD_BASS_PARAM_NAME[id], end, (int)pk);
        }
    defaults();

    /* the worst together: square, all sub, resonance, saturated, driven, accents everywhere, the LFO */
    set(PD_BASS_WAVE, 1); set(PD_BASS_SUB, 1); set(PD_BASS_RESO, 1); set(PD_BASS_DRIVE, 1); set(PD_BASS_ACCENTS, 1);
    set(PD_BASS_ACCENT, 1); set(PD_BASS_ENVMOD, 1); set(PD_BASS_CUTOFF, 1); set(PD_BASS_SATURATE, 1);
    set(PD_BASS_LFO_DEPTH, 1); set(PD_BASS_LFO_RATE, 1);
    run(2 * bar(), &pk);
    CHECK(pk <= 32767, "all hot: peak %d", (int)pk);
    defaults();

    /* the 303's resonance squelches but does not sing on: notes off, it is quiet again within 100 ms */
    set(PD_BASS_RESO, 1); set(PD_BASS_CUTOFF, 0.5);
    run(2 * bar(), NULL);
    set(PD_BASS_DENSITY, 0);
    run(bar(), NULL);
    run(FS / 10, &pk);
    CHECK(pk < 100, "RESONANCE all: rings on with no notes (peak %d)", (int)pk);
    defaults();

    /* SATURATE: more harmonics (the level through a fixed high-pass up) */
    {
        set(PD_BASS_CUTOFF, 1); set(PD_BASS_ENVMOD, 0); set(PD_BASS_RESO, 0); set(PD_BASS_DENSITY, 1);
        double e0 = run(2 * bar(), NULL);
        set(PD_BASS_SATURATE, 1);
        double e1 = run(2 * bar(), NULL);
        CHECK(e1 > e0 * 1.05, "SATURATE all: no hotter (%.2f)", e1 / e0);
        printf("saturate all / none: %.2f\n", sqrt(e1 / e0));
        defaults();
    }

    /* DENSITY only adds: the notes at a lower density are all there at a higher one */
    pd_bass_info lo, hi;
    int subset = 1;
    for (int d = 1; d < 10; d++) {
        set(PD_BASS_DENSITY, d / 10.0);
        pd_bass_get_info(bass.state, &lo);
        set(PD_BASS_DENSITY, (d + 1) / 10.0);
        pd_bass_get_info(bass.state, &hi);
        subset &= (lo.gates & ~hi.gates) == 0;
    }
    CHECK(subset, "DENSITY up took notes away");
    set(PD_BASS_DENSITY, 0.6);
    pd_bass_get_info(bass.state, &lo);
    pd_bass_new(bass.state);
    run(PD_BLOCK, NULL);
    pd_bass_get_info(bass.state, &hi);
    CHECK(lo.gates != hi.gates || memcmp(lo.note, hi.note, sizeof lo.note), "NEW changed nothing");
    pd_bass_get_info(bass.state, &lo);
    pd_bass_mutate(bass.state);
    run(PD_BLOCK, NULL);
    pd_bass_get_info(bass.state, &hi);
    int changed = 0;
    for (unsigned i = 0; i < PD_BASS_STEPS; i++)
        changed += lo.note[i] != hi.note[i] || ((lo.gates ^ hi.gates) >> i & 1u);
    CHECK(changed <= 2, "MUTATE changed %d steps", changed);
    defaults();

    /* the CHOPS: a tape of eight hits a beat apart, cut at its hits; the bass muted, the chops heard */
    {
        CHECK(pd_node_make(&loop, &a, &PD_LOOPER, FS) == 0, "looper made");
        pd_bass_info bi;
        pd_bass_get_info(bass.state, &bi);
        CHECK(bi.slices == 0, "no tape, yet %u slices", bi.slices);
        pd_bass_tape(bass.state, loop.state);
        pd_looper_press(loop.state);                         /* record two bars of hits */
        unsigned beat = FS / 2u, t = 0;
        for (unsigned k = 0; k < 8u * beat; k += PD_BLOCK) {
            pd_sample in[PD_BLOCK], out[PD_BLOCK];
            for (unsigned i = 0; i < PD_BLOCK; i++, t++) {
                unsigned ph = t % beat;
                in[i] = ph < 2000u ? (pd_sample)(((ph / 40u) & 1u ? 20000 : -20000) * (int32_t)(2000u - ph) / 2000) : 0;
            }
            loop.dsp->process(loop.state, in, out, PD_BLOCK);
        }
        pd_looper_press(loop.state);                         /* closed: playing */
        CHECK(pd_looper_length(loop.state) > 0, "the loop did not close");
        pd_looper_stop(loop.state);
        run(PD_BLOCK, NULL);
        pd_bass_get_info(bass.state, &bi);
        CHECK(bi.slices >= 7 && bi.slices <= 9, "eight hits cut in %u slices", bi.slices);
        printf("eight hits: %u slices\n", bi.slices);
        set(PD_BASS_THRESH, 1);
        run(PD_BLOCK, NULL);
        pd_bass_info hi_t;
        pd_bass_get_info(bass.state, &hi_t);
        CHECK(hi_t.slices >= 1 && hi_t.slices <= bi.slices, "THRESHOLD all: %u slices", hi_t.slices);
        set(PD_BASS_THRESH, 0.4);
        pd_bass_mute(bass.state, 1);                         /* the bass silent: what is left is the chops */
        set(PD_BASS_CHOPS, 0);
        run(bar(), NULL);
        run(bar(), &pk);
        CHECK(pk < 100, "CHOPS 0, bass muted: peak %d", (int)pk);
        set(PD_BASS_CHOPS, 0.7);
        double ec = run(2 * bar(), &pk);
        CHECK(pk > 4000 && pk <= 32767, "CHOPS: peak %d", (int)pk);
        set(PD_BASS_CHOP_PITCH, 1); set(PD_BASS_RANGE, 1); set(PD_BASS_CHOP_GATE, 1);
        run(2 * bar(), &pk);
        CHECK(pk > 4000 && pk <= 32767, "CHOPS pitched, whole slices: peak %d", (int)pk);
        set(PD_BASS_CHOP_PITCH, 0); set(PD_BASS_RANGE, 0.25); set(PD_BASS_CHOP_GATE, 0.13);
        pd_bass_chop_mute(bass.state, 1);
        run(FS / 20, NULL);
        run(bar(), &pk);
        CHECK(pk < 100, "chops muted: peak %d", (int)pk);
        pd_bass_chop_mute(bass.state, 0);
        pd_looper_clear(loop.state);
        run(PD_BLOCK, NULL);
        pd_bass_get_info(bass.state, &bi);
        CHECK(bi.slices == 0 && bi.slice < 0, "cleared: %u slices", bi.slices);
        run(FS / 20, NULL);
        run(bar(), &pk);
        CHECK(pk < 100, "cleared, yet chops sound (peak %d)", (int)pk);
        printf("chops rms %.0f\n", sqrt(ec / (2 * bar())));
        pd_bass_mute(bass.state, 0);
        defaults();
    }

    /* stopped: quiet within 50 ms */
    pd_bass_run(bass.state, 0);
    run(FS / 20, NULL);
    run(FS / 10, &pk);
    CHECK(pk < 50, "stopped: still sounding (peak %d)", (int)pk);
    printf("worst block %.1f us on this host (the Pocket AMP's budget: 1450 us a 64-frame half)\n", cost_max);

    /* the tour, for the ear */
    if (argc > 1) {
        char path[512];
        snprintf(path, sizeof path, "%s/bass_tour.wav", argv[1]);
        if (pd_wav_open(&wav, path, FS, 2) == 0) {
            wav_on = 1;
            defaults();
            pd_bass_run(bass.state, 1);
            run(4 * bar(), NULL);                           /* as it starts */
                                                            /* acid: resonance, accents, slides */
            set(PD_BASS_RESO, 0.85); set(PD_BASS_ACCENTS, 0.5); set(PD_BASS_SLIDES, 0.4);
            for (int i = 0; i < 64; i++) {
                set(PD_BASS_CUTOFF, 0.1 + 0.5 * i / 63.0);
                run(bar() / 16, NULL);
            }
            defaults();                                     /* density up, a new line, swing */
            pd_bass_new(bass.state);
            for (int i = 0; i < 64; i++) {
                set(PD_BASS_DENSITY, i / 63.0);
                run(bar() / 16, NULL);
            }
            set(PD_BASS_SWING, 0.6);                        /* then the tube: saturated, driven, the LFO */
            for (int i = 0; i < 64; i++) {
                set(PD_BASS_SATURATE, i / 63.0); set(PD_BASS_DRIVE, 0.1 + 0.5 * i / 63.0);
                run(bar() / 16, NULL);
            }
            set(PD_BASS_LFO_DEPTH, 0.6); set(PD_BASS_LFO_RATE, 0.3); set(PD_BASS_SUB, 0.6); set(PD_BASS_TONE, 0.6);
            run(4 * bar(), NULL);
            pd_bass_run(bass.state, 0);
            run(FS / 2, NULL);
            pd_wav_close(&wav);
            printf("wrote %s\n", path);
        }
    }
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
