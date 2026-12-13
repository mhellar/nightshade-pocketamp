# Disclaimer

Please read this before you install NIGHTSHADE or fit the wheel.

## Use at your own risk

NIGHTSHADE is unofficial, community-made custom firmware. It is provided **"as is", without warranty of any kind**,
as set out in the [GNU General Public License v3](LICENSE) (sections 15 and 16). By installing it, you accept that:

- Installing custom firmware can go wrong: a cable gets pulled, a computer sleeps, a USB port drops out. The Pocket
  AMP's update mode is built to recover from this (reload the installer and press Install again), but there is no
  guarantee.
- Installing custom firmware **may void your Pocket AMP's warranty** with M-VAVE or the shop you bought it from.
- The author(s) accept **no responsibility** for damage to your Pocket AMP, your computer, your speakers, your
  hearing, or anything else, or for any loss that comes from using this firmware.

You can return to the official firmware at any time: see
[Going back to the official firmware](docs/MANUAL.md#going-back-to-the-official-firmware). Keep a copy of the official
`Pocket AMP.fwsc` from [M-VAVE](https://www.m-vave.com/download) before you start.

## Protect your hearing

NIGHTSHADE can make sudden loud sounds: DUB THROW feedback, SUB QUAKE, CRUSH, backspins. Start with the MASTER knob
low, especially on headphones, and turn it up from there.

## Not affiliated with M-VAVE

M-VAVE and Pocket AMP are trademarks of their respective owners. NIGHTSHADE is not made, affiliated with, endorsed
or supported by M-VAVE. Please don't contact M-VAVE support about NIGHTSHADE. Open an issue on
[GitHub](https://github.com/mhellar/nightshade-pocketamp/issues) instead.

## The wheel (hardware)

The NIGHTSHADE wheel is sold separately and is not needed to use the firmware.

- It's a handmade accessory: laser-cut acrylic and a 3D-printed PLA hub. Small marks, layer lines and slight
  differences between units are normal.
- Fit and remove it by pressing or pulling **straight** along the shaft. Forcing it at an angle can crack the hub
  or strain the Pocket AMP's knob.
- Don't use knives, screwdrivers or other metal tools near the panel or the screen.
- The wheel has small parts (screws) and a toothed rim. Keep it away from small children.
- Keep it away from heat (a hot car, direct sun on a dashboard): PLA softens around 55 °C (130 °F).

## AI-assisted development

[Pendel](https://github.com/hugelton/Pendel), the firmware NIGHTSHADE is built on, is developed with the help of AI
coding agents (see [On AI-Assisted Development and Responsibility](https://github.com/hugelton/Felucca/discussions/166)).
NIGHTSHADE's additions were also written with an AI coding agent (Claude Code), directed by the maintainer and
tested on hardware. The DSP is covered by automated host tests, but bugs are still possible.

## Open source

NIGHTSHADE is free software under the [GPL-3.0](LICENSE). You can read, change and share the source code. The
package also contains three JieLi AC79 SDK files under the Apache-2.0 licence; see [LICENSING.md](LICENSING.md).
