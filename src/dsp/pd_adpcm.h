/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* IMA ADPCM, 4 bits a sample: the looper's tape format, shared with the deck that scratches it. */
#ifndef PD_ADPCM_H
#define PD_ADPCM_H

#include "pd_dsp.h"

static const int16_t PD_ADPCM_STEPS[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
};
static const int8_t PD_ADPCM_INDEX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

typedef struct { int32_t pred, idx; } pd_adpcm;

/* decode one code: the next sample */
static inline int32_t pd_adpcm_step(pd_adpcm *s, unsigned code)
{
    int32_t st = PD_ADPCM_STEPS[s->idx], d = st >> 3;
    if (code & 4)
        d += st;
    if (code & 2)
        d += st >> 1;
    if (code & 1)
        d += st >> 2;
    s->pred = pd_clamp(code & 8 ? s->pred - d : s->pred + d, -32768, 32767);
    s->idx = pd_clamp(s->idx + PD_ADPCM_INDEX[code & 7], 0, 88);
    return s->pred;
}

/* the code that takes the predictor closest to x */
static inline unsigned pd_adpcm_code(const pd_adpcm *s, int32_t x)
{
    int32_t st = PD_ADPCM_STEPS[s->idx], d = x - s->pred;
    unsigned code = 0;
    if (d < 0) {
        code = 8;
        d = -d;
    }
    if (d >= st) {
        code |= 4;
        d -= st;
    }
    if (d >= st >> 1) {
        code |= 2;
        d -= st >> 1;
    }
    if (d >= st >> 2)
        code |= 1;
    return code;
}

/* two codes a byte, the earlier in the low nibble */
static inline unsigned pd_adpcm_get(const uint8_t *codes, uint32_t i) { return (codes[i >> 1] >> ((i & 1u) << 2)) & 15u; }

#endif
