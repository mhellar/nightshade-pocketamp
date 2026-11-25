// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
// The Pocket AMP in an AudioWorklet: the whole app (engine, buttons, screen) runs here as WebAssembly, as it runs
// on the device between its audio interrupt and its main loop. The page sends buttons, MIDI and the input choice;
// this sends back the screen about 30 times a second.

const FRAME_MS = 33;
const PENTA = [40, 43, 45, 47, 50, 52, 55, 57, 59, 62, 64, 67];   // E minor pentatonic, guitar range

// two bars of boom bap at 90 BPM (kick, snare, 8th hats, an "ahh" stab on beats 1 and 5), 16-bit: something to
// record and scratch without an MPC plugged in
function makeBeat(fs) {
  const beat = Math.round(fs * 60 / 90), len = 8 * beat, x = new Float32Array(len);
  let seed = 7;
  const rnd = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return (seed >>> 8) / 8388608 - 1; };
  for (let b = 0; b < 8; b++) {
    const at = b * beat;
    if (b % 4 === 0 || b % 4 === 2 || b === 7)
      for (let i = 0; i < 9000 && at + i < len; i++) { const t = i / fs, f = 48 + 110 * Math.exp(-t * 30); x[at + i] += 0.8 * Math.sin(2 * Math.PI * f * t) * Math.exp(-t * 7); }
    if (b % 2 === 1)
      for (let i = 0; i < 7000 && at + i < len; i++) { const t = i / fs; x[at + i] += 0.45 * rnd() * Math.exp(-t * 18) + 0.3 * Math.sin(2 * Math.PI * 190 * t) * Math.exp(-t * 25); }
    for (let h = 0; h < 2; h++)
      for (let i = 0; i < 1500; i++) { const p = at + h * beat / 2 + i; if (p < len) x[p] += 0.12 * (rnd() - 0.5 * rnd()) * Math.exp(-i / fs * 60); }
  }
  for (let r = 0; r < 2; r++) {
    const at = r * 4 * beat + (beat >> 1), F = [730, 1090, 2440], A = [1, 0.5, 0.25], y1 = [0, 0, 0], y2 = [0, 0, 0];
    for (let i = 0; i < beat && at + i < len; i++) {
      const t = i / fs, f0 = 140 * (1 - 0.15 * t), saw = 2 * ((f0 * t) % 1) - 1;
      let s = 0;
      for (let k = 0; k < 3; k++) { const rr = 0.995, w = 2 * Math.PI * F[k] / fs, y = saw * (1 - rr) * 4 + 2 * rr * Math.cos(w) * y1[k] - rr * rr * y2[k]; y2[k] = y1[k]; y1[k] = y; s += A[k] * y; }
      x[at + i] += 0.55 * s * (1 - Math.exp(-t * 60)) * Math.exp(-t * 2.2);
    }
  }
  const o = new Int16Array(len);
  for (let i = 0; i < len; i++) o[i] = Math.round(Math.max(-1, Math.min(1, x[i] * 0.85)) * 30000);
  return o;
}

class PendelProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.ready = false;
    this.keys = 0;
    this.input = 'demo';
    this.nextFrame = 0;
    this.beatPos = 0;
    this.ks = { line: new Float32Array(2048), n: 0, p: 0, next: 0 };
    this.port.onmessage = (e) => {
      try {
        this.message(e.data);
      } catch (err) {
        this.port.postMessage({ type: 'error', text: String(err && err.stack || err) });
      }
    };
    this.port.onmessageerror = () => this.port.postMessage({ type: 'error', text: 'a message could not be read' });
  }

  message(d) {
    if (d.type === 'init') {
      const inst = new WebAssembly.Instance(new WebAssembly.Module(d.bytes), {});   // (a Module does not cross into a worklet)
      this.x = inst.exports;
      this.x._initialize();
      this.x.sim_init(d.palette | 0);
      this.mem = this.x.memory.buffer;
      this.inP = this.x.sim_in();
      this.outP = this.x.sim_out();
      this.scrP = this.x.sim_screen();
      this.ready = true;
      this.port.postMessage({ type: 'ready', rate: sampleRate });
    } else if (!this.ready) {
      return;
    } else if (d.type === 'keys') {
      this.keys = d.down;
    } else if (d.type === 'knob') {
      this.knob = (this.knob || 0) + (d.detents | 0);
    } else if (d.type === 'volume') {
      this.x && this.x.sim_volume(d.dir);
    } else if (d.type === 'midi') {
      this.x.sim_midi(d.data[0], d.data[1] | 0, d.data[2] | 0);
    } else if (d.type === 'input') {
      this.input = d.input;
    } else if (d.type === 'palette') {
      this.x.sim_init(d.palette | 0);          // a fresh start in the new colours (as a power cycle)
    }
  }

  // a plucked string now and then: something to loop without a guitar
  demo(out, n) {
    const ks = this.ks;
    for (let i = 0; i < n; i++) {
      if (ks.next-- <= 0) {
        const note = PENTA[(Math.random() * PENTA.length) | 0];
        ks.n = Math.max(8, Math.round(sampleRate / (440 * Math.pow(2, (note - 69) / 12))));
        for (let k = 0; k < ks.n; k++) ks.line[k] = (Math.random() * 2 - 1) * 0.45;
        ks.p = 0;
        ks.next = (sampleRate * (Math.random() < 0.3 ? 0.25 : 0.5)) | 0;
      }
      if (!ks.n) { out[i] = 0; continue; }
      const q = ks.p + 1 === ks.n ? 0 : ks.p + 1;
      out[i] = ks.line[ks.p];
      ks.line[ks.p] = (ks.line[ks.p] + ks.line[q]) * 0.498;
      ks.p = q;
    }
  }

  process(inputs, outputs) {
    if (!this.ready) return true;
    const out = outputs[0];
    const n = out[0].length;
    const inp = new Int16Array(this.mem, this.inP, n);
    if (this.input === 'mic' && inputs[0] && inputs[0][0]) {
      const m = inputs[0][0];
      for (let i = 0; i < n; i++) inp[i] = Math.max(-32768, Math.min(32767, Math.round(m[i] * 32767)));
    } else if (this.input === 'beat') {   // the MPC stand-in: a 90 BPM boom bap loop with an "ahh" stab to cut
      const b = this.beatBuf || (this.beatBuf = makeBeat(sampleRate));
      for (let i = 0; i < n; i++) { inp[i] = b[this.beatPos]; this.beatPos = (this.beatPos + 1) % b.length; }
    } else if (this.input === 'demo') {
      const f = this.demoBuf || (this.demoBuf = new Float32Array(1024));
      this.demo(f, n);
      for (let i = 0; i < n; i++) inp[i] = Math.round(f[i] * 32767);
    } else {
      inp.fill(0);
    }
    const now = Math.round((currentFrame / sampleRate) * 1000);
    this.x.sim_keys(this.keys, now);
    if (this.knob) { this.x.sim_knob(this.knob, now); this.knob = 0; }
    this.x.sim_audio(n);
    const o = new Int16Array(this.mem, this.outP, 2 * n);
    for (let i = 0; i < n; i++) {
      out[0][i] = o[2 * i] / 32768;
      if (out[1]) out[1][i] = o[2 * i + 1] / 32768;
    }
    if (now >= this.nextFrame) {
      this.nextFrame = now + FRAME_MS;
      if (this.x.sim_frame(now)) {
        const px = new Uint8ClampedArray(this.mem, this.scrP, 240 * 240 * 4).slice();
        this.port.postMessage({ type: 'screen', px }, [px.buffer]);
      }
    }
    return true;
  }
}

registerProcessor('pendel', PendelProcessor);
