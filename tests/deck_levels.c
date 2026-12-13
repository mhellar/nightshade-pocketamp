/* SPDX-License-Identifier: GPL-3.0-only */
/* FLYWHEEL level check: how loud each deck move is next to the loop it plays from (and the input it came from).
 *   build/deck_levels [music.wav]   a 16-bit WAV (mono or stereo, 44.1 kHz) as the record, else a synth drum loop
 * Loudness = K-weighted mean square (BS.1770 filters), in dB against the plain loop. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pd_deck.h"
#include "pd_looper.h"

static uint8_t pool[360 * 1024];
#define BEAT ((unsigned)(PD_FS * 60 / 90))
#define LOOP (8 * BEAT)
static int16_t src[LOOP];

static double frand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (double)(*s >> 8) / 8388608.0 - 1.0; }

static void synth(void)
{
    static double b[LOOP];
    uint32_t seed = 7;
    for (unsigned k = 0; k < 8; k++) {
        unsigned at = k * BEAT;
        if (k % 2 == 0)
            for (unsigned i = 0; i < 9000; i++) {
                double t = i / (double)PD_FS, f = 48 + 110 * exp(-t * 30);
                b[at + i] += 0.8 * sin(2 * M_PI * f * t) * exp(-t * 7);
            }
        else
            for (unsigned i = 0; i < 7000; i++) {
                double t = i / (double)PD_FS;
                b[at + i] += 0.45 * frand(&seed) * exp(-t * 18) + 0.3 * sin(2 * M_PI * 190 * t) * exp(-t * 25);
            }
        for (unsigned i = 0; i < BEAT; i++) {   /* a pad: chords of saws, music under the drums */
            double t = (at + i) / (double)PD_FS, s = 0;
            const double f[3] = { 220, 277.2, 329.6 };
            for (int j = 0; j < 3; j++)
                s += 2 * fmod(f[j] * (k & 4 ? 0.89 : 1) * t, 1.0) - 1;
            b[at + i] += 0.08 * s;
        }
    }
    for (unsigned i = 0; i < LOOP; i++)
        src[i] = (int16_t)lrint(fmax(-1, fmin(1, b[i] * 0.8)) * 30000);
}

static int load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    uint8_t h[12];
    unsigned ch = 1, n = 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return fclose(f), -1;
    for (;;) {
        uint8_t c[8];
        if (fread(c, 1, 8, f) != 8)
            return fclose(f), -1;
        uint32_t sz = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t fm[16];
            if (fread(fm, 1, 16, f) != 16)
                return fclose(f), -1;
            ch = fm[2];
            fseek(f, (long)sz - 16, SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            fseek(f, (long)(PD_FS * 20 * 2 * ch), SEEK_CUR);   /* 20 s in: past an intro */
            int16_t fr[2];
            while (n < LOOP && fread(fr, 2, ch, f) == ch)
                src[n++] = (int16_t)(ch == 2 ? (fr[0] + fr[1]) / 2 : fr[0]);
            break;
        } else
            fseek(f, (long)sz, SEEK_CUR);
    }
    fclose(f);
    return n == LOOP ? 0 : -1;
}

/* ------------------------------------------------------------------------------------------ the meter --- */
typedef struct { double b0, b1, b2, a1, a2, z1, z2; } bq;
static double bq_run(bq *q, double x)
{
    double y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}
typedef struct { bq s, h; double ms, pk; unsigned n; } meter;
static void m_init(meter *m)
{
    memset(m, 0, sizeof *m);    /* BS.1770 at 48 kHz: near enough at 44.1 */
    m->s = (bq){ 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585, 0, 0 };
    m->h = (bq){ 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621, 0, 0 };
}
static void m_add(meter *m, double x)
{
    double y = bq_run(&m->h, bq_run(&m->s, x / 32768.0));
    m->ms += y * y;
    m->n++;
    if (fabs(x) > m->pk)
        m->pk = fabs(x);
}
static double m_db(const meter *m) { return 10 * log10(m->ms / m->n + 1e-20); }

/* ------------------------------------------------------------------------------------------ the rig --- */
static pd_arena ar;
static pd_node lo, dk;
static uint32_t t;
static int src_on;

static void run(unsigned n, meter *m, void (*hand)(uint32_t))
{
    for (unsigned done = 0; done < n; done += PD_BLOCK) {
        pd_sample b[PD_BLOCK];
        if (hand)
            hand(t);
        for (unsigned i = 0; i < PD_BLOCK; i++)
            b[i] = src_on ? src[(t + i) % LOOP] : 0;
        lo.dsp->process(lo.state, b, b, PD_BLOCK);
        dk.dsp->process(dk.state, b, b, PD_BLOCK);
        for (unsigned i = 0; i < PD_BLOCK; i++)
            if (m)
                m_add(m, b[i]);
        t += PD_BLOCK;
    }
}

static void setup(void)
{
    pd_arena_init(&ar, pool, sizeof pool);
    pd_node_make(&lo, &ar, &PD_LOOPER, PD_FS);
    pd_node_make(&dk, &ar, &PD_DECK, PD_FS);
    pd_deck_attach(dk.state, lo.state);
    dk.dsp->set_param(dk.state, PD_DECK_JOG, 10000);
    t = 0;
    src_on = 1;
    pd_looper_press(lo.state);
    run(LOOP, NULL, NULL);
    pd_looper_press(lo.state);
    src_on = 0;
    pd_deck_set_beat(dk.state, BEAT);
    if (getenv("BOOST"))
        pd_deck_boost(dk.state, (unsigned)atoi(getenv("BOOST")));
    uint32_t pts[16];
    for (unsigned i = 0; i < 16; i++)
        pts[i] = i * (LOOP / 16);
    pd_deck_slices(dk.state, pts, 16);
}

/* the wheel by hand: a back-and-forth at f Hz, `turns` turns a stroke, 20 detents a turn */
static double jf, jturns, jacc;
static void hand_jog(uint32_t now)
{
    double tt = now / (double)PD_FS, v = jturns * 20 * 2 * M_PI * jf * cos(2 * M_PI * jf * tt) / 2;
    jacc += v * PD_BLOCK / PD_FS;
    int c = (int)jacc;
    jacc -= c;
    if (c)
        pd_deck_jog(dk.state, c);
}
static void hand_spin(uint32_t now)              /* spinning forward, steady, jturns turns a second */
{
    (void)now;
    jacc += jturns * 20 * PD_BLOCK / (double)PD_FS;
    int c = (int)jacc;
    jacc -= c;
    if (c)
        pd_deck_jog(dk.state, c);
}
static uint32_t sl_next;
static void hand_slice(uint32_t now)
{
    if (now >= sl_next) {
        pd_deck_slice_hit(dk.state, 1);
        sl_next = now + BEAT / 2;
    }
}

static double ref_db;
static void report(const char *name, const meter *m)
{
    printf("  %-22s %+6.1f dB   peak %5.0f\n", name, m_db(m) - ref_db, m->pk);
}

int main(int argc, char **argv)
{
    if (argc > 1 && load(argv[1])) {
        printf("cannot read %s\n", argv[1]);
        return 1;
    }
    if (argc < 2)
        synth();
    meter m;
    m_init(&m);
    for (unsigned i = 0; i < LOOP; i++)
        m_add(&m, src[i]);
    double src_db = m_db(&m);

    setup();
    m_init(&m);
    run(2 * LOOP, &m, NULL);
    ref_db = m_db(&m);
    printf("loop %+.1f dB against its source (%s)\n", ref_db - src_db, argc > 1 ? argv[1] : "synth");
    report("LOOP", &m);

    static const unsigned techs[] = { PD_TECH_BABY, PD_TECH_DRAG, PD_TECH_CHIRP, PD_TECH_TRANS, PD_TECH_FLARE,
                                      PD_TECH_TEAR, PD_TECH_SCRIBBLE, PD_TECH_COMBO };
    for (unsigned k = 0; k < sizeof techs / sizeof techs[0]; k++) {
        setup();
        pd_deck_technique(dk.state, techs[k]);
        pd_deck_scratch(dk.state, 1);
        run(BEAT, NULL, NULL);
        m_init(&m);
        run(2 * LOOP, &m, NULL);
        char nm[40];
        snprintf(nm, sizeof nm, "SCR %s", PD_TECH_NAME[techs[k]]);
        report(nm, &m);
    }
    static const double jog[][2] = { { 2, 0.25 }, { 3, 0.5 }, { 4, 0.5 }, { 2, 1 } };
    for (unsigned k = 0; k < 4; k++) {
        setup();
        jf = jog[k][0];
        jturns = jog[k][1];
        jacc = 0;
        m_init(&m);
        run(2 * LOOP, &m, hand_jog);
        char nm[40];
        snprintf(nm, sizeof nm, "JOG %.0f Hz %.2f turn", jf, jturns);
        report(nm, &m);
    }
    static const double spins[] = { 1, 2, 3 };
    for (unsigned k = 0; k < 3; k++) {
        setup();
        jturns = spins[k];
        jacc = 0;
        m_init(&m);
        run(2 * LOOP, &m, hand_spin);
        char nm[40];
        snprintf(nm, sizeof nm, "SPIN %.0f turn/s", jturns);
        report(nm, &m);
    }
    setup();
    sl_next = 0;
    m_init(&m);
    run(2 * LOOP, &m, hand_slice);
    report("SLICE 1/8 hits", &m);
    static const int32_t va[] = { 2048, 6144, 8192, -4096 };
    for (unsigned k = 0; k < 4; k++) {
        setup();
        pd_deck_vari(dk.state, 1, va[k]);
        m_init(&m);
        run(2 * LOOP, &m, NULL);
        char nm[40];
        snprintf(nm, sizeof nm, "VARI %+.2fx", va[k] / 4096.0);
        report(nm, &m);
    }
    setup();
    pd_deck_loopfx(dk.state, PD_LFX_GRAIN, 1);
    m_init(&m);
    run(2 * LOOP, &m, NULL);
    report("GRAIN", &m);
    setup();
    pd_deck_loopfx(dk.state, PD_LFX_FREEZE, 1);
    m_init(&m);
    run(2 * LOOP, &m, NULL);
    report("FREEZE", &m);
    return 0;
}
