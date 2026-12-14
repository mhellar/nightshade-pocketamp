/* SPDX-License-Identifier: GPL-3.0-only
 * FLYWHEEL on the host (src/app/flywheel.c): a scripted session through the drawer (the demo beat on), GRAB and the
 * five wheel modes, 10 ms at a time, the wheel turned as a hand would. Screenshots (PPM; tools/ppm2png.py makes the
 * PNGs) and the session's sound (OUTDIR/fly_session.wav). Pendel: Copyright (C) 2026 Leo Kuroshita (@kurogedelic),
 * Hügelton Instruments.
 *
 *   fly_sim OUTDIR */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "pd_dsp.h"
#include "wav.h"

static uint16_t fb[240 * 240];

void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px)
{
    for (uint32_t r = 0; r < h && y + r < 240; r++)
        for (uint32_t c = 0; c < w && x + c < 240; c++) {
            uint16_t v = px[r * w + c];
            fb[(y + r) * 240 + x + c] = (uint16_t)(v >> 8 | v << 8);
        }
}
void lcd_sync(void) {}

static const char *outdir;
static uint32_t now;
static uint8_t keys;
static pd_wav wav;
static int wav_ok, failed;
static int32_t peak;

/* the wheel's turns queued: so many detents spread over the next ms */
static int32_t turn_left;
static uint32_t turn_every, turn_t;

static void run(uint32_t ms)
{
    int16_t in[441], out[882];
    for (uint32_t t = 0; t < ms; t += 10) {
        memset(in, 0, sizeof in);
        app_audio(in, out, 441);
        for (unsigned i = 0; i < 882; i++) {
            int32_t a = out[i] < 0 ? -out[i] : out[i];
            if (a > peak)
                peak = a;
        }
        if (wav_ok)
            pd_wav_write(&wav, out, 441);
        now += 10;
        app_keys(keys, now);
        if (turn_left && now - turn_t >= turn_every) {
            int32_t d = turn_left > 0 ? 1 : -1;
            app_knob(d, now);
            turn_left -= d;
            turn_t = now;
        }
        if (now % 30u == 0)
            app_frame(now);
    }
    app_frame(now);
}

/* detents over ms (a hand: evenly) */
static void turn(int32_t det, uint32_t ms)
{
    turn_left = det;
    turn_every = (uint32_t)(ms / (uint32_t)(det < 0 ? -det : det));
    if (!turn_every)
        turn_every = 10;
    turn_t = now;
    run(ms + 20);
}

static void press(uint8_t k, uint32_t hold_ms)
{
    keys |= k;
    run(hold_ms);
    keys &= (uint8_t)~k;
    run(30);
}
static void tap(uint8_t k) { press(k, 60); }

static void shot(const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n240 240\n255\n");
    for (int i = 0; i < 240 * 240; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = { (uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63),
                           (uint8_t)((c & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    const ui_model_t *m = app_model();
    printf("  idle %d intro %d  ", m->widle, m->wintro);
    printf("  %-16s page %d mode %d  %-10s %-11s %-12s loop %d  peak %5d\n", name, m->page, m->wmode,
           m->wlabel ? m->wlabel : "", m->wvalue, m->wnote ? m->wnote : "", m->loop_state, peak);
    peak = 0;
}

#define EXPECT(c, ...) do { if (!(c)) { printf("  FAIL: " __VA_ARGS__); printf("\n"); failed++; } } while (0)

int main(int argc, char **argv)
{
    char path[512];
    outdir = argc > 1 ? argv[1] : ".";
    snprintf(path, sizeof path, "%s/fly_session.wav", outdir);
    wav_ok = !pd_wav_open(&wav, path, PD_FS, 2);

    app_init(0);
    app_power(-1, 1);
    ui_splash("NS-dev");
    shot("00_splash");
    run(600);
    shot("01a_intro");
    run(900);
    shot("01b_intro");
    run(800);
    shot("01c_intro");
    run(600);
    shot("01_deck_empty");
    EXPECT(app_model()->page == UI_PAGE_WHEEL && app_model()->wmode == UI_W_DECK, "not on DECK");

    /* the drawer: DEMO BEAT on (row 7: AMP SKR WEAR EVOLVE DROP TEMPO LOOPLEN DEMO) */
    press(APP_K_HOME, 900);
    shot("02_drawer");
    EXPECT(app_model()->page == UI_PAGE_LIST, "the drawer did not open");
    for (int i = 0; i < 7; i++)
        tap(APP_K_DN);
    turn(1, 20);
    shot("03_drawer_demo");
    tap(APP_K_HOME);
    EXPECT(app_model()->page == UI_PAGE_WHEEL, "the drawer did not close");

    /* the beat rolls; GRAB a bar */
    run(3000);
    tap(APP_K_HOME);
    run(500);
    shot("04_deck_grabbed");
    EXPECT(app_model()->loop_state == UI_LOOP_PLAY, "GRAB: loop state %d", app_model()->loop_state);

    /* DECK: scratch by hand, a flick, a technique, a backspin */
    turn(6, 300);
    turn(-6, 300);
    shot("05_deck_hand");
    turn(12, 120);
    run(100);
    shot("06_deck_throw");
    run(1200);
    press(APP_K_SEL, 1500);
    keys |= APP_K_SEL;
    run(400);
    turn(2, 200);
    shot("07_deck_tech");
    keys &= (uint8_t)~APP_K_SEL;
    run(200);
    tap(APP_K_SEL);
    run(300);
    shot("08_deck_backspin");
    run(2500);

    /* CLOUD: freeze, walk, flick, pitch */
    tap(APP_K_DN);
    shot("10_cloud");
    tap(APP_K_SEL);
    run(300);
    turn(8, 1200);
    shot("11_cloud_frozen");
    turn(30, 300);
    run(60);
    shot("12_cloud_flick");
    keys |= APP_K_SEL;
    run(300);
    turn(5, 400);
    keys &= (uint8_t)~APP_K_SEL;
    run(1500);
    shot("13_cloud_pitch");
    tap(APP_K_SEL);
    run(500);

    /* ECHO: whip, settle, throw, space */
    tap(APP_K_DN);
    run(800);
    shot("20_echo");
    turn(14, 250);
    shot("21_echo_whip");
    run(800);
    shot("22_echo_settled");
    press(APP_K_SEL, 1200);
    shot("23_echo_throw");
    keys |= APP_K_HOME;
    run(100);
    turn(10, 300);
    keys &= (uint8_t)~APP_K_HOME;
    run(1500);
    shot("24_echo_space");

    /* MORPH: the scenes */
    tap(APP_K_DN);
    run(300);
    turn(-14, 500);
    run(800);
    shot("30_morph_dj_lp");
    turn(24, 500);
    run(800);
    shot("31_morph_dj_hp");
    for (int s = 0; s < 9; s++) {
        static const char *const N[9] = { "32_morph_melt", "33_morph_crystal", "34_morph_talk", "36_morph_jet",
                                          "37_morph_crush", "38_morph_ring", "39_morph_wah", "3a_morph_sub",
                                          "3b_morph_swirl" };
        keys |= APP_K_SEL;
        run(300);
        turn(2, 100);
        keys &= (uint8_t)~APP_K_SEL;
        run(100);
        turn(8, 400);
        run(1200);
        shot(N[s]);
    }
    tap(APP_K_SEL);
    run(400);
    shot("35_morph_dry");

    /* SLICE: hits, a ratchet, varispeed */
    tap(APP_K_DN);
    run(300);
    shot("40_slice");
    for (int i = 0; i < 8; i++) {
        turn(1, 10);
        run(110);
    }
    turn(-3, 300);
    shot("41_slice_hits");
    press(APP_K_SEL, 1500);
    shot("42_slice_ratchet");
    keys |= APP_K_SEL;
    run(300);
    turn(-8, 400);
    run(800);
    shot("43_slice_vari");
    keys &= (uint8_t)~APP_K_SEL;
    run(1500);
    shot("44_slice_back");

    /* left alone: the radar */
    run(21000);
    shot("45_idle_radar");
    run(300);
    shot("46_idle_radar");
    run(300);
    shot("47_idle_radar");

    /* back round to DECK, clear */
    tap(APP_K_DN);
    keys |= APP_K_STOP;
    run(2300);
    keys &= (uint8_t)~APP_K_STOP;
    run(200);
    shot("50_cleared");
    EXPECT(app_model()->loop_state == UI_LOOP_EMPTY, "VOL- held did not clear");

    if (wav_ok)
        pd_wav_close(&wav);
    printf("fly_sim: %s (%u s of sound in %s)\n", failed ? "FAILED" : "ok", now / 1000u, path);
    return failed ? 1 : 0;
}
