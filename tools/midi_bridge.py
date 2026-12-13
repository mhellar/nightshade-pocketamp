#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Controllers <-> Mac <-> Pocket AMP: forwards MIDI from every controller on this Mac (the MPC, a nanoKONTROL2) to the
Pocket AMP ("Pendel" / "USB Composite Device") and prints what each sends; the Pocket AMP's lights (CCs on channel 3,
app.c: app_led_next) go back to the nanoKONTROL2.

  midi_bridge.py              forward from every input that is not the Pocket AMP
  midi_bridge.py --list       show the ports
  midi_bridge.py --ch2        also force the pads' notes / CCs onto channel 2 (PUNCH from any page)
  midi_bridge.py --map maps/my_controller.json
                              translate another controller into nanoKONTROL2 / deck / PUNCH messages (repeatable);
                              see docs/CONTROLLER_MAPPING.md and maps/
  midi_bridge.py --learn      print every incoming message as a ready-to-paste "in" rule (to build a map)
A nanoKONTROL always goes to channel 3 (app.c: nano_midi); on connecting, its LED mode is set to EXTERNAL in the
current scene only (not written to its memory: power it off and on to undo). Devices plugged in later, or the
Pocket AMP coming back after a flash, are picked up. Ctrl-C stops it."""
import json
import sys
import time

import mido

AMPS = ("Pendel", "USB Composite Device")   # its USB-MIDI name: macOS shows the product, some hosts the generic one
NANO = "nanoKONTROL"
KORG = [0x42, 0x40, 0x00, 0x01, 0x13, 0x00]  # KORG, global channel 1, nanoKONTROL2


def is_amp(n):
    return any(a in n for a in AMPS)


# ---------------------------------------------------------------- maps ---
# A map turns any controller into the controls the firmware already knows. Targets can be written by name:
# a nanoKONTROL2 control (sent on channel 3, the firmware's NANO_CH) or a raw message.
NANO_NAMES = {}
for _i in range(8):
    NANO_NAMES[f"F{_i + 1}"] = _i          # faders      CC 0..7
    NANO_NAMES[f"K{_i + 1}"] = 16 + _i     # knobs       CC 16..23
    NANO_NAMES[f"S{_i + 1}"] = 32 + _i     # S buttons   CC 32..39
    NANO_NAMES[f"M{_i + 1}"] = 48 + _i     # M buttons   CC 48..55
    NANO_NAMES[f"R{_i + 1}"] = 64 + _i     # R buttons   CC 64..71
NANO_NAMES.update({"PLAY": 41, "STOP": 42, "REW": 43, "FF": 44, "REC": 45, "CYCLE": 46,
                   "TRACK<": 58, "TRACK>": 59, "MARKER_SET": 60, "MARKER<": 61, "MARKER>": 62})


def _norm_out(o):
    """A target: "F1" / "REC" (nanoKONTROL2 names) or {"type": "cc"|"note", "channel": 1..16, "number": n}."""
    if isinstance(o, str):
        key = o.strip().upper()
        if key not in NANO_NAMES:
            raise ValueError(f"unknown target {o!r}; names: {', '.join(NANO_NAMES)}")
        return {"type": "cc", "channel": 3, "number": NANO_NAMES[key]}
    t = o.get("type", "cc")
    if t not in ("cc", "note"):
        raise ValueError(f"out type must be cc or note, not {t!r}")
    return {"type": t, "channel": int(o.get("channel", 1)), "number": int(o["number"])}


def load_map(path):
    with open(path, encoding="utf-8") as f:
        m = json.load(f)
    rules = []
    for r in m.get("rules", []):
        i = r["in"]
        t = i.get("type", "cc")
        if t not in ("cc", "note"):
            raise ValueError(f"{path}: in type must be cc or note, not {t!r}")
        rules.append({"type": t, "channel": i.get("channel"), "number": int(i["number"]),
                      "out": _norm_out(r["out"]), "invert": bool(r.get("invert", False)),
                      "toggle": bool(r.get("toggle", False)), "state": False})
    return {"name": m.get("name", path), "match": m["match"], "passthrough": bool(m.get("passthrough", False)),
            "rules": rules}


def apply_map(mp, m):
    """The messages a controller's message becomes under a map (maybe none)."""
    if m.type == "control_change":
        kind, num, val, gate = "cc", m.control, m.value, m.value >= 64
    elif m.type in ("note_on", "note_off"):
        on = m.type == "note_on" and m.velocity > 0
        kind, num, val, gate = "note", m.note, (m.velocity if on else 0), on
    else:
        return [m] if mp["passthrough"] else []
    out = []
    for r in mp["rules"]:
        if r["type"] != kind or r["number"] != num:
            continue
        if r["channel"] is not None and int(r["channel"]) != m.channel + 1:
            continue
        if r["toggle"]:                    # a momentary button made latching: each press flips it
            if not gate:
                continue
            r["state"] = not r["state"]
            gate, val = r["state"], 127 if r["state"] else 0
        if r["invert"]:
            val, gate = 127 - val, not gate
        o = r["out"]
        ch = o["channel"] - 1
        if o["type"] == "cc":              # a note into a CC: pressed 127, let go 0
            v = val if kind == "cc" else (127 if gate else 0)
            out.append(mido.Message("control_change", channel=ch, control=o["number"], value=v))
        elif gate:                         # a CC into a note: 64 and up is pressed
            out.append(mido.Message("note_on", channel=ch, note=o["number"], velocity=max(1, val) if kind == "note" else 127))
        else:
            out.append(mido.Message("note_off", channel=ch, note=o["number"], velocity=0))
    if not out and mp["passthrough"]:
        out.append(m)
    return out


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
    learn = "--learn" in sys.argv
    maps = []
    args = sys.argv[1:]
    for k, a in enumerate(args):
        if a == "--map" and k + 1 < len(args):
            maps.append(load_map(args[k + 1]))
            print(f"map: {maps[-1]['name']}  (ports matching {maps[-1]['match']!r}, {len(maps[-1]['rules'])} rules)",
                  flush=True)
    amp = {"out": None, "in": None, "name": None}
    nano_outs = {}                        # the nanoKONTROL2s' own ports (their lights)

    def to_amp(name):
        mp = next((x for x in maps if x["match"].lower() in name.lower()), None)
        ch = None if mp else 2 if NANO in name else 1 if force else None

        def cb(m):
            if m.type == "sysex":
                return                    # (the nanoKONTROL2's scene replies)
            if learn and m.type in ("control_change", "note_on"):
                if m.type == "control_change":
                    rule = {"type": "cc", "channel": m.channel + 1, "number": m.control}
                else:
                    rule = {"type": "note", "channel": m.channel + 1, "number": m.note}
                print(f"{name[:24]:24}  {{\"in\": {json.dumps(rule)}, \"out\": \"?\"}}", flush=True)
            if mp is not None:
                msgs = apply_map(mp, m)
            else:
                msgs = [m.copy(channel=ch) if ch is not None and hasattr(m, "channel") else m]
            for o in msgs:
                if amp["out"] is not None:
                    try:
                        amp["out"].send(o)
                    except Exception:
                        pass
                if not learn and o.type in ("note_on", "note_off", "control_change", "program_change", "pitchwheel",
                                            "aftertouch"):
                    print(f"{name[:24]:24}  {o}", flush=True)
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
                        try:
                            amp[k].close()
                        except Exception:     # Windows: closing a port whose device is already gone raises
                            pass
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
