#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Controllers <-> Mac <-> Pocket AMP: forwards MIDI from every controller on this Mac (the MPC, a nanoKONTROL2) to the
Pocket AMP ("Pendel" / "USB Composite Device") and prints what each sends; the Pocket AMP's lights (CCs on channel 3,
app.c: app_led_next) go back to the nanoKONTROL2.

  midi_bridge.py              forward from every input that is not the Pocket AMP
  midi_bridge.py --list       show the ports
  midi_bridge.py --ch2        also force the pads' notes / CCs onto channel 2 (PUNCH from any page)
A nanoKONTROL always goes to channel 3 (app.c: nano_midi); on connecting, its LED mode is set to EXTERNAL in the
current scene only (not written to its memory: power it off and on to undo). Devices plugged in later, or the
Pocket AMP coming back after a flash, are picked up. Ctrl-C stops it."""
import sys
import time

import mido

AMPS = ("Pendel", "USB Composite Device")   # its USB-MIDI name: macOS shows the product, some hosts the generic one
NANO = "nanoKONTROL"
KORG = [0x42, 0x40, 0x00, 0x01, 0x13, 0x00]  # KORG, global channel 1, nanoKONTROL2


def is_amp(n):
    return any(a in n for a in AMPS)


def nano_external_leds(inp, out):
    """Read the current scene, set its LED mode (data byte 2) to EXTERNAL, write it back. True when acknowledged."""
    for _ in inp.iter_pending():
        pass
    out.send(mido.Message("sysex", data=KORG + [0x1F, 0x10, 0x00]))
    got = None
    end = time.time() + 1.5
    while time.time() < end and got is None:
        for m in inp.iter_pending():
            if m.type == "sysex" and list(m.data[:12]) == KORG + [0x7F, 0x7F, 0x02, 0x03, 0x05, 0x40]:
                got = list(m.data)
        time.sleep(0.02)
    if got is None:
        return False
    if got[15] == 1:                      # 8-byte groups (a byte of high bits, then 7): LED mode is decoded byte 2
        return True
    got[15] = 1
    out.send(mido.Message("sysex", data=got))
    end = time.time() + 1.5
    while time.time() < end:
        for m in inp.iter_pending():
            if m.type == "sysex" and list(m.data) == KORG + [0x5F, 0x23, 0x00]:
                return True
        time.sleep(0.02)
    return False


def main():
    if "--list" in sys.argv:
        print("inputs: ", mido.get_input_names())
        print("outputs:", mido.get_output_names())
        return
    force = "--ch2" in sys.argv
    amp = {"out": None, "in": None, "name": None}
    nano_outs = {}                        # the nanoKONTROL2s' own ports (their lights)

    def to_amp(name):
        ch = 2 if NANO in name else 1 if force else None

        def cb(m):
            if m.type == "sysex":
                return                    # (the nanoKONTROL2's scene replies)
            if ch is not None and hasattr(m, "channel"):
                m = m.copy(channel=ch)
            if amp["out"] is not None:
                try:
                    amp["out"].send(m)
                except Exception:
                    pass
            if m.type in ("note_on", "note_off", "control_change", "program_change", "pitchwheel", "aftertouch"):
                print(f"{name[:24]:24}  {m}", flush=True)
        return cb

    def from_amp(m):                      # the lights: CCs on channel 3 -> the nanoKONTROL2 on its channel 1
        if m.type == "control_change" and m.channel == 2:
            for o in list(nano_outs.values()):
                try:
                    o.send(m.copy(channel=0))
                except Exception:
                    pass

    print("bridge up  (nanoKONTROL on channel 3, lights back" + (", pads on channel 2)" if force else ")"), flush=True)
    ports = {}
    try:
        while True:                       # devices come and go: open each new one, drop the ones unplugged
            try:
                ins, outs = mido.get_input_names(), mido.get_output_names()
            except Exception:             # a device unplugged while the ports were being listed: look again
                time.sleep(0.5)
                continue
            a_out = next((n for n in outs if is_amp(n)), None)
            if a_out is None and amp["name"] is not None:   # a list that misses it once (USB audio running): 3 in a row
                amp["miss"] = amp.get("miss", 0) + 1
                if amp["miss"] < 3:
                    time.sleep(1)
                    continue
            amp["miss"] = 0
            if a_out != amp["name"]:
                for k in ("out", "in"):
                    if amp[k] is not None:
                        amp[k].close()
                        amp[k] = None
                amp["name"] = a_out
                if a_out:
                    amp["out"] = mido.open_output(a_out)
                    a_in = next((n for n in ins if is_amp(n)), None)
                    if a_in:
                        amp["in"] = mido.open_input(a_in, callback=from_amp)
                    print(f"+ Pocket AMP ({a_out})", flush=True)
                else:
                    print("- Pocket AMP", flush=True)
            now = [n for n in ins if not is_amp(n)]
            for n in now:
                if n not in ports:
                    if NANO in n:         # its scene first (polled), then the callback
                        o_name = next((o for o in outs if NANO in o), None)
                        if o_name:
                            o = mido.open_output(o_name)
                            with mido.open_input(n) as probe:
                                ok = nano_external_leds(probe, o)
                            nano_outs[n] = o
                            print(f"  {n}: lights " + ("EXTERNAL" if ok else "not set (no reply)"), flush=True)
                    ports[n] = mido.open_input(n, callback=to_amp(n))
                    print(f"+ {n}", flush=True)
            for n in list(ports):
                if n not in now:
                    ports.pop(n).close()
                    if n in nano_outs:
                        nano_outs.pop(n).close()
                    print(f"- {n}", flush=True)
            time.sleep(1)
    except KeyboardInterrupt:
        pass
    for p in list(ports.values()) + list(nano_outs.values()) + [amp["out"], amp["in"]]:
        if p is not None:
            p.close()


if __name__ == "__main__":
    main()
