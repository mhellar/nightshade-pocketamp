#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Controllers -> Mac -> Pocket AMP: forwards MIDI from every controller on this Mac (the MPC, a nanoKONTROL2) to the
Pocket AMP ("Pendel" / "USB Composite Device") and prints what each sends.

  midi_bridge.py              forward from every input that is not the Pocket AMP (clock / active sense not printed)
  midi_bridge.py --list       show the ports
  midi_bridge.py --ch2        also force the pads' notes / CCs onto channel 2 (PUNCH from any page)
A nanoKONTROL always goes to channel 3 (app.c: nano_midi). Devices plugged in later are picked up. Ctrl-C stops it."""
import sys
import time

import mido

AMPS = ("Pendel", "USB Composite Device")   # its USB-MIDI name: macOS shows the product, some hosts the generic one


def is_amp(n):
    return any(a in n for a in AMPS)


def main():
    ins, outs = mido.get_input_names(), mido.get_output_names()
    if "--list" in sys.argv:
        print("inputs: ", ins)
        print("outputs:", outs)
        return
    amp = [n for n in outs if is_amp(n)]
    if not amp:
        sys.exit(f"no Pocket AMP among the MIDI outputs {outs}: is it plugged into this Mac?")
    force = "--ch2" in sys.argv
    out = mido.open_output(amp[0])
    print(f"-> {amp[0]}  (nanoKONTROL on channel 3" + (", pads on channel 2)" if force else ")"), flush=True)

    def fwd(name):
        ch = 2 if "nanoKONTROL" in name else 1 if force else None

        def cb(m):
            if ch is not None and hasattr(m, "channel"):
                m = m.copy(channel=ch)
            out.send(m)
            if m.type in ("note_on", "note_off", "control_change", "program_change", "pitchwheel", "aftertouch"):
                print(f"{name[:24]:24}  {m}", flush=True)
        return cb

    ports = {}
    try:
        while True:                       # devices come and go: open each new one, drop the ones unplugged
            now = [n for n in mido.get_input_names() if not is_amp(n)]
            for n in now:
                if n not in ports:
                    ports[n] = mido.open_input(n, callback=fwd(n))
                    print(f"+ {n}", flush=True)
            for n in list(ports):
                if n not in now:
                    ports.pop(n).close()
                    print(f"- {n}", flush=True)
            time.sleep(1)
    except KeyboardInterrupt:
        pass
    for p in ports.values():
        p.close()
    out.close()


if __name__ == "__main__":
    main()
