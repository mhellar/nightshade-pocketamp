# SKRATCH // WOB

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

A wobble bass, a looper you can scratch, and 36 punch-in effects for the **M-VAVE Pocket AMP**. It's a fork of
[Pendel](https://github.com/hugelton/Pendel), the open-source Pocket AMP firmware by Hügelton Instruments.

**[Web installer](https://mhellar.github.io/wobblelooperpocketamp/)** · **[Manual](docs/MANUAL.md)** ·
**[Cheat sheet](docs/CHEATSHEET.md)** · **[Map your own controller](docs/CONTROLLER_MAPPING.md)** ·
**[Releases](https://github.com/mhellar/wobblelooperpocketamp/releases)**

## What it does

- **WOB**: a dubstep wobble bass that writes its own riffs, in time with the loop. Three voices (WOBBLE, RIDDIM,
  GROWL), 6 LFO shapes, 5 MOD modes, WARP and DIVE
- **GRAB**: take the last beat, two beats, bar or two bars of what's playing and make it the loop
- **The deck**: the loop is a record. Scratch it with 18 techniques, freeze it, cut it, brake it, backspin it
- **LOOP FX**: FREEZE, GRAIN, REVERSE, HALF, CHOP and RISER, played while held
- **TAPE**: a 7-second looper with WEAR (it degrades like tape) and EVOLVE (it rearranges itself)
- **PUNCH**: 36 punch-in effects in three banks (TIME, TONE, SPACE), driven by pad velocity and pressure
- **USB audio**: 2 in / 2 out at 44.1 kHz, so you can play a DAW into it and record it back
- Everything Pendel has: three effect slots, amp models, tuner, metronome

```
             ┌──────────── WOB ────────────┐
IN / USB ────┴─▶ EFX1 ─▶ EFX2 ─▶ EFX3 ─▶ AMP ─▶ TAPE + DECK ─▶ PUNCH ─▶ OUT / USB
```

## Install

**From the browser:** plug the Pocket AMP into a computer with a USB *data* cable, open the
**[web installer](https://mhellar.github.io/wobblelooperpocketamp/)** in Chrome or Edge, and press Install.

**From the command line:**

```
pip install mido python-rtmidi
python tools/pa_install.py skratch-wob3-mod-usbaudio.fwsc --yes
```

The `.fwsc` is on the [releases page](https://github.com/mhellar/wobblelooperpocketamp/releases).

**Back to stock:** get the official firmware from [M-VAVE](https://www.m-vave.com/download) and use the installer's
"Return to the official firmware", or `python tools/pa_install.py "Pocket AMP.fwsc" --yes`. Keep a copy before you
start. Flashing is at your own risk.

## Play

The Pocket AMP is a USB device, so a computer sits between it and your controller. Run the bridge:

```
python tools/midi_bridge.py                                 # KORG nanoKONTROL2: works out of the box, LEDs included
python tools/midi_bridge.py --map maps/my_controller.json   # any other controller
python tools/midi_bridge.py --learn                         # see what your controller sends, to build a map
```

The [cheat sheet](docs/CHEATSHEET.md) has the nanoKONTROL2 layout on one page. For anything else, see
[CONTROLLER_MAPPING.md](docs/CONTROLLER_MAPPING.md). It has the full MIDI map, the map file format, and how to change
the firmware with an AI coding agent. The looper, deck and PUNCH also work from the Pocket AMP's own buttons.

## Build

See [BUILDING.md](BUILDING.md). Clone with the submodule:

```
git clone --recurse-submodules https://github.com/mhellar/wobblelooperpocketamp.git
make test && make wob && make deck && make punch    # the DSP tests on your computer
make sim                                            # the browser simulator, in sim/
```

The firmware needs the JieLi pi32v2 toolchain. This build is made with `PENDEL_CFLAGS=-DPENDEL_UAC=1` for USB audio.
The hardware layer is the submodule [mhellar/pendel-bsp](https://github.com/mhellar/pendel-bsp) (branch
`uac-int-fix`), a fork of [hugelton/pendel-bsp](https://github.com/hugelton/pendel-bsp) with a USB audio fix.

## Built on Pendel

![Pendel's screens: HOME, the effects, the amp, the tape and MENU, in three palettes](docs/screens.png)

[Pendel](https://github.com/hugelton/Pendel) is open-source firmware for the Pocket AMP by Leo Kuroshita
(@kurogedelic), Hügelton Instruments. It's a sibling of [Felucca](https://github.com/hugelton/Felucca) (the M-VAVE FM-1
firmware), on the same chip and with the same look. Its effects rack, amp, looper, tuner, metronome, screens,
installer and update system are all here. This fork adds WOB, the deck, GRAB, LOOP FX, WEAR/EVOLVE, PUNCH, USB audio
and the MIDI bridge. The deck is ported from NU//METAL SKRATCHMASTER for the M-VAVE FM-1.

For plain Pendel, use upstream's [web installer](https://hugelton.github.io/Pendel/).

## AI disclaimer

Pendel is developed with the assistance of AI coding agents. See
[On AI-Assisted Development and Responsibility](https://github.com/hugelton/Felucca/discussions/166). This fork's
additions were also written with AI coding agents (Claude Code), directed and tested by ear on hardware by the
maintainer.

## Credits and licence

[GPL-3.0-only](LICENSE); pendel-bsp is MPL-2.0; the bundled fonts keep their own licences ([LICENSING.md](LICENSING.md)).
Thanks: [CREDITS.md](CREDITS.md).

M-VAVE and Pocket AMP are trademarks of their respective owners. Neither Pendel nor this fork is affiliated with or
endorsed by them.

Pendel: Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments.
SKRATCH // WOB additions: Copyright (C) 2026 Mark Hellar.
