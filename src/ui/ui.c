/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Pendel's screens. Flat, as Felucca: SURF cards on BG, no rules, Inter Tight S/M/L, the palette's tokens (gfx.c).
 * Pictures first: the loop is a tape (its waveform passing a head), the source a scope (or, for the synth, its wave,
 * filter and envelope), each effect its curve; numbers sit under them.
 * The screen is drawn strip by strip: every draw function works in screen coordinates and draw_screen runs once
 * per 40-row strip with cv_oy shifting it (what falls outside the strip is clipped). */
#include <stddef.h>
#include <stdint.h>

#include "ui.h"

#ifdef UI_LINT                         /* the host's layout check (tests/ui_render.c): text boxes in screen rows */
void ui_lint_text(int32_t x0, int32_t y0, int32_t x1, int32_t y1, const char *s, uint32_t flags);
void ui_lint_cover(int32_t x0, int32_t y0, int32_t x1, int32_t y1);      /* what was drawn there is hidden now */
#define LINT_COVER(x0, y0, x1, y1) ui_lint_cover(x0, (y0) - cv_oy, x1, (y1) - cv_oy)
void ui_lint_cell(int32_t x0, int32_t y0, int32_t x1, int32_t y1);      /* a card, panel or row: on the grid */
#define LINT_CELL(x0, y0, x1, y1) ui_lint_cell(x0, y0, x1, y1)
#define GFX_HOOK_TEXT(x0, y0, x1, y1, s, flags) ui_lint_text(x0, (y0) - cv_oy, x1, (y1) - cv_oy, s, flags)
#define GFX_HOOK_BLIT(x, y, r0) ((void)0)
#define GFX_HOOK_BEGIN() ((void)0)
#define GFX_HOOK_PIXELS(n) ((void)0)
#else
#define LINT_COVER(x0, y0, x1, y1) ((void)0)
#define LINT_CELL(x0, y0, x1, y1) ((void)0)
#endif

#define CV_MAX (240u * 40u)       /* the canvas: a 240 x 40 strip, 19 KB (the Pocket AMP's RAM; draw_screen) */
#include "gfx.c"

#include "ui_icons.h"

/* The grid: 4 px. Margins 12, header 0 .. 31, footer 208 .. 239, rows 20, cards and panels on the grid. Few words:
 * icons name things, pictures show them; the footer only says what a button does when it matters. */
#define U 4
#define W 240
#define H 240
#define STRIP 40
/* Felucca's layout (firmware/src/ui.c): header 0..24, four cards 28..72 (57 px at x 3 + 59 c), the panel 76..198,
 * the footer 202..240 (two rows: the keys' hints at +2, names at +19); BG between them */
#define HEAD_H 24
#define CARD_Y 28
#define CARD_W 57
#define CARD_H 44
#define CARD_X(c) (3 + 59 * (int32_t)(c))
#define PANEL_X 3
#define PANEL_W 234
#define PANEL_Y 76
#define PANEL_H 122
#define FOOT_Y 202
#define MARGIN (3 * U)
#define ROW_H (5 * U)

static const uint8_t KEY_KC[] = { KC_SEL, KC_LOOP, KC_UPDN, KC_LR, KC_HOLD, KC_HOME, KC_TSTOP };

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------------------------------------------------------- strings --- */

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
static char *put_sec(char *d, uint32_t ms)          /* 1850 -> "1.85" */
{
    uint32_t cs = (ms + 5u) / 10u;
    d = put_u(d, cs / 100u);
    *d++ = '.';
    *d++ = (char)('0' + cs / 10u % 10u);
    *d++ = (char)('0' + cs % 10u);
    *d = 0;
    return d;
}
static char *put_pct(char *d, uint32_t q15) { return put_s(put_u(d, (q15 * 100u + 16383u) / 32767u), "%"); }
static const char *note_name(uint8_t n, char *b)
{
    static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    char *d = put_s(b, NN[n % 12u]);
    if (n < 12u)
        put_s(d, "-1");
    else
        put_u(d, n / 12u - 1u);
    return b;
}

/* ------------------------------------------------------------ states --- */

static const char *loop_word(uint8_t st)
{
    static const char *const WORDS[] = { "EMPTY", "REC", "PLAY", "DUB", "STOP" };
    return WORDS[st < 5u ? st : 0u];
}

static uint16_t loop_colour(uint8_t st)
{
    return st == UI_LOOP_REC ? T_REC : st == UI_LOOP_DUB ? T_ACCENT : st == UI_LOOP_PLAY ? T_THEME : T_DIM;
}

/* ------------------------------------------------------------- maths --- */

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v)
        b >>= 2;
    while (b) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
        b >>= 2;
    }
    return r;
}

/* a sine-like cycle for pictures, t 0 .. 65535 (two parabolas: no table needed here) */
static int32_t sin_pic(int32_t t)
{
    int32_t x = t & 0x7FFF, y = ((x * (32768 - x)) >> 15) * 4;   /* 4 u (1 - u), u = x / 32768 */
    return t & 0x8000 ? -y : y;
}

/* ------------------------------------------------------------- tape --- */
/* The looper as a tape, drawn flat: the loop's own waveform passing a head through a window of tape. */

/* the clip rows of the strip being drawn */
static void strip_rows(int32_t *y0, int32_t *y1)
{
    if (*y0 < -cv_oy) *y0 = -cv_oy;
    if (*y1 > (int32_t)cv_h - cv_oy) *y1 = (int32_t)cv_h - cv_oy;
}

/* the window of tape: the loop's waveform scrolling past the head at the centre (what has played to its left), the
 * whole loop across the width; while recording, the take so far runs up to the head and the rest is blank tape */
static void tape_strip(int32_t x, int32_t y, int32_t w, int32_t h, const ui_model_t *m, uint16_t fg, uint16_t rest,
                       uint16_t under)
{
    int32_t c, half = w / 2, cy = y + h / 2, n = m->wave_n;
    int32_t head = (int32_t)((uint32_t)m->loop_pos * UI_WAVE >> 16);
    int wrap = m->loop_state != UI_LOOP_REC && n == UI_WAVE;
    cv_rrect(x, y, w, h, 3, T_RAISE, under);
    cv_rect(x, y + 2, w, 1, T_LINE);                         /* the tape's edges */
    cv_rect(x, y + h - 3, w, 1, T_LINE);
    for (c = 0; c < w; c++) {
        int32_t off = c - half, bin = head + off * UI_WAVE / w, a;
        if (wrap)
            bin = ((bin % UI_WAVE) + UI_WAVE) % UI_WAVE;
        if (bin < 0 || bin >= n || m->loop_state == UI_LOOP_EMPTY)
            continue;
        a = m->wave[bin] * (h / 2 - 4) / 255;
        cv_rect(x + c, cy - a, 1, 2 * a + 1, off < 0 ? fg : rest);
    }
    cv_rect(x + half - 1, y, 2, h, T_ACCENT);                /* the head */
    cv_rect(x + half - 3, y, 6, 2, T_ACCENT);
    cv_rect(x + half - 3, y + h - 2, 6, 2, T_ACCENT);
}

/* ------------------------------------------------------------- parts --- */

static void bar(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t v, uint16_t fill, uint16_t under)
{
    int32_t f = (int32_t)((uint32_t)w * (v > 32767u ? 32767u : v) / 32767u);
    cv_rrect(x, y, w, h, h / 2, T_RAISE, under);
    if (f >= h)
        cv_rrect(x, y, f, h, h / 2, fill, T_RAISE);
}

static void meter(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t v, uint16_t under)
{
    int32_t hot = w * 94 / 100, f = (int32_t)((uint32_t)w * v / 32767u);
    bar(x, y, hot, h, v * 100u / 94u, T_THEME, under);
    if (f > hot)
        cv_rect(x + hot, y, f - hot, h, T_REC);
}

/* ------------------------------------------------- anti-aliased lines --- */
/* Lines are drawn by their distance: a pixel is covered by how far its centre lies inside the stroke, and blended
 * over what is already on the canvas. Coordinates in 1/16 px (a pixel's centre at +8). */

static void blend(int32_t x, int32_t y, uint16_t c, int32_t a16)
{
    uint16_t *p;
    y += cv_oy;
    if (a16 <= 0 || (uint32_t)x >= cv_w || (uint32_t)y >= cv_h)
        return;
    p = &cv_px[(uint32_t)y * cv_w + (uint32_t)x];
    *p = swap16(a16 >= 16 ? c : ux_mix(swap16(*p), c, a16 * 100 / 16));
}

/* the distance from p to the segment a-b, all in 1/16 px (products stay in 32 bits on a 240 px screen) */
static int32_t seg_dist(int32_t px, int32_t py, int32_t ax, int32_t ay, int32_t bx, int32_t by)
{
    int32_t dx = bx - ax, dy = by - ay, ux = px - ax, uy = py - ay, l2 = dx * dx + dy * dy, t = ux * dx + uy * dy, cr;
    if (!l2 || t <= 0)
        return (int32_t)isqrt((uint32_t)(ux * ux + uy * uy));
    if (t >= l2) {
        int32_t vx = px - bx, vy = py - by;
        return (int32_t)isqrt((uint32_t)(vx * vx + vy * vy));
    }
    cr = ux * dy - uy * dx;
    return (cr < 0 ? -cr : cr) / (int32_t)isqrt((uint32_t)l2);
}

/* a polyline `width` (1/16 px) wide through n points. Each pixel is drawn once, by the segment nearest to it (ties:
 * the earlier), so the joints do not darken */
static void aa_poly(const int32_t *xs, const int32_t *ys, uint32_t n, int32_t width, uint16_t c)
{
    int32_t half = width / 2;
    uint32_t i;
    for (i = 0; i + 1u < n; i++) {
        int32_t x0 = (xs[i] < xs[i + 1] ? xs[i] : xs[i + 1]) - half - 16, x1 = (xs[i] > xs[i + 1] ? xs[i] : xs[i + 1]) + half + 16;
        int32_t y0 = (ys[i] < ys[i + 1] ? ys[i] : ys[i + 1]) - half - 16, y1 = (ys[i] > ys[i + 1] ? ys[i] : ys[i + 1]) + half + 16;
        int32_t x, y;
        x0 >>= 4, x1 >>= 4, y0 >>= 4, y1 >>= 4;
        y1++;
        strip_rows(&y0, &y1);
        for (y = y0; y < y1; y++)
            for (x = x0; x <= x1; x++) {
                int32_t px = x * 16 + 8, py = y * 16 + 8, d = seg_dist(px, py, xs[i], ys[i], xs[i + 1], ys[i + 1]);
                if (d > half + 8)
                    continue;
                if (i && seg_dist(px, py, xs[i - 1], ys[i - 1], xs[i], ys[i]) <= d)
                    continue;
                if (i + 2u < n && seg_dist(px, py, xs[i + 1], ys[i + 1], xs[i + 2], ys[i + 2]) < d)
                    continue;
                blend(x, y, c, half + 8 - d);
            }
    }
}

#define STROKE 28          /* graphs: 1.75 px */

/* a polyline through n points spread across w, about the line yc */
static void plot(int32_t x, int32_t yc, int32_t w, const int32_t *pts, uint32_t n, uint16_t c)
{
    int32_t xs[UI_SCOPE], ys[UI_SCOPE];
    uint32_t i;
    if (n > UI_SCOPE)
        n = UI_SCOPE;
    for (i = 0; i < n; i++) {
        xs[i] = x * 16 + 8 + (int32_t)(i * (uint32_t)w * 16u / (n - 1u));
        ys[i] = (yc + pts[i]) * 16 + 8;
    }
    aa_poly(xs, ys, n, STROKE, c);
}

/* an icon (IC_*) of size s (12, 16, 24) at (x, y), fg on bg; for the lint it is a box like a text */
static void icon(int32_t x, int32_t y, uint32_t id, int32_t s, uint16_t fg, uint16_t bg)
{
    const uint8_t *d = s == 24 ? IC24_DATA : s == 16 ? IC16_DATA : IC12_DATA;
    const uint8_t *k = (s == 24 ? IC24_INK : s == 16 ? IC16_INK : IC12_INK) + id * 4u;
    if (id >= IC_COUNT)
        return;
    cv_alpha(x, y, (uint32_t)s, (uint32_t)s, d + id * (uint32_t)(s * s / 2), ramp(fg, bg));
    GFX_HOOK_TEXT(x + k[0], y + k[1] + cv_oy, x + k[2], y + k[3] + cv_oy, "(icon)", 4u);
    (void)k;
}
/* .. its ink centred in the box x, y, w, h */
static void icon_in(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t id, int32_t s, uint16_t fg, uint16_t bg)
{
    const uint8_t *k = (s == 24 ? IC24_INK : s == 16 ? IC16_INK : IC12_INK) + (id < IC_COUNT ? id : 0u) * 4u;
    icon(x + HALF_UP(w - (k[2] - k[0])) - k[0], y + HALF_UP(h - (k[3] - k[1])) - k[1], id, s, fg, bg);
}

static const uint8_t LOOP_IC[] = { IC_EMPTY, IC_REC, IC_PLAY, IC_DUB, IC_STOP };

/* the header: the page's icon and name at the left; at the right, on every page, the tempo, the beat (four dots, the
 * one now lit and fading through its beat) and the loop's state */
/* the header (0..24), Felucca's three slots, every element's ink centred on row 12:
 *   left    the cushion: what is in focus (1..3 EFX, A the amp, T the tape, I the input) as Felucca's track number, a
 *           rounded square in THEME with the figure in INK; the REC mark after it while the tape records or overdubs
 *           (MENU: Felucca's menu head instead, the cog in THEME and the title, no centre group)
 *   centre  the tape's state, the metronome (four dots, the beat lit) and the BPM, one group centred on x 120
 *   right   the master level and the battery (USB power: the bolt, in OK green) */
static void header(const ui_model_t *m, uint32_t ic, const char *title)
{
    char b[8];
    int32_t i, gw, x, nb = m->beats ? m->beats : 4, dp = nb <= 4 ? 8 : nb <= 6 ? 6 : 5;   /* the beat dots' pitch */
    if (!m->head_slot && title) {                            /* MENU, as Felucca's (ui_menu.c menu_head): the icon in
                                                              * THEME, the title in M at 30; no tape group */
        icon_in(8, 0, 16, HEAD_H, ic ? ic - 1u : IC_MENU, 16, T_THEME, T_BG);
        cv_text(30, CAP_IN(M, HEAD_H), &AF_M, title, T_TEXT);
        if (m->loop_state == UI_LOOP_REC || m->loop_state == UI_LOOP_DUB)
            icon_in(30 + text_w(&AF_M, title) + 6, 0, 12, HEAD_H, m->loop_state == UI_LOOP_REC ? IC_REC : IC_DUB, 12,
                    T_REC, T_BG);
        if (m->hold_to)
            goto hold;
        goto right;
    }
    if (m->head_slot) {
        char d[2] = { m->head_slot < 4u ? (char)('0' + m->head_slot) : m->head_slot == 4u ? 'A' : m->head_slot == 5u ? 'T' : 'I', 0 };
        cv_rrect(4, 4, 16, 16, -4, T_THEME, T_BG);
        cv_text_in(4, 4 + CAP_IN(S, 16), 16, &AF_S, d, T_INK, T_THEME);
    } else if (ic) {
        icon_in(4, 0, 16, HEAD_H, ic - 1u, 16, T_TEXT, T_BG);
    }
    if (m->loop_state == UI_LOOP_REC || m->loop_state == UI_LOOP_DUB)
        icon_in(23, 0, 12, HEAD_H, m->loop_state == UI_LOOP_REC ? IC_REC : IC_DUB, 12, T_REC, T_BG);
    if (m->hold_to) {                                        /* a hold under way: where it leads, a count, a bar */
    hold:;
        char t[2] = { (char)('0' + m->hold_left % 10u), 0 };
        gw = text_w(&AF_M, m->hold_to) + 8 + text_w(&AF_M, t);
        x = 120 - gw / 2;
        x = cv_text(x, CAP_IN(M, HEAD_H), &AF_M, m->hold_to, T_THEME) + 8;
        cv_text(x, CAP_IN(M, HEAD_H), &AF_M, t, T_TEXT);
        cv_rect(120 - gw / 2, HEAD_H - 3, gw, 2, T_RAISE);
        cv_rect(120 - gw / 2, HEAD_H - 3, gw * m->hold_frac / 255, 2, T_THEME);
        goto right;
    }
    put_u(b, (m->bpm10 + 5u) / 10u);
    gw = 16 + 6 + nb * dp - 2 + 4 + text_w(&AF_M, b);       /* state, metronome (a dot a beat), BPM */
    x = 120 - gw / 2;
    icon_in(x, 0, 16, HEAD_H, LOOP_IC[m->loop_state], 16,
            m->loop_state == UI_LOOP_EMPTY ? T_DIM : loop_colour(m->loop_state), T_BG);
    x += 16 + 6;
    for (i = 0; i < nb; i++) {                               /* the beat (the click on: the lit dot stays bright longer) */
        int32_t on = i == m->beat, d = dp - 2;
        uint16_t c = on ? ux_mix(T_ACCENT, T_DIM, m->beat_frac * (m->metro_on ? 60 : 100) / 255) : T_RAISE;
        cv_rrect(x + i * dp, HEAD_H / 2 - d / 2, d, d, -(d / 2), i == 0 && !on ? T_DIM : c, T_BG);
    }
    x += nb * dp - 2 + 4;
    cv_text(x, CAP_IN(M, HEAD_H), &AF_M, b, T_TEXT);
right:
    {
        char v[8];
        int32_t xr = 208;
        if (m->batt != 0xFFu) {                              /* the battery, a 24 px cell at 214 (Felucca's) */
            static const uint8_t BI[5] = { IC_BAT1, IC_BAT1, IC_BAT3, IC_BAT4, IC_BATCHG };
            uint32_t lv = m->batt > 4u ? 4u : m->batt;
            icon_in(214, 0, 24, HEAD_H, BI[lv], 24, lv == 4u ? T_OK : lv <= 1u ? T_WARN : T_THEME, T_BG);
        } else {
            xr = 236;
        }
        put_u(v, ((uint32_t)m->master * 100u + 16383u) / 32767u);
        xr = cv_text_r(xr, CAP_IN(M, HEAD_H), &AF_M, v, T_MID, T_BG);
        icon_in(xr - 12 - 3, 0, 12, HEAD_H, IC_SPEAKER, 12, T_MID, T_BG);
    }
}

/* the footer (202..240): row 1 the keys' hints (8..232), row 2 a name in THEME left (its icon before it) and the
 * page's title in MID right, as Felucca's */
static void footer(const ui_model_t *m, uint32_t ic, const char *name, const char *right)
{
    khint_t h[3];
    uint32_t i;
    int32_t x = 8;
    for (i = 0; i < m->nhints && i < 3u; i++) {
        h[i].key = KEY_KC[m->hint_key[i] % sizeof KEY_KC];
        h[i].act = m->hint_act[i];
    }
    if (i)
        cv_key_row(8, 232, FOOT_Y + 2, h, i, 0xFFu, T_BG);
    if (ic) {
        icon_in(x, FOOT_Y + 19 + AF_S_CAP_Y, 12, AF_S_CAP_H, ic - 1u, 12, T_MID, T_BG);
        x += 12 + 5;
    }
    if (name)
        cv_text_fit(x, FOOT_Y + 19, &AF_S, name, T_THEME, T_BG, 150);
    if (right)
        cv_text_r(232, FOOT_Y + 19, &AF_S, right, T_MID, T_BG);
}

/* ------------------------------------------------------------ graphs --- */

/* the filter's response on a log frequency axis (the cutoff scale itself across), top = 0 dB */
static void filter_curve(int32_t x, int32_t y, int32_t w, int32_t h, int32_t cutoff, int32_t res, int32_t mode,
                         uint16_t c)
{
    int32_t pts[48], i, xc = cutoff * 47 / 32767, peak = res * h / 2 / 32767, base = h / 3;
    for (i = 0; i < 48; i++) {
        int32_t d = i - xc, ad = d < 0 ? -d : d, v;
        int32_t bump = ad < 4 ? peak * (4 - ad) / 4 : 0;
        if (mode == 1)                                        /* band: falls both ways */
            v = base + ad * 3 - bump;
        else if ((mode != 2 && d <= 0) || (mode == 2 && d >= 0))
            v = base - bump;                                  /* the pass band */
        else
            v = base + ad * (mode == 3 ? 8 : 4) - bump;       /* the stop band, 12 dB / oct (the ladder 24) */
        pts[i] = clampi(v, 0, h - 2);
    }
    plot(x, y, w, pts, 48, c);
}

static void adsr_curve(int32_t x, int32_t y, int32_t w, int32_t h, const int32_t *g, uint16_t c)
{
    /* attack, decay, release take up to a quarter each by their time; sustain holds a quarter */
    int32_t a = 2 + g[0] * (w / 4) / 32767, d = 2 + g[1] * (w / 4) / 32767, r = 2 + g[3] * (w / 4) / 32767;
    int32_t s = h - 2 - g[2] * (h - 4) / 32767, top = 1, bot = h - 2, xs = x + a + d + w / 4;
    int32_t px[5] = { x, x + a, x + a + d, xs, xs + r }, py[5] = { y + bot, y + top, y + s, y + s, y + bot }, i;
    for (i = 0; i < 5; i++) {
        px[i] = px[i] * 16 + 8;
        py[i] = py[i] * 16 + 8;
    }
    aa_poly(px, py, 5, STROKE, c);
}

static void wave_cycle(int32_t x, int32_t y, int32_t w, int32_t h, int32_t wave, uint16_t c)
{
    int32_t pts[33], i, a = h / 2 - 2;
    for (i = 0; i <= 32; i++) {
        int32_t t = i * 2048 > 65535 ? 65535 : i * 2048, v;
        if (wave == 0)
            v = t - 32768;                                    /* saw */
        else if (wave == 1)
            v = t < 32768 ? 32767 : -32767;                   /* square */
        else if (wave == 2)
            v = t < 32768 ? 2 * t - 32768 : 98303 - 2 * t;    /* triangle */
        else
            v = sin_pic(t);
        pts[i] = -v * a / 32768;
    }
    plot(x, y + h / 2, w, pts, 33, c);
}

/* the drive's transfer: input -1 .. 1 across, output up, the same integer maths as the DSP */
static void drive_curve(int32_t x, int32_t y, int32_t w, int32_t h, int32_t drive, int32_t level, uint16_t c)
{
    int32_t pts[41], i, pre = 256 + ((drive * 31) >> 7);
    for (i = 0; i <= 40; i++) {
        int32_t in = (i - 20) * 32767 / 20, v = clampi((in * pre) >> 8, -32767, 32767);
        int32_t o = v - (((((v * v) >> 15) * v) >> 15) * 10923 >> 15);
        o = (((o * 3) >> 1) * (level >> 3)) >> 12;
        pts[i] = -o * (h / 2 - 2) / 32768;
    }
    cv_rect(x, y + h / 2, w, 1, T_LINE);
    cv_rect(x + w / 2, y, 1, h, T_LINE);
    plot(x, y + h / 2, w, pts, 41, c);
}

/* echoes over a 2 s window: the dry hit, then one bar each `time` (1 ms .. 1 s), each fb times the last */
static void delay_taps(int32_t x, int32_t y, int32_t w, int32_t h, int32_t time, int32_t fb, uint16_t c, uint16_t dry)
{
    int32_t t = 1 + time * 999 / 32767, amp = 32767, k, fbq = (fb * 29491) >> 15;
    cv_rect(x, y + h - 1, w, 1, T_LINE);
    cv_rect(x, y + 2, 3, h - 3, dry);
    for (k = 1; k * t <= 2000 && amp > 600; k++) {
        int32_t bx = x + k * t * (w - 4) / 2000, bh;
        if (k > 1)
            amp = (amp * fbq) >> 15;
        bh = amp * (h - 3) / 32767;
        if (bh > 0)
            cv_rect(bx, y + h - 1 - bh, 3, bh, c);
        if (!fbq)
            break;
    }
}

static void scope(int32_t x, int32_t y, int32_t w, int32_t h, const int8_t *s, uint16_t c)
{
    int32_t pts[UI_SCOPE], i;
    for (i = 0; i < UI_SCOPE; i++)
        pts[i] = -s[i] * (h / 2 - 2) / 128;
    cv_rect(x, y + h / 2, w, 1, T_LINE);
    plot(x, y + h / 2, w, pts, UI_SCOPE, c);
}

/* --------------------------------------------------------------- HOME --- */
/* Felucca's home, the chain top to bottom: four cards (EFX1, EFX2, EFX3, AMP: an icon and a name in S, the value in M,
 * a 3 px gauge), the TAPE band (its state, length and level as a card's; the loop passing the head) and the scope (the output; the input's gain and level over it), the two the same height, the footer.
 * LEFT / RIGHT pick a card, the band or the scope (its own colour), the knob sets its value, the push opens it (on the
 * band the push works the tape). */
#define TAPE_Y PANEL_Y
#define TAPE_H 59
#define SCOPE_Y (TAPE_Y + TAPE_H + 4)             /* the cards' 4 px gap */
#define SCOPE_H (PANEL_Y + PANEL_H - SCOPE_Y)

/* HOME's focus: the card, band or scope a faint THEME over SURF (FOCUS_PCT), its name and gauge in ACCENT (Felucca's
 * hot card), the value as it is unfocused */
#define FOCUS_PCT 20
static uint16_t focus_bg(void) { return ux_mix(T_SURF, T_THEME, FOCUS_PCT); }

static void card(int32_t c, int focus, const ui_model_t *m)
{
    int32_t x = CARD_X(c), lx = x + 5;
    int dim = m->card_dim[c];
    uint16_t bg = focus ? focus_bg() : T_SURF;        /* the card in focus: its own colour, no frame */
    uint16_t lc = focus ? T_ACCENT : dim ? T_DIM : T_MID, vc = dim ? T_DIM : T_THEME;
    cv_panel_in(x, CARD_Y, CARD_W, CARD_H, 4, bg, T_BG);
    LINT_CELL(x, CARD_Y, x + CARD_W, CARD_Y + CARD_H);
    if (m->card_icon[c] && m->card_label[c] && 5 + 12 + 2 + text_w(&AF_S, m->card_label[c]) <= CARD_W - 2) {
        icon_in(lx, CARD_Y + 3 + AF_S_CAP_Y, 12, AF_S_CAP_H, m->card_icon[c] - 1u, 12, lc, bg);
        lx += 12 + 2;                                   /* (Felucca: the icon only where it fits with the label) */
    }
    if (m->card_label[c])
        cv_text_fit(lx, CARD_Y + 3, &AF_S, m->card_label[c], lc, bg, x + CARD_W - 2 - lx);
    if (text_w(&AF_M, m->card_value[c]) <= CARD_W - 9)    /* the value in M, in S if it would not fit (Felucca) */
        cv_text_on(x + 5, CARD_Y + 17, &AF_M, m->card_value[c], vc, bg);   /* (its edges blended into the card's colour) */
    else
        cv_text_fit(x + 5, CARD_Y + 20, &AF_S, m->card_value[c], vc, bg, CARD_W - 8);
    if (m->card_bar[c] >= 0) {
        int32_t gw = CARD_W - 10, w = m->card_bar[c] * gw / 32767;
        cv_rect(x + 5, CARD_Y + 37, gw, 3, T_RAISE);
        cv_rect(x + 5, CARD_Y + 37, w, 3, focus ? T_ACCENT : dim ? T_DIM : T_THEME);
    }
}

static void tape_band(const ui_model_t *m, int focus)
{
    uint16_t bg = focus ? focus_bg() : T_SURF, lc = focus ? T_ACCENT : T_MID, dc = T_DIM;
    uint16_t vc = m->loop_state == UI_LOOP_EMPTY ? T_THEME : loop_colour(m->loop_state);
    int32_t lx = PANEL_X + 5;
    char len[12], *d;
    cv_panel_in(PANEL_X, TAPE_Y, PANEL_W, TAPE_H, 4, bg, T_BG);
    LINT_CELL(PANEL_X, TAPE_Y, PANEL_X + PANEL_W, TAPE_Y + TAPE_H);
    icon_in(lx, TAPE_Y + 3 + AF_S_CAP_Y, 12, AF_S_CAP_H, IC_LOOP, 12, lc, bg);       /* as a card: name, state, gauge */
    cv_text_on(lx + 14, TAPE_Y + 3, &AF_S, "TAPE", lc, bg);
    {   /* the deck's move (a technique, SPIN, BRAKE ..) over the loop's state while it has the record */
        const char *w = m->deck_word[0] ? m->deck_word : loop_word(m->loop_state);
        uint16_t c = m->deck_word[0] ? T_REC : vc;                                    /* (the needle's on it) */
        if (text_w(&AF_M, w) <= 54)
            cv_text_on(lx, TAPE_Y + 17, &AF_M, w, c, bg);
        else
            cv_text_fit(lx, TAPE_Y + 20, &AF_S, w, c, bg, 54);
    }
    d = put_u(len, m->loop_len_ms / 1000u);                                            /* its length */
    *d++ = '.';
    *d++ = (char)('0' + m->loop_len_ms / 100u % 10u);
    *d++ = ' ';
    *d++ = 'S';
    *d = 0;
    if (focus && m->deck_sel[0])                                                      /* in focus: the technique PUSH plays */
        cv_text_fit(lx, TAPE_Y + 34, &AF_S, m->deck_sel, T_THEME, bg, 54);
    else
        cv_text_on(lx, TAPE_Y + 34, &AF_S, len, dc, bg);
    cv_rect(lx, TAPE_Y + TAPE_H - 9, 52, 3, T_RAISE);                                  /* its level */
    cv_rect(lx, TAPE_Y + TAPE_H - 9, 52 * m->loop_level / 32767, 3, focus ? T_ACCENT : T_THEME);
    tape_strip(PANEL_X + 64, TAPE_Y + 6, PANEL_W - 70, TAPE_H - 12, m, loop_colour(m->loop_state), T_DIM, bg);
}

static void home(const ui_model_t *m)
{
    int32_t i;
    header(m, IC_HOME + 1u, 0);
    for (i = 0; i < 4; i++)
        card(i, m->focus == i, m);
    tape_band(m, m->focus == 4);
    {   /* the scope: the output; over it the input, its gain (the knob's when in focus) and its level */
        int sf = m->focus == 5;
        uint16_t bg = sf ? focus_bg() : T_SURF, lc = sf ? T_ACCENT : T_MID, vc = T_THEME;
        int32_t lx = PANEL_X + 5, x;
        cv_panel_in(PANEL_X, SCOPE_Y, PANEL_W, SCOPE_H, 4, bg, T_BG);
        LINT_CELL(PANEL_X, SCOPE_Y, PANEL_X + PANEL_W, SCOPE_Y + SCOPE_H);
        scope(PANEL_X + 5, SCOPE_Y + 18, PANEL_W - 10, SCOPE_H - 28, m->scope, T_THEME);
        icon_in(lx, SCOPE_Y + 3 + AF_S_CAP_Y, 12, AF_S_CAP_H, IC_INPUT, 12, lc, bg);
        x = cv_text_on(lx + 14, SCOPE_Y + 3, &AF_S, "IN", lc, bg);
        x = cv_text_on(x + 6, SCOPE_Y + 3, &AF_S, m->in_value, vc, bg);
        meter(x + 8, SCOPE_Y + 3 + AF_S_CAP_Y + AF_S_CAP_H / 2 - 1, PANEL_X + PANEL_W - 5 - (x + 8), 3, m->in_level, bg);
        meter(PANEL_X + 5, SCOPE_Y + SCOPE_H - 7, PANEL_W - 10, 2, m->out_level, bg);
    }
    if (m->focus < 4)
        footer(m, m->card_icon[m->focus], m->card_label[m->focus], "HOME");
    else if (m->focus == 4)
        footer(m, IC_LOOP + 1u, "TAPE", "HOME");
    else
        footer(m, IC_INPUT + 1u, "INPUT", "HOME");
}

/* --------------------------------------------------------------- list --- */
/* An EFX slot and MENU, as Felucca's MENU (ui_menu.c): the rows on a SURF panel (radius 8, 3 px in), a row's name at
 * x 16 and its value right-aligned at 224 in M; the selected row filled THEME (radius 6), its text in INK; 1 px rules
 * between the others, inset 6, none next to the selection. A slot's picture sits in the cards' band above. */

/* the metronome's bar: a cell a beat, numbered, the one now lit and fading through it (the click off: in THEME, quieter);
 * the first taller when ACCENT is on */
static void metro_bar(int32_t x, int32_t y, int32_t w, int32_t h, const int32_t *g)
{
    int32_t n = clampi(g[0], 1, 8), gap = 6, cw = (w - (n - 1) * gap) / n, i;
    x += (w - (n * cw + (n - 1) * gap)) / 2;
    for (i = 0; i < n; i++) {
        int32_t cx = x + i * (cw + gap), tall = i == 0 && g[4], cy = tall ? y : y + 4, ch = tall ? h : h - 8;
        int lit = i == g[1];
        uint16_t c = lit ? ux_mix(g[3] ? T_ACCENT : T_THEME, T_RAISE, g[2] * (g[3] ? 70 : 85) / 255) : T_RAISE;
        char d[2] = { (char)('1' + i), 0 };
        cv_rrect(cx, cy, cw, ch, 4, c, T_SURF);
        cv_text_in(cx, cy + CAP_IN(S, ch), cw, &AF_S, d, lit ? T_INK : T_DIM, c);
    }
}

static void graph(const ui_model_t *m, int32_t x, int32_t y, int32_t w, int32_t h)
{
    const int32_t *g = m->g;
    cv_panel(x, y, w, h, 4, T_BG);
    LINT_CELL(x, y, x + w, y + h);
    x += 8;
    y += 5;
    w -= 16;
    h -= 10;
    switch (m->graph) {
    case UI_G_SCOPE:
        scope(x, y, w, h, m->scope, T_THEME);
        if (g[0]) {                                           /* the gate's threshold, both sides */
            int32_t t = clampi(g[0] * (h / 2) / 8191, 1, h / 2);
            cv_rect(x, y + h / 2 - t, w, 1, T_ACCENT);
            cv_rect(x, y + h / 2 + t, w, 1, T_ACCENT);
        }
        break;
    case UI_G_SYNTH: {
        int32_t cw = (w - 16) / 3;
        wave_cycle(x, y, cw, h, g[0], T_THEME);
        filter_curve(x + cw + 8, y + 2, cw, h - 2, g[1], g[2], 0, T_ACCENT);
        adsr_curve(x + 2 * (cw + 8), y, cw, h, g + 3, T_THEME);
        break;
    }
    case UI_G_DRIVE:
        drive_curve(x + w / 2 - h, y, 2 * h, h, g[0], g[1], T_THEME);
        break;
    case UI_G_DELAY:
        delay_taps(x, y, w, h, g[0], g[1], T_THEME, T_DIM);
        break;
    case UI_G_FILTER:
        filter_curve(x, y + 2, w, h - 2, g[0], g[1], g[2], T_THEME);
        break;
    case UI_G_GAIN:
        bar(x, y + h / 2 - 4, w, 8, (uint32_t)g[0] / 4u, T_THEME, T_SURF);
        cv_rect(x + w / 4, y + h / 2 - 6, 1, 12, T_ACCENT);   /* 1x */
        break;
    case UI_G_METRO:
        metro_bar(x, y, w, h, g);
        break;
    default:
        break;
    }
}

/* Felucca's MENU rows (ui_menu.c): one SURF panel 4..236 (radius 8, 3 px in) as tall as its rows, 24 px rows 2 px
 * apart (6 rows: 1 px; 7: 21 px; 8 and more: 18 px), a 1 px rule in the gap (none beside the selection). */
#define LP_X 4
#define LP_W 232
#define LP_PAD 3
#define MR_X 8
#define MR_W 224
#define MR_LX 16
#define MR_VR 224

/* OFF / ON as Felucca's switch: a 26 x 14 cushion, its knob at the right when ON */
static void row_switch(int32_t y, int32_t h, int on, int sel)
{
    int32_t x = MR_VR - 26, ty = y + HALF_UP(h - 14);
    uint16_t under = sel ? T_THEME : T_SURF;
    uint16_t track = sel ? (on ? T_INK : ux_mix(T_THEME, T_INK, 35)) : on ? T_THEME : T_DIM;
    uint16_t knob = sel ? (on ? T_THEME : T_INK) : on ? T_INK : T_TEXT;
    cv_rrect(x, ty, 26, 14, -7, track, under);
    cv_rrect(on ? x + 14 : x + 2, ty + 2, 10, 10, -5, knob, track);
}

static void list_page(const ui_model_t *m)
{
    char pos[8], *d;
    int32_t y0 = m->graph ? PANEL_Y : CARD_Y, yend = PANEL_Y + PANEL_H, n = m->nrows, first = 0, vis, ph, i;
    int32_t rh = n > 7 ? 18 : n > 6 ? 21 : 24, gap = n <= 5 ? 2 : 1;
    header(m, m->title_icon, m->title);
    if (m->graph)
        graph(m, PANEL_X, CARD_Y, PANEL_W, CARD_H);
    vis = (yend - y0 - 2 * LP_PAD + gap) / (rh + gap);
    if (vis > n)
        vis = n;
    if (m->focus >= vis)
        first = m->focus - vis + 1;
    ph = (vis ? vis * (rh + gap) - gap : 0) + 2 * LP_PAD;
    cv_panel(LP_X, y0, LP_W, ph, 8, T_BG);
    LINT_CELL(LP_X, y0, LP_X + LP_W, y0 + ph);
    for (i = first; i < n && i < first + vis; i++) {
        const ui_row_t *r = &m->rows[i];
        int32_t y = y0 + LP_PAD + (i - first) * (rh + gap), sel = i == m->focus;
        uint16_t under = sel ? T_THEME : T_SURF, lab = sel ? T_INK : r->dim ? T_DIM : T_TEXT;
        uint16_t val = sel ? T_INK : r->dim ? T_DIM : T_THEME;
        const aafont_t *vf = text_w(&AF_M, r->value) > 100 ? &AF_S : &AF_M;
        if (sel)
            cv_rrect(MR_X, y, MR_W, rh, 6, T_THEME, T_SURF);
        else if (i > first && i - 1 != m->focus)
            cv_rect(MR_X + 6, y - 1, MR_W - 12, 1, T_LINE);
        cv_text_fit(MR_LX, y + CAP_IN(M, rh), &AF_M, r->label, lab, under, 110);
        if (r->kind == UI_ROW_SWITCH) {
            row_switch(y, rh, r->value[0] == 'O' && r->value[1] == 'N', sel);
        } else if (r->kind == UI_ROW_COLOR) {        /* the palette's name and its five colours (BG SURF TEXT THEME ACCENT) */
            const uint16_t *tok = &T_BG;
            int32_t x0 = MR_VR - 74, sy = y + HALF_UP(rh - 12), c;
            cv_text_r(x0 - 6, y + CAP_IN(M, rh), &AF_M, r->value, val, under);
            for (c = 0; c < 5; c++) {
                cv_rrect(x0 + c * 15, sy, 12, 12, -3, T_RAISE, under);
                cv_rrect(x0 + 1 + c * 15, sy + 1, 10, 10, -2, tok[c], T_RAISE);
            }
        } else if (r->vicon) {
            icon_in(MR_VR - 16, y, 16, rh, r->vicon - 1u, 16, val, under);
        } else {
            cv_text_r(MR_VR, y + (vf == &AF_M ? CAP_IN(M, rh) : CAP_IN(S, rh)), vf, r->value, val, under);
        }
    }
    d = put_u(pos, (uint32_t)m->focus + 1u);
    *d++ = '/';
    put_u(d, m->nrows);
    footer(m, m->title_icon, m->title, pos);
}

/* -------------------------------------------------------------- tuner --- */
/* The tuner, one panel: the note in L (the octave after it in M), green when within 3 cents; under it the cents as a
 * marker on a -50 .. +50 scale, the cents in words and the frequency. The sound goes on through it. */
#define TU_X0 19
#define TU_W 202                   /* the scale: 2 px a cent */
#define TU_Y 112

static void tuner_page(const ui_model_t *m)
{
    static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    int32_t c = m->tuner_cents10, ok = m->tuner_ok, intune = ok && c > -30 && c < 30, i, x;
    uint16_t nc = !ok ? T_DIM : intune ? T_OK : T_TEXT, mc = intune ? T_OK : T_THEME;
    char oct[4], line[16], *d;
    header(m, m->title_icon, m->title);
    cv_panel(PANEL_X, CARD_Y, PANEL_W, PANEL_Y + PANEL_H - CARD_Y, 4, T_BG);
    LINT_CELL(PANEL_X, CARD_Y, PANEL_X + PANEL_W, PANEL_Y + PANEL_H);
    {                                                         /* the note */
        const char *nm = ok ? NN[m->tuner_note % 12u] : "-";
        int32_t ly = 46, cap_bot = ly + AF_L_CAP_Y + AF_L_CAP_H, wl = text_w(&AF_L, nm), wo = 0;
        if (ok) {
            put_u(oct, m->tuner_note / 12u > 0 ? m->tuner_note / 12u - 1u : 0u);
            wo = 3 + text_w(&AF_M, oct);
        }
        x = 120 - (wl + wo) / 2;
        x = cv_text_on(x, ly, &AF_L, nm, nc, T_SURF);
        if (ok)
            cv_text_on(x + 3, cap_bot - AF_M_CAP_Y - AF_M_CAP_H, &AF_M, oct, nc, T_SURF);
    }
    for (i = -2; i <= 2; i++) {                               /* the scale: -50 -25 0 +25 +50 */
        int32_t tx = TU_X0 + TU_W / 2 + i * 50, th = i ? 8 : 16;
        cv_rect(tx, TU_Y + 10 - th / 2, i ? 1 : 2, th, i ? T_LINE : T_ACCENT);
    }
    cv_rect(TU_X0, TU_Y + 10, TU_W, 1, T_LINE);
    cv_text_on(TU_X0 - 4, TU_Y + 20, &AF_S, "-50", T_DIM, T_SURF);
    cv_text_r(TU_X0 + TU_W + 4, TU_Y + 20, &AF_S, "+50", T_DIM, T_SURF);
    if (ok) {                                                 /* the marker: 2 px a cent */
        int32_t mx = TU_X0 + TU_W / 2 + clampi(c, -500, 500) / 5;
        cv_rrect(mx - 4, TU_Y, 9, 21, 3, mc, T_SURF);
    }
    if (ok) {                                                 /* "+3.2 CENTS", "82.4 HZ" */
        int32_t a = c < 0 ? -c : c;
        d = line;
        *d++ = c < 0 ? '-' : c > 0 ? '+' : ' ';
        if (d[-1] == ' ')
            d--;
        d = put_u(d, (uint32_t)a / 10u);
        *d++ = '.';
        *d++ = (char)('0' + a % 10);
        put_s(d, " CENTS");
        cv_text_in(PANEL_X, 146, PANEL_W, &AF_M, line, intune ? T_OK : T_TEXT, T_SURF);
        d = put_u(line, m->tuner_hz10 / 10u);
        *d++ = '.';
        *d++ = (char)('0' + m->tuner_hz10 % 10u);
        put_s(d, " HZ");
        cv_text_in(PANEL_X, 172, PANEL_W, &AF_S, line, T_DIM, T_SURF);
    } else {
        cv_text_in(PANEL_X, 146, PANEL_W, &AF_M, "PLAY A STRING", T_DIM, T_SURF);
    }
    footer(m, m->title_icon, m->title, "MUTED");
}

/* ------------------------------------------------------------- driver --- */

void ui_init(uint32_t palette) { palette_set(palette % NPALETTES); }

/* The power-on splash, Felucca's (ui_draw.c draw_splash): a RAISE square (176) centred on the screen, square corners;
 * in it, in M, 16 px in from the left: at the top the name and the version, the first line's capitals 16 px down; at
 * the bottom the maker and "with community", the last baseline 16 px up. Drawn in strips, straight on the panel. */
static uint32_t strip_sig[H / STRIP];                  /* (ui_draw's: the strips as last sent) */
#define SPL_SQ 176
#define SPL_X0 ((W - SPL_SQ) / 2)
#define SPL_PAD 16
#define SPL_PITCH 20

void ui_splash(const char *version)
{
#if defined(UI_SPLASH_FLYWHEEL) || !defined(UI_SPLASH_PENDEL)
    static const char *const L[4] = { "NIGHTSHADE", 0, "on Pendel by", "H\xFCgelton Instr." };   /* (GPL: credited) */
#else
    static const char *const L[4] = { "Pendel", 0, "H\xFCgelton Instruments", "with community" };
#endif
    int32_t ty = SPL_X0 + SPL_PAD - AF_M_CAP_Y;                       /* the first line's top */
    int32_t by = SPL_X0 + SPL_SQ - SPL_PAD - AF_M_CAP_H - AF_M_CAP_Y; /* the last line's top */
    uint32_t y;
    for (y = 0; y < H; y += STRIP) {
        cv_begin(W, STRIP, T_BG);
        cv_oy = -(int32_t)y;
        cv_rect(SPL_X0, SPL_X0, SPL_SQ, SPL_SQ, T_RAISE);
        cv_text_on(SPL_X0 + SPL_PAD, ty, &AF_M, L[0], T_TEXT, T_RAISE);
        cv_text_on(SPL_X0 + SPL_PAD, ty + SPL_PITCH, &AF_M, version, T_TEXT, T_RAISE);
        cv_text_on(SPL_X0 + SPL_PAD, by - SPL_PITCH, &AF_M, L[2], T_TEXT, T_RAISE);
        cv_text_on(SPL_X0 + SPL_PAD, by, &AF_M, L[3], T_TEXT, T_RAISE);
        cv_oy = 0;
        cv_blit(0, y);
        strip_sig[y / STRIP] = 0;                                     /* the next frame redraws everything */
    }
    lcd_sync();
}
void ui_notice(const char *title, const char *line)
{
    uint32_t y;
    for (y = 0; y < H; y += STRIP) {
        cv_begin(W, STRIP, T_BG);
        cv_oy = -(int32_t)y;
        cv_text_on((W - text_w(&AF_M, title)) / 2, 92, &AF_M, title, T_TEXT, T_BG);
        if (line)
            cv_text_on((W - text_w(&AF_S, line)) / 2, 124, &AF_S, line, T_THEME, T_BG);
        cv_oy = 0;
        cv_blit(0, y);
        strip_sig[y / STRIP] = 0;                                     /* the next frame redraws everything */
    }
    lcd_sync();
}
void ui_palette(uint32_t i) { palette_set(i % NPALETTES); }
const char *ui_palette_name(uint32_t i) { return UI_PALETTES[i % NPALETTES].name; }
uint32_t ui_palette_count(void) { return NPALETTES; }

/* a controller's readout: a bar over the footer, whatever the page */
static void toast(const char *t)
{
    cv_rect(0, FOOT_Y, W, H - FOOT_Y, T_BG);
    cv_rrect(6, FOOT_Y + 4, W - 12, H - FOOT_Y - 8, 6, T_THEME, T_BG);
    cv_text_in(6, FOOT_Y + 12, W - 12, &AF_M, t, T_BG, T_THEME);
}

/* ------------------------------------------------------------ FLYWHEEL --- */
/* The wheel page. The tall clear wheel sits on the PARAM knob, its axle off the screen's right edge; its clear band
 * between the two rings of finger dimples sweeps across the screen's middle, and only a column at the left is out
 * from under it. So the words go in that column, and the picture is drawn round the axle itself: rings and marks at
 * the wheel's own radii, turned with the wheel, seen through the acrylic. Axle and radii from the photograph
 * (IMG_3872): change UI_WHEEL_CX / CY if the wheel sits elsewhere. */
#ifndef UI_WHEEL_CX
#define UI_WHEEL_CX 372
#endif
#ifndef UI_WHEEL_CY
#define UI_WHEEL_CY 180
#endif
#define WR0 146                /* the picture's band: inside the outer dimples, outside the inner ones */
#define WR1 252
#define WCOL 88                /* the clear column: x 0 .. WCOL */
#define WNEEDLE UI_WHEEL_NEEDLE

/* atan(z), z Q10 in -1024 .. 1024, in 1/65536 turns (|error| < 0.3 deg) */
static int32_t atan_q(int32_t z)
{
    int32_t a = z < 0 ? -z : z;
    return z * 8 - (((z * (a - 1024)) >> 10) * (2552 + ((691 * a) >> 10)) >> 10);
}
/* the angle round the axle of the point dx (< 0: left of it), dy, in 1/65536 turns: 32768 straight left, growing
 * clockwise on the screen (y runs down) */
static uint32_t wheel_angle(int32_t dx, int32_t dy)
{
    int32_t ax = -dx, t;
    if (dy > -ax && dy < ax) {
        t = (dy * 1024) / ax;
        return (uint32_t)(32768 - atan_q(t)) & 0xFFFFu;
    }
    t = (ax * 1024) / (dy < 0 ? -dy : dy);           /* steeper than 45 degrees: from the vertical */
    return (uint32_t)(dy < 0 ? 49152 - atan_q(t) : 16384 + atan_q(t)) & 0xFFFFu;}

/* The look: a late-80s car deck's amber display (a vacuum fluorescent one). Everything is cells, lit or not, and an
 * unlit cell still shows faintly (the ghost of the segment); lit cells carry the display's fine mesh. Numbers are
 * seven-segment digits with their ghost 8s behind them. */
enum { C_OFF, C_GHOST, C_DIM, C_LIT, C_HOT };
#define CELL_R 6               /* a ring of cells: 4 px lit, 2 px gap */
#define CELL_A 341u            /* a cell's width round the wheel: 1/192 turn (~6.5 px at the band's middle) */
#define NROWS ((WR1 - WR0 + CELL_R - 1) / CELL_R)

/* a cell's level: ri the ring (0 inner .. NROWS - 1), a its place on the wheel (turning with it), rel from the
 * needle (fixed), ci the cell round the wheel */
static int wheel_cell(const ui_model_t *m, int32_t ri, uint32_t a, int32_t rel)
{
    const int hot = m->wflags & UI_WF_HOT, lit = m->wflags & UI_WF_LIT;
    const uint32_t ci = a / CELL_A;
    const int needle = rel > -(int32_t)CELL_A / 2 && rel < (int32_t)CELL_A / 2;
    switch (m->wmode) {
    case UI_W_DECK:
    case UI_W_CLOUD: {
        int lv = C_GHOST;
        if (ri >= 8 && m->wave_n) {                          /* the record: the loop's peaks, a bar a cell */
            uint32_t b = ci * UI_WAVE / (65536u / CELL_A);
            int32_t amp = (b < m->wave_n ? m->wave[b] : 0) * (NROWS - 8) / 200;
            if (ri - 8 < amp)
                lv = m->wmode == UI_W_CLOUD && lit ? C_HOT : C_LIT;
        } else if (m->wmode == UI_W_DECK) {
            if (ci % 24u == 0u)                              /* the label's spokes */
                lv = hot ? C_HOT : C_DIM;
            else if (ri == 7)
                lv = C_DIM;
        } else {                                             /* the grains, scattered round the cloud */
            uint32_t h = ci * 977u + (uint32_t)ri * 131u + (m->wphase >> 11) * 7919u;
            h ^= h >> 7;
            h *= 2654435761u;
            if ((h >> 24) < (uint32_t)(lit ? 18 + m->wspeed / 4 : 5))
                lv = lit ? C_HOT : C_DIM;
        }
        if (needle)
            lv = C_HOT;
        return lv;
    }
    case UI_W_ECHO: {
        int32_t sp = 2 + m->wgauge / 6000, ph = (int32_t)(m->wphase >> 12) % sp;   /* rings out, a ring an echo */
        int32_t k = ri / sp;
        if ((ri + sp - ph) % sp == 0)
            return k < (lit ? 9 : 3) ? (lit ? C_HOT : C_LIT) : C_DIM;
        if (ci % 32u == 0u && ri > 1 && ri < NROWS - 2)      /* the reel's spokes */
            return hot ? C_LIT : C_DIM;
        return C_GHOST;
    }
    case UI_W_MORPH: {
        const int32_t span = 5200;
        if (rel <= -span || rel >= span)
            return ri == 6 || ri == 12 ? C_GHOST : C_OFF;
        if (ri >= 7 && ri <= 11) {                           /* the bar graph, segment by segment */
            int32_t v = (rel / (int32_t)CELL_A) * (int32_t)CELL_A * 32767 / span, g = m->wgauge;
            int on = m->wflags & UI_WF_BIPOLAR ? (g >= 0 ? v >= 0 && v <= g : v < 0 && v >= g) : v <= g * 2 - 32767;
            if (m->wflags & UI_WF_DRY)
                return C_GHOST;
            return on ? (hot ? C_HOT : C_LIT) : C_GHOST;
        }
        if (ri == 13 || ri == 14) {                          /* the scale: a tick every 4 cells, longer every 16 */
            int32_t q = (rel + 65536) / (int32_t)CELL_A;
            return q % 4 == 0 && (ri == 13 || q % 16 == 0) ? C_DIM : C_OFF;
        }
        if (ri == 4 && ci % 8u == 0u)                        /* ticks turning with the wheel */
            return hot ? C_LIT : C_DIM;
        return C_OFF;
    }
    case UI_W_SLICE: {
        uint32_t n = m->wnslice ? m->wnslice : 16u, w = 65536u / n, i = a / w, f = a % w;
        if (ri >= 3 && ri <= 14 && f > CELL_A && f < w - CELL_A) {
            if (i == m->wslice)
                return lit ? C_HOT : C_LIT;
            return i & 1u ? C_GHOST : C_DIM;
        }
        if (needle && ri >= 1)
            return C_HOT;
        return C_OFF;
    }
    default:
        return C_OFF;
    }
}

/* the glow: each segment on the glass has a brightness that eases up when it lights and fades when it goes out (a
 * dimmed display's PWM, the phosphor's afterglow), so a spun wheel leaves amber trails. Kept per segment of the
 * screen (not of the wheel), updated once a frame by the first pixel of it drawn */
#define GLOW_CELLS (65536u / CELL_A + 1u)
static uint8_t glow[NROWS][GLOW_CELLS], glow_at[NROWS][GLOW_CELLS];
static uint8_t glow_frame;
static const uint8_t LV_GLOW[5] = { 0, 0, 92, 210, 255 };

/* Deep Radiant Violet detector: high-blue, high-red, low-green theme (PURPLE) gets a 4-stop indigo->UV->orchid->white ramp */
static int is_violet_theme(void)
{
    uint32_t r = (T_THEME >> 11) & 31u, g = (T_THEME >> 5) & 63u, b = T_THEME & 31u;
    return b >= 24u && r >= 18u && g <= 32u;
}
#define V_DEEP ((uint16_t)((7u << 11) | (2u << 5) | 18u))     /* deep royal ultraviolet indigo (57, 8, 148) */
#define V_ELEC ((uint16_t)((17u << 11) | (6u << 5) | 30u))    /* electric ultraviolet (140, 24, 246) */

static uint16_t glow_lut[2][64];                             /* the glow's colours, swapped for the panel: 64 steps, and
                                                              * the same on the mesh's rows; made once a frame */
static void glow_lut_make(void)
{
    int vio = is_violet_theme();
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t g = i * 255u / 63u;
        uint16_t c;
        if (vio) {
            c = g <= 115u ? ux_mix(T_BG, V_DEEP, (int32_t)(g * 100u / 115u))
                : g <= 210u ? ux_mix(V_DEEP, T_THEME, (int32_t)((g - 115u) * 100u / 95u))
                            : ux_mix(T_THEME, T_ACCENT, (int32_t)((g - 210u) * 100u / 45u));
        } else {
            c = g <= 210u ? ux_mix(ux_mix(T_BG, T_THEME, 9), T_THEME, (int32_t)(g * 100u / 210u))
                          : ux_mix(T_THEME, T_ACCENT, (int32_t)((g - 210u) * 100u / 45u));
        }
        glow_lut[0][i] = swap16(c);
        glow_lut[1][i] = swap16(ux_mix(c, T_BG, 30));
    }
}
#define glow_px(g, y) glow_lut[(y) % 3 == 2][(g) >> 2]

static uint32_t glow_step(int32_t ri, uint32_t fc, int lv)
{
    uint8_t *g = &glow[ri][fc];
    uint32_t t = LV_GLOW[lv], v = *g, n = (uint8_t)(glow_frame - glow_at[ri][fc]);
    if (n) {
        glow_at[ri][fc] = glow_frame;
        if (n > 6u)
            n = 6u;
        while (n--)
            v = v > t ? t + (v - t) * 5u / 8u : v + (t - v) * 3u / 4u;   /* out slowly, in quickly */
        *g = (uint8_t)v;
    }
    return v;
}

/* ------------------------------------------------------------- the show --- */
/* Light thrown into the glow buffer once a frame, so it trails off as the segments do: shockwaves out from the axle
 * on each hit in the sound, a wave in on a change of mode, sparks off the needle when the wheel is flicked, the radar
 * when it is left alone, and the ignition at power-on. All in the glass's own cells (screen-fixed). */
#define FC_LO 60                                             /* the cells round the wheel that can be on the screen */
#define FC_HI 140
static struct {
    int16_t pos[4];                                          /* waves: the ring, Q4 (-1: none) */
    int8_t dir[4];
    uint8_t amp[4];
    int16_t sr[24], sf[24], vr[24], vf[24];                  /* sparks: ring and cell Q4, their speeds */
    uint8_t life[24];
    uint8_t mode, rng_seeded;
    uint32_t rng, sweep;
} fx;

static uint32_t fx_rand(void)
{
    fx.rng = fx.rng * 1664525u + 1013904223u;
    return fx.rng >> 8;
}

static void glow_inject(int32_t ri, int32_t fc, uint32_t v)
{
    if (ri < 0 || ri >= NROWS || fc < 0 || fc >= (int32_t)GLOW_CELLS)
        return;
    if (glow_at[ri][fc] != glow_frame) {                     /* bring it up to this frame first (as it fades) */
        uint32_t g = glow[ri][fc], n = (uint8_t)(glow_frame - glow_at[ri][fc]);
        if (n > 6u)
            n = 6u;
        while (n--)
            g = g * 5u / 8u;
        glow[ri][fc] = (uint8_t)g;
        glow_at[ri][fc] = glow_frame;
    }
    if (v > glow[ri][fc])
        glow[ri][fc] = (uint8_t)(v > 255u ? 255u : v);
}

static void wave(int dir, uint32_t amp)
{
    unsigned i, best = 0;
    for (i = 0; i < 4u; i++)
        if (fx.pos[i] < 0 || fx.amp[i] < fx.amp[best])
            best = i;
    for (i = 0; i < 4u; i++)
        if (fx.pos[i] < 0) {
            best = i;
            break;
        }
    fx.pos[best] = (int16_t)(dir > 0 ? 0 : (NROWS - 1) * 16);
    fx.dir[best] = (int8_t)dir;
    fx.amp[best] = (uint8_t)amp;
}

static void fx_frame(const ui_model_t *m)
{
    unsigned i;
    int32_t f;
    if (!fx.rng_seeded) {
        for (i = 0; i < 4u; i++)
            fx.pos[i] = -1;
        fx.rng = 0x9E3779B9u;
        fx.rng_seeded = 1;
        fx.mode = m->wmode;
    }
    if (m->wmode != fx.mode) {                               /* a new mode: a wave closes in */
        fx.mode = m->wmode;
        wave(-1, 255);
    }
    if (m->wpulse)                                           /* a hit: a shockwave out */
        wave(1, 120u + m->wpulse / 2u);
    for (i = 0; i < 4u; i++) {
        if (fx.pos[i] < 0)
            continue;
        for (f = FC_LO; f < FC_HI; f++)
            glow_inject(fx.pos[i] >> 4, f, fx.amp[i]);
        fx.pos[i] = (int16_t)(fx.pos[i] + fx.dir[i] * 22);   /* ~1.4 rings a frame */
        fx.amp[i] = (uint8_t)(fx.amp[i] * 7u / 8u);
        if (fx.pos[i] < 0 || fx.pos[i] >= NROWS * 16 || fx.amp[i] < 20u)
            fx.pos[i] = -1;
    }
    if (m->wspeed > 60) {                                    /* sparks off the needle, flung the way it turns */
        unsigned n = (unsigned)m->wspeed / 60u;
        for (i = 0; i < 24u && n; i++)
            if (!fx.life[i]) {
                fx.sr[i] = (int16_t)((NROWS - 2 - (int32_t)(fx_rand() % 6u)) * 16);
                fx.sf[i] = (int16_t)((int32_t)(WNEEDLE / CELL_A) * 16);
                fx.vf[i] = (int16_t)(m->wdir * (14 + (int32_t)(fx_rand() % 30u)) * (m->wspeed / 40 + 1) / 2);
                fx.vr[i] = (int16_t)((int32_t)(fx_rand() % 17u) - 8);
                fx.life[i] = (uint8_t)(10u + fx_rand() % 10u);
                n--;
            }
    }
    for (i = 0; i < 24u; i++) {
        if (!fx.life[i])
            continue;
        glow_inject(fx.sr[i] >> 4, fx.sf[i] >> 4, 120u + fx.life[i] * 7u);
        fx.sr[i] = (int16_t)(fx.sr[i] + fx.vr[i]);
        fx.sf[i] = (int16_t)(fx.sf[i] + fx.vf[i]);
        fx.vf[i] = (int16_t)(fx.vf[i] * 15 / 16);
        fx.life[i]--;
    }
    if (m->widle || (m->wintro && m->wintro < 150)) {        /* the scanner: a beam swept to and fro across the glass
                                                              * (and the ignition's, faster) */
        uint32_t span = 2u * (122u - 86u), p;
        fx.sweep += m->wintro ? 3u : 1u;
        p = fx.sweep % span;
        f = 86 + (int32_t)(p < span / 2u ? p : span - p);
        for (i = 0; i < (unsigned)NROWS; i++)
            glow_inject((int32_t)i, f, 255u);
    }
    if (m->wintro) {                                         /* the ignition: the rings come on outward, then a wave */
        int32_t lit = m->wintro * NROWS / 120;
        for (i = 0; i < (unsigned)NROWS && (int32_t)i < lit; i++) {
            unsigned k;
            for (k = 0; k < 4u; k++)                         /* the segments flicker on as the filament warms */
                glow_inject((int32_t)i, 78 + (int32_t)(fx_rand() % 50u), 140u + fx_rand() % 116u);
        }
        if (lit > 0 && lit <= NROWS)                         /* the ring coming on now: whole */
            for (f = 78; f < 128; f++)
                glow_inject(lit - 1, f, 255u);
        if (m->wintro >= 150 && m->wintro < 160)
            wave(1, 255);
    }
}

/* the picture: every pixel of the band right of the column, by its radius and angle round the axle */
static void wheel_band(const ui_model_t *m)
{
    int32_t y0 = HEAD_H, y1 = H, y;
    strip_rows(&y0, &y1);
    for (y = y0; y < y1; y++) {
        const int32_t dy = y - UI_WHEEL_CY;
        int32_t x = WCOL, r, dx = x - UI_WHEEL_CX, r2;
        int32_t last_ri = -1, last_ci = -1, lv = 0;
        uint16_t *row = &cv_px[(uint32_t)(y + cv_oy) * cv_w];
        r = (int32_t)isqrt((uint32_t)(dx * dx + dy * dy));
        for (; x < W; x++, dx++) {
            r2 = dx * dx + dy * dy;
            while (r > 0 && r * r > r2)
                r--;
            if (r < WR0 || r >= WR1)
                continue;
            if ((r - WR0) % CELL_R >= CELL_R - 2)            /* the gap between rings */
                continue;
            {
                const uint32_t phi = wheel_angle(dx, dy), a = (phi - m->wangle) & 0xFFFFu;
                const int32_t rel = (int32_t)(int16_t)(uint16_t)(phi - WNEEDLE);
                const int32_t ri = (r - WR0) / CELL_R, ci = (int32_t)(a / CELL_A);
                if (m->wmode == UI_W_MORPH || (m->wmode != UI_W_SLICE && rel > -(int32_t)CELL_A && rel < (int32_t)CELL_A)) {
                    if (((uint32_t)(rel + 65536) % CELL_A) < 70u)   /* fixed cells: their gaps */
                        continue;
                } else if (a % CELL_A < 70u)                  /* cells on the wheel: their gaps */
                    continue;
                if (ri != last_ri || ci != last_ci || m->wmode == UI_W_MORPH) {
                    lv = m->wintro && m->wintro < 170 ? C_GHOST : wheel_cell(m, ri, a, rel);
                    last_ri = ri;
                    last_ci = ci;
                }
                if (lv)
                    row[x] = glow_px(glow_step(ri, phi / CELL_A, lv), y);
                else if (glow[ri][phi / CELL_A] > 8u)         /* nothing here now: what is left of the glow */
                    row[x] = glow_px(glow_step(ri, phi / CELL_A, C_OFF), y);
            }
        }
    }
}

/* ------------------------------------------------------- seven segments --- */
/*  a
 * f b
 *  g
 * e c
 *  d   */
static const uint8_t SEG7[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

static void seg_digit(int32_t x, int32_t y, int32_t h, uint8_t bits, uint16_t on, uint16_t ghost)
{
    int32_t w = h / 2 + 1, t = h >= 18 ? 3 : 2, m = y + h / 2 - t / 2;
    for (int s = 0; s < 7; s++) {
        uint16_t c = bits & (1u << s) ? on : ghost;
        switch (s) {
        case 0: cv_rect(x + t, y, w - 2 * t, t, c); break;
        case 1: cv_rect(x + w - t, y + t, t, h / 2 - t, c); break;
        case 2: cv_rect(x + w - t, m + t, t, y + h - t - m - t, c); break;
        case 3: cv_rect(x + t, y + h - t, w - 2 * t, t, c); break;
        case 4: cv_rect(x, m + t, t, y + h - t - m - t, c); break;
        case 5: cv_rect(x, y + t, t, h / 2 - t, c); break;
        default: cv_rect(x + t, m, w - 2 * t, t, c); break;
        }
    }
}

/* a value in seven segments as far as it is a number (digits, - + . /), the rest (a unit) in S after it */
static int32_t seg_text(int32_t x, int32_t y, int32_t h, const char *s, uint16_t on)
{
    const uint16_t ghost = ux_mix(T_BG, T_THEME, 10);
    int32_t w = h / 2 + 1;
    for (; *s; s++) {
        char ch = *s;
        if (ch >= '0' && ch <= '9') {
            seg_digit(x, y, h, SEG7[ch - '0'], on, ghost);
            x += w + 3;
        } else if (ch == '-' || ch == '+') {
            seg_digit(x, y, h, 0x40, on, ghost);
            if (ch == '+')
                cv_rect(x + w / 2 - 1, y + h / 4 + 1, 2, h / 2 - 1, on);
            x += w + 3;
        } else if (ch == '.') {
            cv_rect(x - 2, y + h - 3, 3, 3, on);
            x += 3;
        } else if (ch == '/') {
            int32_t yy;
            for (yy = 0; yy < h; yy++)
                cv_rect(x + (h - yy) * 6 / h, y + yy, 2, 1, on);
            x += 10;
        } else if (ch == ' ') {
            x += 4;
        } else {
            x = cv_text(x + 1, y + h - AF_S_CAP_H - AF_S_CAP_Y, &AF_S, s, on);
            break;
        }
    }
    return x;
}
static int seg_able(const char *s) { return *s >= '0' && *s <= '9' ? 1 : (*s == '-' || *s == '+') && s[1] >= '0' && s[1] <= '9'; }

/* --------------------------------------------------------------- ORBIT --- */
/* The second look (LOOK in the drawer): a radial HUD. A segmented core ring at the band's inner edge, circuit
 * branches grown out of it and turning with the wheel (the record's peaks, the grains, the slices), a thick gauge arc
 * on a tick scale fixed to the glass, a diamond needle; in the column, the modes as a chain of nodes, the name big,
 * its label boxed. The show (waves, sparks, scanner) still glows through it. */
#define OB_CORE0 148
#define OB_CORE1 160
#define OB_TREE0 166
#define OB_TREE1 206
#define OB_GA0 226
#define OB_GA1 234
#define OB_SC0 240
#define OB_G0 (-4600)                                        /* the gauge, from the needle: -4600 .. +5600 */
#define OB_GSPAN 10200
enum { OC_TRACK, OC_LINE, OC_NODE, OC_LIT, OC_HOT, OC_CORE, OC_CORE_LIT, OC_GAUGE, OC_TICK, OC_N };
static uint16_t ob_c[OC_N], ob_haze[24];
static uint32_t ob_pulse, ob_needle_a;
static int32_t ob_frac, ob_fill0, ob_amt;

static uint32_t ob_hash(uint32_t x)
{
    x *= 2654435761u;
    x ^= x >> 15;
    x *= 2246822519u;
    return x ^ (x >> 13);
}

static void orbit_frame(const ui_model_t *m)
{
    int32_t i;
    int vio = is_violet_theme();
    if (vio) {
        ob_c[OC_TRACK] = swap16(ux_mix(T_BG, V_DEEP, 55));
        ob_c[OC_LINE] = swap16(V_ELEC);
        ob_c[OC_NODE] = swap16(ux_mix(V_ELEC, T_THEME, 60));
        ob_c[OC_LIT] = swap16(T_THEME);
        ob_c[OC_HOT] = swap16(T_ACCENT);
        ob_c[OC_CORE] = swap16(ux_mix(T_BG, V_DEEP, 75));
        ob_c[OC_CORE_LIT] = swap16(T_THEME);
    } else {
        ob_c[OC_TRACK] = swap16(ux_mix(T_BG, T_THEME, 18));
        ob_c[OC_LINE] = swap16(ux_mix(T_BG, T_THEME, 42));
        ob_c[OC_NODE] = swap16(ux_mix(T_BG, T_THEME, 72));
        ob_c[OC_LIT] = swap16(T_THEME);
        ob_c[OC_HOT] = swap16(T_ACCENT);
        ob_c[OC_CORE] = swap16(ux_mix(T_BG, T_THEME, 26));
        ob_c[OC_CORE_LIT] = swap16(T_THEME);
    }
    ob_c[OC_GAUGE] = swap16(T_TEXT);
    ob_c[OC_TICK] = swap16(ux_mix(T_BG, T_TEXT, 45));
    ob_pulse = m->wpulse ? 255u : ob_pulse * 13u / 16u;      /* the halo swells on a hit */
    for (i = 0; i < 24; i++)
        ob_haze[i] = swap16(ux_mix(T_BG, vio ? V_DEEP : T_THEME, (24 - i) * (5 + (int32_t)ob_pulse / 18) / 24));
    ob_needle_a = (WNEEDLE - m->wangle) & 0xFFFFu;
    ob_fill0 = 0;
    if (m->wmode == UI_W_DECK)
        ob_frac = m->wrpm10 >= 780u ? 65536 : (int32_t)m->wrpm10 * 65536 / 780;   /* a tachometer, 0 .. 78 */
    else if (m->wmode == UI_W_SLICE)
        ob_frac = (int32_t)(m->wslice + 1u) * 65536 / (m->wnslice ? m->wnslice : 16);
    else if (m->wflags & UI_WF_BIPOLAR) {
        ob_fill0 = 32768;
        ob_frac = 32768 + m->wgauge;
    } else
        ob_frac = m->wgauge * 2;
    if (ob_frac < 0)
        ob_frac = 0;
    if (ob_frac > 65536)
        ob_frac = 65536;
    ob_amt = ob_fill0 ? (ob_frac > 32768 ? ob_frac - 32768 : 32768 - ob_frac) * 2 : ob_frac;
}

/* the circuit: a branch per 1/24 of the wheel (SLICE: per slice), a trunk out of the core, an elbow, a run out to its
 * node; pxa = the wheel's units per pixel at radius r */
static int ob_tree(const ui_model_t *m, int32_t r, uint32_t a, int32_t pxa)
{
    const uint32_t nb = m->wmode == UI_W_SLICE && m->wnslice ? m->wnslice : 36u, bw = 65536u / nb;
    const uint32_t b = (a / bw) % nb, h = ob_hash(b * 7u + m->wmode * 131u);
    const int32_t off = (int32_t)(a % bw) - (int32_t)bw / 2;
    int32_t len1, r1, r2, d, dr, dt, d2, ao, ad;
    int lv = OC_LINE, node = OC_NODE, fill = 0;
    if ((m->wmode == UI_W_DECK || m->wmode == UI_W_CLOUD) && m->wave_n) {
        uint32_t wb = b * UI_WAVE / nb;
        len1 = 4 + (wb < m->wave_n ? m->wave[wb] * 22 / 200 : 0);   /* the record's peaks set the trunks */
    } else
        len1 = 4 + (int32_t)(h % 20u);
    r1 = OB_TREE0 + len1;
    d = (int32_t)bw * (int32_t)(3u + (h >> 3) % 4u) / 16;
    if (h & 1u)
        d = -d;
    if ((h >> 10) % 3u == 0u)
        d = 0;                                               /* a straight one */
    r2 = r1 + 8 + (int32_t)((h >> 6) % 14u);
    if (r2 > OB_TREE1)
        r2 = OB_TREE1;
    if (r1 > r2 - 6)
        r1 = r2 - 6;
    switch (m->wmode) {
    case UI_W_DECK:
        if (b == (ob_needle_a / bw) % nb)
            lv = node = OC_HOT, fill = 1;
        break;
    case UI_W_CLOUD:
        if (m->wflags & UI_WF_LIT) {
            lv = OC_LIT;
            node = (ob_hash(b + (m->wphase >> 11)) & 3u) == 0u ? OC_HOT : OC_LIT;
            fill = node == OC_HOT;
        }
        break;
    case UI_W_MORPH:
        if (!(m->wflags & UI_WF_DRY) && (int32_t)((h >> 16) & 0xFFu) < ob_amt >> 8)
            lv = node = OC_LIT, fill = 1;
        break;
    case UI_W_SLICE:
        if (b == m->wslice)
            lv = node = OC_HOT, fill = 2;
        else if (b & 1u)
            lv = OC_TRACK;
        break;
    default:
        break;
    }
    if ((m->wflags & UI_WF_HOT) && lv == OC_LINE)
        lv = OC_NODE;
    dr = r - r2;                                             /* the node: a ring, filled when lit */
    dt = (off - d) * 16 / pxa;
    d2 = dr * dr * 256 + dt * dt;
    if (fill == 2 && d2 <= 26 * 256)
        return node;
    if (d2 <= 12 * 256)
        return d2 >= 5 * 256 || fill ? node : -1;
    if (d) {                                                 /* the elbow's dot */
        dr = r - r1;
        dt = off * 16 / pxa;
        if (dr * dr * 256 + dt * dt <= 2 * 256)
            return node;
    }
    ao = off < 0 ? -off : off;
    ad = off - d < 0 ? d - off : off - d;
    if (r <= r1 && ao * 2 <= pxa)
        return lv;                                           /* the trunk */
    if (d && r == r1 && (d > 0 ? off >= 0 && off <= d : off <= 0 && off >= d))
        return lv;                                           /* the elbow */
    if (r > r1 && r < r2 - 3 && ad * 2 <= pxa)
        return lv;                                           /* out to the node */
    return -1;
}

/* ECHO: dashed rings riding out, a ring an echo, and the reel's dotted spokes */
static int ob_echo(const ui_model_t *m, int32_t r, uint32_t a, int32_t pxa)
{
    const int32_t sp = 7 + m->wgauge / 3500, ph = (int32_t)(m->wphase >> 10) % sp;
    if ((r - OB_TREE0 + sp - ph) % sp == 0) {
        int32_t k = (r - OB_TREE0) / sp;
        if ((a / (uint32_t)(pxa * 4)) % 3u == 0u)
            return -1;
        return k < (m->wflags & UI_WF_LIT ? 5 : 1) ? OC_LIT : OC_LINE;
    }
    if ((a % 4096u) * 2u <= (uint32_t)pxa && (r & 1))
        return OC_TRACK;
    return -1;
}

/* the op-art field: rings of dots, hex-packed, each dot's size its value (a halftone); 7 px apart */
#define OD_R0 165
#define OD_P 7
#define OD_NR 8
static uint32_t od_w[OD_NR];                                 /* a dot's width round the wheel, per ring */
static void od_frame(void)
{
    int32_t k;
    for (k = 0; k < OD_NR; k++)
        od_w[k] = 65536u / (uint32_t)((2 * 355 * (OD_R0 + k * OD_P)) / (113 * OD_P));
}

/* the dot (ring k, centre ac on the wheel, rc from the needle) a value 0 .. 256, and hot? */
static int32_t od_value(const ui_model_t *m, int32_t k, uint32_t ac, int32_t rc, uint32_t j, int *hot)
{
    int32_t v = 0;
    switch (m->wmode) {
    case UI_W_DECK:
    case UI_W_CLOUD:
        if (m->wmode == UI_W_CLOUD && (m->wflags & UI_WF_LIT)) {   /* frozen: a shimmer of grains */
            uint32_t h = ob_hash(j * 31u + (uint32_t)k * 977u + (m->wphase >> 11));
            v = (int32_t)(h & 0xFFu);
            v = v * v >> 8;
            *hot = v > 200;
        } else {                                             /* the record's peaks, filling the rings outward */
            uint32_t wb = ac * UI_WAVE >> 16;
            int32_t amp = m->wave_n && wb < m->wave_n ? m->wave[wb] : 0;
            v = 48 + (amp * OD_NR * 256 / 200 - k * 256) / 2;
            if (m->wmode == UI_W_CLOUD)
                v = v * 2 / 3;
            if (v < 14)
                v = 14;                                      /* the floor: a fine halftone everywhere */
            *hot = m->wmode == UI_W_DECK && rc > -(int32_t)od_w[k] && rc < (int32_t)od_w[k];
        }
        break;
    case UI_W_ECHO: {                                        /* ripples of dots riding out */
        int32_t lam = 14 + m->wgauge / 2000, t = (k * OD_P * 256 / lam - (int32_t)(m->wphase >> 6)) & 255;
        v = (t < 128 ? t : 255 - t) * 2;
        if (!(m->wflags & UI_WF_LIT))
            v = v / 2 + 20;
        break;
    }
    case UI_W_MORPH: {                                       /* a lit sphere of dots round the needle */
        int32_t span = 900 + ob_amt * 7000 / 65536, d = rc < 0 ? -rc : rc;
        v = m->wflags & UI_WF_DRY ? 24 : 256 - d * 256 / span + (k - OD_NR / 2) * 12;
        break;
    }
    case UI_W_SLICE: {
        uint32_t n = m->wnslice ? m->wnslice : 16u, s = ac / (65536u / n);
        v = s == m->wslice ? 256 : (s & 1u ? 40 : 96);
        *hot = s == m->wslice;
        break;
    }
    default:
        break;
    }
    return v + (int32_t)ob_pulse / 5;
}

/* a pixel of the field: a colour index, or -1 */
static int od_px(const ui_model_t *m, int32_t r, uint32_t phi, uint32_t a, int32_t rel, int32_t pxa)
{
    const int32_t k = (r - OD_R0 + OD_P / 2) / OD_P, dr = r - (OD_R0 + k * OD_P);
    uint32_t w, off, j, ac;
    int32_t dt, d2, v, rq, hot = 0, ri;
    if (k < 0 || k >= OD_NR)
        return -1;
    w = od_w[k];
    off = (k & 1) ? w / 2u : 0u;                             /* hex packing: every other ring half a dot on */
    if (m->wmode == UI_W_CLOUD && (m->wflags & UI_WF_LIT))
        off += (uint32_t)k * (m->wphase >> 4);               /* frozen: the rings twist into a spiral */
    j = ((a + off) & 0xFFFFu) / w;
    dt = (int32_t)((a + off) & 0xFFFFu) - (int32_t)(j * w + w / 2u);
    ac = (a - (uint32_t)dt) & 0xFFFFu;
    dt = dt * 16 / pxa;                                      /* Q4 px */
    v = od_value(m, k, ac, rel - (int32_t)((int32_t)(uint16_t)(a - ac) == 0 ? 0 : (int16_t)(uint16_t)(a - ac)), j, &hot);
    ri = (r - WR0) / CELL_R;                                 /* the show swells the dots it passes */
    if (ri >= 0 && ri < NROWS)
        v += (int32_t)glow_step(ri, phi / CELL_A, C_OFF);
    if (v <= 8)
        return -1;
    if (v > 256)
        v = 256;
    rq = 9 + v * 46 / 256;                                   /* the dot's radius, Q4: 0.6 .. 3.4 px */
    d2 = dr * dr * 256 + dt * dt;
    if (d2 > (rq + 6) * (rq + 6))
        return -1;
    if (d2 > (rq - 6) * (rq - 6))
        return hot ? OC_LIT : OC_LINE;                       /* its edge, half lit */
    return hot ? OC_HOT : OC_LIT;
}

static void orbit_band(const ui_model_t *m)
{
    int32_t y0 = HEAD_H, y1 = H, y;
    const int32_t lim = m->wintro && m->wintro < 170 ? WR0 + (WR1 - WR0) * m->wintro / 170 : WR1;
    const int32_t ge = OB_G0 + ob_frac * OB_GSPAN / 65536;
    const int32_t lo = ob_fill0 < ob_frac ? ob_fill0 : ob_frac, hi = ob_fill0 < ob_frac ? ob_frac : ob_fill0;
    strip_rows(&y0, &y1);
    for (y = y0; y < y1; y++) {
        const int32_t dy = y - UI_WHEEL_CY;
        int32_t x = WCOL, r, dx = x - UI_WHEEL_CX, r2, pxa = 64, last_r = -1;
        uint16_t *row = &cv_px[(uint32_t)(y + cv_oy) * cv_w];
        r = (int32_t)isqrt((uint32_t)(dx * dx + dy * dy));
        for (; x < W; x++, dx++) {
            int c = -1, in_field = 0;
            r2 = dx * dx + dy * dy;
            while (r > 0 && r * r > r2)
                r--;
            if (r < WR0 - 2 || r >= WR1)
                continue;
            if (r != last_r) {
                pxa = 10430 / r;
                last_r = r;
            }
            {
                const uint32_t phi = wheel_angle(dx, dy), a = (phi - m->wangle) & 0xFFFFu;
                const int32_t rel = (int32_t)(int16_t)(uint16_t)(phi - WNEEDLE), ga = rel - OB_G0;
                if (r <= lim) {
                    if (r >= OB_CORE0 && r < OB_CORE1) {                 /* the core ring, in segments */
                        uint32_t n = m->wmode == UI_W_SLICE && m->wnslice ? m->wnslice : 16u, w = 65536u / n;
                        uint32_t i = a / w;
                        int lit = m->wmode == UI_W_SLICE ? i == m->wslice : i == ob_needle_a / w;
                        if (a % w >= (uint32_t)pxa * 2u)
                            c = lit ? OC_CORE_LIT : OC_CORE;
                    } else if (r == OB_CORE0 - 2) {
                        c = OC_TRACK;
                    } else if (r >= OD_R0 - 4 && r < OD_R0 + OD_NR * OD_P - 3) {
                        c = od_px(m, r, phi, a, rel, pxa);
                        in_field = 1;
                    } else if (r >= OB_GA0 && r < OB_GA1 && ga >= 0 && ga <= OB_GSPAN) {   /* the gauge */
                        int32_t v = ga * 65536 / OB_GSPAN;
                        if (v >= lo && v <= hi) {
                            if (ga % (OB_GSPAN / 26) >= pxa)
                                c = OC_GAUGE;
                        } else if (r == (OB_GA0 + OB_GA1) / 2 && ((ga / pxa) & 3) == 0) {
                            c = OC_TRACK;
                        }
                    } else if (r >= OB_SC0 && r < OB_SC0 + 8 && ga >= 0 && ga <= OB_GSPAN) {   /* its scale */
                        int32_t st = OB_GSPAN / 26, n = ga / st;
                        if (ga % st < pxa && r < OB_SC0 + (n % 5 == 0 ? 8 : 3))
                            c = OC_TICK;
                        else if (r == OB_SC0)
                            c = OC_TRACK;
                    }
                    {   /* the gauge's end cap */
                        int32_t e = rel - ge;
                        if (r >= OB_GA0 - 4 && r < OB_GA1 + 4 && (e < 0 ? -e : e) <= pxa && ob_frac != ob_fill0)
                            c = OC_HOT;
                    }
                    if (r >= OB_CORE1 && (rel < 0 ? -rel : rel) * 2 <= pxa && (r < 236 || r > 252))
                        c = OC_HOT;                                      /* the needle */
                    {   /* its diamond, in a ring */
                        int32_t dr = r - 244, dt = rel * 16 / pxa;
                        int32_t ad = (dr < 0 ? -dr : dr) * 16 + (dt < 0 ? -dt : dt), d2 = dr * dr * 256 + dt * dt;
                        (void)d2;
                        if (ad <= 5 * 16)
                            c = OC_HOT;
                    }
                }
                if (c >= 0) {
                    row[x] = ob_c[c];
                } else {
                    int32_t ri = (r - WR0) / CELL_R;
                    uint32_t fc = phi / CELL_A;
                    if (!in_field && r >= WR0 && ri < NROWS && glow[ri][fc] > 8u &&      /* the show, as a wireframe of its cells */
                        ((r - WR0) % CELL_R == 0 || phi % CELL_A < (uint32_t)pxa))
                        row[x] = glow_px(glow_step(ri, fc, C_OFF), 0);

                }
            }
        }
    }
}

static void orbit_dot(int32_t cx, int32_t cy, int32_t rad, uint16_t ring, uint16_t fill)
{
    int32_t i, j, o = rad * rad + rad, in = (rad - 1) * (rad - 1) + (rad - 1);
    for (j = -rad; j <= rad; j++)
        for (i = -rad; i <= rad; i++) {
            int32_t d = i * i + j * j;
            if (d <= o)
                cv_rect(cx + i, cy + j, 1, 1, d >= in ? ring : fill);
        }
}

/* the column, ORBIT's way */
static void orbit_column(const ui_model_t *m)
{
    static const char *const NAME[UI_W_MODES] = { "DECK", "CLOUD", "ECHO", "MORPH", "SLICE" };
    const uint16_t track = ux_mix(T_BG, T_THEME, 35);
    char b[12];
    int32_t x, i;
    icon_in(3, 0, 16, HEAD_H, LOOP_IC[m->loop_state], 16,
            (m->wflags & UI_WF_ARM) ? T_REC : (m->loop_state == UI_LOOP_EMPTY ? T_DIM : loop_colour(m->loop_state)), T_BG);
    put_u(b, (m->bpm10 + 5u) / 10u);
    x = cv_text(22, 2, &AF_M, b, T_TEXT);
    x = cv_text(x + 3, 7, &AF_S, (m->wflags & UI_WF_CLK) ? "CLK" : "BPM", (m->wflags & UI_WF_CLK) ? T_ACCENT : T_MID);
    for (i = 0; i < 4; i++)
        orbit_dot(x + 6 + i * 7, 12, 2, i == m->beat ? T_ACCENT : track, i == m->beat ? T_ACCENT : T_BG);
    cv_rect(3, HEAD_H + 1, WCOL - 8, 1, track);
    if (m->hold_to)
        cv_rect(3, HEAD_H + 1, (WCOL - 8) * m->hold_frac / 255, 2, T_ACCENT);
    for (i = 0; i < UI_W_MODES; i++) {                       /* the modes, a halftone ramp up to the one on */
        int32_t d = i - m->wmode, ad = d < 0 ? -d : d;
        int32_t rad = ad == 0 ? 6 : ad == 1 ? 3 : ad == 2 ? 2 : 1;
        orbit_dot(8 + i * 17, 38, rad, ad == 0 ? T_ACCENT : T_THEME, ad == 0 ? T_ACCENT : T_THEME);
    }
    {
        const char *nm = NAME[m->wmode % UI_W_MODES];
        if (text_w(&AF_L, nm) <= WCOL - 4)
            cv_text(2, 44, &AF_L, nm, T_TEXT);
        else
            cv_text_fit(3, 52, &AF_M, nm, T_TEXT, T_BG, WCOL - 6);
    }
    if (m->wlabel) {                                         /* the label, boxed */
        int32_t w = text_w(&AF_S, m->wlabel) + 7;
        if (w > WCOL - 4)
            w = WCOL - 4;
        cv_rect(3, 76, w, 15, T_THEME);
        cv_text_fit(6, 77, &AF_S, m->wlabel, T_INK, T_THEME, w - 6);
    }
    {   /* the value: its number big, its unit small */
        const char *v = m->hold_to ? m->hold_to : m->wvalue;
        const uint16_t c = m->wflags & UI_WF_DRY ? T_DIM : T_THEME;
        uint32_t n = 0;
        while (v[n] && n < sizeof b - 1u && ((v[n] >= '0' && v[n] <= '9') || v[n] == '-' || v[n] == '+' || v[n] == '.' || v[n] == '/'))
            b[n] = v[n], n++;
        b[n] = 0;
        if (n && text_w(&AF_L, b) <= WCOL - 20) {
            x = cv_text(2, 92, &AF_L, b, c);
            while (v[n] == ' ')
                n++;
            if (v[n])
                cv_text_fit(x + 3, 107, &AF_S, v + n, T_MID, T_BG, WCOL - 4 - x);
        } else {
            cv_text_fit(3, 98, &AF_M, v, c, T_BG, WCOL - 6);
        }
    }
    if (m->wnote) {
        orbit_dot(7, 133, 2, m->wflags & UI_WF_LIT ? T_ACCENT : track, m->wflags & UI_WF_LIT ? T_ACCENT : T_BG);
        cv_text_fit(13, 126, &AF_S, m->wnote, m->wflags & UI_WF_LIT ? T_ACCENT : T_MID, T_BG, WCOL - 16);
    }
    if (m->loop_state != UI_LOOP_EMPTY) {                    /* the tape: its peaks on a line, where it is */
        int32_t p = (int32_t)((uint32_t)m->loop_pos * 40u >> 16);
        cv_rect(4, 156, 80, 1, track);
        for (i = 0; i < 40; i++) {
            uint32_t bn = (uint32_t)i * UI_WAVE / 40u;
            int32_t a = bn < m->wave_n ? m->wave[bn] * 10 / 200 : 0;
            if (a)
                cv_rect(4 + i * 2, 156 - a, 1, a, i < p ? T_THEME : track);
        }
        orbit_dot(4 + p * 2, 156, 3, T_ACCENT, T_ACCENT);
    } else {
        cv_text_fit(4, 144, &AF_S, "NO LOOP", T_DIM, T_BG, WCOL - 8);
    }
    for (i = 0; i < 2; i++)
        if (m->whint[i])
            cv_key_hint(4, 168 + i * 19, KEY_KC[m->whint_key[i] % sizeof KEY_KC], m->whint[i], 1, T_BG);
    if (m->toast && m->toast[0])
        cv_text_fit(4, 213, &AF_S, m->toast, T_ACCENT, T_BG, WCOL - 8);
    if (m->wmode == UI_W_DECK) {                             /* the tachometer's speeds, inside its arc */
        cv_text_on(154, 202, &AF_S, "00", T_MID, T_BG);
        cv_text_on(158, 114, &AF_S, "33", T_MID, T_BG);
        cv_text_on(170, 84, &AF_S, "45", T_MID, T_BG);
        cv_text_on(214, 30, &AF_S, "78", T_MID, T_BG);
    }
    {   /* the RPM, at the band's foot */
        char r[8];
        int32_t x0;
        put_u(r, (m->wrpm10 + 5u) / 10u);
        x0 = 236 - text_w(&AF_M, r);
        cv_rect(x0 - 30, 212, 240 - (x0 - 30), 28, T_BG);
        cv_rect(x0 - 28, 214, 236 - (x0 - 28), 1, track);
        cv_text(x0 - 26, 222, &AF_S, "RPM", T_MID);
        cv_text(x0, 217, &AF_M, r, m->wspeed > 2 ? T_ACCENT : T_TEXT);
    }
}

static void wheel_page(const ui_model_t *m)
{
    static const char *const NAME[UI_W_MODES] = { "DECK", "CLOUD", "ECHO", "MORPH", "SLICE" };
    if (cv_oy == 0) {                                         /* (the first strip: a new frame) */
        glow_frame++;
        glow_lut_make();
        fx_frame(m);
        orbit_frame(m);
        od_frame();
    }
    if (m->wintro) {                                          /* the ignition: the band, and the name typed in */
        static const char WORD[2][6] = { "NIGHT", "SHADE" };   /* NIGHTSHADE, typed on two lines */
        char t[6];
        int32_t n = m->wintro * 11 / 140, j, k, y = 0, cx = 4, cy = 92;
        if (m->wlook)
            orbit_band(m);
        else
            wheel_band(m);
        for (k = 0; k < 2; k++) {
            for (j = 0; j < 5 && k * 5 + j < n; j++)
                t[j] = WORD[k][j];
            t[j] = 0;
            y = 92 + k * 20;
            if (j)
                cv_text(4, y, &AF_M, t, T_THEME);
            if (k * 5 + j == n || (k == 1 && n >= 10)) {
                cx = 4 + (j ? text_w(&AF_M, t) + 2 : 0);
                cy = y;
            }
            if (k * 5 + j < 5 * (k + 1))
                break;
        }
        if (n < 10 && (m->wintro >> 3) & 1)
            cv_rect(cx, cy, 8, 15, T_ACCENT);                   /* the cursor */
        if (m->wintro > 150) {
            cv_text_on(4, 136, &AF_S, "ENGAGED", ux_mix(T_BG, T_ACCENT, (m->wintro - 150) * 100 / 105), T_BG);
            seg_text(4, 160, 14, "00", ux_mix(T_BG, T_THEME, 60));
        }
        cv_rect(3, HEAD_H + 1, (WCOL - 8) * m->wintro / 255, 1, T_THEME);
        return;
    }
    static const char *const ANN[UI_W_MODES] = { "D", "C", "E", "M", "S" };
    char b[8];
    int32_t x, i;
    if (m->wlook) {
        orbit_band(m);
        orbit_column(m);
        return;
    }
    wheel_band(m);
    /* the header, in the column: the tape's state, the tempo in segments, the beat */
    icon_in(3, 0, 16, HEAD_H, LOOP_IC[m->loop_state], 16, m->loop_state == UI_LOOP_EMPTY ? T_DIM : loop_colour(m->loop_state), T_BG);
    put_u(b, (m->bpm10 + 5u) / 10u);
    x = seg_text(22, 5, 14, b, T_TEXT) + 3;
    for (i = 0; i < 4; i++) {
        uint16_t c = i == m->beat ? ux_mix(T_ACCENT, T_DIM, m->beat_frac * 100 / 255) : ux_mix(T_BG, T_THEME, 12);
        cv_rect(x + i * 5, HEAD_H / 2 - 1, 3, 3, c);
    }
    cv_rect(3, HEAD_H + 1, WCOL - 8, 1, ux_mix(T_BG, T_THEME, 40));   /* the faceplate's double rule */
    cv_rect(3, HEAD_H + 3, WCOL - 8, 1, ux_mix(T_BG, T_THEME, 20));
    if (m->hold_to)
        cv_rect(3, HEAD_H + 1, (WCOL - 8) * m->hold_frac / 255, 3, T_ACCENT);
    /* the annunciators: D C E M S, the mode's lit */
    for (i = 0; i < UI_W_MODES; i++) {
        int32_t bx = 3 + i * 16, on = i == m->wmode;
        if (on)
            cv_rect(bx, 31, 14, 14, T_THEME);
        else
            cv_frame(bx, 31, 14, 14, ux_mix(T_BG, T_THEME, 18));
        cv_text_in(bx, 31 + CAP_IN(S, 14), 14, &AF_S, ANN[i], on ? T_INK : ux_mix(T_BG, T_THEME, 30), on ? T_THEME : T_BG);
    }
    cv_text_fit(4, 52, &AF_M, NAME[m->wmode % UI_W_MODES], T_THEME, T_BG, WCOL - 8);
    if (m->wlabel)
        cv_text_fit(4, 76, &AF_S, m->wlabel, T_MID, T_BG, WCOL - 8);
    {
        const char *v = m->hold_to ? m->hold_to : m->wvalue;
        uint16_t c = m->wflags & UI_WF_DRY ? T_DIM : T_TEXT;
        if (seg_able(v))
            seg_text(4, 92, 20, v, c);
        else
            cv_text_fit(4, 95, &AF_M, v, c, T_BG, WCOL - 6);
    }
    if (m->wnote)
        cv_text_fit(4, 118, &AF_S, m->wnote, m->wflags & UI_WF_LIT ? T_ACCENT : T_MID, T_BG, WCOL - 8);
    /* the tape: a level meter of the loop, segment by segment, and where it is */
    if (m->loop_state != UI_LOOP_EMPTY) {
        int32_t n = 20, p = (int32_t)((uint32_t)m->loop_pos * (uint32_t)n >> 16);
        for (i = 0; i < n; i++) {
            uint32_t bn = (uint32_t)i * UI_WAVE / (uint32_t)n;
            int32_t a = bn < m->wave_n ? m->wave[bn] * 5 / 200 : 0, j;
            for (j = 0; j < 5; j++)
                cv_rect(4 + i * 4, 150 - j * 4, 3, 3, j < a ? (i == p ? T_ACCENT : i < p ? T_THEME : ux_mix(T_BG, T_THEME, 40))
                                                           : ux_mix(T_BG, T_THEME, 9));
        }
    } else {
        cv_text_fit(4, 140, &AF_S, "NO LOOP", T_DIM, T_BG, WCOL - 8);
    }
    for (i = 0; i < 2; i++)
        if (m->whint[i])
            cv_key_hint(4, 168 + i * 19, KEY_KC[m->whint_key[i] % sizeof KEY_KC], m->whint[i], 1, T_BG);
    if (m->toast && m->toast[0])
        cv_text_fit(4, 213, &AF_S, m->toast, T_ACCENT, T_BG, WCOL - 8);
    {   /* the tachometer, through the glass at the band's foot */
        char r[8];
        put_u(r, (m->wrpm10 + 5u) / 10u);
        cv_rect(148, 214, 86, 22, T_BG);
        cv_frame(148, 214, 86, 22, ux_mix(T_BG, T_THEME, 30));
        cv_text(153, 218 + 4, &AF_S, "RPM", T_MID);
        seg_text(184, 218, 14, r, m->wspeed > 2 ? T_ACCENT : T_THEME);
    }
}


static void draw_screen(const ui_model_t *m)
{
    if (m->page == UI_PAGE_WHEEL) {
        wheel_page(m);
        return;
    }
    if (m->page == UI_PAGE_LIST)
        list_page(m);
    else if (m->page == UI_PAGE_TUNER)
        tuner_page(m);
    else
        home(m);
    if (m->toast && m->toast[0])
        toast(m->toast);
}

/* a strip's pixels hashed (FNV-1a over its words): a strip that comes out as it was is not sent again (the panel's
 * SPI is most of a frame's time) */
static uint32_t strip_sig[H / STRIP];

static uint32_t strip_hash(void)
{
    const uint32_t *w = (const uint32_t *)(const void *)cv_px;
    uint32_t h = 2166136261u, i, n = cv_w * cv_h / 2u;
    for (i = 0; i < n; i++)
        h = (h ^ w[i]) * 16777619u;
    return h | 1u;                                      /* never 0: 0 means "not drawn yet" */
}

void ui_draw(const ui_model_t *m)
{
    uint32_t y;
    for (y = 0; y < H; y += STRIP) {
        uint32_t h;
        cv_begin(W, STRIP, T_BG);
        cv_oy = -(int32_t)y;
        draw_screen(m);
        cv_oy = 0;
        h = strip_hash();
        if (h != strip_sig[y / STRIP]) {
            strip_sig[y / STRIP] = h;
            cv_blit(0, y);
        }
    }
    lcd_sync();
}

void ui_redraw_all(void)                                /* the panel lost its picture (woke, re-initialised) */
{
    uint32_t i;
    for (i = 0; i < H / STRIP; i++)
        strip_sig[i] = 0;
}
