# SKRATCH // WOB manual

A wobble bass, a looper you can scratch, and 36 punch-in effects, all running on an M-VAVE Pocket AMP. This is a
fork of [Pendel](https://github.com/hugelton/Pendel), the open-source Pocket AMP firmware. Everything Pendel does
still works (effects, amp, tape, tuner, metronome). This build adds:

- **WOB**: a dubstep bass that writes and plays its own riffs in time with the loop
- **The deck**: the looper's tape becomes a record you can scratch, freeze, brake and backspin
- **GRAB**: take the last beat, two beats, bar or two bars of what's playing and make it the loop
- **LOOP FX**: FREEZE, GRAIN, REVERSE, HALF, CHOP and RISER, played on the loop while held
- **WEAR and EVOLVE**: the loop slowly rewrites itself as it plays
- **PUNCH**: 36 punch-in effects in three banks
- **USB audio**: 2 in / 2 out at 44.1 kHz to and from a computer

It's built to be played from a MIDI controller through a computer. The default layout is a KORG nanoKONTROL2. Other
controllers are covered in [CONTROLLER_MAPPING.md](CONTROLLER_MAPPING.md). A one-page summary is in
[CHEATSHEET.md](CHEATSHEET.md).

Contents:

1. [What you need](#1-what-you-need)
2. [Installing](#2-installing)
3. [Connecting a controller](#3-connecting-a-controller)
4. [How the sound flows](#4-how-the-sound-flows)
5. [Quick start: your first wobble](#5-quick-start-your-first-wobble)
6. [WOB, the wobble bass](#6-wob-the-wobble-bass)
7. [The looper (TAPE)](#7-the-looper-tape)
8. [GRAB and the deck](#8-grab-and-the-deck)
9. [LOOP FX](#9-loop-fx)
10. [PUNCH](#10-punch)
11. [Effects and AMP](#11-effects-and-amp)
12. [Playing from the Pocket AMP itself](#12-playing-from-the-pocket-amp-itself)
13. [USB audio and DAWs](#13-usb-audio-and-daws)
14. [Troubleshooting](#14-troubleshooting)
15. [Building it yourself](#15-building-it-yourself)

## 1. What you need

- An M-VAVE Pocket AMP
- A USB **data** cable. Many cables, like the ones bundled with vapes and cheap lights, only charge. If the computer
  doesn't see the amp, try another cable first.
- A computer running macOS, Windows or Linux with Python 3.10 or newer
- A MIDI controller (optional but recommended): a KORG nanoKONTROL2 works out of the box, anything else through a map
  file
- Headphones or a speaker on the amp's output. WOB has a sub an octave down that small speakers won't show you.

## 2. Installing

Install the Python packages once:

```
pip install mido python-rtmidi
```

Close anything that might hold the amp's MIDI port (a DAW, the bridge), plug the amp in, and check it's seen:

```
python tools/pa_install.py --info
```

Flash the firmware (the `.fwsc` from this repo's releases):

```
python tools/pa_install.py skratch-wob3-mod-usbaudio.fwsc --yes
```

The amp restarts into SKRATCH // WOB.

**Going back to stock:** flash M-VAVE's official firmware file the same way. `pa_install.py` only accepts the
genuine file, which it checks by its SHA-256. Keep a copy before you start.

```
python tools/pa_install.py "Pocket AMP V1.05 official.fwsc" --yes
```

**Or from the browser:** open the [SKRATCH // WOB web installer](https://mhellar.github.io/wobblelooperpocketamp/) in Chrome or Edge with the amp plugged in
and press Install. It uses Web MIDI, so you don't need Python. Its "Return to the official firmware" button takes
M-VAVE's file and puts the amp back to stock. (Upstream's installer at hugelton.github.io/Pendel installs plain
Pendel, not this build.)

If something goes wrong mid-flash, the amp falls back to its boot loader after a crash or failed boots, and you can
flash again from there. Flashing is at your own risk.

## 3. Connecting a controller

The Pocket AMP is a USB *device*, so a controller can't plug into it directly. The bridge script runs on the computer
and passes MIDI from your controllers to the amp:

```
python tools/midi_bridge.py --list     # see what's connected
python tools/midi_bridge.py            # run it
```

Leave it running while you play. It:

- forwards every MIDI input on the computer to the amp
- moves a nanoKONTROL2 to channel 3, where the firmware expects it, and puts its LEDs in external mode so the amp can
  light them (this only changes the current scene; power-cycle the nano to undo)
- sends the amp's LED states back to the nanoKONTROL2
- picks up devices plugged in later, and finds the amp again after it restarts

Options:

| Option | Does |
| --- | --- |
| `--list` | list MIDI ports and quit |
| `--ch2` | also force other controllers onto channel 2, so pads play PUNCH from any page |
| `--map FILE.json` | translate another controller (see [CONTROLLER_MAPPING.md](CONTROLLER_MAPPING.md)); repeatable |
| `--learn` | print each incoming message as a map rule, to help build a map |

The amp's MIDI port shows up as **Pendel** on macOS, and **Pendel** or **USB Composite Device** on Windows.

**Windows:** only one program can open a MIDI port at a time. If your DAW has the nanoKONTROL2 or the amp open, the
bridge can't, and the other way round. Disable them in the DAW, or use loopMIDI to send from the DAW into the bridge.

## 4. How the sound flows

```
                 ┌──────────────── WOB (the bass) ───────────────┐
 IN (jack/USB) ──┴─▶ EFX1 ─▶ EFX2 ─▶ EFX3 ─▶ AMP ─▶ TAPE + DECK ─▶ PUNCH ─▶ MASTER ─▶ OUT (jack/USB)
```

- WOB plays alongside whatever comes into the input. Both go through the effects and the amp, and both get recorded by
  the tape.
- The **TAPE** is the looper, up to 7 seconds. It also sets the **tempo** that WOB, the metronome and the deck follow.
- The **deck** sits on the tape. Whatever the loop holds is the record.
- **PUNCH** is the last stage, so its effects hit everything.

At power-on the effects and the amp are off, so a sampler or line input comes through clean. The tempo is 120 BPM, the
master is at 80%, and WOB is at 55% and stopped.

## 5. Quick start: your first wobble

With a nanoKONTROL2 and the bridge running:

1. Press **S1**. WOB starts playing a riff.
2. Pull **F1** (cutoff) down and push **F2** (depth) up. That's the wobble.
3. Turn **K2** (rate) to change the wobble speed, or hold **S2** for 1/16 and **M2** for 1/8 triplets.
4. Press **M1** for a new riff, and **R1** to switch voice: WOBBLE → RIDDIM → GROWL.
5. Hold **S2 and M2 together** for DIVE: the bass drops an octave and roars.
6. Press **REC** to record a loop and **REC** again to close it. Now WOB is in time with your loop.
7. Hold **S7**: the loop freezes. Press **MARKER SET** to pick another LOOP FX, then hold S7 again.
8. Press **S8** for the PUNCH page and play the effects.

## 6. WOB, the wobble bass

WOB is two detuned saws and a square, plus an FM growl, through a four-pole low-pass filter and a vowel formant. An
LFO locked to the tempo sweeps both, and restarts on every note. A clean sine sub plays an octave below. WOB writes
its own riffs: two bars of long, half-time notes in a minor or phrygian key, each note with its own wobble rate.

### Controls (nanoKONTROL2 strips 1–3)

| Control | Name | What it does |
| --- | --- | --- |
| F1 | CUTOFF | where the filter sits; the wobble sweeps up from here |
| K1 | RESO | filter resonance |
| F2 | DEPTH | how far the wobble sweeps |
| K2 | RATE | the wobble's speed. At 0 (AUTO) each riff note picks its own; turn it up to set one for all: 1/1, 1/2, 1/4, 1/4T, 1/8, 1/8T, 1/16, 1/32 |
| F3 | LEVEL | WOB's volume |
| K3 | GROWL | FM and drive; the vowel opens with it |
| S1 | RUN | start / stop (starts from the top of the riff) |
| M1 | NEW RIFF | write a new two-bar riff |
| R1 | VOICE | next voice: WOBBLE, RIDDIM, GROWL |
| S2 (hold) | 1/16 | wobble at 1/16 while held |
| M2 (hold) | 1/8T | wobble at 1/8 triplets while held |
| S2 + M2 (hold) | DIVE | drop 12 semitones and roar while held |
| R2 | HOLD NOTE | the current note stays on and the wobble keeps running, with no restarts |
| S3 / M3 | TRANSPOSE | down / up a semitone (across octaves −2 to +1) |
| R3 | MUTATE | change a note or two of the riff |
| F5 | WARP | modulation intensity: how hard the MOD mode works |
| MARKER < | SHAPE | next LFO shape (on the HOME page) |
| MARKER > | MOD | next modulation mode (on the HOME page) |

The three rate controls stack: K2 overrides the riff's rates, and holding S2 or M2 overrides K2.

### Voices

| Voice | Character |
| --- | --- |
| WOBBLE | the classic: wide saws, vowel filter, big sub |
| RIDDIM | gated triplet pulses, bit-crushed, filter opened up |
| GROWL | FM plus a Reese bass; the vowel talks |

Each voice reads the same controls in its own way, so cutoff and growl don't sound the same across all three.

### LFO shapes (MARKER <)

| Shape | Sounds like |
| --- | --- |
| SINE | smooth "wub" |
| SAW | wah falling each cycle |
| RAMP | "yoi" rising each cycle |
| SQUARE | on / off chop |
| STEP | sample and hold, random steps |
| BOUNCE | a bouncing-ball curve |

### MOD modes (MARKER >), with WARP (F5) as the amount

| Mode | What WARP does |
| --- | --- |
| CLASSIC | plain wobble |
| TALK | morphs through the vowels U, O, A, E |
| SCREAM | FM and a pitch bend |
| WARP | the LFO bends its own rate |
| CHAOS | jumps between rate multiples |

### Timing

WOB plays at the tempo: MENU > TEMPO, or once a loop is recorded, the loop's own tempo (the loop length is split into
a power-of-two number of beats that lands between 70 and 140 BPM). Record your loop first, then start WOB, and the
riff sits on the loop's bar.

## 7. The looper (TAPE)

One mono loop, up to 7 seconds, recorded at the end of the chain (so it records WOB, the input and the effects).

| nanoKONTROL2 | Amp | Does |
| --- | --- | --- |
| REC | VOL+ | empty: record. Recording: close the loop and play. Playing: overdub. Overdubbing: back to play |
| PLAY | | stopped: play. Overdubbing: back to play |
| STOP | VOL− | stop. Stopped: VOL− plays from the top |
| R5 (stopped) | VOL− held 2 s | clear the loop |
| K5 | knob on the TAPE band | loop level |
| S5 | | WEAR on / off |
| M5 | | EVOLVE on / off |

REC acts on the press, so it's tight to play on the beat.

**WEAR** re-records the loop onto itself on every pass, the way a tape loop degrades: a little level and top end lost,
some hiss, and now and then a dropout. Leave it on and the loop slowly turns to dust.

**EVOLVE** swaps a slice (an eighth note) now and then with a slice from either side of it. The loop rearranges
itself over time. Both can be on at once.

## 8. GRAB and the deck

### GRAB

GRAB samples what you're hearing right now without having to record a loop first. The looper keeps a rolling buffer
of everything that plays. Press **S6** and the last stretch of it becomes the loop, cut on WOB's bar line when WOB is
running, and it plays on the beat.

| Control | Does |
| --- | --- |
| S6 | GRAB |
| K7 | GRAB length: 1 beat, 2 beats, 1 bar, 2 bars |

The rolling buffer uses the back half of the tape (about 3.5 s), so it runs while the tape is empty or the loop fits
in the front half. If there isn't enough rolled for the length you asked for, GRAB halves the length until it fits.

### The deck

Whatever's in the loop is also a record on a turntable. Touch it and the deck takes over from the loop. The loop fades
out underneath but its playhead keeps running, so the beat is kept. Let go and the loop comes back.

| Control | Does |
| --- | --- |
| F6 | the hand: move the fader to drag the record (its full travel is the whole loop) |
| K6 | REACH: how far a technique moves the record |
| M6 (hold) | scratch with the current technique, locked to the beat |
| R6 | BACKSPIN |
| F7 | deck PITCH, −12 to +12 semitones |
| M7 (hold) | CUT: the crossfader shuts every other 32nd (a transformer) |
| R7 | BRAKE: the motor powers off and the record winds down. Press again to power it back on |
| REW / FF (hold) | turn the record backwards / forwards |
| TRACK < / > | previous / next technique |
| CYCLE | DROP: GRID or FREE |

**DROP** decides what happens when you let go. **GRID**: the loop comes back where the beat is, or on the next bar
after a backspin or brake. **FREE**: the motor pulls the record back up to speed from where your hand left it, and the
loop carries on from there.

**Techniques** (TRACK < / >): BABY, DRAG, STAB, FORWARD, BACKWARD, CHIRP, TRANSFORM, TEAR, FLARE, 2-CLICK, ORBIT,
CRAB, TWIDDLE, TAZER, SCRIBBLE, HYDROPLANE, LASER, and COMBO (routines of four strung together). Each is scored like
turntablist notation and plays in time with the loop's beat.

## 9. LOOP FX

Six effects that take over the loop while you hold **S7**. **MARKER SET** picks which one S7 plays.

| LOOP FX | What it does |
| --- | --- |
| FREEZE | loops a tiny sliver of the record |
| GRAIN | an overlapping granular cloud. F6 (the hand) moves through the loop, F7 pitches it |
| REVERSE | plays the tape backwards; lands back on the grid when you let go |
| HALF | half-time, chopped and screwed |
| CHOP | a tempo-synced glitch slicer: jumps between slices, sometimes reversed |
| RISER | a beat-repeat that speeds up and climbs in pitch: a build-up |

From MIDI channel 1, notes 39 and 43–47 play FREEZE, GRAIN, REVERSE, HALF, CHOP and RISER directly. That's handy for
pads or DAW clips.

## 10. PUNCH

36 effects you punch in by holding them, in three banks of twelve.

| TIME | TONE | SPACE |
| --- | --- | --- |
| STUTTER | LOWPASS | ECHO |
| REVERSE | HIGHPASS | PING PONG |
| TAPE STOP | TELEPHONE | REVERB |
| GATE | WAH | SHIMMER |
| ROLL | VOWEL | FLANGER |
| SCRATCH | BITCRUSH | PHASER |
| VARISPEED | DECIMATE | CHORUS |
| SHUFFLE | DRIVE | AUTOPAN |
| FREEZE | RING MOD | PITCH |
| SPINBACK | RESONATOR | SUB |
| SLOW-MO | KILL | DUB THROW |
| BUILD | LO-FI | WIDE |

**Opening it:** S8 toggles the PUNCH page (or MENU > PUNCH on the amp).

**On the amp:** LEFT / RIGHT picks an effect, the knob sets its amount, and holding PUSH punches it in. While PUSH is
held, LEFT or RIGHT latches it on. LEFT + RIGHT together let go of everything.

**From the nanoKONTROL2:** K8 sets the amount of the effect played last, M8 latches it, R8 lets go of everything
latched. On the PUNCH page, MARKER < / > change bank.

**From pads** (MIDI channel 2 from any page, or any channel while the PUNCH page is open; an MPC's 16 pads fit
exactly):

| Note | Does |
| --- | --- |
| 36–47 | hold the twelve effects of the bank on screen |
| 48 / 49 / 50 | pick the TIME / TONE / SPACE bank |
| 51 | let go of everything latched |
| CC 20 / CC 21 | amount of the pad played last / of the selected effect |

Velocity and aftertouch drive the effect: play softly for gentle and harder for hot (STUTTER goes from long to short,
LOWPASS from open to shut, REVERB from small to huge). Effects without a range (KILL, ECHO, PITCH) keep their set
amount.

## 11. Effects and AMP

Pendel's own rack is still here: three effect slots and an amp. In this build WOB takes over nanoKONTROL2 strips 1–3,
so you reach the effect slots on the amp itself (section 12). The AMP stays on strip 4:

| Control | Does |
| --- | --- |
| F4 | AMP level |
| K4 | AMP gain |
| S4 | AMP on / off |
| M4 / R4 | next / previous amp model (clean, crunch, lead) |

The effect slots have drive, fuzz, filter, auto-wah, crush, phaser, flanger, tremolo, wobble, pitch, delay, room,
noise and gain. They all start off. Turn them on from their card on HOME.

Strip 8: **F8** is the master volume.

## 12. Playing from the Pocket AMP itself

Everything except WOB can be played without a computer. WOB's controls are on MIDI only.

| Control | Does |
| --- | --- |
| knob (turn) | the value in focus: an effect's first value, the AMP's gain, the tape level, the input gain |
| knob (push) | opens what's in focus. On the TAPE band: tap to record / close / overdub, hold 0.7 s to stop, 2 s to clear |
| LEFT / RIGHT | move the focus: EFX1, EFX2, EFX3, AMP, TAPE, the scope; or a row in a list |
| HOME | back to HOME. Hold 0.7 s for MENU |
| VOL+ | the tape from any page: record, close, overdub, play |
| VOL− | stop the tape (stopped: play from the top). Hold 2 s to clear |

**The deck on the amp:** focus the TAPE band with a loop recorded. The knob becomes your hand on the record, holding
PUSH plays the technique, turning the knob while PUSH is held picks the technique, and HOME is BACKSPIN.

**MENU** (hold HOME): input gain, gate, low cut, colour theme, master, tape level, tempo, metronome, tuner, PUNCH,
version, CPU load.

**Tuner:** push on the scope on HOME, or MENU > TUNER.

## 13. USB audio and DAWs

The release firmware is also a USB sound card: 2 in and 2 out at 44.1 kHz.

- **Computer → amp:** audio from your DAW comes in as the amp's input, mixed to mono with the jack. The looper, deck
  and effects can use it, so you can GRAB a beat from your DAW and scratch it.
- **Amp → computer:** the amp's output, taken before the volume knob, for recording.

Set your DAW's sample rate to **44.1 kHz** and pick the Pocket AMP as its audio device. The bridge keeps working
while USB audio runs.

**MIDI from a DAW** (channel 1) is handy for sequencing the performance:

| Message | Does |
| --- | --- |
| note 35 (held) | WOB DIVE |
| notes 43–47 (held) | GRAIN, REVERSE, HALF, CHOP, RISER |
| note 39 / 40 (held) | FREEZE / CUT |
| note 37 / 38 | backspin / brake |
| CC 25 / 26 / 27 | WOB WARP / MOD / SHAPE |

The full list is in [CONTROLLER_MAPPING.md](CONTROLLER_MAPPING.md#channel-1-notes-and-ccs-for-the-deck-and-wob-deck_midi).
Send the DAW's MIDI to the amp's port (`Pendel`). On Windows, if the bridge already has that port open, send it into
the bridge through loopMIDI instead.

## 14. Troubleshooting

| Problem | Try |
| --- | --- |
| `pa_install.py --info` doesn't find the amp | another USB cable (a data cable, not a charging one); close the bridge and any DAW; another USB port |
| Bridge says `- Pocket AMP` or never shows `+ Pocket AMP` | same as above; it retries every second, and with USB audio running it waits for three misses before dropping the amp |
| Controller moves but nothing happens | open the PUNCH page (S8): the title shows the last MIDI message heard for 3 s. Nothing there means the MIDI isn't reaching the amp. A message there but no response means it's the wrong channel or number (see CONTROLLER_MAPPING.md) |
| nanoKONTROL2 LEDs don't light | the bridge prints `lights EXTERNAL` when it set them up. If it says `not set (no reply)`, unplug the nano, plug it back in, and restart the bridge |
| "Port in use" / can't open on Windows | another program has the port; close it or use loopMIDI |
| WOB is silent | press S1 (it starts stopped); check F3 (level) and F8 (master) |
| WOB isn't in time with the loop | record the loop first, then restart WOB (S1 twice) so it starts on the loop's bar |
| GRAB does nothing | nothing has rolled yet, or the loop is too long to leave room for the rolling buffer. Clear the loop (R5 when stopped) |
| Deck controls do nothing | the deck needs a loop on the tape: record or GRAB one |
| Crackles with USB audio | DAW at 44.1 kHz; a bigger buffer in the DAW |
| Want stock back | `python tools/pa_install.py "Pocket AMP V1.05 official.fwsc" --yes` |

## 15. Building it yourself

See [BUILDING.md](../BUILDING.md). In short:

```
git clone --recurse-submodules https://github.com/mhellar/wobblelooperpocketamp.git
make test && make wob && make deck && make punch   # DSP tests on your computer
make sim                                           # the browser simulator, in sim/
make ui
PENDEL_CFLAGS=-DPENDEL_UAC=1 JIELI_TOOLCHAIN=/path/to/toolchain firmware/pa/build.sh   # firmware, with USB audio
```

The code you'll most likely want to touch:

| File | What's in it |
| --- | --- |
| `src/app/app.c` | the controls: MIDI (`nano_midi_do`, `deck_midi`, `punch_midi`), buttons (`app_keys`), screens |
| `src/dsp/pd_wob.c` | WOB: voices, riffs, LFO shapes, MOD modes |
| `src/dsp/pd_deck.c` | the deck: techniques, LOOP FX |
| `src/dsp/pd_looper.c` | the tape, WEAR, EVOLVE, GRAB |
| `src/dsp/pd_punch.c` | the 36 PUNCH effects |
| `tools/midi_bridge.py` | the bridge and the map files |

## Credits

Pendel is by Leo Kuroshita (@kurogedelic), Hügelton Instruments, and is GPL-3.0-only. The deck is a port of NU//METAL
SKRATCHMASTER's deck from the M-VAVE FM-1. M-VAVE and Pocket AMP are trademarks of their owners. This project isn't
affiliated with or endorsed by them.
