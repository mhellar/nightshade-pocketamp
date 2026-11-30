/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Pendel, the application (memos/2026-10-28_ui_plan.md).
 *
 * An effects unit with a tape, its HOME the chain top to bottom: four cards, EFX1, EFX2, EFX3 (each OFF or an effect)
 * and AMP; the TAPE band; the scope, where the input's gain is set. The input (gain, gate and low cut: MENU) runs
 * through EFX1..3, the amp, then the tape.
 * Keys (Felucca's manners): UP / DN (the LEFT / RIGHT buttons) move the focus, L / R (the knob) set its value, both
 * repeating when held (faster after a second); SEL (the knob's push) acts when let go: on HOME it opens the card in
 * focus (on the scope, IN, the TUNER); on the TAPE band it records, closes, overdubs (on the press when it starts or closes a take: timing), held
 * 0.7 s it stops, 2 s it clears. L+R: the default. HOME: a tap goes home (or closes MENU), held 0.7 s it opens MENU.
 * LOOP (VOL+) works the tape from any page, on the press: record, close, overdub, play; STOP (VOL-) stops it (stopped:
 * a tap plays from the top), held 2 s it clears.
 * Pages: HOME, an EFX slot, AMP, MENU, and from MENU the METRONOME (its click mixed into the output) and the TUNER
 * (it listens to the input, the sound going on; also the push on HOME's scope). */
#include "app.h"

#include "pd_deck.h"
#include "pd_effects.h"
#include "pd_looper.h"
#include "pd_metro.h"
#include "pd_modules.h"
#include "pd_punch.h"
#include "pd_rack.h"
#include "pd_tuner.h"
#include "pd_wob.h"
#include "ui_icons.h"

#ifndef APP_POOL
#define APP_POOL __attribute__((section(".pool")))
#endif
#define ARENA_BYTES (336u * 1024u)

/* ------------------------------------------------------- parameters --- */

enum { F_PCT, F_CHOICE, F_SEMI, F_MS, F_HZ, F_X4, F_X8, F_OFFPCT, F_RATE, F_PITCH, F_BITS };

typedef struct {
    const char *name;
    int32_t def;
    uint8_t fmt, choices;
    const char *const *labels;
    uint8_t icon;                /* IC_* */
    const uint8_t *vicons;       /* a choice: its icons, IC_* */
} param_t;

typedef struct {
    const char *name;            /* short, for the cards and lists */
    uint8_t icon;
    const PendelDSP *dsp;
    uint8_t graph, np;
    param_t p[10];
} kind_t;

static const char *const WAVES[] = { "SAW", "SQUARE", "TRI", "SINE" };
static const char *const MODES[] = { "LP", "BP", "HP", "LADDER", "SALLEN" };
static const uint8_t WAVE_IC[] = { IC_SAW, IC_SQUARE, IC_TRI, IC_SINE };
static const uint8_t MODE_IC[] = { IC_LP, IC_BP, IC_HP, IC_LP, IC_LP };
static const char *const AMP_MODELS[PD_AMP_MODELS] = { "OFF", "CLEAN", "CRUNCH", "LEAD" };
static const char *const OFF_ON[] = { "OFF", "ON" };

enum { K_SYNTH, K_INPUT, K_DRIVE, K_DELAY, K_FILTER, K_GAIN,
       K_FUZZ, K_WAH, K_CRUSH, K_FLANGER, K_PHASER, K_TREMOLO, K_WOBBLE, K_NOISE, K_PITCH, K_ROOM, K_AMP, K_COUNT };
static const kind_t KINDS[K_COUNT] = {
    { "SYNTH", IC_SYNTH, &PD_SYNTH, UI_G_SYNTH, PD_SYN_PARAMS,
      { { "WAVE", 0, F_CHOICE, 4, WAVES, IC_SAW, WAVE_IC }, { "TUNE", 16384, F_SEMI, 0, 0, IC_TUNE, 0 },
        { "CUTOFF", 18000, F_HZ, 0, 0, IC_CUTOFF, 0 }, { "RESONANCE", 8000, F_PCT, 0, 0, IC_RESO, 0 },
        { "ENV AMOUNT", 12000, F_PCT, 0, 0, IC_ENV, 0 }, { "ATTACK", 2000, F_PCT, 0, 0, IC_ATTACK, 0 },
        { "DECAY", 14000, F_PCT, 0, 0, IC_DECAY, 0 }, { "SUSTAIN", 20000, F_PCT, 0, 0, IC_SUSTAIN, 0 },
        { "RELEASE", 12000, F_PCT, 0, 0, IC_RELEASE, 0 }, { "LEVEL", 26000, F_PCT, 0, 0, IC_LEVEL, 0 } } },
    { "INPUT", IC_INPUT, &PD_INPUT, UI_G_SCOPE, PD_IN_PARAMS,
      { { "GAIN", 4096, F_X8, 0, 0, IC_AMP, 0 }, { "GATE", 0, F_OFFPCT, 0, 0, IC_GATE, 0 },
        { "LOW CUT", 0, F_OFFPCT, 0, 0, IC_LOWCUT, 0 } } },
    { "DRIVE", IC_DRIVE, &PD_FX_DRIVE, UI_G_DRIVE, PD_DRV_PARAMS,
      { { "DRIVE", 12000, F_PCT, 0, 0, IC_DRIVE, 0 }, { "TONE", 20000, F_PCT, 0, 0, IC_TONE, 0 },
        { "LEVEL", 20000, F_PCT, 0, 0, IC_LEVEL, 0 } } },
    { "DELAY", IC_DELAY, &PD_FX_DELAY, UI_G_DELAY, PD_DLY_PARAMS,
      { { "TIME", 12000, F_MS, 0, 0, IC_TIME, 0 }, { "FEEDBACK", 12000, F_PCT, 0, 0, IC_FEEDBACK, 0 } } },
    { "FILTER", IC_FILTER, &PD_FX_FILTER, UI_G_FILTER, PD_FLT_PARAMS,
      { { "CUTOFF", 20000, F_HZ, 0, 0, IC_CUTOFF, 0 }, { "RESONANCE", 6000, F_PCT, 0, 0, IC_RESO, 0 },
        { "MODE", 0, F_CHOICE, PD_FLT_MODES, MODES, IC_FILTER, MODE_IC } } },
    { "GAIN", IC_GAIN, &PD_FX_GAIN, UI_G_GAIN, PD_GAIN_PARAMS, { { "GAIN", 8192, F_X4, 0, 0, IC_GAIN, 0 } } },
    /* pd_effects.c: two values each, the scope above them */
    { "FUZZ", IC_FUZZ, &PD_FX_FUZZ, UI_G_SCOPE, PD_FUZZ_PARAMS,
      { { "FUZZ", 16000, F_PCT, 0, 0, IC_FUZZ, 0 }, { "BIAS", 6000, F_PCT, 0, 0, IC_BIAS, 0 } } },
    { "WAH", IC_WAH, &PD_FX_WAH, UI_G_SCOPE, PD_WAH_PARAMS,
      { { "SENS", 20000, F_PCT, 0, 0, IC_ENV, 0 }, { "RESONANCE", 20000, F_PCT, 0, 0, IC_RESO, 0 } } },
    { "CRUSH", IC_CRUSH, &PD_FX_CRUSH, UI_G_SCOPE, PD_CRUSH_PARAMS,
      { { "BITS", 16384, F_BITS, 0, 0, IC_CRUSH, 0 }, { "DOWNSAMPLE", 6000, F_PCT, 0, 0, IC_STEPS, 0 } } },
    { "FLANGER", IC_FLANGER, &PD_FX_FLANGER, UI_G_SCOPE, PD_FLG_PARAMS,
      { { "RATE", 9000, F_RATE, 0, 0, IC_RATE, 0 }, { "FEEDBACK", 16000, F_PCT, 0, 0, IC_FEEDBACK, 0 } } },
    { "PHASER", IC_PHASER, &PD_FX_PHASER, UI_G_SCOPE, PD_PHS_PARAMS,
      { { "RATE", 9000, F_RATE, 0, 0, IC_RATE, 0 }, { "DEPTH", 20000, F_PCT, 0, 0, IC_DEPTH, 0 } } },
    { "TREMOLO", IC_TREMOLO, &PD_FX_TREMOLO, UI_G_SCOPE, PD_TRM_PARAMS,
      { { "RATE", 19000, F_RATE, 0, 0, IC_RATE, 0 }, { "DEPTH", 20000, F_PCT, 0, 0, IC_DEPTH, 0 } } },
    { "WOBBLE", IC_WOBBLE, &PD_FX_WOBBLE, UI_G_SCOPE, PD_WOB_PARAMS,
      { { "RATE", 12000, F_RATE, 0, 0, IC_RATE, 0 }, { "DEPTH", 8000, F_PCT, 0, 0, IC_DEPTH, 0 } } },
    { "NOISE", IC_NOISE, &PD_FX_NOISE, UI_G_SCOPE, PD_NOISE_PARAMS,
      { { "HISS", 12000, F_PCT, 0, 0, IC_NOISE, 0 }, { "CRACKLE", 12000, F_PCT, 0, 0, IC_PROB, 0 } } },
    { "PITCH", IC_PITCH, &PD_FX_PITCH, UI_G_SCOPE, PD_PIT_PARAMS,
      { { "PITCH", 24576, F_PITCH, 0, 0, IC_PITCH, 0 }, { "FEEDBACK", 0, F_PCT, 0, 0, IC_FEEDBACK, 0 } } },
    { "ROOM", IC_ROOM, &PD_FX_ROOM, UI_G_SCOPE, PD_ROOM_PARAMS,
      { { "SIZE", 16384, F_PCT, 0, 0, IC_SIZE, 0 }, { "DECAY", 18000, F_PCT, 0, 0, IC_DECAY, 0 } } },
    /* the AMP card's, after EFX3 (pd_effects.c): MODEL OFF passes the sound */
    { "AMP", IC_AMP, &PD_FX_AMP, UI_G_SCOPE, PD_AMP_PARAMS,
      { { "MODEL", PD_AMP_CLEAN, F_CHOICE, PD_AMP_MODELS, AMP_MODELS, IC_AMP, 0 },
        { "GAIN", 12000, F_PCT, 0, 0, IC_DRIVE, 0 }, { "BASS", 16384, F_PCT, 0, 0, IC_LP, 0 },
        { "MID", 16384, F_PCT, 0, 0, IC_BP, 0 }, { "TREBLE", 16384, F_PCT, 0, 0, IC_HP, 0 },
        { "LEVEL", 16384, F_PCT, 0, 0, IC_LEVEL, 0 }, { "CAB", 1, F_CHOICE, 2, OFF_ON, IC_SPEAKER, 0 } } },
};

/* a module the app made: its kind and its parameters as set */
typedef struct {
    uint8_t kind;
    pd_node node;
    int32_t v[10];
} unit_t;

/* ------------------------------------------------------------- state --- */

static uint8_t pool[ARENA_BYTES] APP_POOL;
static pd_arena arena;
static pd_engine eng;

/* the deck can take the record: a closed loop, playing, overdubbing or stopped */
static int deck_ready(void)
{
    int st = pd_looper_state(eng.looper.state);
    return st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB || st == PD_LOOP_STOP;
}
static int on_deck(void);                 /* HOME with the TAPE band in focus, and a record on it */
static unit_t synth_u, input_u;
static unit_t fx_u[PD_RACK_SLOTS];        /* in rack order: fx_u[i] is eng.fx.slot[i] */
static unit_t spare[PD_RACK_SLOTS * 2];   /* effects no slot holds, kept for reuse (their memory stays in the arena) */
static unsigned nspare;
static ui_model_t mdl;

enum { P_HOME, P_SOURCE, P_FXEDIT, P_MENU, P_METRO, P_TUNER, P_PUNCH, P_COUNT };

/* the three EFX slots: the rack's slots 0..2, always there; an OFF slot is bypassed (its last effect kept) */
#define NSLOT 3u
#define SK_OFF 0xFFu
static uint8_t slot_kind[NSLOT];          /* SK_OFF or K_* */
static const char *const SLOT_NAMES[NSLOT] = { "EFX1", "EFX2", "EFX3" };
#define AMP_SLOT 3u                       /* the rack's slot 3 (fx_u[3]): the AMP card, always there */
#define TAPE_FOCUS 4u                     /* HOME: EFX1..3, AMP, then the TAPE band */
#define SCOPE_FOCUS 5u                    /* and the scope: the input's gain (the push: the TUNER) */
#define amp_model() ((unsigned)fx_u[AMP_SLOT].v[PD_AMP_MODEL])
/* an EFX slot's page: TYPE, MIX, then the effect's values; the AMP's: its values alone */
#define EDIT_FIRST() (ui.edit == AMP_SLOT ? 0u : 2u)
static struct {
    uint8_t page, home_focus, row[P_COUNT];
    uint8_t edit;                         /* P_FXEDIT: the slot */
    uint8_t edit_row[AMP_SLOT + 1u];      /* each slot's page (EFX1..3, AMP): its row, kept */
    uint8_t menu, menu_sel;
    uint8_t palette;                      /* MENU > COLOR */
    int32_t master, loop_level;
    uint8_t note;
    uint32_t bpm10;                       /* the tempo (1/10 BPM): MENU > TEMPO (120), or a loop's */
    uint32_t loop_len, loop_beats;        /* the loop the tempo was taken from, and its beats */
} ui;

/* audio side: a ring of the latest output for the scope, the block peaks */
#define RING 1024u
static int16_t ring_buf[RING];
static volatile uint32_t ring_w;
static volatile uint16_t peak_in, peak_out;
static volatile uint32_t clock_s;           /* samples since start */

/* the metronome (MENU > METRONOME): its clock is the header's beat; the audio follows the tempo or a loop */
static pd_metro metro;
static uint32_t metro_bpm10;                /* the tempo the clock was last set to (audio side) */
static uint8_t metro_following;             /* the clock follows the loop (audio side) */

/* the tuner (MENU > TUNER): while it is open the input goes, decimated, into the scope's
 * ring (the scope is not on screen then: the two share its 2 KB) */
_Static_assert(RING * sizeof ring_buf[0] >= PD_TUNER_N * sizeof(int16_t), "the tuner borrows the scope's ring");
static pd_tuner tun;
static volatile uint8_t tuner_on;
static uint8_t tuner_back;                  /* the page its push goes back to: HOME (from the scope) or MENU */
static struct {
    int32_t c16;                            /* the pitch shown, 1/16 cent above note 0, smoothed */
    uint32_t hz10, t;                       /* its frequency; when it was last heard (ms) */
    uint8_t ok;
} tn;
#define TUNER_HOLD_MS 600u                  /* a pitch stays on screen this long after the string fades */

/* -------------------------------------------------------------- units --- */

static void unit_set(unit_t *u, unsigned i, int32_t v)
{
    const param_t *p = &KINDS[u->kind].p[i];
    if (p->choices) {                      /* a choice: stored as its index, set as the middle of its range */
        v = v < 0 ? 0 : v >= p->choices ? p->choices - 1 : v;
        u->v[i] = v;
        u->node.dsp->set_param(u->node.state, i, (int32_t)(((2 * v + 1) * 32768) / (2 * p->choices)));
        return;
    }
    u->v[i] = v < 0 ? 0 : v > PD_PARAM_MAX ? PD_PARAM_MAX : v;
    u->node.dsp->set_param(u->node.state, i, u->v[i]);
}

static int unit_make(unit_t *u, unsigned kind)
{
    u->kind = (uint8_t)kind;
    if (pd_node_make(&u->node, &arena, KINDS[kind].dsp, PD_FS))
        return -1;
    for (unsigned i = 0; i < KINDS[kind].np; i++)
        unit_set(u, i, KINDS[kind].p[i].def);
    return 0;
}

/* the next rack slot, at start-up (EFX1..3, AMP) */
static int fx_add(unsigned kind)
{
    unsigned n = eng.fx.count;
    unit_t u;
    if (n >= PD_RACK_SLOTS || unit_make(&u, kind))
        return -1;
    eng.fx.slot[n].node = u.node;
    eng.fx.slot[n].on = 1;
    eng.fx.slot[n].mix = PD_MIX_WET;
    eng.fx.count = n + 1;
    fx_u[n] = u;
    return (int)n;
}

/* a slot's TYPE: OFF bypasses it; an effect comes from the spares or is made (its memory stays in the arena) */
static const uint8_t SLOT_TYPES[] = {                     /* in a pedalboard's order */
    SK_OFF, K_DRIVE, K_FUZZ, K_FILTER, K_WAH, K_CRUSH, K_PHASER, K_FLANGER, K_TREMOLO, K_WOBBLE, K_PITCH,
    K_DELAY, K_ROOM, K_NOISE, K_GAIN,
};
#define NTYPES (sizeof SLOT_TYPES)

static int slot_set(unsigned i, unsigned kind)
{
    unit_t u;
    if (kind == SK_OFF) {
        slot_kind[i] = SK_OFF;
        eng.fx.slot[i].on = 0;
        return 0;
    }
    if (fx_u[i].kind != kind) {
        unsigned j;
        for (j = 0; j < nspare; j++)
            if (spare[j].kind == kind)
                break;
        if (j < nspare) {
            u = spare[j];
            spare[j] = spare[--nspare];
            u.node.dsp->reset(u.node.state);
        } else if (unit_make(&u, kind)) {
            return -1;                                   /* no room in the arena: the slot stays as it was */
        }
        if (nspare < PD_RACK_SLOTS * 2)
            spare[nspare++] = fx_u[i];
        fx_u[i] = u;
        eng.fx.slot[i].node = u.node;
    }
    slot_kind[i] = (uint8_t)kind;
    eng.fx.slot[i].on = 1;
    return 0;
}

static unsigned type_index(unsigned i)
{
    for (unsigned t = 0; t < NTYPES; t++)
        if (SLOT_TYPES[t] == slot_kind[i])
            return t;
    return 0;
}

/* ------------------------------------------------------------ format --- */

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
static char *put_x(char *d, uint32_t hundredths)          /* 150 -> "1.50x" */
{
    d = put_u(d, hundredths / 100u);
    *d++ = '.';
    *d++ = (char)('0' + hundredths / 10u % 10u);
    *d++ = (char)('0' + hundredths % 10u);
    return put_s(d, "x");
}
static uint32_t pct(int32_t v) { return ((uint32_t)v * 100u + 16383u) / 32767u; }

/* the cutoff scale: 20 Hz * 2^(10 v / 32767), in whole Hz (2^frac by a cubic, within 0.1 %) */
static uint32_t cutoff_hz(int32_t v)
{
    uint32_t oct = (uint32_t)v * 10u / 32767u, f = (uint32_t)v * 10u % 32767u * 65536u / 32767u;   /* frac, Q16 */
    uint32_t m = 65536u + ((f * 45426u) >> 16) + ((((f * f) >> 16) * 15743u) >> 16) + ((((((f * f) >> 16) * f) >> 16) * 4367u) >> 16);
    return (20u << oct) * (m >> 6) >> 10;
}

static void format(char *d, const param_t *p, int32_t v)
{
    switch (p->fmt) {
    case F_CHOICE:
        put_s(d, p->labels[v]);
        break;
    case F_SEMI: {
        int32_t s = ((v - 16384) * 12 + (v >= 16384 ? 8192 : -8192)) / 16384;
        if (s > 0)
            *d++ = '+';
        else if (s < 0)
            *d++ = '-';
        put_s(put_u(d, (uint32_t)(s < 0 ? -s : s)), " ST");
        break;
    }
    case F_MS:
        put_s(put_u(d, 1u + (uint32_t)v * 999u / 32767u), " MS");
        break;
    case F_HZ: {
        uint32_t hz = cutoff_hz(v);
        if (hz >= 1000u) {
            d = put_u(d, hz / 1000u);
            *d++ = '.';
            *d++ = (char)('0' + hz / 100u % 10u);
            put_s(d, " kHz");
        } else {
            put_s(put_u(d, hz), " Hz");
        }
        break;
    }
    case F_RATE: {                                    /* PD_LFO_INC's rate, as the effect runs it */
        uint32_t i = (uint32_t)v >> 7, c = PD_LFO_CHZ[i] + ((PD_LFO_CHZ[i + (i < 256u)] - PD_LFO_CHZ[i]) * ((uint32_t)v & 127u) >> 7);
        d = put_u(d, c / 100u);
        *d++ = '.';
        if (c < 1000u)
            *d++ = (char)('0' + c / 10u % 10u);
        if (c < 100u)
            *d++ = (char)('0' + c % 10u);
        put_s(d, " HZ");
        break;
    }
    case F_PITCH: {
        int32_t s = pd_pitch_semis(v);
        if (s > 0)
            *d++ = '+';
        else if (s < 0)
            *d++ = '-';
        put_s(put_u(d, (uint32_t)(s < 0 ? -s : s)), " ST");
        break;
    }
    case F_BITS:
        put_s(put_u(d, 16u - ((uint32_t)v * 14u + 16383u) / 32768u), " BIT");
        break;
    case F_X4:
        put_x(d, (uint32_t)v * 400u / 32767u);
        break;
    case F_X8:
        put_x(d, (uint32_t)v * 800u / 32767u);
        break;
    case F_OFFPCT:
        if (!v) {
            put_s(d, "OFF");
            break;
        }
        /* fall through */
    default:
        put_s(put_u(d, pct(v)), "%");
        break;
    }
}

/* -------------------------------------------------------------- pages --- */

/* Pendel is an effects rack: the source is the input. APP_SOURCE_SELECT 1 brings back the choice of the synthesizer
 * (its code stays): a SOURCE row on that page, and MIDI notes. */
#define SRC_ROW (APP_SOURCE_SELECT ? 1u : 0u)      /* the source page's rows before the parameters */

static unit_t *src_unit(void) { return eng.source == PD_SRC_INPUT ? &input_u : &synth_u; }

/* MENU (HOME held): the settings, a list like Felucca's: the knob sets the selected row's value, live */
enum { MR_IN_GAIN, MR_IN_GATE, MR_IN_LOWCUT, MR_COLOR, MR_MASTER, MR_TAPE, MR_TEMPO, MR_METRO, MR_TUNER, MR_PUNCH, MR_VERSION, MR_CPU,
       MENU_ROWS };
/* METRONOME: the click, the tempo, the beats in a bar, the accent on the first, the click's level */
enum { MT_CLICK, MT_TEMPO, MT_BEATS, MT_ACCENT, MT_LEVEL, METRO_ROWS };
#define METRO_LEVEL_DEF 16384
#define MENU_HOLD_MS 700u
#define TEMPO_MIN 400u                             /* MENU > TEMPO, in 1/10 BPM: 40 .. 240, 1 BPM a step */
#define TEMPO_MAX 2400u

static unsigned page_rows(void)
{
    switch (ui.page) {
    case P_SOURCE: return SRC_ROW + KINDS[src_unit()->kind].np;
    case P_FXEDIT:
        if (ui.edit == AMP_SLOT)
            return KINDS[K_AMP].np;
        return slot_kind[ui.edit] == SK_OFF ? 1u : 2u + KINDS[slot_kind[ui.edit]].np;   /* TYPE, MIX, params */
    case P_MENU: return MENU_ROWS;
    case P_METRO: return METRO_ROWS;
    case P_PUNCH: return eng.punch.dsp ? PD_PUNCH_FX : 0u;
    default: return 0;
    }
}

static void tape_level_add(int32_t d)
{
    ui.loop_level = ui.loop_level + d < 0 ? 0 : ui.loop_level + d > 32767 ? 32767 : ui.loop_level + d;
    eng.looper.dsp->set_param(eng.looper.state, PD_LOOP_LEVEL, ui.loop_level);
}

/* MENU > TEMPO and METRONOME > TEMPO: whole BPM (a loop holds its own tempo) */
static void tempo_step(int dir, int big)
{
    if (ui.loop_len)
        return;
    int32_t b = (int32_t)ui.bpm10 / 10 * 10 + dir * (big ? 50 : 10);
    ui.bpm10 = (uint32_t)(b < (int32_t)TEMPO_MIN ? TEMPO_MIN : b > (int32_t)TEMPO_MAX ? TEMPO_MAX : b);
}

static void metro_click(int on)
{
    if (on && !metro.on && !ui.loop_len)
        pd_metro_restart(&metro);                        /* switched on: the bar starts now */
    metro.on = (uint8_t)(on != 0);
}

/* one step of L/R on the focused thing: dir -1 / +1, big = the repeat's later, faster steps */
static void adjust(int dir, int big)
{
    int32_t step = big ? 2048 : 512;
    unsigned r = ui.row[ui.page];
    unit_t *u = NULL;
    unsigned pi = 0;
    switch (ui.page) {
    case P_HOME:                                         /* the focused card: its effect's first value, the AMP's gain, the TAPE level */
        if (ui.home_focus < NSLOT) {
            if (slot_kind[ui.home_focus] == SK_OFF)
                return;
            u = &fx_u[ui.home_focus];
            pi = 0;
            break;
        }
        if (ui.home_focus == AMP_SLOT) {
            if (amp_model() == PD_AMP_OFF)
                return;
            u = &fx_u[AMP_SLOT];
            pi = PD_AMP_GAIN;
            break;
        }
        if (ui.home_focus == SCOPE_FOCUS) {
            u = &input_u;
            pi = PD_IN_GAIN;
            break;
        }
        if (ui.home_focus == TAPE_FOCUS)
            tape_level_add(dir * step);
        return;
    case P_MENU:
        if (r >= MR_IN_GAIN && r <= MR_IN_LOWCUT) {
            u = &input_u;
            pi = r - MR_IN_GAIN;
            break;
        }
        if (r == MR_COLOR) {
            ui.palette = (uint8_t)((ui.palette + ui_palette_count() + (uint32_t)(dir > 0 ? 1 : -1)) % ui_palette_count());
            ui_palette(ui.palette);
        } else if (r == MR_MASTER) {
            app_master_step(dir);
        } else if (r == MR_TAPE) {
            tape_level_add(dir * step);
        } else if (r == MR_TEMPO) {
            tempo_step(dir, big);
        } else if (r == MR_METRO) {
            metro_click(dir > 0);
        }
        return;
    case P_METRO:
        if (r == MT_CLICK)
            metro_click(dir > 0);
        else if (r == MT_TEMPO)
            tempo_step(dir, big);
        else if (r == MT_BEATS)
            pd_metro_beats(&metro, (unsigned)((int)metro.beats + dir));
        else if (r == MT_ACCENT)
            metro.accent = dir > 0;
        else if (r == MT_LEVEL)
            metro.level = pd_clamp(metro.level + dir * step, 0, 32767);
        return;
    case P_PUNCH:                                        /* the selected effect's amount (held or not) */
        if (eng.punch.dsp)
            pd_punch_amount(eng.punch.state, r, pd_punch_get_amount(eng.punch.state, r) + dir * step);
        return;
    case P_SOURCE:
        if (SRC_ROW && !r) {
            pd_engine_select(&eng, eng.source == PD_SRC_INPUT ? PD_SRC_INSTRUMENT : PD_SRC_INPUT);
            ui.row[P_SOURCE] = 0;
            return;
        }
        u = src_unit();
        pi = r - SRC_ROW;
        break;
    case P_FXEDIT:
        if (ui.edit == AMP_SLOT) {
            u = &fx_u[AMP_SLOT];
            pi = r;
            break;
        }
        if (r == 0) {                                    /* TYPE: in SLOT_TYPES' order (no wrap) */
            int t = (int)type_index(ui.edit) + (dir > 0 ? 1 : -1);
            if (t >= 0 && t < (int)NTYPES)
                slot_set(ui.edit, SLOT_TYPES[t]);
        } else if (slot_kind[ui.edit] == SK_OFF) {
            return;
        } else if (r == 1) {
            int32_t m = eng.fx.slot[ui.edit].mix + dir * step;
            eng.fx.slot[ui.edit].mix = m < 0 ? 0 : m > PD_MIX_WET ? PD_MIX_WET : m;
        } else if (r < 2u + KINDS[slot_kind[ui.edit]].np) {
            u = &fx_u[ui.edit];
            pi = r - 2u;
            break;
        }
        return;
    default:
        return;
    }
    if (KINDS[u->kind].p[pi].choices)
        unit_set(u, pi, u->v[pi] + dir);
    else
        unit_set(u, pi, u->v[pi] + dir * step);
}

static void reset_value(void)
{
    unsigned r = ui.row[ui.page];
    if (ui.page == P_HOME && ui.home_focus < NSLOT && slot_kind[ui.home_focus] != SK_OFF) {
        unit_set(&fx_u[ui.home_focus], 0, KINDS[slot_kind[ui.home_focus]].p[0].def);
    } else if (ui.page == P_HOME && ui.home_focus == SCOPE_FOCUS) {
        unit_set(&input_u, PD_IN_GAIN, KINDS[K_INPUT].p[PD_IN_GAIN].def);
    } else if (ui.page == P_HOME && ui.home_focus == AMP_SLOT && amp_model() != PD_AMP_OFF) {
        unit_set(&fx_u[AMP_SLOT], PD_AMP_GAIN, KINDS[K_AMP].p[PD_AMP_GAIN].def);
    } else if (ui.page == P_FXEDIT && ui.edit == AMP_SLOT) {
        if (r != PD_AMP_MODEL)                           /* (L+R on MODEL does not switch the amp off) */
            unit_set(&fx_u[AMP_SLOT], r, KINDS[K_AMP].p[r].def);
    } else if (ui.page == P_HOME && ui.home_focus == TAPE_FOCUS) {
        ui.loop_level = 24576;                               /* GRAB MIX 75 %: a grab doubles what plays */
    eng.looper.dsp->set_param(eng.looper.state, PD_LOOP_LEVEL, ui.loop_level);
        eng.looper.dsp->set_param(eng.looper.state, PD_LOOP_LEVEL, ui.loop_level);
    } else if (ui.page == P_SOURCE && r >= SRC_ROW) {
        unit_set(src_unit(), r - SRC_ROW, KINDS[src_unit()->kind].p[r - SRC_ROW].def);
    } else if (ui.page == P_FXEDIT && slot_kind[ui.edit] != SK_OFF && r == 1u) {
        eng.fx.slot[ui.edit].mix = PD_MIX_WET;
    } else if (ui.page == P_FXEDIT && slot_kind[ui.edit] != SK_OFF && r >= 2u && r < 2u + KINDS[slot_kind[ui.edit]].np) {
        unit_set(&fx_u[ui.edit], r - 2u, KINDS[slot_kind[ui.edit]].p[r - 2u].def);
    } else if (ui.page == P_MENU && r <= MR_IN_LOWCUT) {
        unit_set(&input_u, r, KINDS[K_INPUT].p[r].def);
    } else if ((ui.page == P_MENU && r == MR_TEMPO && !ui.loop_len) || (ui.page == P_METRO && r == MT_TEMPO && !ui.loop_len)) {
        ui.bpm10 = 1200;
    } else if (ui.page == P_METRO && r == MT_BEATS) {
        pd_metro_beats(&metro, 4);
    } else if (ui.page == P_METRO && r == MT_LEVEL) {
        metro.level = METRO_LEVEL_DEF;
    }
}

/* the tuner listens while its page is open, the sound going on (TODO: a long-press way in, with the header's hold
 * countdown, once that is in) */
static void tuner_open(int on)
{
    if (on && !tuner_on) {
        pd_tuner_reset(&tun);
        tn.ok = 0;
        tuner_on = 1;
    } else if (!on && tuner_on) {
        tuner_on = 0;
        for (unsigned i = 0; i < RING; i++)                  /* the ring is the scope's again */
            ring_buf[i] = 0;
    }
}

static void go(unsigned page)
{
    tuner_open(page == P_TUNER);
    ui.page = (uint8_t)page;
    unsigned n = page_rows();
    if (n && ui.row[page] >= n)
        ui.row[page] = (uint8_t)(n - 1u);
}

static void select_tap(void)
{
    unsigned r = ui.row[ui.page];
    switch (ui.page) {
    case P_HOME:                                         /* a card's page: its slot or the AMP; the scope: the TUNER (the
                                                          * TAPE band takes the push itself: app_keys) */
        if (ui.home_focus <= AMP_SLOT) {
            ui.edit = ui.home_focus;
            ui.row[P_FXEDIT] = ui.edit_row[ui.edit];
            go(P_FXEDIT);
        } else if (ui.home_focus == SCOPE_FOCUS) {
            tuner_back = P_HOME;
            go(P_TUNER);
        }
        break;
    case P_FXEDIT:
        break;
    case P_MENU:                                         /* the push opens PUNCH, METRONOME, the TUNER */
        if (r == MR_PUNCH && eng.punch.dsp)
            go(P_PUNCH);
        else if (r == MR_METRO)
            go(P_METRO);
        else if (r == MR_TUNER) {
            tuner_back = P_MENU;
            go(P_TUNER);
        }
        break;
    case P_METRO:                                        /* the push flips a switch */
        if (r == MT_CLICK)
            metro_click(!metro.on);
        else if (r == MT_ACCENT)
            metro.accent = !metro.accent;
        break;
    case P_TUNER:                                        /* the push closes it, back where it was opened */
        if (tuner_back == P_MENU)
            ui.row[P_MENU] = MR_TUNER;
        go(tuner_back == P_MENU ? P_MENU : P_HOME);
        break;
    case P_SOURCE:
        if (SRC_ROW && r == 0)
            adjust(1, 0);
        break;
    default:
        break;
    }
}

static void move_focus(int dir)
{
    if (ui.page == P_HOME) {
        int f = (int)ui.home_focus + dir;
        ui.home_focus = (uint8_t)(f < 0 ? 0 : f > (int)SCOPE_FOCUS ? (int)SCOPE_FOCUS : f);
        return;
    }
    unsigned n = page_rows();
    int r = (int)ui.row[ui.page] + dir;
    if (n)
        ui.row[ui.page] = (uint8_t)(r < 0 ? 0 : r >= (int)n ? (int)n - 1 : r);
    if (ui.page == P_FXEDIT)
        ui.edit_row[ui.edit] = ui.row[P_FXEDIT];
}

/* ------------------------------------------------------------ buttons --- */

#define HOLD_MS 400u
#define LOOP_STOP_MS 700u
#define LOOP_CLEAR_MS 2000u
#define REPEAT_MS 70u
#define FAST_MS 1000u


static struct {
    uint8_t down;
    uint32_t t0[6], next[6];
    uint8_t used, held;                   /* a bit per key: took part in a combo / its hold fired */
    uint8_t loop_acted;                   /* the push on the TAPE band acted on the press */
    uint8_t tape_keys;                    /* the push, working the tape this press (on the TAPE band) */
    uint32_t home_t0;                     /* HOME: when it went down, and whether its hold (MENU) fired */
    uint8_t home_held;
    uint32_t stop_t0;                     /* STOP: when it went down; whether it stopped the tape, or its hold cleared it */
    uint8_t stop_acted, stop_held;
    int8_t punch_fx;                      /* PUNCH: the effect the push holds in (-1: none) */
} k;

static void nano_tick(void);              /* the nanoKONTROL2's << / >> held (MIDI below) */
static int on_deck(void) { return ui.page == P_HOME && ui.home_focus == TAPE_FOCUS && deck_ready(); }

static unsigned bit_index(uint8_t b) { unsigned i = 0; while (!(b & 1u)) { b >>= 1; i++; } return i; }

void app_keys(uint8_t down, uint32_t now)
{
    uint8_t pressed = down & (uint8_t)~k.down, released = k.down & (uint8_t)~down;
    unsigned i;

    nano_tick();

    if (pressed & APP_K_HOME) {                              /* HOME: a tap goes home (or closes MENU), a hold opens MENU */
        k.home_t0 = now;
        k.home_held = 0;
    }
    if ((down & APP_K_HOME) && !k.home_held && now - k.home_t0 >= MENU_HOLD_MS) {
        k.home_held = 1;
        ui.menu = 0;
        go(ui.page == P_MENU ? P_HOME : P_MENU);
    }
    if ((released & APP_K_HOME) && !k.home_held) {
        if (on_deck())
            pd_deck_backspin(eng.deck.state);                /* HOME on HOME, on the deck: the backspin */
        ui.menu = 0;
        go(P_HOME);
    }
    if (pressed & APP_K_STOP) {                              /* STOP: a sounding tape stops at once */
        int st = pd_looper_state(eng.looper.state);
        k.stop_t0 = now;
        k.stop_held = 0;
        k.stop_acted = st == PD_LOOP_RECORD || st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB;
        if (k.stop_acted)
            pd_looper_stop(eng.looper.state);
    }
    if ((down & APP_K_STOP) && !k.stop_held && now - k.stop_t0 >= LOOP_CLEAR_MS) {
        k.stop_held = 1;                                     /* held 2 s: clear */
        pd_looper_clear(eng.looper.state);
    }
    if ((released & APP_K_STOP) && !k.stop_acted && !k.stop_held
        && pd_looper_state(eng.looper.state) == PD_LOOP_STOP)
        pd_looper_press(eng.looper.state);                   /* stopped: a tap plays from the top */
    for (i = 0; i < 6u; i++) {
        uint8_t b = (uint8_t)(1u << i);
        if (!(pressed & b))
            continue;
        k.t0[i] = now;
        k.next[i] = now + HOLD_MS;
        k.used &= (uint8_t)~b;
        k.held &= (uint8_t)~b;
        if ((b == APP_K_L || b == APP_K_R) && (down & APP_K_L) && (down & APP_K_R)) {
            reset_value();                                   /* L + R: the default */
            k.used |= APP_K_L | APP_K_R;
            continue;
        }
        if (ui.page == P_PUNCH && eng.punch.dsp) {           /* PUNCH: the push holds the effect in; with it held,
                                                              * LEFT / RIGHT latch it; LEFT + RIGHT let go of all */
            if ((b == APP_K_UP || b == APP_K_DN) && (down & APP_K_UP) && (down & APP_K_DN)) {
                pd_punch_unlatch_all(eng.punch.state);
                k.used |= APP_K_UP | APP_K_DN;
                continue;
            }
            if ((b == APP_K_UP || b == APP_K_DN) && k.punch_fx >= 0) {
                unsigned f = (unsigned)k.punch_fx;
                pd_punch_latch(eng.punch.state, f, !pd_punch_is_latched(eng.punch.state, f));
                k.used |= b;
                continue;
            }
            if (b == APP_K_SEL) {
                k.punch_fx = (int8_t)ui.row[P_PUNCH];
                pd_punch_hold(eng.punch.state, (unsigned)k.punch_fx, PD_PH_UNIT, 1);
                continue;
            }
        }
        k.tape_keys &= (uint8_t)~b;
        if (b == APP_K_SEL && !(k.down & ~b) && ui.page == P_HOME && ui.home_focus == TAPE_FOCUS)
            k.tape_keys |= b;
        if (b == APP_K_LOOP)                                 /* the tape's key, on the press (timing): record, close,
                                                              * overdub, play */
            pd_looper_press(eng.looper.state);
        else if (b == APP_K_UP || b == APP_K_DN)
            move_focus(b == APP_K_UP ? -1 : 1);
        else if (b == APP_K_L || b == APP_K_R)
            adjust(b == APP_K_R ? 1 : -1, 0);
        else if (k.tape_keys & b) {                          /* the tape: a tap records, closes, overdubs; held 0.7 s
                                                              * it stops, 2 s it clears */
            int st = pd_looper_state(eng.looper.state);
            k.loop_acted = st == PD_LOOP_EMPTY || st == PD_LOOP_RECORD;
            if (k.loop_acted)
                pd_looper_press(eng.looper.state);           /* starting or closing a take: on the beat */
            else if (deck_ready()) {
                pd_deck_scratch(eng.deck.state, 1);          /* a record on the deck: the technique while held
                                                              * (overdub: VOL+; stop and clear: VOL-) */
                k.loop_acted = 2;
            }
        } else if (b == APP_K_SEL && (k.down & ~b))
            k.used |= b;
    }

    for (i = 0; i < 6u; i++) {                               /* held */
        uint8_t b = (uint8_t)(1u << i);
        if (!(down & b) || (k.used & b))
            continue;
        uint32_t t = now - k.t0[i];
        if ((b & (APP_K_UP | APP_K_DN | APP_K_L | APP_K_R)) && !ui.menu && (int32_t)(now - k.next[i]) >= 0) {
            k.next[i] = now + REPEAT_MS;
            if (b == APP_K_UP || b == APP_K_DN)
                move_focus(b == APP_K_UP ? -1 : 1);
            else
                adjust(b == APP_K_R ? 1 : -1, t >= FAST_MS);
        }
        if ((k.tape_keys & b) && !k.loop_acted) {
            if (t >= LOOP_CLEAR_MS && !(k.held & 0x80u)) {
                k.held |= 0x80u | b;
                pd_looper_clear(eng.looper.state);
            } else if (t >= LOOP_STOP_MS && !(k.held & b)) {
                k.held |= b;
                pd_looper_stop(eng.looper.state);
            }
        }
    }

    for (i = 0; i < 6u; i++) {                               /* let go */
        uint8_t b = (uint8_t)(1u << i);
        if (!(released & b))
            continue;
        if (b == APP_K_SEL && k.punch_fx >= 0) {
            pd_punch_hold(eng.punch.state, (unsigned)k.punch_fx, PD_PH_UNIT, 0);
            k.punch_fx = -1;
            continue;
        }
        if (k.tape_keys & b) {
            if (k.loop_acted == 2)
                pd_deck_scratch(eng.deck.state, 0);
            else if (!k.loop_acted && !(k.used & b) && !(k.held & b))
                pd_looper_press(eng.looper.state);
            k.held &= (uint8_t)~0x80u;
            k.tape_keys &= (uint8_t)~b;
        } else if (b == APP_K_SEL && !(k.used & b) && !(k.held & b)) {
            select_tap();
        }
    }
    k.down = down;
}

void app_master_step(int dir)
{
    int32_t v = ui.master + dir * 1024;
    ui.master = v < 0 ? 0 : v > 32767 ? 32767 : v;
    eng.master = ui.master;
}

/* the knob: a detent is an L / R step; detents in one direction less than ACC_GAP ms apart take more (Felucca's
 * KNOB ACCEL: 25 ms x2, 16 ms x3, 12 ms x4, 10 ms x5 .. 6 ms or less x8); a choice always moves by one */
#define ACC_GAP 40u
#define ACC_RATE 50u
static struct { uint32_t t; int dir; } knob;

static int focus_is_choice(void)                         /* a list of names (TYPE, MODE, COLOR): one step a detent */
{
    unsigned r = ui.row[ui.page];
    const unit_t *u = 0;
    unsigned pi = 0;
    if (ui.page == P_FXEDIT && ui.edit == AMP_SLOT) {
        u = &fx_u[AMP_SLOT];
        pi = r;
    } else if (ui.page == P_FXEDIT) {
        if (r == 0)
            return 1;
        if (slot_kind[ui.edit] != SK_OFF && r >= 2u) {
            u = &fx_u[ui.edit];
            pi = r - 2u;
        }
    } else if (ui.page == P_HOME && ui.home_focus < NSLOT && slot_kind[ui.home_focus] != SK_OFF) {
        u = &fx_u[ui.home_focus];
    } else if (ui.page == P_MENU) {
        return r == MR_COLOR || r == MR_METRO;
    } else if (ui.page == P_METRO) {
        return r != MT_LEVEL;                            /* (TEMPO: a BPM a detent) */
    }
    return u && pi < KINDS[u->kind].np && KINDS[u->kind].p[pi].choices;
}

void app_knob(int32_t detents, uint32_t now)
{
    int dir = detents > 0 ? 1 : -1;
    int32_t n = detents < 0 ? -detents : detents;
    if (on_deck()) {                                      /* the deck: the knob is the hand on the record; with the
                                                           * push held (the technique playing) it picks the technique */
        if (k.down & APP_K_SEL) {
            int32_t t = (int32_t)pd_deck_get_technique(eng.deck.state) + detents;
            t = ((t % PD_TECHS) + PD_TECHS) % PD_TECHS;
            pd_deck_technique(eng.deck.state, (unsigned)t);
            k.used |= APP_K_SEL;
        } else
            pd_deck_jog(eng.deck.state, detents);
        knob.t = now;
        knob.dir = dir;
        return;
    }
    while (n--) {
        uint32_t gap = now - knob.t, mult = 1;
        if (knob.dir == dir && gap < ACC_GAP)
            mult = gap ? ACC_RATE / gap : 8u;
        mult = mult < 1u ? 1u : mult > 8u ? 8u : mult;
        if (focus_is_choice())
            mult = 1;
        knob.t = now;
        knob.dir = dir;
        if (k.down & APP_K_SEL)
            k.used |= APP_K_SEL;                          /* (a turn while the push is held: the push does not act) */
        while (mult--)
            adjust(dir, 0);
    }
}

void app_power(int32_t level, int usb) { mdl.batt = (uint8_t)(usb ? 4 : level < 0 ? 0xFF : level > 3 ? 3 : level); }

/* --------------------------------------------------------------- MIDI --- */

/* the deck from MIDI (an MPC's pads / Bitwig): notes 48 + t hold technique t (PD_TECH_*: BABY .. COMBO),
 * 35 WOB DIVE held, 36 holds the one chosen, 37 BACKSPIN, 38 BRAKE (again: power on), 39 FREEZE held, 40 CUT held,
 * 41 HAMSTER on/off, 42 DROP GRID/FREE, 43..47 GRAIN/REVERSE/HALF/CHOP/RISER held;
 * CC 20 jog (rel 64), 21 REACH, 22 PITCH, 23 TORQUE, 24 LEVEL, 25 WOB WARP, 26 WOB MOD, 27 WOB SHAPE */
static uint32_t midi_scr;                        /* a bit per note holding the technique */
static uint8_t midi_ham, midi_drop;
static pd_node wob;                              /* WOB bass (dsp NULL: none), declared here for MIDI */

static void deck_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    void *dk = eng.deck.state;
    unsigned type = st & 0xF0u;
    int on = type == 0x90u && d2, off = type == 0x80u || (type == 0x90u && !d2);
    if (type == 0xB0u) {
        if (d1 == 20 && d2 != 64)
            pd_deck_jog(dk, (int32_t)d2 - 64);
        else if (d1 >= 21 && d1 <= 24) {
            static const uint8_t P[4] = { PD_DECK_REACH, PD_DECK_PITCH, PD_DECK_TORQUE, PD_DECK_LEVEL };
            eng.deck.dsp->set_param(dk, P[d1 - 21], (int32_t)d2 * PD_PARAM_MAX / 127);
        } else if (wob.dsp && d1 >= 25 && d1 <= 27) {
            static const uint8_t WP[3] = { PD_WUB_WARP, PD_WUB_MOD, PD_WUB_SHAPE };
            wob.dsp->set_param(wob.state, WP[d1 - 25], (int32_t)d2 * PD_PARAM_MAX / 127);
        }
        return;
    }
    if (!on && !off)
        return;
    if (d1 == 35 && wob.dsp)
        pd_wob_dive(wob.state, on);
    else if (d1 == 36 || (d1 >= 48 && d1 < 48 + PD_TECHS)) {
        uint32_t bit = d1 == 36 ? 1u : 1u << (d1 - 47);
        if (on && d1 >= 48)
            pd_deck_technique(dk, d1 - 48u);
        midi_scr = on ? midi_scr | bit : midi_scr & ~bit;
        pd_deck_scratch(dk, midi_scr != 0);
    } else if (on && d1 == 37)
        pd_deck_backspin(dk);
    else if (on && d1 == 38)
        pd_deck_brake(dk);
    else if (d1 == 39)
        pd_deck_freeze(dk, on);
    else if (d1 >= 43 && d1 <= 47)
        pd_deck_loopfx(dk, (unsigned)(PD_LFX_GRAIN + (d1 - 43)), on);
    else if (d1 == 40)
        pd_deck_cut(dk, on);
    else if (on && d1 == 41)
        pd_deck_hamster(dk, midi_ham ^= 1u);
    else if (on && d1 == 42)
        eng.deck.dsp->set_param(dk, PD_DECK_DROP, (midi_drop ^= 1u) ? PD_PARAM_MAX : 0);
}

/* PUNCH from MIDI: channel 2 from any page, or any channel while the PUNCH page is open (the deck has the rest).
 * Sixteen pads (an MPC Sample sends notes 36 .. 51 on channel 1): 36 .. 47 hold the twelve effects of the bank on
 * screen, 48 / 49 / 50 pick the bank TIME / TONE / SPACE, 51 lets go of everything latched. CC 20 the amount of the
 * pad played last (absolute), CC 21 the selected effect's */
static int8_t midi_punch_last = -1;
static int8_t midi_pad_fx[PD_PUNCH_BANK];             /* the effect each pad holds (-1: none) */
/* the last MIDI message heard (any), for PUNCH's title: what an MPC actually sends */
static volatile uint32_t midi_seen_n;
static volatile uint8_t midi_seen[3];
static uint32_t midi_shown_n, midi_shown_t, frame_now;
/* what a controller just did, for the screen (ui toast) until toast_t + TOAST_MS */
#define TOAST_MS 2000u
static char toast_txt[28];
static uint32_t toast_t;
static void toast3(const char *a, const char *b, const char *c)
{
    char *d = toast_txt, *e = toast_txt + sizeof toast_txt - 1;
    const char *w[3] = { a, b, c };
    for (int i = 0; i < 3; i++) {
        if (!w[i] || !w[i][0])
            continue;
        if (d > toast_txt && d < e)
            *d++ = ' ';
        for (const char *q = w[i]; *q && d < e; q++)
            *d++ = *q;
    }
    *d = 0;
    toast_t = frame_now ? frame_now : 1u;
}

static int punch_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    unsigned type = st & 0xF0u;
    if (!eng.punch.dsp || ((st & 0x0Fu) != 1u && ui.page != P_PUNCH))
        return 0;
    int on = type == 0x90u && d2, off = type == 0x80u || (type == 0x90u && !d2);
    if (type == 0xB0u && (d1 == 20 || d1 == 21)) {
        int f = d1 == 20 ? midi_punch_last : (int)ui.row[P_PUNCH];
        if (f >= 0)
            pd_punch_amount(eng.punch.state, (unsigned)f, (int32_t)d2 * PD_PARAM_MAX / 127);
        return 1;
    }
    if (type == 0xA0u && d1 >= 36 && d1 < 36 + PD_PUNCH_BANK) {   /* then the pad's pressure */
        if (midi_pad_fx[d1 - 36u] >= 0)
            pd_punch_drive(eng.punch.state, (unsigned)midi_pad_fx[d1 - 36u], (int32_t)d2 * PD_PARAM_MAX / 127);
        return 1;
    }
    if (type == 0xD0u) {                                 /* channel pressure: every pad held */
        for (unsigned i = 0; i < PD_PUNCH_BANK; i++)
            if (midi_pad_fx[i] >= 0)
                pd_punch_drive(eng.punch.state, (unsigned)midi_pad_fx[i], (int32_t)d1 * PD_PARAM_MAX / 127);
        return 1;
    }
    if ((on || off) && d1 >= 36 && d1 < 36 + PD_PUNCH_BANK) {
        unsigned i = d1 - 36u;
        if (on) {                                        /* the bank on screen now; its note-off lets go of the same */
            unsigned f = ui.row[P_PUNCH] / PD_PUNCH_BANK * PD_PUNCH_BANK + i;
            midi_pad_fx[i] = (int8_t)f;
            pd_punch_drive(eng.punch.state, f, (int32_t)d2 * PD_PARAM_MAX / 127);   /* how hard: the velocity, */
            pd_punch_hold(eng.punch.state, f, PD_PH_MIDI, 1);
            toast3(PD_PUNCH_NAME[f], "", "");
            midi_punch_last = (int8_t)f;
            if (k.punch_fx < 0)
                ui.row[P_PUNCH] = (uint8_t)f;            /* the screen follows the pads */
        } else if (midi_pad_fx[i] >= 0) {
            pd_punch_hold(eng.punch.state, (unsigned)midi_pad_fx[i], PD_PH_MIDI, 0);
            midi_pad_fx[i] = -1;
        }
        return 1;
    }
    if (on && d1 >= 48 && d1 < 48 + PD_PUNCH_BANKS) {
        if (k.punch_fx < 0)
            ui.row[P_PUNCH] = (uint8_t)((d1 - 48u) * PD_PUNCH_BANK + ui.row[P_PUNCH] % PD_PUNCH_BANK);
        return 1;
    }
    if (on && d1 == 51) {
        pd_punch_unlatch_all(eng.punch.state);
        return 1;
    }
    if (off && d1 >= 48 && d1 <= 51)
        return 1;
    return ui.page == P_PUNCH;                           /* on the page, the deck hears none of it */
}

/* a KORG nanoKONTROL2 (factory CCs; midi_bridge.py moves it to channel 3): eight strips of fader / knob / S M R,
 *   1..3 EFX1..3  knob value 1, fader value 2, S on / off, M next type, R previous type
 *   4    AMP      knob GAIN, fader LEVEL, S on / off (MODEL OFF), M next model, R previous
 *   5    TAPE     fader the hand on the record (its travel: the whole loop), knob the tape's level, S WEAR on / off,
 *                 M EVOLVE on / off (the tape rewritten as it plays: pd_looper_wear / _evolve), R clear (stopped)
 *   6    DECK     knob PITCH, fader LEVEL, S the technique held, M BACKSPIN, R BRAKE
 *   7    DECK     knob TORQUE, fader REACH, S FREEZE held, M CUT held, R HAMSTER on / off
 *   8    MASTER   knob PUNCH's amount (the pad played last), fader the volume, S PUNCH page / HOME, M latch the
 *                 pad played last, R let go of everything latched
 * and the transport: REC record / close / overdub, PLAY play (stopped) or out of overdub, STOP stop, CYCLE DROP
 * GRID / FREE, << >> held the hand turning the record back / forward, TRACK < > the technique, MARKER < > PUNCH's bank */
#define NANO_CH 2u
/* WOB, the wobble bass (strips 1..3 + F5 WARP + MARKER <> SHAPE/MOD), and GRAB (strips 6, 7 + MARKER SET LOOP FX):
 * the last beat / 2 beats / bar / 2 bars of what plays, off the looper's rolling half, snapped to WOB's bar line */
static uint8_t grab_len = 2;
static uint8_t nano_lfx = PD_LFX_FREEZE;                   /* selected LOOP FX held by S7 (FREEZE/GRAIN/REVERSE/HALF/CHOP/RISER) */
static uint8_t nano_rate_held;                             /* bit 0: S2 (1/16), bit 1: M2 (1/8T); both together = WOB DIVE */
static int8_t nano_hand_last = -1;                         /* fader 6, the hand (and grain cloud scrubber) */
static int8_t nano_pitch_semi;                             /* fader 7: deck pitch -12..+12 st (for readout) */
static const char *const GRAB_LEN_NAME[4] = { "1 BEAT", "2 BEATS", "1 BAR", "2 BARS" };
static void wob_choice_set(unsigned id, int n, int c)
{
    wob.dsp->set_param(wob.state, id, (int32_t)(((2 * c + 1) * 32768) / (2 * n)));
}
static int wob_choice(unsigned id, int n) { return pd_wob_get(wob.state, id) * n >> 15; }
static void wob_transpose(int dir)                          /* a semitone, across the octaves (-2 .. +1) */
{
    int r = wob_choice(PD_WUB_ROOT, 12) + dir, o = pd_wob_get_octave(wob.state);
    if (r > 11 && o < 1) {
        r = 0;
        pd_wob_octave(wob.state, 1);
    } else if (r < 0 && o > -2) {
        r = 11;
        pd_wob_octave(wob.state, -1);
    }
    wob_choice_set(PD_WUB_ROOT, 12, pd_clamp(r, 0, 11));
}
static void wob_growl(int32_t v)                            /* GROWL: the FM and the drive, and the vowel with them */
{
    wob.dsp->set_param(wob.state, PD_WUB_GROWL, v);
    wob.dsp->set_param(wob.state, PD_WUB_VOWEL, 9830 + (v * 19661 >> 15));   /* 30 .. 90 % */
}
/* GRAB: 0, or -1 (nothing rolled yet); *took: the samples taken */
static int grab_now(uint32_t *took)
{
    uint32_t since = 0, bar;
    if (wob.dsp && pd_wob_running(wob.state))
        bar = pd_wob_bar(wob.state, &since);
    else
        bar = (uint32_t)PD_FS * 2400u / (ui.bpm10 ? ui.bpm10 : 1200u);   /* four beats at the tempo */
    uint32_t n = grab_len == 0 ? bar / 4u : grab_len == 1 ? bar / 2u : grab_len == 2 ? bar : bar * 2u;
    for (; n >= bar / 4u && n > 0; n /= 2u) {               /* too long for what has rolled: halve it */
        uint32_t back = since % n;
        if (!pd_looper_grab(eng.looper.state, n, back)) {
            *took = n;
            return 0;
        }
    }
    return -1;
}
static uint8_t nano_jog;                              /* 1: << held, 2: >> held */
static uint8_t slot_last[NSLOT];                      /* the type an EFX slot had before S turned it off */
static uint8_t amp_last = PD_AMP_CLEAN;
static uint32_t nano_held[2];                         /* a bit per button CC 32 .. 95, held now */

static void nano_slot_type(unsigned i, int dir)       /* the next / previous effect that fits in the arena */
{
    unsigned t = type_index(i);
    for (unsigned n = 1; n < NTYPES; n++) {
        t = (t + NTYPES + (unsigned)dir) % NTYPES;
        if (SLOT_TYPES[t] != SK_OFF && !slot_set(i, SLOT_TYPES[t]))
            return;
    }
}

static void row_param(ui_row_t *r, const unit_t *u, unsigned i);
/* the readout of a nanoKONTROL2 control just handled: what it changed, read back from the state */
static void nano_readout(uint8_t d1, uint8_t d2)
{
    unsigned c = d1 & 7u, grp = d1 & ~7u;
    int on = d2 >= 64, knob = grp == 0 || grp == 16;
    char v[12];
    ui_row_t t;
    void *dk = eng.deck.state;
    if (!knob && d1 >= 32 && !on)
        return;                                                           /* (a release says nothing) */
    if (d1 < 24 || (d1 >= 32 && d1 < 40) || (d1 >= 48 && d1 < 56) || (d1 >= 64 && d1 < 72)) {
        if (c < 3 && wob.dsp) {
            static const uint8_t FAD[3] = { PD_WUB_CUTOFF, PD_WUB_DEPTH, 0xFF };
            static const uint8_t KNB[3] = { PD_WUB_RESO, PD_WUB_RATE, PD_WUB_GROWL };
            const void *b = wob.state;
            if (grp == 0 && FAD[c] == 0xFF) {
                put_s(put_u(v, pct(pd_wob_get_level(b))), "%");
                toast3("WOB LEVEL", v, "");
            } else if (knob) {
                unsigned id = grp == 0 ? FAD[c] : KNB[c];
                pd_wob_value_text(id, pd_wob_get(b, id), v);
                toast3("WOB", PD_WUB_PARAM_NAME[id], v);
            } else {
                switch (d1) {
                case 32: toast3("WOB", pd_wob_running(b) ? "RUN" : "STOP", ""); break;
                case 48: toast3("WOB", "NEW RIFF", ""); break;
                case 64: toast3("BASS", PD_WUB_VOICE_NAME[pd_wob_get_voice(b) % PD_WUB_VOICES], ""); break;
                case 33: case 49:
                    if (pd_wob_diving(b))
                        toast3("WOB", "DIVE", "-12 ST");
                    else
                        toast3("WOB RATE", PD_WUB_RATE_NAME[pd_wob_rate_now(b) & 7], "");
                    break;
                case 65: toast3("HOLD NOTE", OFF_ON[pd_wob_holding(b) != 0], ""); break;
                case 34: case 50: {
                    int o = pd_wob_get_octave(b);
                    char *d = put_s(v, PD_WUB_NOTE_NAME[wob_choice(PD_WUB_ROOT, 12)]);
                    put_u(d, (uint32_t)(2 + o));
                    toast3("WOB KEY", v, "");
                    break;
                }
                case 66: toast3("WOB", "MUTATE", ""); break;
                default: break;
                }
            }
        } else if (c < NSLOT) {
            unsigned kd = slot_kind[c];
            if (kd == SK_OFF)
                toast3(SLOT_NAMES[c], "OFF", "");
            else if (knob) {
                unsigned pi = grp == 16 ? 0u : 1u;
                if (pi >= KINDS[fx_u[c].kind].np)
                    return;
                row_param(&t, &fx_u[c], pi);
                toast3(KINDS[kd].name, KINDS[fx_u[c].kind].p[pi].name, t.value);
            } else
                toast3(SLOT_NAMES[c], KINDS[kd].name, "");
        } else if (c == 3) {
            if (knob) {
                put_s(put_u(v, pct(fx_u[AMP_SLOT].v[grp == 16 ? PD_AMP_GAIN : PD_AMP_LEVEL])), "%");
                toast3("AMP", grp == 16 ? "GAIN" : "LEVEL", v);
            } else
                toast3("AMP", AMP_MODELS[amp_model() % PD_AMP_MODELS], "");
        } else if (c == 4) {
            if (grp == 16) {
                put_s(put_u(v, pct(ui.loop_level)), "%");
                toast3("TAPE LEVEL", v, "");
            } else if (grp == 0) {
                if (wob.dsp) {
                    pd_wob_value_text(PD_WUB_WARP, pd_wob_get(wob.state, PD_WUB_WARP), v);
                    toast3("WOB WARP", v, PD_WUB_MOD_NAME[wob_choice(PD_WUB_MOD, PD_WUB_MODS)]);
                } else
                    toast3("SCRUB", "", "");
            } else if (grp == 32)
                toast3("WEAR", OFF_ON[pd_looper_wearing(eng.looper.state) != 0], "");
            else if (grp == 48)
                toast3("EVOLVE", OFF_ON[pd_looper_evolving(eng.looper.state) != 0], "");
            else
                toast3("TAPE", pd_looper_state(eng.looper.state) == PD_LOOP_EMPTY ? "CLEARED" : "STOP IT TO CLEAR", "");
        } else if (c == 5 || c == 6) {
            static const char *const BT[2][3] = { { "GRAB", "SCRATCH", "BACKSPIN" }, { "FREEZE", "CUT", "BRAKE" } };
            if (c == 5 && grp == 0)
                toast3("HAND", deck_ready() ? "" : "GRAB FIRST", "");
            else if (c == 5 && grp == 16) {
                put_s(put_u(v, pct((int32_t)d2 * PD_PARAM_MAX / 127)), "%");
                toast3("REACH", v, "");
            } else if (c == 6 && grp == 0) {
                char *p = v;
                int s = nano_pitch_semi;
                if (s > 0) *p++ = '+';
                else if (s < 0) { *p++ = '-'; s = -s; }
                put_s(put_u(p, (uint32_t)s), " ST");
                toast3("DECK PITCH", v, "");
            } else if (c == 6 && grp == 16)
                toast3("GRAB LENGTH", GRAB_LEN_NAME[grab_len & 3u], "");
            else if (c == 5 && grp == 32)
                toast3("GRAB", pd_looper_grabbing(eng.looper.state) ? GRAB_LEN_NAME[grab_len & 3u] : "NOTHING YET", "");
            else if (c == 6 && grp == 32)
                toast3(PD_LFX_NAME[nano_lfx % PD_LFX_COUNT], deck_ready() ? "" : "GRAB FIRST", "");
            else
                toast3(BT[c - 5][(grp - 32) / 16], deck_ready() ? "" : "GRAB FIRST", "");
        } else {
            int pf = midi_punch_last >= 0 ? midi_punch_last : (int)ui.row[P_PUNCH];
            if (grp == 0) {
                put_s(put_u(v, pct(ui.master)), "%");
                toast3("VOLUME", v, "");
            } else if (!eng.punch.dsp)
                toast3("NO PUNCH", "", "");
            else if (grp == 16) {
                pd_punch_value_text((unsigned)pf, pd_punch_get_amount(eng.punch.state, (unsigned)pf), v);
                toast3(PD_PUNCH_NAME[pf], PD_PUNCH_KNOB[pf], v);
            } else if (grp == 32)
                toast3(ui.page == P_PUNCH ? "PUNCH PAGE" : "HOME", "", "");
            else if (grp == 48)
                toast3(PD_PUNCH_NAME[pf],
                       pd_punch_is_latched(eng.punch.state, (unsigned)pf) ? "LATCHED" : "LET GO", "");
            else if (grp == 64)
                toast3("PUNCH", "ALL LET GO", "");
        }
        return;
    }
    switch (d1) {
    case 45: case 41: case 42: {
        static const char *const LS[] = { "EMPTY", "RECORDING", "PLAYING", "OVERDUB", "STOPPED" };
        int ls = pd_looper_state(eng.looper.state);
        toast3("LOOP", LS[ls >= 0 && ls < 5 ? ls : 0], "");
        break;
    }
    case 46: toast3("DROP", OFF_ON[midi_drop & 1u], ""); break;
    case 43: case 44: toast3("JOG", d1 == 44 ? ">>" : "<<", ""); break;
    case 58: case 59: toast3("TECHNIQUE", PD_TECH_NAME[pd_deck_get_technique(dk)], ""); break;
    case 60: toast3("LOOP FX", PD_LFX_NAME[nano_lfx % PD_LFX_COUNT], "HOLD S7"); break;
    case 61: case 62:
        if (ui.page == P_PUNCH && eng.punch.dsp)
            toast3("PADS", PD_PUNCH_BANK_NAME[ui.row[P_PUNCH] / PD_PUNCH_BANK], "");
        else if (wob.dsp) {
            if (d1 == 61)
                toast3("WOB SHAPE", PD_WUB_SHAPE_NAME[wob_choice(PD_WUB_SHAPE, PD_WUB_SHAPES)], "");
            else
                toast3("WOB MOD", PD_WUB_MOD_NAME[wob_choice(PD_WUB_MOD, PD_WUB_MODS)], "");
        }
        break;
    default: break;
    }
}

static int nano_midi_do(uint8_t st, uint8_t d1, uint8_t d2);
static int nano_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    int r = nano_midi_do(st, d1, d2);
    if (r && (st & 0xF0u) == 0xB0u && (st & 0x0Fu) == NANO_CH)
        nano_readout(d1, d2);
    return r;
}

static int nano_midi_do(uint8_t st, uint8_t d1, uint8_t d2)
{
    if ((st & 0x0Fu) != NANO_CH || (st & 0xF0u) != 0xB0u)
        return (st & 0x0Fu) == NANO_CH;
    int32_t v = (int32_t)d2 * PD_PARAM_MAX / 127;
    unsigned c = d1 & 7u, grp = d1 & ~7u;
    int on = d2 >= 64;
    if (d1 >= 32 && d1 < 96)                                              /* a button: held, for its light */
        nano_held[(d1 - 32u) >> 5] = on ? nano_held[(d1 - 32u) >> 5] | 1u << (d1 & 31u)
                                        : nano_held[(d1 - 32u) >> 5] & ~(1u << (d1 & 31u));
    void *dk = eng.deck.state;
    if (d1 < 24 || (d1 >= 32 && d1 < 40) || (d1 >= 48 && d1 < 56) || (d1 >= 64 && d1 < 72)) {
        if (c < 3 && wob.dsp) {                                           /* WOB */
            static const uint8_t FAD[3] = { PD_WUB_CUTOFF, PD_WUB_DEPTH, 0xFF };
            static const uint8_t KNB[3] = { PD_WUB_RESO, PD_WUB_RATE, 0xFE };
            void *b = wob.state;
            uint8_t id = grp == 0 ? FAD[c] : KNB[c];
            if (grp == 0 || grp == 16) {
                if (id == 0xFF)
                    pd_wob_level(b, v);
                else if (id == 0xFE)
                    wob_growl(v);
                else
                    wob.dsp->set_param(b, id, v);
            } else if (d1 == 33 || d1 == 49) {                            /* held: 1/16, 1/8T; BOTH together = WOB DIVE */
                uint8_t bit = d1 == 33 ? 1u : 2u;
                nano_rate_held = on ? (uint8_t)(nano_rate_held | bit) : (uint8_t)(nano_rate_held & ~bit);
                pd_wob_dive(b, nano_rate_held == 3u);
                pd_wob_hold_rate(b, nano_rate_held == 1u ? 6 : nano_rate_held == 2u ? 5 : -1);
            }
            else if (on) {
                switch (d1) {
                case 32: pd_wob_run(b, !pd_wob_running(b)); break;
                case 48: pd_wob_new(b); break;
                case 64: pd_wob_voice(b, (pd_wob_get_voice(b) + 1u) % PD_WUB_VOICES); break;   /* the voice */
                case 65: pd_wob_hold_note(b, !pd_wob_holding(b)); break;
                case 34: wob_transpose(-1); break;
                case 50: wob_transpose(1); break;
                case 66: pd_wob_mutate(b); break;
                default: break;
                }
            }
        } else if (c < NSLOT) {                                           /* EFX1..3 */
            unit_t *u = &fx_u[c];
            if (grp == 0 || grp == 16) {
                unsigned pi = grp == 16 ? 0u : 1u;
                if (slot_kind[c] != SK_OFF && pi < KINDS[u->kind].np && !KINDS[u->kind].p[pi].choices)
                    unit_set(u, pi, v);
            } else if (on && grp == 32) {
                if (slot_kind[c] == SK_OFF)
                    slot_set(c, slot_last[c] ? slot_last[c] : K_DRIVE);
                else {
                    slot_last[c] = slot_kind[c];
                    slot_set(c, SK_OFF);
                }
            } else if (on)
                nano_slot_type(c, grp == 48 ? 1 : -1);
        } else if (c == 3) {                                              /* AMP */
            unit_t *u = &fx_u[AMP_SLOT];
            unsigned m = amp_model();
            if (grp == 0 || grp == 16)
                unit_set(u, grp == 16 ? PD_AMP_GAIN : PD_AMP_LEVEL, v);
            else if (on && grp == 32) {
                if (m != PD_AMP_OFF)
                    amp_last = (uint8_t)m;
                unit_set(u, PD_AMP_MODEL, m != PD_AMP_OFF ? PD_AMP_OFF : amp_last);
            } else if (on) {
                m = m == PD_AMP_OFF ? amp_last : m;
                m = grp == 48 ? m % (PD_AMP_MODELS - 1u) + 1u : (m + PD_AMP_MODELS - 3u) % (PD_AMP_MODELS - 1u) + 1u;
                unit_set(u, PD_AMP_MODEL, (int32_t)m);
            }
        } else if (c == 4) {                                              /* TAPE + F5 WOB WARP */
            int ls = pd_looper_state(eng.looper.state);
            if (grp == 16) {
                ui.loop_level = v;
                eng.looper.dsp->set_param(eng.looper.state, PD_LOOP_LEVEL, v);
            } else if (grp == 0) {                                        /* F5: WOB WARP (modulation intensity) */
                if (wob.dsp)
                    wob.dsp->set_param(wob.state, PD_WUB_WARP, v);
            } else if (on && grp == 32)
                pd_looper_wear(eng.looper.state, !pd_looper_wearing(eng.looper.state));
            else if (on && grp == 48) {
                uint32_t beat = pd_deck_beat(dk);
                pd_looper_evolve(eng.looper.state, !pd_looper_evolving(eng.looper.state), beat / 2u);   /* 8ths */
            }
            else if (on && grp == 64 && (ls == PD_LOOP_STOP || ls == PD_LOOP_EMPTY))
                pd_looper_clear(eng.looper.state);
        } else if (c == 5) {                                              /* GRAB: the hand (and grain scrub), REACH; GRAB SCRATCH BACKSPIN */
            if (grp == 0) {
                if (nano_hand_last >= 0 && deck_ready())
                    pd_deck_scrub(dk, ((int32_t)d2 - nano_hand_last) * (int32_t)pd_looper_length(eng.looper.state) / 127);
                nano_hand_last = (int8_t)d2;
            } else if (grp == 16)
                eng.deck.dsp->set_param(dk, PD_DECK_REACH, v);
            else if (on && grp == 32) {
                uint32_t n;
                (void)grab_now(&n);
            } else if (grp == 48)
                pd_deck_scratch(dk, on && deck_ready());
            else if (on && grp == 64 && deck_ready())
                pd_deck_backspin(dk);
        } else if (c == 6) {                                              /* LOOP FX: F7 DECK PITCH, K7 GRAB LENGTH; S7 LOOP FX, M7 CUT, R7 BRAKE */
            if (grp == 0) {
                nano_pitch_semi = (int8_t)((v * 24 + 16384) / 32768 - 12);
                eng.deck.dsp->set_param(dk, PD_DECK_PITCH, v);
            } else if (grp == 16)
                grab_len = (uint8_t)(d2 * 4u / 128u);
            else if (grp == 32)
                pd_deck_loopfx(dk, nano_lfx, on && deck_ready());
            else if (grp == 48)
                pd_deck_cut(dk, on && deck_ready());
            else if (on && grp == 64 && deck_ready())
                pd_deck_brake(dk);
        } else {                                                          /* MASTER, PUNCH */
            int pf = midi_punch_last >= 0 ? midi_punch_last : (int)ui.row[P_PUNCH];
            if (grp == 0)
                ui.master = eng.master = v;
            else if (!eng.punch.dsp)
                ;
            else if (grp == 16)
                pd_punch_amount(eng.punch.state, (unsigned)pf, v);
            else if (on && grp == 32)
                go(ui.page == P_PUNCH ? P_HOME : P_PUNCH);
            else if (on && grp == 48)
                pd_punch_latch(eng.punch.state, (unsigned)pf, !pd_punch_is_latched(eng.punch.state, (unsigned)pf));
            else if (on && grp == 64)
                pd_punch_unlatch_all(eng.punch.state);
        }
        return 1;
    }
    if (!on) {
        if (d1 == 43 || d1 == 44)
            nano_jog = 0;
        return 1;
    }
    switch (d1) {
    case 45: pd_looper_press(eng.looper.state); break;                    /* REC */
    case 41: {                                                            /* PLAY */
        int ls = pd_looper_state(eng.looper.state);
        if (ls == PD_LOOP_STOP || ls == PD_LOOP_OVERDUB)
            pd_looper_press(eng.looper.state);
        break;
    }
    case 42: pd_looper_stop(eng.looper.state); break;                     /* STOP */
    case 46: eng.deck.dsp->set_param(dk, PD_DECK_DROP, (midi_drop ^= 1u) ? PD_PARAM_MAX : 0); break;
    case 43: nano_jog = 1; break;
    case 44: nano_jog = 2; break;
    case 58: case 59: {                                                   /* TRACK < > */
        int32_t t = (int32_t)pd_deck_get_technique(dk) + (d1 == 59 ? 1 : -1);
        pd_deck_technique(dk, (unsigned)((t + PD_TECHS) % PD_TECHS));
        break;
    }
    case 60:                                                              /* MARKER SET: cycle LOOP FX (held by S7) */
        nano_lfx = (uint8_t)((nano_lfx + 1u) % PD_LFX_COUNT);
        break;
    case 61: case 62:                                                     /* MARKER < >: PUNCH bank on PUNCH page; WOB SHAPE / MOD on HOME */
        if (ui.page == P_PUNCH && eng.punch.dsp && k.punch_fx < 0) {
            unsigned b = (ui.row[P_PUNCH] / PD_PUNCH_BANK + (d1 == 62 ? 1u : PD_PUNCH_BANKS - 1u)) % PD_PUNCH_BANKS;
            ui.row[P_PUNCH] = (uint8_t)(b * PD_PUNCH_BANK + ui.row[P_PUNCH] % PD_PUNCH_BANK);
        } else if (wob.dsp) {
            if (d1 == 61)
                wob_choice_set(PD_WUB_SHAPE, PD_WUB_SHAPES, (wob_choice(PD_WUB_SHAPE, PD_WUB_SHAPES) + 1) % PD_WUB_SHAPES);
            else
                wob_choice_set(PD_WUB_MOD, PD_WUB_MODS, (wob_choice(PD_WUB_MOD, PD_WUB_MODS) + 1) % PD_WUB_MODS);
        }
        break;
    }
    return 1;
}

/* every ~10 ms: << / >> held turn the record */
static void nano_tick(void)
{
    if (nano_jog && deck_ready())
        pd_deck_jog(eng.deck.state, nano_jog == 2 ? 1 : -1);
}

/* the lights: S M R and the transport, what is on lit; a button that acts on the press lit while held */
static const uint8_t NANO_LEDS[] = { 32, 33, 34, 35, 36, 37, 38, 39, 48, 49, 50, 51, 52, 53, 54, 55,
                                     64, 65, 66, 67, 68, 69, 70, 71, 41, 42, 43, 44, 45, 46 };
#define NLEDS (sizeof NANO_LEDS)
static uint32_t led_sent, led_known;                  /* a bit per NANO_LEDS: its light as sent; sent at all */

static int nano_led(unsigned cc)
{
    int ls = pd_looper_state(eng.looper.state);
    int held = (nano_held[(cc - 32u) >> 5] >> (cc & 31u)) & 1u;
    unsigned c = cc & 7u, grp = cc & ~7u;
    if (cc >= 41 && cc <= 46) {
        switch (cc) {
        case 45: return ls == PD_LOOP_RECORD || ls == PD_LOOP_OVERDUB;                 /* REC */
        case 41: return ls == PD_LOOP_PLAY || ls == PD_LOOP_OVERDUB;                   /* PLAY */
        case 42: return ls == PD_LOOP_STOP;                                            /* STOP */
        case 46: return midi_drop;                                                     /* CYCLE: DROP FREE */
        default: return held;                                                          /* << >> */
        }
    }
    if (c < 3 && wob.dsp) {
        if (cc == 32)
            return pd_wob_running(wob.state);
        if (cc == 64)
            return pd_wob_get_voice(wob.state) != 0;                                   /* lit: RIDDIM or GROWL */
        if (cc == 65)
            return pd_wob_holding(wob.state);
        return held;
    }
    if (c == 5 && grp == 32)
        return pd_looper_grabbing(eng.looper.state) || deck_ready();                  /* GRAB: lit, a grab is held */
    if (c < NSLOT)
        return grp == 32 ? slot_kind[c] != SK_OFF : held;
    if (c == 3)
        return grp == 32 ? amp_model() != PD_AMP_OFF : held;
    if (c == 4) {
        if (grp == 32)
            return pd_looper_wearing(eng.looper.state);
        if (grp == 48)
            return pd_looper_evolving(eng.looper.state);
        return held;
    }
    if (c == 7 && eng.punch.dsp) {
        int pf = midi_punch_last >= 0 ? midi_punch_last : (int)ui.row[P_PUNCH];
        if (grp == 32)
            return ui.page == P_PUNCH;
        if (grp == 48)
            return pd_punch_is_latched(eng.punch.state, (unsigned)pf);
        for (unsigned f = 0; f < PD_PUNCH_FX; f++)                                      /* R: anything latched */
            if (pd_punch_is_latched(eng.punch.state, f))
                return 1;
        return 0;
    }
    return held;                                     /* the deck's hands (scratch, freeze, cut) and the momentary ones */
}

int app_led_next(uint8_t *cc, uint8_t *val)
{
    for (unsigned i = 0; i < NLEDS; i++) {
        uint32_t b = 1u << i, v = nano_led(NANO_LEDS[i]) ? b : 0u;
        if (!(led_known & b) || (led_sent & b) != v) {
            led_known |= b;
            led_sent = (led_sent & ~b) | v;
            *cc = NANO_LEDS[i];
            *val = v ? 127u : 0u;
            return 1;
        }
    }
    return 0;
}

void app_led_refresh(void) { led_known = 0; }

void app_midi(uint8_t st, uint8_t d1, uint8_t d2)
{
    if (st < 0xF0u) {                                    /* (not clock / transport: they would hide the pads) */
        midi_seen[0] = st;
        midi_seen[1] = d1;
        midi_seen[2] = d2;
        midi_seen_n++;
    }
    if (nano_midi(st, d1, d2) || punch_midi(st, d1, d2))
        return;
    if (!APP_SOURCE_SELECT) {
        deck_midi(st, d1, d2);                   /* no synthesizer to play: the notes play the deck */
        return;
    }
    if ((st & 0xF0u) == 0x90u && d2) {
        pd_synth_note_on(synth_u.node.state, d1, d2);
        ui.note = d1;
    } else if ((st & 0xF0u) == 0x80u || ((st & 0xF0u) == 0x90u && !d2)) {
        pd_synth_note_off(synth_u.node.state, d1);
        if (ui.note == d1)
            ui.note = 0;
    }
}

/* -------------------------------------------------------------- audio --- */

/* the metronome's block: its clock follows a playing loop, or the tempo; its click added to the output */
static void metro_block(int16_t *out, unsigned n)
{
    pd_sample c[PD_BLOCK];
    int st = pd_looper_state(eng.looper.state);
    uint32_t len = ui.loop_len, beats = ui.loop_beats;
    if ((st == PD_LOOP_PLAY || st == PD_LOOP_OVERDUB) && len && beats && len / beats) {
        uint32_t l, pos, cap;
        pd_looper_peek(eng.looper.state, &l, &pos, &cap);
        pd_metro_follow(&metro, pos, len / beats);
        metro_following = 1;
    } else if (metro_following || ui.bpm10 != metro_bpm10) {
        metro_following = 0;
        metro_bpm10 = ui.bpm10;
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
    while (frames) {
        unsigned n = frames < PD_BLOCK ? frames : PD_BLOCK;
        int tuning = tuner_on;
        pd_engine_process(&eng, in, out, n);
        metro_block(out, n);
        if (tuning)
            pd_tuner_feed(&tun, ring_buf, in, n);
        for (unsigned i = 0; i < n; i++) {
            uint32_t a = (uint32_t)(in ? (in[i] < 0 ? -in[i] : in[i]) : 0), b = (uint32_t)(out[2 * i] < 0 ? -out[2 * i] : out[2 * i]);
            if (a > pi) pi = a;
            if (b > po) po = b;
            if (!tuning)
                ring_buf[(ring_w + i) & (RING - 1u)] = out[2 * i];
        }
        ring_w += n;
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

static void fill_scope(void)
{
    uint32_t end = ring_w, start = end - RING + 2u * UI_SCOPE * 2u, t, i;
    /* the latest rising zero crossing that leaves a whole window after it: a still picture of a steady tone */
    for (t = end - 2u * UI_SCOPE * 2u; t > start; t--)
        if (ring_buf[(t - 1u) & (RING - 1u)] < 0 && ring_buf[t & (RING - 1u)] >= 0)
            break;
    if (t <= start)
        t = end - 2u * UI_SCOPE * 2u;
    for (i = 0; i < UI_SCOPE; i++) {
        int32_t v = ring_buf[(t + i * 4u) & (RING - 1u)] >> 8;
        mdl.scope[i] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
    }
}

/* a / b as 0 .. 65535 for a <= b, in 32 bits (b up to 2^24) */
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
    mdl.loop_len_ms = len * 1000u / PD_FS;                  /* (397 k samples * 1000 fits in 32 bits) */
    mdl.loop_cap_ms = cap * 1000u / PD_FS;
    mdl.loop_level = (uint16_t)ui.loop_level;
    span = st == PD_LOOP_RECORD ? cap : len;                 /* recording: the ring is the room, filling up */
    mdl.loop_pos = (uint16_t)frac16(pos, span);
    {   /* the deck: with the record in hand the tape moves under the head as the needle does */
        static const char *const MODE[PD_DK_MODES] = { "", "CUT", "HAND", "", "THROW", "SPIN", "BRAKE", "FREEZE",
                                                       "MOTOR", "WAIT", "GRAIN", "REV", "HALF", "CHOP", "RISER" };
        pd_deck_info di;
        const char *w;
        unsigned i;
        pd_deck_get_info(eng.deck.state, &di);
        if (di.mode != PD_DK_OFF && di.len && st != PD_LOOP_RECORD)
            mdl.loop_pos = (uint16_t)frac16(di.pos, di.len);
        w = di.mode == PD_DK_SCR ? PD_TECH_NAME[di.tech] : MODE[di.mode < PD_DK_MODES ? di.mode : 0];
        for (i = 0; w[i] && i < sizeof mdl.deck_word - 1u; i++)
            mdl.deck_word[i] = w[i];
        mdl.deck_word[i] = 0;
        w = deck_ready() ? PD_TECH_NAME[pd_deck_get_technique(eng.deck.state)] : "";
        for (i = 0; w[i] && i < sizeof mdl.deck_sel - 1u; i++)
            mdl.deck_sel[i] = w[i];
        mdl.deck_sel[i] = 0;
    }
    mdl.wave_n = st == PD_LOOP_EMPTY || !span ? 0 : (uint16_t)(len * UI_WAVE / span);
    for (b = 0; b < mdl.wave_n; b++) {                       /* the blocks' peaks under each bin */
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

/* the tempo: MENU > TEMPO, until a closed loop sets it, taken as 1, 2, 4 .. 64 beats, whichever lands in 70 .. 140
 * BPM; the beat is the metronome's, which runs with the loop's position (metro_block), or free at the tempo */
static void fill_tempo(void)
{
    uint32_t len, pos, cap;
    int st = pd_looper_state(eng.looper.state);
    pd_looper_peek(eng.looper.state, &len, &pos, &cap);
    if (st != PD_LOOP_EMPTY && st != PD_LOOP_RECORD && len && len != ui.loop_len) {
        uint32_t n = 1;
        while (n < 64u && n * 600u * PD_FS / len < 700u)
            n <<= 1;
        ui.loop_len = len;
        ui.loop_beats = n;
        ui.bpm10 = n * 600u * PD_FS / len;
        pd_deck_set_beat(eng.deck.state, len / n);         /* the deck's techniques on the loop's beat */
    }
    if (st == PD_LOOP_EMPTY)
        ui.loop_len = 0;
    mdl.bpm10 = (uint16_t)ui.bpm10;
    mdl.beat = metro.beat;                                   /* the metronome's clock: the loop's or the tempo's */
    mdl.beat_frac = pd_metro_frac(&metro);
    mdl.beats = metro.beats;
    mdl.metro_on = metro.on;
}

/* the tuner: a look when the audio has filled one; the pitch smoothed while it stays on a note */
static void fill_tuner(uint32_t now)
{
    pd_pitch p;
    int r = tuner_on ? pd_tuner_poll(&tun, ring_buf, &p) : -1;
    if (r == 1) {
        int32_t d = p.c16 - tn.c16;
        if (tn.ok && d > -400 && d < 400)                    /* within a quarter tone: halfway to it */
            tn.c16 += d / 2;
        else
            tn.c16 = p.c16;
        tn.hz10 = p.hz10;
        tn.t = now;
        tn.ok = 1;
    } else if (r == 0 && tn.ok && now - tn.t > TUNER_HOLD_MS) {
        tn.ok = 0;
    }
    mdl.tuner_ok = tn.ok;
    if (tn.ok) {
        int32_t note = (tn.c16 + 800) / 1600, off = tn.c16 - note * 1600;
        mdl.tuner_note = (uint8_t)pd_clamp(note, 0, 127);
        mdl.tuner_cents10 = (int16_t)((off * 10 + (off < 0 ? -8 : 8)) / 16);
        mdl.tuner_hz10 = tn.hz10;
    }
}

static void hints(uint8_t k0, const char *a0, uint8_t k1, const char *a1, uint8_t k2, const char *a2)
{
    mdl.hint_key[0] = k0;
    mdl.hint_act[0] = a0;
    mdl.hint_key[1] = k1;
    mdl.hint_act[1] = a1;
    mdl.hint_key[2] = k2;
    mdl.hint_act[2] = a2;
    mdl.nhints = 3;
}

static const char *loop_next(void)
{
    static const char *const N[] = { "REC", "PLAY", "DUB", "PLAY", "PLAY" };
    return N[mdl.loop_state % 5u];
}

static void row(ui_row_t *r, const char *label, uint8_t ic, int32_t bar, uint8_t vic)
{
    r->label = label;
    r->value[0] = 0;
    r->bar = bar;
    r->dim = 0;
    r->icon = ic;                                    /* (icons in the model are IC_* + 1, 0 = none) */
    r->vicon = vic;
    r->kind = UI_ROW_VALUE;
}

static void row_param(ui_row_t *r, const unit_t *u, unsigned i)
{
    const param_t *p = &KINDS[u->kind].p[i];
    row(r, p->name, (uint8_t)(p->icon + 1u), p->choices ? -1 : u->v[i], p->vicons ? (uint8_t)(p->vicons[u->v[i]] + 1u) : 0);
    if (!p->vicons)
        format(r->value, p, u->v[i]);
    if (p->labels == OFF_ON)
        r->kind = UI_ROW_SWITCH;
}

static void graph_of(const unit_t *u)
{
    const int32_t *v = u->v;
    mdl.graph = KINDS[u->kind].graph;
    switch (u->kind) {
    case K_SYNTH:
        mdl.g[0] = v[PD_SYN_WAVE];
        mdl.g[1] = v[PD_SYN_CUTOFF];
        mdl.g[2] = v[PD_SYN_RESONANCE];
        mdl.g[3] = v[PD_SYN_ATTACK];
        mdl.g[4] = v[PD_SYN_DECAY];
        mdl.g[5] = v[PD_SYN_SUSTAIN];
        mdl.g[6] = v[PD_SYN_RELEASE];
        break;
    case K_INPUT:
        mdl.g[0] = (v[PD_IN_GATE] * (v[PD_IN_GATE] >> 2)) >> 15;
        mdl.g[1] = v[PD_IN_LOWCUT];
        break;
    default:
        for (unsigned i = 0; i < 8u; i++)
            mdl.g[i] = i < KINDS[u->kind].np && mdl.graph != UI_G_SCOPE ? v[i] : 0;   /* (the scope's g: the gate) */
        break;
    }
}

static void no_hints(void) { mdl.nhints = 0; }

static void fill_page(void)
{
    unsigned r, n = 0;
    mdl.graph = UI_G_NONE;
    mdl.nrows = 0;
    mdl.title = 0;
    mdl.title_icon = 0;
    no_hints();
    mdl.head_slot = ui.page == P_HOME ? (uint8_t)(ui.home_focus + 1u) : ui.page == P_FXEDIT ? (uint8_t)(ui.edit + 1u)
                  : 0u;                                                   /* 1..3 EFX, 4 AMP, 5 TAPE, 6 IN */
    switch (ui.page) {
    case P_HOME: {
        ui_row_t t;
        mdl.page = UI_PAGE_HOME;
        mdl.focus = ui.home_focus;
        for (r = 0; r < NSLOT; r++) {                    /* EFX1..3: the effect's name and first value; OFF: the slot */
            unsigned kd = slot_kind[r];
            if (kd == SK_OFF) {
                mdl.card_label[r] = SLOT_NAMES[r];
                put_s(mdl.card_value[r], "OFF");
                mdl.card_icon[r] = IC_FX + 1u;
                mdl.card_dim[r] = 1;
                mdl.card_bar[r] = -1;
            } else {
                row_param(&t, &fx_u[r], 0);
                mdl.card_label[r] = KINDS[kd].name;
                put_s(mdl.card_value[r], t.value);
                mdl.card_icon[r] = (uint8_t)(KINDS[kd].icon + 1u);
                mdl.card_dim[r] = 0;
                mdl.card_bar[r] = KINDS[kd].p[0].choices ? -1 : fx_u[r].v[0];
            }
        }
        {                                                /* the scope's: the input's gain */
            ui_row_t t;
            row_param(&t, &input_u, PD_IN_GAIN);
            put_s(mdl.in_value, t.value);
            mdl.in_bar = input_u.v[PD_IN_GAIN];
        }
        mdl.card_icon[AMP_SLOT] = IC_AMP + 1u;           /* AMP: the model, its gain (OFF: dim) */
        if (amp_model() == PD_AMP_OFF) {
            mdl.card_label[AMP_SLOT] = "AMP";
            put_s(mdl.card_value[AMP_SLOT], "OFF");
            mdl.card_dim[AMP_SLOT] = 1;
            mdl.card_bar[AMP_SLOT] = -1;
        } else {
            mdl.card_label[AMP_SLOT] = AMP_MODELS[amp_model()];
            put_s(put_u(mdl.card_value[AMP_SLOT], pct(fx_u[AMP_SLOT].v[PD_AMP_GAIN])), "%");
            mdl.card_dim[AMP_SLOT] = 0;
            mdl.card_bar[AMP_SLOT] = fx_u[AMP_SLOT].v[PD_AMP_GAIN];
        }
        if (ui.home_focus == SCOPE_FOCUS) {
            hints(UI_KEY_UPDN, "SELECT", UI_KEY_LR, "GAIN", UI_KEY_SEL, "TUNER");
        } else if (ui.home_focus != TAPE_FOCUS) {
            hints(UI_KEY_UPDN, "SELECT", UI_KEY_LR, "VALUE", UI_KEY_SEL, "OPEN");
        } else if (mdl.loop_state == UI_LOOP_EMPTY) {    /* the TAPE band: VOL+ what comes next, VOL- stop (stopped:
                                                          * play; held: clear), KNOB its level */
            hints(UI_KEY_LOOP, loop_next(), UI_KEY_LR, "LEVEL", 0, 0);
            mdl.nhints = 2;
        } else if (deck_ready()) {                       /* a record on the deck: the knob is the hand, PUSH the
                                                          * technique (HOME the backspin; VOL- still stops) */
            hints(UI_KEY_LOOP, loop_next(), UI_KEY_LR, "JOG", UI_KEY_SEL, "SKRATCH");
        } else {
            hints(UI_KEY_LOOP, loop_next(), UI_KEY_STOP, mdl.loop_state == UI_LOOP_STOP ? "PLAY" : "STOP", UI_KEY_LR,
                  "LEVEL");
        }
        return;
    }
    case P_MENU: {
        static const char *const NAMES[MENU_ROWS] = { "INPUT GAIN", "GATE", "LOW CUT", "COLOR", "MASTER", "TAPE LEVEL",
                                                      "TEMPO", "METRONOME", "TUNER", "PUNCH", "VERSION", "CPU" };
        static const uint8_t ICONS[MENU_ROWS] = { IC_AMP, IC_GATE, IC_LOWCUT, IC_COLOR, IC_SPEAKER, IC_LOOP, IC_TIME,
                                                  IC_METRO, IC_TUNE, IC_FX, IC_INFO, IC_INFO };
        mdl.title = "MENU";
        mdl.title_icon = IC_MENU + 1u;
        for (r = 0; r < MENU_ROWS; r++)
            row(&mdl.rows[r], NAMES[r], (uint8_t)(ICONS[r] + 1u), r == MR_MASTER ? ui.master : r == MR_TAPE ? ui.loop_level : -1, 0);
        for (r = MR_IN_GAIN; r <= MR_IN_LOWCUT; r++) {
            ui_row_t t;
            row_param(&t, &input_u, r - MR_IN_GAIN);
            put_s(mdl.rows[r].value, t.value);
            mdl.rows[r].bar = input_u.v[r - MR_IN_GAIN];
        }
        put_s(mdl.rows[MR_COLOR].value, ui_palette_name(ui.palette));
        mdl.rows[MR_COLOR].kind = UI_ROW_COLOR;
        put_s(put_u(mdl.rows[MR_MASTER].value, pct(ui.master)), "%");
        put_s(put_u(mdl.rows[MR_TAPE].value, pct(ui.loop_level)), "%");
        put_s(put_u(mdl.rows[MR_TEMPO].value, (ui.bpm10 + 5u) / 10u), ui.loop_len ? " LOOP" : " BPM");
        put_s(mdl.rows[MR_METRO].value, OFF_ON[metro.on]);
        mdl.rows[MR_METRO].kind = UI_ROW_SWITCH;
        put_s(mdl.rows[MR_TUNER].value, "OPEN");
        put_s(mdl.rows[MR_PUNCH].value, eng.punch.dsp ? "OPEN" : "NO ROOM");
        put_s(mdl.rows[MR_VERSION].value, PENDEL_VERSION);
        put_s(put_u(mdl.rows[MR_CPU].value, mdl.cpu_pct), "%");
        n = MENU_ROWS;
        if (ui.row[P_MENU] == MR_METRO || ui.row[P_MENU] == MR_TUNER || ui.row[P_MENU] == MR_PUNCH)
            hints(UI_KEY_HOME, "CLOSE", UI_KEY_UPDN, "ROW", UI_KEY_SEL, "OPEN");
        else
            hints(UI_KEY_HOME, "CLOSE", UI_KEY_UPDN, "ROW", UI_KEY_LR, "VALUE");
        break;
    }
    case P_METRO: {                                      /* the bar's beats on top, then the click's rows */
        static const char *const NAMES[METRO_ROWS] = { "CLICK", "TEMPO", "BEATS", "ACCENT", "LEVEL" };
        static const uint8_t ICONS[METRO_ROWS] = { IC_METRO, IC_TIME, IC_BEAT, IC_LEVEL, IC_SPEAKER };
        mdl.title = "METRONOME";
        mdl.title_icon = IC_METRO + 1u;
        for (r = 0; r < METRO_ROWS; r++)
            row(&mdl.rows[r], NAMES[r], (uint8_t)(ICONS[r] + 1u), r == MT_LEVEL ? metro.level : -1, 0);
        put_s(mdl.rows[MT_CLICK].value, OFF_ON[metro.on]);
        mdl.rows[MT_CLICK].kind = UI_ROW_SWITCH;
        put_s(put_u(mdl.rows[MT_TEMPO].value, (ui.bpm10 + 5u) / 10u), ui.loop_len ? " LOOP" : " BPM");
        put_s(put_u(mdl.rows[MT_BEATS].value, metro.beats), metro.beats == 1u ? " BEAT" : " BEATS");
        put_s(mdl.rows[MT_ACCENT].value, OFF_ON[metro.accent]);
        mdl.rows[MT_ACCENT].kind = UI_ROW_SWITCH;
        put_s(put_u(mdl.rows[MT_LEVEL].value, pct(metro.level)), "%");
        n = METRO_ROWS;
        mdl.graph = UI_G_METRO;
        mdl.g[0] = metro.beats;
        mdl.g[1] = metro.beat;
        mdl.g[2] = pd_metro_frac(&metro);
        mdl.g[3] = metro.on;
        mdl.g[4] = metro.accent;
        hints(UI_KEY_HOME, "BACK", UI_KEY_UPDN, "ROW", UI_KEY_LR, "VALUE");
        break;
    }
    case P_PUNCH: {                                      /* the selected effect's bank: twelve rows, the ones in lit */
        static const char *const TITLES[PD_PUNCH_BANKS] = { "PUNCH TIME", "PUNCH TONE", "PUNCH SPACE" };
        static const uint8_t BICON[PD_PUNCH_BANKS] = { IC_TIME, IC_FILTER, IC_ROOM };
        unsigned sel = ui.row[P_PUNCH], bank = sel / PD_PUNCH_BANK, held = k.punch_fx >= 0;
        mdl.title = TITLES[bank];
        mdl.title_icon = (uint8_t)(BICON[bank] + 1u);
        if (midi_seen_n != midi_shown_n) {               /* MIDI heard: the title shows it for 3 s */
            midi_shown_n = midi_seen_n;
            midi_shown_t = frame_now ? frame_now : 1u;
        }
        if (midi_shown_t && frame_now - midi_shown_t < 3000u) {
            static char mt[24];                          /* "CH2 NOTE 40" / "CH1 CC 20 64" / "MIDI F8" */
            unsigned t = midi_seen[0] & 0xF0u, ch = (midi_seen[0] & 0x0Fu) + 1u;
            char *d = put_s(mt, "CH");
            d = put_u(d, ch);
            if (t == 0x90u && midi_seen[2]) {
                d = put_s(put_u(put_s(d, " NOTE "), midi_seen[1]), "");
            } else if (t == 0x80u || t == 0x90u) {
                d = put_s(put_u(put_s(d, " OFF "), midi_seen[1]), "");
            } else if (t == 0xB0u) {
                d = put_u(put_s(put_u(put_s(d, " CC "), midi_seen[1]), " "), midi_seen[2]);
            } else {
                static const char HX[] = "0123456789ABCDEF";
                d = put_s(mt, "MIDI ");
                *d++ = HX[midi_seen[0] >> 4];
                *d++ = HX[midi_seen[0] & 15u];
                *d = 0;
            }
            mdl.title = mt;
            mdl.title_icon = IC_BEAT + 1u;
        }
        for (r = 0; r < PD_PUNCH_BANK; r++) {
            unsigned f = bank * PD_PUNCH_BANK + r;
            int32_t v = pd_punch_get_amount(eng.punch.state, f);
            char *d;
            row(&mdl.rows[r], PD_PUNCH_NAME[f], 0, v, 0);
            d = mdl.rows[r].value;
            if (pd_punch_is_latched(eng.punch.state, f))
                d = put_s(d, "L ");                      /* latched */
            else if (pd_punch_is_on(eng.punch.state, f))
                d = put_s(d, "IN ");                     /* held (the push or a pad) */
            pd_punch_value_text(f, v, d);
            mdl.rows[r].dim = (uint8_t)!pd_punch_is_on(eng.punch.state, f);
        }
        n = PD_PUNCH_BANK;
        mdl.graph = UI_G_SCOPE;                          /* the output, live (g0: no gate line) */
        mdl.g[0] = 0;
        mdl.page = UI_PAGE_LIST;
        mdl.focus = (uint8_t)(sel % PD_PUNCH_BANK);
        mdl.nrows = (uint8_t)n;
        if (held)
            hints(UI_KEY_UPDN, "LATCH", UI_KEY_LR, PD_PUNCH_KNOB[sel], UI_KEY_HOME, "HOME");
        else
            hints(UI_KEY_SEL, "PUNCH", UI_KEY_UPDN, "FX", UI_KEY_LR, PD_PUNCH_KNOB[sel]);
        return;
    }
    case P_TUNER:                                        /* its own screen: the note, the cents */
        mdl.page = UI_PAGE_TUNER;
        mdl.title = "TUNER";
        mdl.title_icon = IC_TUNE + 1u;
        mdl.focus = 0;
        mdl.nrows = 0;
        hints(UI_KEY_HOME, "HOME", UI_KEY_SEL, "CLOSE", 0, 0);
        mdl.nhints = 2;
        return;
    case P_SOURCE: {
        unit_t *u = src_unit();
        mdl.title = KINDS[u->kind].name;
        mdl.title_icon = (uint8_t)(KINDS[u->kind].icon + 1u);
        if (SRC_ROW)
            row(&mdl.rows[n++], "SOURCE", 0, -1, (uint8_t)(KINDS[u->kind].icon + 1u));
        for (r = 0; r < KINDS[u->kind].np && n < UI_ROWS; r++)
            row_param(&mdl.rows[n++], u, r);
        graph_of(u);
        break;
    }
    case P_FXEDIT: {                                     /* an EFX slot: TYPE, MIX, the effect's values */
        unsigned kd = ui.edit < NSLOT ? slot_kind[ui.edit] : SK_OFF;
        if (ui.edit == AMP_SLOT) {                       /* the AMP: its values, MODEL first */
            mdl.title = "AMP";
            mdl.title_icon = IC_AMP + 1u;
            for (r = 0; r < KINDS[K_AMP].np && n < UI_ROWS; r++)
                row_param(&mdl.rows[n++], &fx_u[AMP_SLOT], r);
            graph_of(&fx_u[AMP_SLOT]);
            hints(UI_KEY_HOME, "BACK", UI_KEY_UPDN, "ROW", UI_KEY_LR, "VALUE");
            break;
        }
        pd_slot *sl = &eng.fx.slot[ui.edit];
        int32_t mix = sl->mix > 32767 ? 32767 : sl->mix;
        mdl.title = SLOT_NAMES[ui.edit];
        mdl.title_icon = (uint8_t)((kd == SK_OFF ? IC_FX : KINDS[kd].icon) + 1u);
        row(&mdl.rows[n], "TYPE", IC_FX + 1u, -1, kd == SK_OFF ? 0 : (uint8_t)(KINDS[kd].icon + 1u));
        put_s(mdl.rows[n++].value, kd == SK_OFF ? "OFF" : KINDS[kd].name);
        if (kd != SK_OFF) {
            row(&mdl.rows[n], "MIX", IC_MIX + 1u, mix, 0);
            put_s(put_u(mdl.rows[n++].value, pct(mix)), "%");
            for (r = 0; r < KINDS[kd].np && n < UI_ROWS; r++)
                row_param(&mdl.rows[n++], &fx_u[ui.edit], r);
            graph_of(&fx_u[ui.edit]);
        }
        mdl.rows[0].vicon = 0;                           /* TYPE: the name in words */
        hints(UI_KEY_HOME, "BACK", UI_KEY_UPDN, "ROW", UI_KEY_LR, "VALUE");
        break;
    }
    default:
        break;
    }
    mdl.page = UI_PAGE_LIST;
    mdl.nrows = (uint8_t)n;
    mdl.focus = ui.row[ui.page];
}

/* a hold under way, for the header: where it leads and a count, 5 .. 1, to it (shown after HOLD_SHOW_MS, so a tap
 * does not flash it) */
#define HOLD_SHOW_MS 150u

static void hold_set(const char *to, uint32_t t, uint32_t t0, uint32_t end)
{
    if (t < HOLD_SHOW_MS || t >= end)
        return;
    mdl.hold_to = to;
    mdl.hold_left = (uint8_t)(((end - t) * 5u + (end - t0) - 1u) / (end - t0));   /* 5, 4, 3, 2, 1 across the hold */
    mdl.hold_frac = (uint8_t)((t - t0) * 255u / (end - t0));
}

static void fill_hold(uint32_t now)
{
    int st = pd_looper_state(eng.looper.state);
    unsigned i = bit_index(APP_K_SEL);
    mdl.hold_to = 0;
    if ((k.down & APP_K_HOME) && !k.home_held)
        hold_set(ui.page == P_MENU ? "HOME" : "MENU", now - k.home_t0, 0, MENU_HOLD_MS);
    else if ((k.down & APP_K_STOP) && !k.stop_held && st != PD_LOOP_EMPTY)
        hold_set("CLEAR", now - k.stop_t0, 0, LOOP_CLEAR_MS);
    else if ((k.tape_keys & APP_K_SEL) && (k.down & APP_K_SEL) && !k.loop_acted && !(k.used & APP_K_SEL)
             && !(k.held & 0x80u) && st != PD_LOOP_EMPTY) {
        uint32_t t = now - k.t0[i];
        if (!(k.held & APP_K_SEL) && st != PD_LOOP_STOP)
            hold_set("STOP", t, 0, LOOP_STOP_MS);
        else
            hold_set("CLEAR", t, LOOP_STOP_MS, LOOP_CLEAR_MS);
    }
}

void app_frame(uint32_t now)
{
    frame_now = now;
    if (wob.dsp)
        pd_wob_tempo(wob.state, ui.bpm10);               /* WOB at the tempo (MENU > TEMPO, or the loop's) */
    fill_hold(now);
    mdl.source = eng.source == PD_SRC_INPUT || eng.thru ? UI_SRC_INPUT : UI_SRC_INSTRUMENT;   /* (WOB: the input heard through it) */
    fill_loop();
    fill_tempo();
    fill_tuner(now);
    if (!tuner_on)
        fill_scope();
    /* meters: the peak since the last frame, falling no faster than ~1/8 a frame */
    mdl.in_level = peak_in > mdl.in_level ? peak_in : (uint16_t)(mdl.in_level - (mdl.in_level >> 3));
    mdl.out_level = peak_out > mdl.out_level ? peak_out : (uint16_t)(mdl.out_level - (mdl.out_level >> 3));
    peak_in = peak_out = 0;
    mdl.master = (uint16_t)ui.master;
    mdl.midi_note = ui.note;
    mdl.cpu_pct = eng.load.budget ? (uint8_t)(eng.load.peak * 100u / eng.load.budget) : 0;
    eng.load.peak = 0;
    fill_page();
    mdl.toast = toast_t && now - toast_t < TOAST_MS ? toast_txt : NULL;   /* a controller's readout, on any page */
    mdl.menu_open = 0;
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
    zero(&eng, sizeof eng);
    zero(&ui, sizeof ui);
    zero(&k, sizeof k);
    zero(&mdl, sizeof mdl);
    zero(fx_u, sizeof fx_u);
    zero(ring_buf, sizeof ring_buf);
    nspare = 0;
    ring_w = 0;
    tuner_on = 0;
    tuner_back = P_HOME;
    zero(&tn, sizeof tn);
    pd_tuner_reset(&tun);
    pd_metro_init(&metro);
    metro.level = METRO_LEVEL_DEF;
    metro_bpm10 = 0;
    metro_following = 0;
    pd_arena_init(&arena, pool, sizeof pool);
    pd_engine_init(&eng, &arena, PD_FS);
    synth_u.kind = K_SYNTH;
    synth_u.node = eng.instrument;
    input_u.kind = K_INPUT;
    input_u.node = eng.buffer;
    for (unsigned i = 0; i < KINDS[K_SYNTH].np; i++)
        unit_set(&synth_u, i, KINDS[K_SYNTH].p[i].def);
    for (unsigned i = 0; i < KINDS[K_INPUT].np; i++)
        unit_set(&input_u, i, KINDS[K_INPUT].p[i].def);
    if (!APP_SOURCE_SELECT)
        pd_engine_select(&eng, PD_SRC_INPUT);
    fx_add(K_DRIVE);                                     /* EFX1 DRIVE, EFX2 DELAY, EFX3 OFF (a GAIN, bypassed) */
#if APP_SKRATCH_CLEAN
    fx_add(K_GAIN);                                      /* SKRATCH starts with EFX2 OFF: its DELAY (88 KB) is made
                                                          * only when picked, and PUNCH gets the room */
#else
    fx_add(K_DELAY);
#endif
    fx_add(K_GAIN);
    fx_add(K_AMP);                                       /* the AMP card: rack slot 3, after EFX3 */
    slot_kind[0] = K_DRIVE;
    slot_kind[1] = APP_SKRATCH_CLEAN ? K_GAIN : K_DELAY;
    slot_set(2, SK_OFF);
    eng.fx.slot[1].mix = 9000;
#if APP_SKRATCH_CLEAN
    slot_set(0, SK_OFF);                                 /* SKRATCH: a sampler's line out is the record, so the chain
                                                          * starts clean (no DRIVE, no DELAY, the AMP off); each is
                                                          * one push away on its card */
    slot_set(1, SK_OFF);
    unit_set(&fx_u[AMP_SLOT], PD_AMP_MODEL, PD_AMP_OFF);
#endif
    if (pd_node_make(&eng.punch, &arena, &PD_PUNCH, PD_FS))
        eng.punch.dsp = NULL;                            /* no room: no PUNCH (MENU says so) */
    if (pd_node_make(&wob, &arena, &PD_WUB, PD_FS))     /* WOB: the source, the input heard beside it */
        wob.dsp = NULL;
    else {
        eng.instrument = wob;                            /* (synth_u keeps the synthesizer's node, unheard) */
        eng.thru = 1;
        pd_engine_select(&eng, PD_SRC_INSTRUMENT);
        pd_wob_level(wob.state, 18022);                  /* 55 %: room for a grab on top */
    }
    pd_looper_roll(eng.looper.state, 1);                 /* GRAB: the rolling half */
    grab_len = 2;
    nano_lfx = PD_LFX_FREEZE;
    nano_rate_held = 0;
    nano_pitch_semi = 0;
    nano_hand_last = -1;
    k.punch_fx = -1;
    midi_punch_last = -1;
    for (unsigned i = 0; i < PD_PUNCH_BANK; i++)
        midi_pad_fx[i] = -1;
    ui.master = eng.master = 26214;
    ui.loop_level = 32767;
    ui.bpm10 = 1200;
    clock_s = 0;
    ui.page = P_HOME;
    ui.home_focus = 0;
    ui.palette = (uint8_t)(palette % ui_palette_count());
    mdl.batt = 0xFF;
    ui_init(palette);
}
