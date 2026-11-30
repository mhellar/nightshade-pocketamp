/* SPDX-License-Identifier: GPL-3.0-only */
/* WOB: a dubstep wobble bass with its own riffs.
 * Two detuned saws and a square (and an FM growl) through a four-pole low-pass and a vowel formant ("yoy"), both
 * swept by an LFO locked to the tempo that starts again with every note; drive after; a clean sine sub an octave
 * down under it all. The riff: long half-time notes in a minor or phrygian key, each with its own wobble rate.
 * RATE takes the wobble over from the riff; pd_wob_hold_rate (a held button) takes it over from both. */
#ifndef PD_WUB_H_
#define PD_WUB_H_

#include "pd_dsp.h"

enum {
    PD_WUB_CUTOFF, PD_WUB_RESO, PD_WUB_DEPTH, PD_WUB_RATE, PD_WUB_SHAPE, PD_WUB_GROWL, PD_WUB_VOWEL, PD_WUB_SUB,
    PD_WUB_DETUNE, PD_WUB_GLIDE, PD_WUB_ROOT, PD_WUB_SCALE, PD_WUB_WARP, PD_WUB_MOD,
    PD_WUB_PARAMS
};
#define PD_WUB_STEPS 32                      /* the riff: two bars of sixteenths */
#define PD_WUB_RATES 8                       /* 1/1 1/2 1/4 1/4T 1/8 1/8T 1/16 1/32 */
#define PD_WUB_SHAPES 6                      /* SINE, SAW (wah down), RAMP (yoi up), SQUARE, STEP (S&H), BOUNCE */
#define PD_WUB_MODS 5                        /* CLASSIC, TALK (vowel morph), SCREAM (FM+bend), WARP (LFO->rate), CHAOS */
#define PD_WUB_SCALES 2
#define PD_WUB_VOICES 3                      /* WOBBLE; RIDDIM (gated triplet pulse, crushed); GROWL (FM + Reese, the vowel talks) */

extern const PendelDSP PD_WUB;
extern const char *const PD_WUB_PARAM_NAME[PD_WUB_PARAMS];
extern const int16_t PD_WUB_DEF[PD_WUB_PARAMS];
extern const char *const PD_WUB_RATE_NAME[PD_WUB_RATES];
extern const char *const PD_WUB_SHAPE_NAME[PD_WUB_SHAPES];
extern const char *const PD_WUB_MOD_NAME[PD_WUB_MODS];
extern const char *const PD_WUB_NOTE_NAME[12];
extern const char *const PD_WUB_VOICE_NAME[PD_WUB_VOICES];

void pd_wob_tempo(void *w, uint32_t bpm10);
void pd_wob_run(void *w, int on);            /* on: from the riff's start */
int pd_wob_running(const void *w);
void pd_wob_new(void *w);                    /* a new riff */
void pd_wob_mutate(void *w);                 /* a note or two changed */
void pd_wob_octave(void *w, int dir);        /* -2 .. +1 */
int pd_wob_get_octave(const void *w);
void pd_wob_level(void *w, int32_t v);
int32_t pd_wob_get_level(const void *w);
void pd_wob_hold_rate(void *w, int rate);    /* a rate (0 .. PD_WUB_RATES-1) while held; -1: let go */
void pd_wob_voice(void *w, unsigned v);      /* the same controls, each voice its own idea of them */
unsigned pd_wob_get_voice(const void *w);
void pd_wob_hold_note(void *w, int on);      /* HOLD: the note now stays on, the wobble runs on (no restarts) */
int pd_wob_holding(const void *w);
void pd_wob_dive(void *w, int on);           /* DIVE: momentary -12 st sub drop + growl roar */
int pd_wob_diving(const void *w);
int32_t pd_wob_get(const void *w, unsigned id);
int pd_wob_rate_now(const void *w);          /* the wobble's rate as it is now */
/* a bar (16 sixteenths) in samples; since: how far into it (0: stopped) */
uint32_t pd_wob_bar(const void *w, uint32_t *since);
/* a parameter in words: "1/8T", "SAW", "45%", "F#", "PHRYGIAN", "AUTO" (at most 11 characters) */
void pd_wob_value_text(unsigned id, int32_t v, char *out);

#endif
