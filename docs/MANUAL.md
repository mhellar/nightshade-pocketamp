# NIGHTSHADE manual

NIGHTSHADE is custom firmware for the **M-VAVE Pocket AMP**. It turns the amp into a scratch looper you play with
one big wheel: catch a loop, then scratch it, freeze it, slice it, echo it and bend it.

It's made for the NIGHTSHADE clear acrylic wheel, which fits on the Pocket AMP's PARAM knob, but it works with the
stock knob too.

- [What you need](#what-you-need)
- [Install](#install)
- [Going back to the official firmware](#going-back-to-the-official-firmware)
- [The first five minutes](#the-first-five-minutes)
- [The buttons](#the-buttons)
- [The five modes](#the-five-modes)
- [The drawer (settings)](#the-drawer-settings)
- [The screen](#the-screen)
- [Sound in: guitar, a phone, a computer](#sound-in-guitar-a-phone-a-computer)
- [Fitting the wheel](#fitting-the-wheel)
- [Troubleshooting](#troubleshooting)
- [Specs](#specs)

Read the [disclaimer](../DISCLAIMER.md) before you install.

---

## What you need

- An M-VAVE Pocket AMP
- A USB-C **data** cable. Some cables only charge; those won't work for installing.
- A computer with Chrome or Edge (Windows, macOS, Linux or ChromeOS) for the web installer
- Headphones or an amp/speaker on the Pocket AMP's output

## Install

### From the browser (easiest)

1. Plug the Pocket AMP straight into the computer. Avoid USB hubs.
2. Close any other app that uses MIDI (a DAW, the M-VAVE app).
3. Open the **[NIGHTSHADE web installer](https://mhellar.github.io/nightshade-pocketamp/)** in Chrome or Edge.
4. Press **Install**. Allow MIDI access when the browser asks.
5. Wait for **Done**. Don't unplug the cable while it's writing. It takes about a minute.

The Pocket AMP restarts into NIGHTSHADE: a purple splash, then the wheel lights up and types NIGHT / SHADE.

If it stops halfway, the Pocket AMP stays in update mode, so nothing is lost. Reload the page and press Install again
to carry on.

### From the command line

```
pip install mido python-rtmidi
python tools/pa_install.py nightshade-1.1.0.fwsc --yes
```

Get the `.fwsc` file from the [releases page](https://github.com/mhellar/nightshade-pocketamp/releases).

## Going back to the official firmware

You can always go back.

1. Download the official Pocket AMP firmware from [M-VAVE](https://www.m-vave.com/download). Keep a copy before you
   start.
2. In the web installer, open **Return to the official firmware**, choose the unmodified `Pocket AMP.fwsc` and press
   the button.

Or from the command line: `python tools/pa_install.py "Pocket AMP.fwsc" --yes`.

Installing firmware never touches the area where the Pocket AMP keeps its presets, Bluetooth pairing and amp/cab
data.

---

## The first five minutes

1. Turn it on and press any button to skip the intro.
2. Hold **HOME** for a second to open the drawer. Press **>** until you reach **DEMO BEAT** and turn the wheel right
   to switch it on. Tap **HOME** to close the drawer. You now hear a boom-bap beat.
3. Tap **HOME**. That's **GRAB**: the last bar you heard becomes the loop.
4. You're in **DECK**. Spin the wheel: you're scratching the loop. Flick it and it coasts. Let go and the beat drops
   back in on time.
5. Tap the wheel (**PUSH**) for a backspin. Hold PUSH for a scratch pattern, and turn the wheel while holding to pick
   another one.
6. Press **>** to go through the other modes: CLOUD, ECHO, MORPH, SLICE.

Swap the demo beat for anything: your guitar, a phone on the input, or music from a computer over USB.

## The buttons

| Button | What it does |
|---|---|
| **Wheel** (PARAM) | Depends on the mode. It's the instrument. |
| **PUSH** (press the wheel) | Tap, hold, or hold and turn: depends on the mode |
| **<  >** | Change mode: DECK, CLOUD, ECHO, MORPH, SLICE |
| **HOME** tap | **GRAB**: the last bar played becomes the loop |
| **HOME** hold | Open or close the **drawer** (settings) |
| **VOL+** | The looper: record, then close the loop, then overdub, then play |
| **VOL−** | Stop. When stopped, a tap plays from the top. Hold 2 seconds to **clear** the loop |
| **MASTER** knob (side) | Volume |

Two ways to get a loop:
- **GRAB** (HOME tap) takes the last bar of whatever is coming in. GRAB uses the drawer's TEMPO to decide how long a
  bar is, so set TEMPO to the music first, or send MIDI clock (below) and it takes the last bar on the beat.
  A recorded loop sets the tempo for you.
- **Record** with VOL+. With LOOP LEN on FREE (the default): press to start, press again to close the loop. With
  LOOP LEN on **1 BAR** or **2 BARS**: tap VOL+ once and it records exactly that many bars at the TEMPO and closes
  the loop itself, so your timing doesn't have to be tight. With MIDI clock it waits for the next downbeat
  (the screen says ARMED). Loops can be up to 8 seconds long.

## The five modes

### DECK: the loop is a record

| Move | What happens |
|---|---|
| Spin | Scratch. A quick flick throws the record, and it coasts back up to speed |
| PUSH tap | Backspin |
| PUSH hold | Play a scratch technique, locked to the beat |
| PUSH hold + turn (or < >) | Pick the technique: BABY, DRAG, STAB, FORWARD, BACKWARD, CHIRP, TRANSFORM, TEAR, FLARE, 2-CLICK, ORBIT, CRAB, TWIDDLE, TAZER, SCRIBBLE, HYDROPLANE, LASER, or COMBO (random routines of four) |
| HOME + PUSH | Brake: the platter's power goes off and it winds down. Again to power back up |
| HOME + turn | Pitch, −12 to +12 semitones |

When you let go, the loop comes back on the beat (DROP = GRID in the drawer), or from wherever you left the record
(DROP = FREE).

### CLOUD: freeze into grains

| Move | What happens |
|---|---|
| PUSH tap | Freeze the loop into a cloud of grains, or let it go. With no loop yet, it grabs one first |
| Spin | Walk through the cloud. Turning on a playing loop freezes it where it is |
| Hard flick | Throws grains up into a shimmer |
| PUSH hold + turn | The cloud's pitch, −12 to +12 semitones |

### ECHO: a tape echo you can bend

| Move | What happens |
|---|---|
| Spin | Echo time. The repeats bend as you turn. Stop for half a second and it settles on the beat |
| PUSH tap | Snap to the beat now |
| PUSH hold | DUB THROW: the feedback runs away while you hold |
| HOME + turn | Space: how much reverb |

### MORPH: ten one-knob effects

Turn the wheel to set the amount. **PUSH tap** switches between dry and the effect. **PUSH hold** slams it full on
while held. **PUSH hold + turn** picks the scene.

| Scene | The wheel |
|---|---|
| DJ FILTER | Left: low-pass. Right: high-pass and wider. It stops in the middle, which is dry |
| TAPE MELT | Wow, flutter, crackle and a room |
| CRYSTAL | An octave up in a big shimmering hall |
| TALK BOX | Vowels: U, O, A, E, I |
| JET | Flanger, with more feedback and width as you turn |
| CRUSH | Bits drop first, then the sample rate |
| RING MOD | The ring's pitch, from a 30 Hz wobble to metal bells |
| WAH | The wheel is the pedal, heel to toe |
| SUB QUAKE | An octave below, pushed into drive |
| SWIRL | A phaser, with the sound circling your head |

### SLICE: every click is a hit

The loop is cut into up to 16 slices at its hits.

| Move | What happens |
|---|---|
| Wheel click forward | Play the next slice |
| Wheel click back | Play the slice before, backwards |
| PUSH tap | Cut the loop again (after an overdub) |
| PUSH hold | Ratchet: repeat the slice every 1/16, then 1/32 after two beats |
| PUSH hold + turn | Varispeed, −2x to +2x |

Leave the wheel still for two beats and the loop plays normally again.

## The drawer (settings)

Hold **HOME** to open it. **< >** picks a row, the wheel changes it, and **HOME** closes it.

| Row | What it does |
|---|---|
| AMP | Guitar amp before the looper: OFF, CLEAN, CRUNCH, LEAD |
| SKRATCH LVL | How much louder scratches are than the loop, +0 to +6 dB (default +3) |
| TAPE WEAR | The loop wears out like old tape each time it goes round |
| EVOLVE | The loop rearranges its own pieces as it plays |
| DROP | After a scratch: GRID (back on the beat) or FREE (from where you left the record) |
| TEMPO | 60–200 BPM, used by GRAB, LOOP LEN and the demo beat. Shows **CLK** when MIDI clock is setting it |
| LOOP LEN | FREE (press VOL+ to start and to stop), 1 BAR or 2 BARS (one tap records exactly that, on the beat) |
| DEMO BEAT | A boom-bap beat mixed into the input, to grab and scratch |
| INPUT GAIN | Input level, 0.2x to 8.0x |
| LOOK | ORBIT (op-art radial) or VFD 89 (amber car-stereo display) |
| COLOR | PURPLE, ROTOR, VFD 89, NUCLEAR, AMBER, ICE, MONO |
| VERSION | The firmware version |

Settings go back to their defaults when you power off.

## The screen

The left column shows the tempo, the mode, its value and what PUSH and HOME do right now. On the right, the picture
turns with the wheel: the ring of dots is the loop, the arc gauge is the value, and the needle is where you are.
Hits in the sound send a shockwave out from the centre.

## Sound in: guitar, a phone, a computer

- **IN jack:** a guitar (try AMP = CRUNCH), or a phone/mixer through a cable. Use INPUT GAIN for level.
- **USB audio:** plugged into a computer, the Pocket AMP is a 2-in / 2-out 44.1 kHz audio interface. Play music from
  the computer into it, GRAB a bar, and scratch it. What NIGHTSHADE plays also goes back to the computer, so you can
  record it.

## Fitting the wheel

1. Pull the stock PARAM knob straight up and off.
2. Line the wheel's hub up with the shaft and press it straight down with firm, even pressure. Don't twist or rock it.
3. To take it off, pull straight up.

Keep knives and screwdrivers away from the Pocket AMP's panel and screen. If the hub is too tight or too loose,
contact the seller before forcing it.

## Sync to a DAW: MIDI clock

Plugged into a computer over USB, NIGHTSHADE follows **MIDI clock** from your DAW (Bitwig, Ableton, Logic, Reaper and
others). Turn on clock output to the Pocket AMP's MIDI port in your DAW and press play: TEMPO shows the DAW's BPM with
**CLK**, GRAB takes the last bar on the beat, and with LOOP LEN on 1 BAR or 2 BARS a tap of VOL+ records from the next
downbeat. Start, Stop and Continue are followed too. When the clock stops for more than a moment, TEMPO goes back to
the drawer's setting.

Clock comes in over **USB only**. The Pocket AMP has no MIDI DIN socket, so a hardware synth needs a computer (or
a USB MIDI host box) in between.

## Troubleshooting

| Problem | Try |
|---|---|
| The installer says "Pocket AMP not found" | Use a data cable, plug straight into the computer, close other MIDI apps, then press Install again |
| No Install button / "This browser cannot do it" | Use Chrome or Edge. Safari and Firefox can't talk MIDI SysEx |
| The browser never asked about MIDI | Allow MIDI in the site settings (the icon in the address bar) |
| The install stopped | Reload the page and press Install again. It picks up where it left off |
| GRAB says NOTHING YET | Nothing has come in yet. Play something, or switch on DEMO BEAT |
| GRAB cuts the bar in the wrong place | Set TEMPO in the drawer to the music's tempo, or send MIDI clock from your DAW |
| TEMPO doesn't show CLK | Turn on MIDI clock output to the Pocket AMP in your DAW, and press play |
| VOL+ says ARMED and waits | MIDI clock is on with LOOP LEN 1 or 2 BARS: it starts on the next downbeat |
| Scratches too loud or too quiet | SKRATCH LVL in the drawer |
| No sound | Turn the MASTER knob up; check INPUT GAIN; check the loop isn't stopped (VOL−) |

Found a bug? Open an issue: [github.com/mhellar/nightshade-pocketamp/issues](https://github.com/mhellar/nightshade-pocketamp/issues).

## Specs

- 44.1 kHz audio, mono loop (4-bit ADPCM), up to 8 seconds
- 5 wheel modes, 18 scratch techniques, 10 MORPH scenes, tape echo and reverb
- 4 amp models (with OFF)
- USB audio, 2 in / 2 out
- MIDI clock in over USB (24 PPQN, Start / Stop / Continue)
- 7 colour palettes, 2 screen looks

---

NIGHTSHADE is a fork of [Pendel](https://github.com/hugelton/Pendel) by Leo Kuroshita (@kurogedelic), Hügelton
Instruments. GPL-3.0. M-VAVE and Pocket AMP are trademarks of their owners; NIGHTSHADE is not affiliated with or
endorsed by them.
