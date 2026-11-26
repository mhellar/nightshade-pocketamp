/* SPDX-License-Identifier: GPL-3.0-only */
/* TUBE BASS: an acid bass line as close to the classic silver box as Pendel gets it, then taken on through a tube,
 * and the looper's tape chopped to play along.
 *
 * The 303 part: one oscillator, saw or square; the ladder low-pass with its feedback through a high-pass (pd_tb),
 * so the resonance squelches; the filter envelope's DECAY (accented notes always decay short), ENV MOD (which also
 * pulls the cutoff down a little, as on the box); ACCENT louder and brighter, its brightness through the "wow"
 * capacitor: slower with more resonance, and piling up over accents in a row; SLIDE: the gate held over to the
 * next note, the pitch gliding (60 ms as the box, longer with the SLIDE time). With the TUBE part at its defaults
 * that is all there is.
 *
 * The TUBE part: SATURATE, the oscillator through a tube before the filter (asymmetric: even harmonics); DRIVE
 * after it, then TONE; a SUB an octave down; an ATTACK; the SLIDE time; an LFO on the cutoff.
 *
 * The line: up to 16 steps, each with its own random rolls (gate, degree, octave, accent, slide); the knobs only
 * decide what the rolls become, so turning DENSITY up adds notes to the same line instead of a new one.
 * NEW rolls everything again, MUTATE re-rolls two steps, AUTO mutates now and then at the bar.
 *
 * CHOPS: the looper's tape (pd_bass_tape) cut where its level rises through THRESHOLD; steps play a slice now and
 * then (CHOPS: how often, the beats first), the same rolls choosing which, so a slice comes back where it was;
 * CHOP GATE 1 .. 16 steps or the whole slice; CHOP PITCH plays them at the line's notes. SHUFFLE re-rolls which.
 * INPUT: the audio input heard (and recorded by the looper) with the bass, when the engine passes it in.
 * Controls go through volatile fields, read at a block's start (the app writes them from the main loop). */
#ifndef PD_BASS_H
#define PD_BASS_H

#include "pd_dsp.h"

enum {
    /* the 303 */
    PD_BASS_WAVE, PD_BASS_TUNE, PD_BASS_CUTOFF, PD_BASS_RESO, PD_BASS_ENVMOD, PD_BASS_DECAY, PD_BASS_ACCENT,
    /* the tube */
    PD_BASS_SATURATE, PD_BASS_DRIVE, PD_BASS_TONE, PD_BASS_SUB, PD_BASS_ATTACK, PD_BASS_SLIDE, PD_BASS_LFO_RATE,
    PD_BASS_LFO_DEPTH,
    /* the line */
    PD_BASS_DENSITY, PD_BASS_RANGE, PD_BASS_SLIDES, PD_BASS_ACCENTS, PD_BASS_ROOT, PD_BASS_SCALE, PD_BASS_LENGTH,
    PD_BASS_SWING,
    /* the chops */
    PD_BASS_CHOPS, PD_BASS_THRESH, PD_BASS_CHOP_GATE, PD_BASS_CHOP_PITCH, PD_BASS_CHOP_LEVEL, PD_BASS_INPUT,
    PD_BASS_PARAMS
};
#define PD_BASS_TUBE PD_BASS_SATURATE         /* where each group starts */
#define PD_BASS_LINE PD_BASS_DENSITY
#define PD_BASS_CHOP PD_BASS_CHOPS
#define PD_BASS_STEPS 16
#define PD_BASS_SCALES 7
#define PD_BASS_SLICES 32                     /* the tape cut in at most this many */

extern const PendelDSP PD_BASS;
extern const char *const PD_BASS_PARAM_NAME[PD_BASS_PARAMS];
extern const int16_t PD_BASS_DEF[PD_BASS_PARAMS];
extern const char *const PD_BASS_SCALE_NAME[PD_BASS_SCALES];
extern const char *const PD_BASS_NOTE_NAME[12];

void pd_bass_tape(void *b, const void *looper);       /* the looper whose tape is chopped (NULL: none) */
void pd_bass_shuffle(void *b);                        /* the steps' slices chosen again */
void pd_bass_chop_mute(void *b, int on);
int pd_bass_chop_muted(const void *b);

void pd_bass_tempo(void *b, uint32_t bpm10);          /* 1/10 BPM */
void pd_bass_run(void *b, int on);                    /* on: from the first step */
int pd_bass_running(const void *b);
void pd_bass_new(void *b);                            /* a new line */
void pd_bass_mutate(void *b);                         /* two steps re-rolled */
void pd_bass_auto(void *b, int on);                   /* now and then a step re-rolled at the bar */
int pd_bass_auto_on(const void *b);
void pd_bass_mute(void *b, int on);
int pd_bass_muted(const void *b);
void pd_bass_octave(void *b, int dir);                /* the line's octave, -2 .. +1 */
int pd_bass_get_octave(const void *b);
int32_t pd_bass_get(const void *b, unsigned id);      /* a parameter as set */
void pd_bass_level(void *b, int32_t v);               /* the 303's level (the chops and the input are not touched) */
int32_t pd_bass_get_level(const void *b);
/* a bar (the line's LENGTH steps, swing and all) in samples; since: how far into it the line is (0: stopped) */
uint32_t pd_bass_bar(const void *b, uint32_t *since);

typedef struct {
    uint8_t step, length, running;
    uint16_t gates, accents, slides, chops;           /* a bit per step, as the knobs make them now */
    uint8_t note[PD_BASS_STEPS];                      /* MIDI notes */
    int8_t slice;                                     /* the slice playing, -1: none */
    uint8_t slices;                                   /* the tape cut in this many (0: no tape) */
} pd_bass_info;
void pd_bass_get_info(const void *b, pd_bass_info *info);

/* a parameter's value in words: "C", "MINOR", "+2 ST", "60 MS", "16", "45%" (at most 11 characters) */
void pd_bass_value_text(unsigned id, int32_t v, char *out);

#endif
