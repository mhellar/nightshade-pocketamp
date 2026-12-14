# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Host build of the Pendel DSP layer: tests and WAV renders.
#
#   make            build and run the tests
#   make wav        the same, and write the WAVs to build/wav/
#   make FS=48000   tables for another rate
#   make sim        build the browser simulator (sim/pendel.wasm; serve sim/ over http)
#   make ui         render the screens to build/ui/*.png (fonts, palettes, keycaps generated from assets/)

FS ?= 44118
CC ?= cc
BUILD := build
CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -Werror \
          -fsanitize=address,undefined -fno-sanitize-recover=undefined \
          -Isrc/dsp -I$(BUILD)
DSP := src/dsp/pd_core.c src/dsp/pd_osc.c src/dsp/pd_modules.c src/dsp/pd_effects.c src/dsp/pd_rack.c src/dsp/pd_looper.c \
       src/dsp/pd_tuner.c src/dsp/pd_metro.c src/dsp/pd_deck.c src/dsp/pd_punch.c src/dsp/pd_bass.c src/dsp/pd_wob.c

.PHONY: test wav ui sim clean deck punch bass wob fly levels
test: $(BUILD)/test_dsp
	$(BUILD)/test_dsp

wav: $(BUILD)/test_dsp
	mkdir -p $(BUILD)/wav
	$(BUILD)/test_dsp $(BUILD)/wav

$(BUILD)/test_deck: $(DSP) tests/test_deck.c host/wav.c $(wildcard src/dsp/*.h) host/wav.h $(BUILD)/pd_tables.h
	$(CC) $(CFLAGS) -o $@ $(DSP) tests/test_deck.c host/wav.c -lm

# the deck (pd_deck: NU//METAL's turntable on the looper's tape): checks, and the renders in build/wav/
deck: $(BUILD)/test_deck
	mkdir -p $(BUILD)/wav
	$(BUILD)/test_deck $(BUILD)/wav

$(BUILD)/test_punch: $(DSP) tests/test_punch.c host/wav.c $(wildcard src/dsp/*.h) host/wav.h $(BUILD)/pd_tables.h
	$(CC) $(CFLAGS) -o $@ $(DSP) tests/test_punch.c host/wav.c -lm

$(BUILD)/test_bass: $(DSP) tests/test_bass.c host/wav.c $(wildcard src/dsp/*.h) host/wav.h $(BUILD)/pd_tables.h
	$(CC) $(CFLAGS) -o $@ $(DSP) tests/test_bass.c host/wav.c -lm

$(BUILD)/test_wob: $(DSP) tests/test_wob.c host/wav.c $(wildcard src/dsp/*.h) host/wav.h $(BUILD)/pd_tables.h
	$(CC) $(CFLAGS) -o $@ $(DSP) tests/test_wob.c host/wav.c -lm

# WOB (pd_wob): checks, and build/wav/wob_tour.wav
wob: $(BUILD)/test_wob
	mkdir -p $(BUILD)/wav
	$(BUILD)/test_wob $(BUILD)/wav

# TUBE BASS (pd_bass): checks, and build/wav/bass_tour.wav
bass: $(BUILD)/test_bass
	mkdir -p $(BUILD)/wav
	$(BUILD)/test_bass $(BUILD)/wav

# PUNCH (pd_punch: FX//MASTER's 36 punch-in effects): checks, and the renders in build/wav/
punch: $(BUILD)/test_punch
	mkdir -p $(BUILD)/wav
	$(BUILD)/test_punch $(BUILD)/wav

$(BUILD)/pd_tables.h: tools/gen_tables.py Makefile
	mkdir -p $(BUILD)
	python3 tools/gen_tables.py --fs $(FS) $@

$(BUILD)/test_dsp: $(DSP) tests/test_dsp.c host/wav.c $(wildcard src/dsp/*.h) host/wav.h $(BUILD)/pd_tables.h
	$(CC) $(CFLAGS) -o $@ $(DSP) tests/test_dsp.c host/wav.c -lm

GEN := $(BUILD)/gen
UI_HDR := $(GEN)/ui_fonts.h $(GEN)/ui_palettes.h $(GEN)/ui_keycaps.h $(GEN)/ui_icons.h
UI_CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined \
             -fno-sanitize-recover=undefined -DUI_POOL= -DAPP_POOL= -Isrc/ui -Isrc/app -Isrc/dsp -I$(BUILD) -I$(GEN)

$(GEN)/ui_fonts.h: tools/gen_aa_font.py tools/aa_raster.py assets/fonts/InterTight[wght].ttf
	mkdir -p $(GEN)
	python3 tools/gen_aa_font.py $@ --preset inter-tight
$(GEN)/ui_palettes.h: tools/gen_ui_palettes.py
	mkdir -p $(GEN)
	python3 tools/gen_ui_palettes.py $@
$(GEN)/ui_icons.h: tools/gen_icons.py tools/aa_raster.py assets/fonts/fukiai.ttf
	mkdir -p $(GEN)
	python3 tools/gen_icons.py $@
$(GEN)/ui_keycaps.h: tools/gen_aa_keycaps.py tools/aa_raster.py
	mkdir -p $(GEN)
	python3 tools/gen_aa_keycaps.py $@

APP := src/app/app.c src/ui/ui.c
$(BUILD)/ui_render: $(APP) $(DSP) src/ui/gfx.c src/ui/ui.h src/app/app.h tests/ui_render.c $(UI_HDR) $(BUILD)/pd_tables.h
	$(CC) $(UI_CFLAGS) -DUI_LINT -DAPP_SKRATCH_CLEAN=0 -o $@ $(APP) $(DSP) tests/ui_render.c

ui: $(BUILD)/ui_render
	rm -rf $(BUILD)/ui && mkdir -p $(BUILD)/ui
	$(BUILD)/ui_render $(BUILD)/ui
	python3 tools/ppm2png.py $(BUILD)/ui

# FLYWHEEL (src/app/flywheel.c): the scripted session on the host, its screens (build/fly/*.png) and its sound
FLY := src/app/flywheel.c src/ui/ui.c
$(BUILD)/fly_sim: $(FLY) $(DSP) src/ui/gfx.c src/ui/ui.h src/app/app.h tests/fly_sim.c host/wav.c $(UI_HDR) $(BUILD)/pd_tables.h
	$(CC) $(UI_CFLAGS) -Ihost -DPD_LOOPER_SECONDS=8 -DUI_SPLASH_FLYWHEEL -o $@ $(FLY) $(DSP) tests/fly_sim.c host/wav.c -lm

fly: $(BUILD)/fly_sim
	rm -rf $(BUILD)/fly && mkdir -p $(BUILD)/fly
	$(BUILD)/fly_sim $(BUILD)/fly
	python3 tools/ppm2png.py $(BUILD)/fly

SIM_EXPORTS := _sim_init,_sim_in,_sim_out,_sim_screen,_sim_audio,_sim_keys,_sim_volume,_sim_knob,_sim_midi,_sim_frame
sim/pendel.wasm: $(APP) $(DSP) src/ui/gfx.c src/ui/ui.h src/app/app.h sim/sim_api.c $(UI_HDR) $(BUILD)/pd_tables.h
	emcc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -DUI_POOL= -DAPP_POOL= \
	     -Isrc/ui -Isrc/app -Isrc/dsp -I$(BUILD) -I$(GEN) \
	     --no-entry -sSTANDALONE_WASM -sEXPORTED_FUNCTIONS=$(SIM_EXPORTS) -sINITIAL_MEMORY=4194304 \
	     -sALLOW_MEMORY_GROWTH=0 -sSTACK_SIZE=131072 -o $@ $(APP) $(DSP) sim/sim_api.c

sim: sim/pendel.wasm

clean:
	rm -rf $(BUILD)

# FLYWHEEL: each deck move's loudness against the loop (make levels, or make levels WAV=song.wav)
$(BUILD)/deck_levels: $(DSP) tests/deck_levels.c $(wildcard src/dsp/*.h) $(BUILD)/pd_tables.h
	$(CC) -std=gnu11 -O2 -Isrc/dsp -I$(BUILD) -o $@ $(DSP) tests/deck_levels.c -lm

levels: $(BUILD)/deck_levels
	$(BUILD)/deck_levels $(WAV)
