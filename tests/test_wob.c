/* SPDX-License-Identifier: GPL-3.0-only */
/* WOB (pd_wob): checks, and build/wav/wob_tour.wav */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pd_wob.h"
#include "../host/wav.h"

#define FS 44118u
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static _Alignas(8) uint8_t state[4096];
static pd_wav wav;
static int recording;

static void run(void *w, double sec, int16_t *keep, unsigned *nkeep, int *peak, double *rms)
{
    pd_sample out[PD_BLOCK];
    int16_t st[PD_BLOCK * 2];
    unsigned n = (unsigned)(sec * FS);
    double acc = 0;
    int pk = 0;
    for (unsigned k = 0; k < n; k += PD_BLOCK) {
        PD_WUB.process(w, NULL, out, PD_BLOCK);
        for (unsigned i = 0; i < PD_BLOCK; i++) {
            int a = abs(out[i]);
            if (a > pk) pk = a;
            acc += (double)out[i] * out[i];
            st[2 * i] = st[2 * i + 1] = (int16_t)out[i];
            if (keep && *nkeep < FS * 8u) keep[(*nkeep)++] = (int16_t)out[i];
        }
        if (recording) pd_wav_write(&wav, st, PD_BLOCK);
    }
    if (peak) *peak = pk;
    if (rms) *rms = __builtin_sqrt(acc / n);
}

/* the wobble's period: the brightness (|first difference|, smoothed 5 ms) autocorrelated, its best lag 30..1500 ms */
static double wobble_period(const int16_t *x, unsigned n)
{
    static double b[FS * 8];
    double s = 0, mean = 0;
    static double d[FS * 8];
    const unsigned win = FS * 30 / 1000;               /* a 30 ms average: the oscillator's own cycle gone */
    for (unsigned i = 1; i < n; i++)
        d[i] = abs(x[i] - x[i - 1]);
    for (unsigned i = 1; i < n; i++) {
        s += d[i] - (i > win ? d[i - win] : 0);
        b[i] = s / win;
        mean += b[i];
    }
    mean /= n;
    double best = -1e300;
    unsigned lag_best = 0;
    int dipped = 0;                                    /* the first peak after the correlation has gone negative */
    for (unsigned lag = FS * 60 / 1000; lag < FS * 3 / 2 && lag < n / 2; lag += 8) {
        double c = 0;
        for (unsigned i = 1; i + lag < n; i += 4) c += (b[i] - mean) * (b[i + lag] - mean);
        if (c < 0) dipped = 1;
        if (dipped && c > best) { best = c; lag_best = lag; }
        if (dipped && c < 0 && best > 0) break;
    }
    return lag_best * 1000.0 / FS;
}

static void set(void *w, unsigned id, double v) { PD_WUB.set_param(w, id, (int32_t)(v * 32767)); }
static void set_rate(void *w, int r) { PD_WUB.set_param(w, PD_WUB_RATE, (int32_t)(((2 * (r + 1) + 1) * 32768) / (2 * (PD_WUB_RATES + 1)))); }

int main(int argc, char **argv)
{
    char path[512];
    int pk;
    double rms;
    static int16_t keep[FS * 8];
    unsigned nk;
    void *w = state;
    CHECK(PD_WUB.state_size <= sizeof state, "state %u", PD_WUB.state_size);
    printf("WOB state: %u bytes\n", PD_WUB.state_size);
    PD_WUB.init(w, NULL, FS);

    /* stopped: silent */
    run(w, 0.5, NULL, NULL, &pk, &rms);
    CHECK(pk == 0, "stopped but %d", pk);

    /* the riff at 120 */
    pd_wob_tempo(w, 1200);
    pd_wob_run(w, 1);
    run(w, 8, NULL, NULL, &pk, &rms);
    printf("riff 8 s: peak %d rms %.0f\n", pk, rms);
    CHECK(pk > 12000 && pk <= 32767 && rms > 2500, "riff peak %d rms %.0f", pk, rms);

    /* the bar */
    uint32_t since, bar = pd_wob_bar(w, &since);
    CHECK(bar == 16u * (FS * 150u / 1200u) && since < bar, "bar %u since %u", bar, since);

    /* the wobble rate follows RATE: 1/4 at 120 = 500 ms, 1/8 = 250 ms, 1/16 = 125 ms (sustained note: a riff of one note) */
    pd_wob_run(w, 0);
    run(w, 0.05, NULL, NULL, NULL, NULL);
    for (unsigned s = 0; s < PD_WUB_STEPS; s++) { (void)s; }
    static const int R[3] = { 2, 4, 6 };
    static const double MS[3] = { 500, 250, 125 };
    for (int k = 0; k < 3; k++) {
        pd_wob_hold_rate(w, R[k]);
        pd_wob_hold_note(w, 1);
        set(w, PD_WUB_DETUNE, 0);                       /* (the oscillators' beating would read as a wobble) */
        set(w, PD_WUB_GROWL, 0);
        set(w, PD_WUB_VOWEL, 0);
        pd_wob_run(w, 1);
        run(w, 0.3, NULL, NULL, NULL, NULL);
        nk = 0;
        run(w, 3.0, keep, &nk, NULL, NULL);
        double ms = wobble_period(keep, nk);
        printf("wobble %s: period %.0f ms (want %.0f or a multiple)\n", PD_WUB_RATE_NAME[R[k]], ms, MS[k]);
        double q = ms / MS[k], fr = q - (int)(q + 0.5);
        CHECK(q > 0.92 && q < 1.08 && fr < 0.08 && fr > -0.08, "rate %s: %.0f ms", PD_WUB_RATE_NAME[R[k]], ms);
        pd_wob_run(w, 0);
        run(w, 0.05, NULL, NULL, NULL, NULL);
    }
    pd_wob_hold_rate(w, -1);
    pd_wob_hold_note(w, 0);

    /* every parameter at both ends, the rest at defaults, and all up at once: no overflow, sound */
    for (unsigned id = 0; id < PD_WUB_PARAMS; id++)
        for (int e = 0; e < 2; e++) {
            PD_WUB.init(w, NULL, FS);
            pd_wob_run(w, 1);
            PD_WUB.set_param(w, id, e ? PD_PARAM_MAX : 0);
            run(w, 2, NULL, NULL, &pk, &rms);
            CHECK(pk <= 32767, "%s %d peak %d", PD_WUB_PARAM_NAME[id], e, pk);
            if (!(id == PD_WUB_CUTOFF && !e))
                CHECK(rms > 300, "%s=%d: rms %.0f", PD_WUB_PARAM_NAME[id], e, rms);
        }
    PD_WUB.init(w, NULL, FS);
    for (unsigned id = 0; id < PD_WUB_PARAMS; id++) PD_WUB.set_param(w, id, PD_PARAM_MAX);
    pd_wob_octave(w, 1);
    pd_wob_run(w, 1);
    run(w, 3, NULL, NULL, &pk, &rms);
    printf("all up: peak %d rms %.0f\n", pk, rms);
    CHECK(pk <= 32767 && rms > 1000, "all up %d %.0f", pk, rms);
    pd_wob_octave(w, -3);
    run(w, 1, NULL, NULL, &pk, NULL);
    CHECK(pd_wob_get_octave(w) == -2, "octave %d", pd_wob_get_octave(w));

    /* each voice: sound, its level beside WOBBLE's, every parameter at both ends */
    for (unsigned vc = 0; vc < PD_WUB_VOICES; vc++) {
        PD_WUB.init(w, NULL, FS);
        pd_wob_voice(w, vc);
        pd_wob_run(w, 1);
        run(w, 8, NULL, NULL, &pk, &rms);
        printf("voice %-6s: peak %d rms %.0f\n", PD_WUB_VOICE_NAME[vc], pk, rms);
        CHECK(pk > 8000 && pk <= 32767 && rms > 2000, "voice %s peak %d rms %.0f", PD_WUB_VOICE_NAME[vc], pk, rms);
        for (unsigned id = 0; id < PD_WUB_PARAMS; id++)
            for (int e = 0; e < 2; e++) {
                PD_WUB.set_param(w, id, e ? PD_PARAM_MAX : 0);
                run(w, 0.5, NULL, NULL, &pk, NULL);
                CHECK(pk <= 32767, "%s %s=%d", PD_WUB_VOICE_NAME[vc], PD_WUB_PARAM_NAME[id], e);
                PD_WUB.set_param(w, id, PD_WUB_DEF[id]);
            }
        for (unsigned id = 0; id < PD_WUB_PARAMS; id++) PD_WUB.set_param(w, id, PD_PARAM_MAX);
        run(w, 2, NULL, NULL, &pk, &rms);
        CHECK(pk <= 32767 && rms > 500, "%s all up %d %.0f", PD_WUB_VOICE_NAME[vc], pk, rms);
    }

    /* all 6 LFO shapes + all 5 modulation modes + WARP + DIVE: sound, no overflow */
    for (unsigned sh = 0; sh < PD_WUB_SHAPES; sh++) {
        PD_WUB.init(w, NULL, FS);
        PD_WUB.set_param(w, PD_WUB_SHAPE, (int32_t)(((2 * sh + 1) * 32768) / (2 * PD_WUB_SHAPES)));
        pd_wob_run(w, 1);
        run(w, 1.0, NULL, NULL, &pk, &rms);
        CHECK(pk <= 32767 && rms > 1000, "shape %s: pk %d rms %.0f", PD_WUB_SHAPE_NAME[sh], pk, rms);
    }
    for (unsigned md = 0; md < PD_WUB_MODS; md++) {
        PD_WUB.init(w, NULL, FS);
        PD_WUB.set_param(w, PD_WUB_MOD, (int32_t)(((2 * md + 1) * 32768) / (2 * PD_WUB_MODS)));
        set(w, PD_WUB_WARP, 0.8);
        pd_wob_run(w, 1);
        run(w, 1.5, NULL, NULL, &pk, &rms);
        printf("mod %-7s : peak %d rms %.0f\n", PD_WUB_MOD_NAME[md], pk, rms);
        CHECK(pk <= 32767 && rms > 1000, "mod %s: pk %d rms %.0f", PD_WUB_MOD_NAME[md], pk, rms);
    }
    PD_WUB.init(w, NULL, FS);
    pd_wob_run(w, 1);
    pd_wob_dive(w, 1);
    run(w, 0.8, NULL, NULL, &pk, &rms);
    CHECK(pk <= 32767 && rms > 1000 && pd_wob_diving(w), "dive: pk %d rms %.0f", pk, rms);
    pd_wob_dive(w, 0);
    run(w, 0.5, NULL, NULL, &pk, &rms);
    CHECK(pk <= 32767 && rms > 1000 && !pd_wob_diving(w), "dive release: pk %d rms %.0f", pk, rms);

    /* the text */
    char t[16];
    pd_wob_value_text(PD_WUB_RATE, 0, t);
    CHECK(!strcmp(t, "AUTO"), "%s", t);
    pd_wob_value_text(PD_WUB_RATE, PD_PARAM_MAX, t);
    CHECK(!strcmp(t, "1/32"), "%s", t);
    pd_wob_value_text(PD_WUB_MOD, PD_PARAM_MAX, t);
    CHECK(!strcmp(t, "CHAOS"), "%s", t);
    pd_wob_value_text(PD_WUB_SHAPE, PD_PARAM_MAX, t);
    CHECK(!strcmp(t, "BOUNCE"), "%s", t);

    /* the tour */
    if (argc > 1) {
        snprintf(path, sizeof path, "%s/wob_tour.wav", argv[1]);
        if (!pd_wav_open(&wav, path, FS, 2)) {
            recording = 1;
            PD_WUB.init(w, NULL, FS);
            pd_wob_tempo(w, 1400);                                  /* dubstep: 140, half time */
            pd_wob_run(w, 1);
            run(w, 13.7, NULL, NULL, NULL, NULL);                    /* the riff, its own rates */
            set_rate(w, 4);                                          /* RATE 1/8 */
            run(w, 3.4, NULL, NULL, NULL, NULL);
            pd_wob_hold_rate(w, 6);                                  /* held: 1/16 */
            run(w, 1.7, NULL, NULL, NULL, NULL);
            pd_wob_hold_rate(w, 5);                                  /* held: 1/8T */
            run(w, 1.7, NULL, NULL, NULL, NULL);
            pd_wob_hold_rate(w, -1);
            set(w, PD_WUB_RATE, 0);
            set(w, PD_WUB_SHAPE, 0.5);                               /* SAW */
            run(w, 6.9, NULL, NULL, NULL, NULL);
            set(w, PD_WUB_SHAPE, 0.9);                               /* SQUARE */
            run(w, 6.9, NULL, NULL, NULL, NULL);
            set(w, PD_WUB_SHAPE, 0.1);
            set(w, PD_WUB_GROWL, 0.85);                              /* GROWL */
            set(w, PD_WUB_VOWEL, 0.8);
            run(w, 6.9, NULL, NULL, NULL, NULL);
            pd_wob_new(w);                                           /* a new riff, low */
            pd_wob_octave(w, -1);
            set(w, PD_WUB_RESO, 0.75);
            run(w, 13.7, NULL, NULL, NULL, NULL);
            set(w, PD_WUB_RESO, 0.45);
            pd_wob_octave(w, 1);
            pd_wob_voice(w, 1);                                      /* RIDDIM */
            run(w, 13.7, NULL, NULL, NULL, NULL);
            pd_wob_voice(w, 2);                                      /* GROWL */
            run(w, 13.7, NULL, NULL, NULL, NULL);
            pd_wob_run(w, 0);
            run(w, 1, NULL, NULL, NULL, NULL);
            pd_wav_close(&wav);
            printf("wrote %s\n", path);
        }
    }
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
