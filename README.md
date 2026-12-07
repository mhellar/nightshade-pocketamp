# Pendel

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

> **This is a fork: SKRATCH // WOB**, a wobble bass and looper build of Pendel for the M-VAVE Pocket AMP (branch
> `usb-audio`). Upstream Pendel is [hugelton/Pendel](https://github.com/hugelton/Pendel); everything below this box
> is its README.
>
> - **WOB**: a dubstep wobble bass with three voices (WOBBLE / RIDDIM / GROWL), 6 LFO shapes, 5 MOD modes, WARP and
>   DIVE, locked to the looper's bar
> - **GRAB + LOOP FX**: grab the last beat(s) of what's playing, then FREEZE / GRAIN / REVERSE / HALF / CHOP / RISER
>   it, scratch it, brake it, backspin it
> - **TAPE**: the looper gains WEAR and EVOLVE (the loop rewrites itself as it plays) and a fader to scrub it
> - **PUNCH**: 36 punch-in effects on pads
> - **USB audio**: 2 in / 2 out at 44.1 kHz, plus the console
>
> **[Manual](docs/MANUAL.md)** · **[Cheat sheet](docs/CHEATSHEET.md)** · **[Map your own controller](docs/CONTROLLER_MAPPING.md)**
>
> It's played from a computer over USB MIDI with [`tools/midi_bridge.py`](tools/midi_bridge.py). The layout is made
> for a KORG nanoKONTROL2, and **any other controller** works through a map file, with no reflash needed:
> **[docs/CONTROLLER_MAPPING.md](docs/CONTROLLER_MAPPING.md)** has the full MIDI map, the map file format, and how to
> change it with an AI coding agent.
>
> **Install from the browser:** [mhellar.github.io/wobblelooperpocketamp](https://mhellar.github.io/wobblelooperpocketamp/) (Chrome or Edge, amp plugged in by
> USB). Upstream's installer further down installs plain Pendel, not this build. Or from the command line:
>
> ```
> pip install mido python-rtmidi
> python tools/pa_install.py skratch-wob3-mod-usbaudio.fwsc --yes   # flash (release asset)
> python tools/midi_bridge.py                                        # nanoKONTROL2
> python tools/midi_bridge.py --map maps/my_controller.json          # anything else
> ```
>
> Flashing is at your own risk. Keep M-VAVE's official `.fwsc` to go back to stock (`pa_install.py` flashes it too).

![Pendel's screens: HOME, the effects, the amp, the tape and MENU, in three palettes](docs/screens.png)

## Overview

Pendel is open-source firmware for the M-VAVE Pocket AMP: an effects unit with a tape loop.

```
IN → EFX1 → EFX2 → EFX3 → AMP → TAPE
```

- **EFX1–3**: drive, fuzz, filter, auto-wah, crush, phaser, flanger, tremolo, wobble, pitch, delay, room, noise, gain
- **AMP**: clean, crunch or lead, with bass, middle, treble and a cabinet
- **TAPE**: a 9-second looper on VOL+ (record, overdub) and VOL- (stop, hold to clear); it also sets the tempo
- **METRONOME** (MENU): a click at the tempo, 1–8 beats to the bar, an accent on the first, its own level
- **TUNER** (push on HOME's IN, or MENU): the note, the octave and the cents, E1 to E6 and beyond; the sound goes on through it

A sibling of [Felucca](https://github.com/hugelton/Felucca) (the M-VAVE FM-1 firmware), on the same chip and the same
look. Hardware layer: [pendel-bsp](https://github.com/hugelton/pendel-bsp) (MPL-2.0).

The Pocket AMP firmware is at version 1.1.0. Connect the Pocket AMP to a computer by USB, open the [web
installer](https://hugelton.github.io/Pendel/) in Chrome or Edge and press Install; no extra hardware is needed.
Installing is at your own risk: the installer's **Return to the official firmware**, with the official file from
M-VAVE, takes you back.

- Install: [web installer](https://hugelton.github.io/Pendel/), or `tools/pa_install.py` ([BUILDING.md](BUILDING.md))
- Build: [BUILDING.md](BUILDING.md)
- Try: the browser simulator in `sim/`

## Platform Support

| Platform | Status | Notes |
| --- | --- | --- |
| M-VAVE Pocket AMP | Released | 1.1.0; firmware and [web installer](https://hugelton.github.io/Pendel/) available. |
| Browser | In progress | The simulator in `sim/`. |

## AI disclaimer

Pendel is developed with the assistance of AI coding agents (code, tests, documentation, maintenance). The design,
features, sound design and direction are the maintainer's, and no generative AI is used for music, icons or artwork.
See [On AI-Assisted Development and Responsibility](https://github.com/hugelton/Felucca/discussions/166).

## Credits and licence

[GPL-3.0-only](LICENSE); pendel-bsp is MPL-2.0; the bundled fonts keep their own licences ([LICENSING.md](LICENSING.md)).
Thanks: [CREDITS.md](CREDITS.md).

M-VAVE and Pocket AMP are trademarks of their respective owners. Pendel is not affiliated with or endorsed by them.

Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
