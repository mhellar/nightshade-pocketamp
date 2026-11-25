#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""MPC -> Mac -> Pocket AMP: forwards MIDI from a controller (the MPC on USB) to the Pocket AMP ("USB Composite
Device") and prints what each pad sends, so PUNCH can be mapped to it.

  midi_bridge.py              forward from every input that is not the Pocket AMP (clock / active sense not printed)
  midi_bridge.py --list       show the ports
  midi_bridge.py --ch2        also force every note / CC onto channel 2 (PUNCH from any page)
Ctrl-C stops it."""
import sys
import time

import mido

AMP = "USB Composite Device"


def main():
    ins, outs = mido.get_input_names(), mido.get_output_names()
    if "--list" in sys.argv:
        print("inputs: ", ins)
        print("outputs:", outs)
        return
    amp = [n for n in outs if AMP in n]
    if not amp:
        sys.exit(f"no Pocket AMP among the MIDI outputs {outs}: is it plugged into this Mac?")
    srcs = [n for n in ins if AMP not in n]
    if not srcs:
        sys.exit(f"no MIDI input besides the Pocket AMP {ins}: is the MPC plugged into this Mac (USB-B) and on?")
    force = "--ch2" in sys.argv
    out = mido.open_output(amp[0])
    print(f"{', '.join(srcs)}  ->  {amp[0]}" + ("  (notes and CCs moved to channel 2)" if force else ""))

    def fwd(name):
        def cb(m):
            if force and hasattr(m, "channel"):
                m = m.copy(channel=1)
            out.send(m)
            if m.type in ("note_on", "note_off", "control_change", "program_change", "pitchwheel", "aftertouch",
                          "polytouch"):
                print(f"{name[:24]:24}  {m}")
        return cb

    ports = [mido.open_input(n, callback=fwd(n)) for n in srcs]
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass
    for p in ports:
        p.close()
    out.close()


if __name__ == "__main__":
    main()
