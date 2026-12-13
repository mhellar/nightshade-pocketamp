/* SPDX-License-Identifier: GPL-3.0-only
 * Port of NU//METAL SKRATCHMASTER PRO 4.0's deck (FM-1) to Pendel; Pendel: Copyright (C) 2026 Leo Kuroshita
 * (@kurogedelic), Hügelton Instruments. */
/* The deck: a turntable under the looper's tape. Whatever the looper holds (an MPC loop, a riff) is the record.
 * Touch it (the jog, a technique, a backspin, a brake, a freeze, the cut) and the deck takes the record from the
 * loop: the loop's playback fades out under it while its playhead runs on, so the beat is kept. Let go and, with
 * DROP = GRID, the loop comes back where the beat is (after a backspin or a brake: on the next bar); with DROP = FREE
 * the motor pulls the record back to speed from where the hand left it and the loop plays on from there.
 *
 * Its output is what comes in (the loop included) plus the deck. Integer only, no 64-bit multiplies. */
#ifndef PD_DECK_H
#define PD_DECK_H

#include "pd_dsp.h"

enum { PD_DECK_LEVEL, PD_DECK_REACH, PD_DECK_TORQUE, PD_DECK_DROP, PD_DECK_PITCH, PD_DECK_JOG, PD_DECK_PARAMS };
enum { PD_DROP_GRID, PD_DROP_FREE };

/* the techniques, scored like TTM (turntablist transcription); COMBO strings routines of four together */
enum { PD_TECH_BABY, PD_TECH_DRAG, PD_TECH_STAB, PD_TECH_FWD, PD_TECH_BACK, PD_TECH_CHIRP, PD_TECH_TRANS,
       PD_TECH_TEAR, PD_TECH_FLARE, PD_TECH_FLARE2, PD_TECH_ORBIT, PD_TECH_CRAB, PD_TECH_TWIDDLE, PD_TECH_TAZER,
       PD_TECH_SCRIBBLE, PD_TECH_HYDRO, PD_TECH_LASER, PD_TECH_COMBO, PD_TECHS };
extern const char *const PD_TECH_NAME[PD_TECHS];

/* what the deck is doing */
enum { PD_DK_OFF,      /* the loop plays, the deck is silent and its needle follows the loop's playhead */
       PD_DK_FOLLOW,   /* the needle rides the playhead with the fader under the CUT */
       PD_DK_HAND,     /* the jog: the hand on the record */
       PD_DK_SCR,      /* a technique, held */
       PD_DK_THROW,    /* let go mid-flick: it spins on and drifts back to the motor's speed */
       PD_DK_SPIN,     /* the backspin */
       PD_DK_BRAKE,    /* the motor's power off: slower and slower, to a stop */
       PD_DK_FRZ,      /* a sliver of the record looped */
       PD_DK_MOTOR,    /* FREE: the motor pulls the record to speed; at speed the loop takes over from there */
       PD_DK_WAIT,     /* GRID: silent until the bar comes round, then the loop drops in */
       PD_DK_GRAIN,    /* dual-grain overlapping granular cloud (scrubbable with HAND, pitched with PITCH) */
       PD_DK_REV,      /* backwards tape playback, grid-locked on release */
       PD_DK_HALF,     /* half-time chopped & screwed playback */
       PD_DK_CHOP,     /* tempo-synced beat-mash / glitch slicer (jumps slices, occasional reverse/flip) */
       PD_DK_RISER,    /* accelerating pitch-climbing beat-repeat buildup */
       PD_DK_SLICE,    /* FLYWHEEL: the loop cut at its hits, each wheel click plays the next (or, turned back, the one
                        * before, backwards); held still for two beats it lets go */
       PD_DK_VARI,     /* FLYWHEEL: the tape at a speed the hand sets, -2x .. +2x */
       PD_DK_MODES };

/* live performance loop FX modes (beyond scratch & freeze) */
enum { PD_LFX_FREEZE, PD_LFX_GRAIN, PD_LFX_REV, PD_LFX_HALF, PD_LFX_CHOP, PD_LFX_RISER, PD_LFX_COUNT };
extern const char *const PD_LFX_NAME[PD_LFX_COUNT];

extern const PendelDSP PD_DECK;

void pd_deck_attach(void *deck, void *looper);           /* the looper (PD_LOOPER) whose tape is the record */
void pd_deck_set_beat(void *deck, uint32_t samples);     /* a beat's length; 0: guessed from the loop (70..140 BPM) */
uint32_t pd_deck_beat(const void *deck);                 /* the beat in use, samples (0: no record) */

void pd_deck_jog(void *deck, int32_t clicks);            /* the encoder's detents: the hand turns the record */
void pd_deck_scrub(void *deck, int32_t samples);         /* the hand moves the record so many samples (a fader) */
void pd_deck_scratch(void *deck, int on);                /* hold: the technique, locked to the beat */
void pd_deck_technique(void *deck, unsigned t);          /* PD_TECH_*: held now, the next loop of it is the new one */
unsigned pd_deck_get_technique(const void *deck);
void pd_deck_backspin(void *deck);
void pd_deck_brake(void *deck);                          /* again while braking or stopped: the power back on */
void pd_deck_freeze(void *deck, int on);
void pd_deck_loopfx(void *deck, unsigned lfx, int on);   /* hold any PD_LFX_* mode */
void pd_deck_cut(void *deck, int on);                    /* the transformer: the fader shut every other 32nd */
void pd_deck_hamster(void *deck, int on);                /* the fader's clicks reversed */

/* FLYWHEEL. SLICE: the cut points (samples, ascending, the first 0; at most PD_DECK_SLICES), set from the main loop
 * while no slice plays; a hit moves `steps` slices on (negative: back, played backwards); the ratchet (div 16 or 32,
 * 0 off) retriggers the slice in hand every 1/div note. VARI: the tape at `rate` (Q12, 4096 = 1x, negative
 * backwards) while on. GRAIN still: the cloud stays where the hand leaves it (no drift). */
#define PD_DECK_SLICES 16
void pd_deck_slices(void *deck, const uint32_t *starts, unsigned n);
void pd_deck_slice_hit(void *deck, int32_t steps);
void pd_deck_ratchet(void *deck, unsigned div);
void pd_deck_vari(void *deck, int on, int32_t rate);
void pd_deck_grain_still(void *deck, int on);
void pd_deck_boost(void *deck, unsigned db);              /* the hand's moves (scratch, jog, backspin, throw): +0..6 dB */

/* for drawing */
typedef struct {
    uint8_t mode, tech, gate, hamster;
    uint16_t fader;            /* 0..32767 */
    int32_t speed;             /* Q12: 4096 = the record at its own speed, negative backwards */
    uint32_t pos, len;         /* the needle and the record, samples */
    uint32_t angle;            /* the platter's rotation, 2^32 a turn (33 1/3 rpm at speed) */
    uint32_t tech_ph;          /* where in the technique, Q16 beats */
    uint8_t slice, nslice;     /* SLICE: the slice in hand, how many */
} pd_deck_info;
void pd_deck_get_info(const void *deck, pd_deck_info *info);

/* the technique's score, for drawing: the record 0..32767 of the REACH at ph (Q16 beats), the fader 1 open */
int32_t pd_deck_tech_pos(unsigned t, uint32_t ph);
unsigned pd_deck_tech_open(unsigned t, uint32_t ph, int hamster);
unsigned pd_deck_tech_beats(unsigned t);

#endif
