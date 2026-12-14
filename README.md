# NIGHTSHADE

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

A scratch looper you play with one big wheel, for the **M-VAVE Pocket AMP**. Catch a loop, then scratch it,
freeze it, slice it, echo it and bend it. It's a fork of [Pendel](https://github.com/hugelton/Pendel), the
open-source Pocket AMP firmware by Hügelton Instruments.

**[Web installer](https://mhellar.github.io/nightshade-pocketamp/)** · **[Manual](docs/MANUAL.md)** ·
**[Cheat sheet](docs/CHEATSHEET.md)** · **[Disclaimer](DISCLAIMER.md)** ·
**[Releases](https://github.com/mhellar/nightshade-pocketamp/releases)**

![The NIGHTSHADE wheel on a Pocket AMP](docs/nightshade.jpg)

## What it does

Five modes on the PARAM knob, which is meant to wear the NIGHTSHADE clear acrylic scratch wheel:

- **DECK**: the loop is a record. Scratch it, throw it, backspin it, brake it, and play 18 turntablist techniques
  locked to the beat
- **CLOUD**: freeze the loop into a cloud of grains and walk through it
- **ECHO**: a tape echo you bend with the wheel, which settles back on the beat. Hold for a dub throw
- **MORPH**: ten one-knob effects: DJ filter, tape melt, crystal, talk box, jet, crush, ring mod, wah, sub quake,
  swirl
- **SLICE**: the loop is cut at its hits, and every click of the wheel plays the next one

Plus **GRAB** (the last bar you played becomes the loop), an 8-second looper with tape wear and evolve, **bar-locked
recording** (LOOP LEN: one tap records exactly 1 or 2 bars), **MIDI clock** over USB from your DAW, a demo beat,
four amp models, and **USB audio** (2 in / 2 out at 44.1 kHz), so you can play music from a computer into it and
scratch it.

![NIGHTSHADE's screens: the ignition, DECK, CLOUD, ECHO, MORPH and SLICE](docs/screens.png)

## Install

**From the browser:** plug the Pocket AMP into a computer with a USB *data* cable, open the
**[web installer](https://mhellar.github.io/nightshade-pocketamp/)** in Chrome or Edge, and press Install.

**From the command line:**

```
pip install mido python-rtmidi
python tools/pa_install.py nightshade-1.1.0.fwsc --yes
```

The `.fwsc` is on the [releases page](https://github.com/mhellar/nightshade-pocketamp/releases).

**Back to stock:** get the official firmware from [M-VAVE](https://www.m-vave.com/download) and use the installer's
"Return to the official firmware", or `python tools/pa_install.py "Pocket AMP.fwsc" --yes`. Keep a copy before you
start.

Flashing custom firmware is at your own risk. Read the [disclaimer](DISCLAIMER.md) first.

## Play

Everything is on the Pocket AMP itself: the wheel, PUSH (press the wheel), < >, HOME, VOL+ and VOL−. The
[cheat sheet](docs/CHEATSHEET.md) fits on one page, and the [manual](docs/MANUAL.md) has the rest.

Quick start: hold HOME, switch DEMO BEAT on, tap HOME to close, tap HOME again to GRAB a bar, then spin the wheel.

## Build

See [BUILDING.md](BUILDING.md). Clone with the submodule:

```
git clone --recurse-submodules https://github.com/mhellar/nightshade-pocketamp.git
make deck && make fly       # the deck's tests, and NIGHTSHADE's scripted session (screens + sound) on your computer
make levels                 # how loud each deck move is against the loop
```

NIGHTSHADE's app is `src/app/flywheel.c` (its working name was FLYWHEEL). The firmware needs the JieLi pi32v2
toolchain, built with `PENDEL_APP=src/app/flywheel.c` and
`PENDEL_CFLAGS='-DPENDEL_UAC=1 -DPD_LOOPER_SECONDS=8 -DUI_SPLASH_FLYWHEEL -DPENDEL_VERSION="NS-1.1"'`. The hardware layer is the
submodule [mhellar/pendel-bsp](https://github.com/mhellar/pendel-bsp) (branch `uac-int-fix`), a fork of
[hugelton/pendel-bsp](https://github.com/hugelton/pendel-bsp) with a USB audio fix.

## Built on Pendel

[Pendel](https://github.com/hugelton/Pendel) is open-source firmware for the Pocket AMP by Leo Kuroshita
(@kurogedelic), Hügelton Instruments. Its effects, amp, looper, screens, installer and update system are all here.
NIGHTSHADE adds the wheel app, the deck (ported from NU//METAL SKRATCHMASTER for the M-VAVE FM-1), the punch-in
effects (ported from FX//MASTER), GRAB, SLICE, the MORPH scenes and the purple screens.

For plain Pendel, use upstream's [web installer](https://hugelton.github.io/Pendel/). This repository also keeps the
history of [SKRATCH // WOB](https://github.com/mhellar/wobblelooperpocketamp), NIGHTSHADE's sibling.

## AI disclaimer

Pendel is developed with the assistance of AI coding agents. See
[On AI-Assisted Development and Responsibility](https://github.com/hugelton/Felucca/discussions/166). NIGHTSHADE's
additions were also written with an AI coding agent (Claude Code), directed and tested on hardware by the
maintainer.

## Credits and licence

[GPL-3.0-only](LICENSE); pendel-bsp is MPL-2.0; the bundled fonts keep their own licences ([LICENSING.md](LICENSING.md)).
Thanks: [CREDITS.md](CREDITS.md).

M-VAVE and Pocket AMP are trademarks of their respective owners. Neither Pendel nor NIGHTSHADE is affiliated with or
endorsed by them.

Pendel: Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments.
NIGHTSHADE additions: Copyright (C) 2026 Mark Hellar.
