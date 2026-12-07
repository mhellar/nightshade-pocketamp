# Using your own controller

The WOB build was played with a KORG nanoKONTROL2, so that's what the firmware listens for. You don't need one,
though. Any MIDI controller works if it sends the messages listed below, and you have three ways to get it there:

| Route | Reflash? | Good for |
| --- | --- | --- |
| [1. A map file for the bridge](#1-a-map-file-for-the-bridge) | no | most controllers; quick to try |
| [2. Send the messages directly](#2-send-the-messages-directly) | no | controllers with an editor app, DAWs, Max/Pd, TouchOSC |
| [3. Change the firmware](#3-change-the-firmware) | yes | new behaviour, not only new knobs |

All three end the same way: MIDI arrives at the Pocket AMP over USB, and `app_midi()` in
[`src/app/app.c`](../src/app/app.c) decides what it does.

```
your controller ──USB──▶ computer (tools/midi_bridge.py) ──USB──▶ Pocket AMP
                                                  ◀── LED CCs (ch 3) ──
```

The Pocket AMP is a USB device, not a host, so a controller can't plug straight into it. A computer (or a phone or
Pi running the bridge) sits in between.

## What the firmware listens to

Channels are written 1–16 here. In code and in mido they're 0–15, so "channel 3" is `NANO_CH 2u` and `channel=2`.

### Channel 3: the nanoKONTROL2 layout (`nano_midi_do`)

The factory nanoKONTROL2 CCs: faders 0–7, knobs 16–23, S buttons 32–39, M 48–55, R 64–71. A button counts as
pressed at value 64 or more. The "name" column is what you write in a map file.

| Strip | Fader (F) | Knob (K) | S | M | R |
| --- | --- | --- | --- | --- | --- |
| 1 WOB | cutoff | resonance | run / stop | new riff | next voice (WOBBLE / RIDDIM / GROWL) |
| 2 WOB | depth | rate | hold = 1/16 | hold = 1/8T (S+M held together = DIVE −12 st) | hold note on/off |
| 3 WOB | level | growl | transpose −1 | transpose +1 | mutate |
| 4 AMP | level | gain | amp on / off | next model | previous model |
| 5 TAPE | WOB warp | tape level | WEAR on / off | EVOLVE on / off | clear (when stopped) |
| 6 GRAB | the hand (scrub the loop) | reach | GRAB the last beat(s) | scratch (held) | backspin |
| 7 LOOP FX | deck pitch −12..+12 st | grab length (1 beat / 2 beats / 1 bar / 2 bars) | LOOP FX (held) | CUT (held) | brake |
| 8 MASTER | volume | PUNCH amount | PUNCH page / HOME | latch last PUNCH pad | let go of all latched |

Transport:

| Name | CC | Does |
| --- | --- | --- |
| `REC` | 45 | record / close the loop / overdub |
| `PLAY` | 41 | play (from stop) or leave overdub |
| `STOP` | 42 | stop the looper |
| `CYCLE` | 46 | deck DROP: grid / free |
| `REW` / `FF` | 43 / 44 | held: turn the record back / forward |
| `TRACK<` / `TRACK>` | 58 / 59 | previous / next scratch technique |
| `MARKER_SET` | 60 | next LOOP FX (FREEZE, GRAIN, REVERSE, HALF, CHOP, RISER), played by S7 |
| `MARKER<` / `MARKER>` | 61 / 62 | HOME: next WOB shape / next WOB mod. PUNCH page: previous / next bank |

Strips 1–3 are EFX1–3 in the stock layout and become WOB when the WOB node is present (`wob.dsp`), which it is in
this build.

### Channel 1: notes and CCs for the deck and WOB (`deck_midi`)

These suit pads and DAW clips. (They play the deck because this build has no synth source; with
`APP_SOURCE_SELECT 1`, notes would play the synth instead.)

| Message | Does |
| --- | --- |
| note 35 (held) | WOB DIVE |
| note 36 (held) | scratch with the chosen technique |
| notes 48 + n (held) | pick technique n and scratch |
| note 37 / 38 | backspin / brake |
| note 39 / 40 (held) | FREEZE / CUT |
| note 41 / 42 | hamster on/off / DROP grid/free |
| notes 43–47 (held) | GRAIN / REVERSE / HALF / CHOP / RISER |
| CC 20 | jog, relative (64 = stop, above = forward, below = back) |
| CC 21–24 | deck REACH / PITCH / TORQUE / LEVEL |
| CC 25–27 | WOB WARP / MOD / SHAPE |

### Channel 2 (or any channel on the PUNCH page): PUNCH pads (`punch_midi`)

Notes 36–47 hold the twelve effects of the bank on screen. Velocity and pressure (poly or channel aftertouch) drive
them. Notes 48 / 49 / 50 pick the TIME / TONE / SPACE bank, 51 lets go of everything latched. CC 20 sets the amount
of the pad played last, CC 21 the amount of the selected effect.

### Lights back out

The amp sends CC on channel 3 with value 127 / 0 for every S/M/R and transport button that's on (`app_led_next`). The
bridge forwards these only to a nanoKONTROL2. If your controller has LEDs, you can route them yourself (see route 3,
or add a reverse rule to the bridge).

### Seeing what arrives

A control the firmware recognises pops up a short readout on screen (`WOB NEW RIFF`). To see the raw messages, open
the PUNCH page (S8): its title bar shows the last message heard for 3 seconds (`CH3 CC 0 64`, `CH1 NOTE 36`). If
nothing shows there, the MIDI never reached the amp.

## 1. A map file for the bridge

`tools/midi_bridge.py` can translate any controller into the messages above. Nothing on the amp changes.

Setup (Python 3.10+, macOS / Windows / Linux):

```
pip install mido python-rtmidi
python tools/midi_bridge.py --list
```

Find your controller's input name in the list. Then see what it sends:

```
python tools/midi_bridge.py --learn
```

Move each knob and hit each pad. Every message prints as a rule ready to paste:

```
Launchkey Mini MK3        {"in": {"type": "cc", "channel": 1, "number": 21}, "out": "?"}
```

Copy [`maps/example_knobs_and_pads.json`](../maps/example_knobs_and_pads.json) to `maps/my_controller.json`, set
`"match"` to part of the port name, paste your `in`s and pick an `out` for each. Then run:

```
python tools/midi_bridge.py --map maps/my_controller.json
```

The format:

```json
{
  "name": "Launchkey Mini",
  "match": "Launchkey",
  "passthrough": false,
  "rules": [
    { "in": { "type": "cc",   "channel": 1, "number": 21 }, "out": "F1" },
    { "in": { "type": "note", "channel": 10, "number": 40 }, "out": "REC" },
    { "in": { "type": "note", "channel": 10, "number": 41 }, "out": "S1", "toggle": true },
    { "in": { "type": "cc",   "channel": 1, "number": 22 }, "out": { "type": "cc", "channel": 1, "number": 25 } },
    { "in": { "type": "note", "channel": 10, "number": 42 }, "out": { "type": "note", "channel": 1, "number": 35 } }
  ]
}
```

- **`match`**: a case-insensitive piece of the input port name. A mapped port doesn't get the default nanoKONTROL2 /
  `--ch2` channel handling.
- **`in`**: `type` is `cc` or `note`. Leave out `channel` to accept any channel.
- **`out`**: a name from the tables above (`F1`–`F8`, `K1`–`K8`, `S1`–`S8`, `M1`–`M8`, `R1`–`R8`, `PLAY`, `STOP`,
  `REW`, `FF`, `REC`, `CYCLE`, `TRACK<`, `TRACK>`, `MARKER_SET`, `MARKER<`, `MARKER>`), which sends that
  nanoKONTROL2 CC on channel 3. It can also be a raw `{type, channel, number}` to reach the channel 1 and 2 messages.
- **Note to CC**: press sends 127, release sends 0. That's how a pad holds S7 (LOOP FX) or M6 (scratch).
- **CC to note**: 64 and up is note on, below is note off.
- **`toggle`**: makes a momentary pad latch (each press flips between 127 and 0). Avoid it on targets that already
  toggle on press (S1 run/stop, S5 WEAR, `CYCLE`), or they'll flip twice.
- **`invert`**: flips a fader or knob (127 − value) or a button's sense.
- **`passthrough`**: `true` also forwards anything no rule matches, unchanged.
- Keys starting with `_` (`_what`, `_how`) are ignored, so use them for notes.

Several `--map` flags can be given for several controllers. A nanoKONTROL2 next to them keeps working as before.

**Windows:** a MIDI port can only be opened by one program at a time. Close your DAW's hold on the controller and the
Pocket AMP, or use loopMIDI to share them. The amp shows up as `Pendel` or `USB Composite Device`; the bridge looks
for both.

## 2. Send the messages directly

If your controller has an editor (KORG Kontrol Editor, Novation Components, Arturia MIDI Control Center and so on),
or you're sending from a DAW, Max, Pd or TouchOSC, set each control to send the CC/note from the tables. For
nanoKONTROL2-layout controls, that means channel 3. The bridge still has to carry it to the amp (it forwards every
input untouched unless it's mapped or a nanoKONTROL), or your DAW can output straight to the `Pendel` port.

For a DAW, the channel 1 notes are the useful ones: a clip with note 35 played wherever the drop should land runs WOB
DIVE on the beat.

## 3. Change the firmware

Want a control to do something none of the above do? Change the firmware. All of it lives in `src/app/app.c`:

| Function | What it is |
| --- | --- |
| `app_midi()` | entry point: every incoming message goes nano → PUNCH → deck/synth |
| `nano_midi_do()` | channel 3 (`NANO_CH`): the strip tables above. `c = d1 & 7` is the strip, `grp = d1 & ~7` is 0 fader / 16 knob / 32 S / 48 M / 64 R |
| `deck_midi()` | channel 1 notes and CCs |
| `punch_midi()` | channel 2 pads |
| `nano_readout()` | the on-screen readout for each control |
| `nano_led()` / `NANO_LEDS[]` | which lights the amp sends back |

The DSP calls you'll reach for: `pd_wob_*` (`src/dsp/pd_wob.h`), `pd_looper_*` (`pd_looper.h`), `pd_deck_*`
(`pd_deck.h`), `pd_punch_*` (`pd_punch.h`). Parameters run 0..`PD_PARAM_MAX`; MIDI 0–127 scales with
`(int32_t)d2 * PD_PARAM_MAX / 127`.

To move the whole layout to another channel, change `#define NANO_CH 2u`. Remember the bridge's light routing
(`from_amp`, `m.channel == 2`) too.

Build and flash steps are in [BUILDING.md](../BUILDING.md). Try changes in the browser simulator (`sim/`) first,
and run the tests (`make test`, `make wob`, `make deck`, `make punch`). Keep the official firmware file at hand: `tools/pa_install.py` puts it back.

## Vibe coding it

This is how the WOB build was made: by asking an AI coding agent (Claude Code here; Cursor, Copilot and the like work
too) and listening to the result. Some prompts that work well in this repo:

**A map file, no firmware change:**

> Here's the output of `python tools/midi_bridge.py --learn` while I moved every control on my Arturia MiniLab 3:
> *(paste)*. Read docs/CONTROLLER_MAPPING.md and write `maps/minilab3.json`: the 8 knobs on the WOB strips (cutoff,
> reso, depth, rate, level, growl, warp, volume), pads 1–8 on run, new riff, voice, mutate, REC, PLAY, STOP, GRAB.

**A firmware change:**

> In src/app/app.c, `nano_midi_do()`: make R2 (CC 65) cycle the WOB rate through 1/4, 1/8, 1/16 instead of toggling
> hold-note, and give it a readout in `nano_readout()`. Add a test in tests/test_wob.c if it touches pd_wob. Then
> build with `make` and tell me how to flash.

**A new controller as a first-class citizen:**

> Add support for a second controller on channel 4 in app.c, alongside the nanoKONTROL2 on channel 3. It has 16
> pads (notes 36–51) and 8 knobs (CC 70–77). Follow the style of `nano_midi_do()`. The pads should play the six LOOP
> FX held, GRAB, and the WOB voices.

Tips:

- Point the agent at this file and at the function by name. `app.c` is long.
- Ask for one change at a time and listen to each before the next.
- Make it run the tests (`make wob` etc.) and the simulator before you flash.
- Keep the stock `.fwsc` from M-VAVE somewhere safe.
