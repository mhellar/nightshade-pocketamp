/* SPDX-License-Identifier: GPL-3.0-only
 * Port of FX//MASTER (tds3_keys, 2026-11-18) to Pendel; Pendel: Copyright (C) 2026 Leo Kuroshita (@kurogedelic),
 * Hügelton Instruments. */
/* PUNCH: 36 punch-in effects at the end of the chain (after the looper and the deck), in three banks of twelve.
 * Hold one = in, let go = out, any number stack; a latched one stays in. Each has one AMOUNT (0..PD_PARAM_MAX), its
 * own and kept.
 *
 *   TIME   the read head of a slip buffer (the last ~1.5 s of what comes in, at half rate): STUTTER REVERSE TAPE STOP
 *          GATE ROLL SCRATCH VARISPEED SHUFFLE FREEZE SPINBACK SLOW-MO BUILD. Let go and the live sound is back at
 *          once (nothing was lost: the slip). The newest TIME effect owns the head; GATE stacks with any of them.
 *   TONE   a mono chain: LOWPASS HIGHPASS TELEPHONE WAH VOWEL BITCRUSH DECIMATE DRIVE RING MOD RESONATOR KILL LO-FI
 *   SPACE  stereo: ECHO PING PONG REVERB SHIMMER FLANGER PHASER CHORUS AUTOPAN PITCH SUB DUB THROW WIDE.
 *          ECHO, PING PONG and DUB THROW share one delay line (the newest of them sets its character), REVERB and
 *          SHIMMER one reverb; they are sends, so their tails ring on after the pad is let go.
 *
 * Nothing on and the tails gone: the output is the input, bit for bit. Integer only, no 64-bit multiplies of its own
 * (the filters are pd_svf). Controls go through volatile fields read at a block's start, as the deck's do. */
#ifndef PD_PUNCH_H
#define PD_PUNCH_H

#include "pd_dsp.h"

#define PD_PUNCH_FX 36
#define PD_PUNCH_BANK 12
enum { PD_PB_TIME, PD_PB_TONE, PD_PB_SPACE, PD_PUNCH_BANKS };

enum {
    /* TIME */
    PD_P_STUTTER, PD_P_REVERSE, PD_P_TAPESTOP, PD_P_GATE, PD_P_ROLL, PD_P_SCRATCH, PD_P_VARISPEED, PD_P_SHUFFLE,
    PD_P_FREEZE, PD_P_SPINBACK, PD_P_SLOWMO, PD_P_BUILD,
    /* TONE */
    PD_P_LOWPASS, PD_P_HIGHPASS, PD_P_PHONE, PD_P_WAH, PD_P_VOWEL, PD_P_CRUSH, PD_P_DECIMATE, PD_P_DRIVE, PD_P_RING,
    PD_P_RESONATOR, PD_P_KILL, PD_P_LOFI,
    /* SPACE */
    PD_P_ECHO, PD_P_PINGPONG, PD_P_REVERB, PD_P_SHIMMER, PD_P_FLANGER, PD_P_PHASER, PD_P_CHORUS, PD_P_AUTOPAN,
    PD_P_PITCH, PD_P_SUB, PD_P_DUB, PD_P_WIDE,
};

extern const char *const PD_PUNCH_NAME[PD_PUNCH_FX];      /* "STUTTER" .. */
extern const char *const PD_PUNCH_KNOB[PD_PUNCH_FX];      /* what the amount is: "LENGTH" .. */
extern const char *const PD_PUNCH_BANK_NAME[PD_PUNCH_BANKS];
extern const int16_t PD_PUNCH_DEF[PD_PUNCH_FX];           /* each amount's default */

/* who holds an effect: each source has its own bit, so the unit's push and a MIDI pad do not let go of each other */
enum { PD_PH_UNIT = 1, PD_PH_MIDI = 2, PD_PH_FADER = 4 };

extern const PendelDSP PD_PUNCH;   /* process(): mono in, the stereo output's mid (pd_punch_render gives both sides) */

size_t pd_punch_mem(void);
/* one block: mono in, stereo out (Q15 with headroom, as pd_sample) */
void pd_punch_render(void *p, const pd_sample *in, pd_sample *l, pd_sample *r, unsigned frames);

void pd_punch_hold(void *p, unsigned fx, unsigned who, int on);
void pd_punch_latch(void *p, unsigned fx, int on);
void pd_punch_unlatch_all(void *p);                       /* and lets go of everything held */
void pd_punch_amount(void *p, unsigned fx, int32_t v);    /* 0..PD_PARAM_MAX */
int32_t pd_punch_get_amount(const void *p, unsigned fx);
/* how hard it is played (a pad's pressure, a fader), 0..PD_PARAM_MAX, -1: not driven (the amount as set). Driven, the
 * amount follows its effect's range from gentle to hot (PD_PUNCH_RANGE: STUTTER long -> short, LOWPASS open -> shut,
 * REVERB small -> huge ...); an effect with no range (KILL, ECHO, PITCH: choices or a pitch) keeps its amount. It goes
 * back to -1 when the effect is let go of (no holder, not latched) */
void pd_punch_drive(void *p, unsigned fx, int32_t v);
extern const int16_t PD_PUNCH_RANGE[PD_PUNCH_FX][2];      /* gentle, hot; -1: none */
int pd_punch_is_on(const void *p, unsigned fx);           /* held or latched */
int pd_punch_is_latched(const void *p, unsigned fx);
int pd_punch_active(const void *p);                       /* anything on, or a tail still ringing */

/* the amount in words, for the screen: "250 MS", "1.50X", "-3 ST" (at most 11 characters) */
void pd_punch_value_text(unsigned fx, int32_t v, char *out);

/* FLYWHEEL: ECHO's feedback, Q15 (18022 = 0.55 as set; above ~0.75 it is clipped as it goes round: a dub throw) */
void pd_punch_echo_fb(void *p, int32_t fb);
#endif
