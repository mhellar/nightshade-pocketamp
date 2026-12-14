/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The looper at the end of the chain: one loop in RAM, record / play / overdub / stop / clear.
 * Its output is what comes in plus the loop. The loop is mono, 4-bit IMA ADPCM, at most PD_LOOPER_SECONDS long. */
#ifndef PD_LOOPER_H
#define PD_LOOPER_H

#include "pd_dsp.h"

#ifndef PD_LOOPER_SECONDS
#define PD_LOOPER_SECONDS 7    /* 7 s at 44.1 kHz is 159 KB of the pool (9 s before PUNCH took ~140 KB) */
#endif
#define PD_LOOPER_BLOCK 256    /* samples a block: each has its own ADPCM state and peak */
#define PD_LOOPER_FADE 64      /* samples faded at the loop's ends and when playback starts or stops */

enum { PD_LOOP_EMPTY, PD_LOOP_RECORD, PD_LOOP_PLAY, PD_LOOP_OVERDUB, PD_LOOP_STOP };
enum { PD_LOOP_LEVEL, PD_LOOP_PARAMS };

extern const PendelDSP PD_LOOPER;

/* the one-button cycle: empty -> record -> play -> overdub -> play ...; stopped -> play */
void pd_looper_press(void *state);
void pd_looper_stop(void *state);
void pd_looper_clear(void *state);
int pd_looper_state(const void *state);
uint32_t pd_looper_length(const void *state);   /* samples, 0 while empty or recording the first pass */
/* for drawing: the peak of each PD_LOOPER_BLOCK samples (|x| >> 6, at most 255), how many samples there are (while
 * recording: so far), the play / record position, the room */
const uint8_t *pd_looper_peek(const void *state, uint32_t *len, uint32_t *pos, uint32_t *cap);

/* for the deck (pd_deck): the tape as it stands (len 0 while empty or recording), and the loop's own playhead */
typedef struct {
    const uint8_t *codes;
    const int16_t *bpred;
    const uint8_t *bidx;
    uint32_t len, pos;
} pd_loop_view;
void pd_looper_view(const void *state, pd_loop_view *v);
/* on: the deck has the record, the loop's playback fades out (PD_LOOPER_FADE) but its playhead runs on, so the
 * beat is kept; off: it fades back in where it is */
void pd_looper_hold(void *state, int on);
/* the playhead to pos (mod the length), the decoder primed there: the deck lets go of the record where it is */
void pd_looper_seek(void *state, uint32_t pos);

/* the tape rewritten as it plays (each pass onto the last, so it builds up), from the next block on:
 * WEAR: a little level and top lost a pass, the re-recording's hiss, now and then a flake (a dropout);
 * EVOLVE: now and then a slice (slice samples: a beat's eighth, say) taken from one or two slices either side */
void pd_looper_wear(void *state, int on);
void pd_looper_evolve(void *state, int on, uint32_t slice);
int pd_looper_wearing(const void *state);
int pd_looper_evolving(const void *state);
int pd_looper_rewriting(const void *state);     /* playing, and wear or evolve writing the tape now */

/* GRAB (live grab): with ROLL on, the back half of the tape records what comes in, round and round, whenever the
 * front half is free (empty, or the loop fits in it); GRAB takes the n samples that ended `back` samples ago and
 * makes them the loop (in the front half: decoded and re-encoded, PD_LOOPER_GRAB_RATE samples a call), then plays
 * it from where it would be now, so a grab ending on a bar line plays on the beat. The loop before it fades out. */
#define PD_LOOPER_GRAB_RATE 256u
void pd_looper_roll(void *state, int on);
uint32_t pd_looper_roll_room(const void *state);   /* the most a grab can take now (0: nothing rolled yet) */
int pd_looper_grab(void *state, uint32_t n, uint32_t back);   /* 0, or -1: not that much rolled */
int pd_looper_grabbing(const void *state);

/* Quantized / fixed-length recording: wait `delay` samples (0 = start now), record exactly `len` samples
 * (0 = manual close) and auto-close into PLAY on the exact sample. Calling pd_looper_stop/clear cancels arming. */
void pd_looper_arm(void *state, uint32_t len, uint32_t delay);
int pd_looper_armed(const void *state);

#endif
