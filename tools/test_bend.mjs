// SPDX-License-Identifier: GPL-3.0-only
// Golden test for the MIDI pitch bend: the Q16 multiplier is the same polynomial as skrewell_synth.c
// (syn_apply_bend / skr_synth_set_bend), and the engine must actually move the pitch by it.
import assert from 'node:assert/strict';
import { SkrewellEngine, bendQ16For } from '../web/skrewell-engine.js';

// ---- 1. the polynomial is a faithful 2^(st/12) over the whole bend range
{
  let worst = 0;
  for (let st = -8192; st <= 8192; st += 128) {
    const f = bendQ16For(st) / 65536;
    const exact = Math.pow(2, (st / 4096) / 12);
    const cents = 1200 * Math.log2(f / exact);
    if (Math.abs(cents) > Math.abs(worst)) worst = cents;
  }
  assert.ok(Math.abs(worst) < 1.5, `bend error ${worst.toFixed(2)} cents (want < 1.5)`);
  assert.equal(bendQ16For(0), 65536, 'no bend is unity gain');
  assert.equal(bendQ16For(99999), bendQ16For(8192), 'bend is clamped, not wrapped');
  assert.equal(bendQ16For(-99999), bendQ16For(-8192));
  console.log(`Bend: worst error ${worst.toFixed(2)} cents over +-2 semitones`);
}

// ---- 2. the engine moves an actual note: +2 st must shorten the period by 1/1.1225.
// Autocorrelation, not zero crossings: with a resonant filter and a sub oscillator the ZCR measures the
// harmonics, not the pitch.
function period(buf, fs = 44100, minHz = 140, maxHz = 400) {
  const n = buf.length / 2;
  const lo = Math.floor(fs / maxHz), hi = Math.ceil(fs / minHz);
  let bestLag = lo, bestVal = -2;
  for (let lag = lo; lag <= hi; lag++) {
    let s = 0, e1 = 0, e2 = 0;
    for (let i = 0; i + lag < n; i++) {
      const a = buf[2 * i], b = buf[2 * (i + lag)];
      s += a * b; e1 += a * a; e2 += b * b;
    }
    const v = s / Math.sqrt(e1 * e2 + 1);
    if (v > bestVal) { bestVal = v; bestLag = lag; }
  }
  return bestLag;
}
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  eng.mod.trackMuteMask = 0x07;      // keep only LEAD (bit 3)
  eng.fx.revMix = 0; eng.fx.delayMix = 0; eng.fx.chorusMix = 0; eng.fx.masterGlue = 0;
  eng.synth.leadWave = 0;            // supersaw
  eng.synth.leadDet = 0;             // no detune: a clean period to measure
  eng.synth.leadCut = 1023; eng.synth.leadRes = 0;
  const buf = new Int32Array(22050 * 2);

  eng.synth.bendQ16 = 65536;
  eng.trigLead(57, 0, 0);            // A3
  buf.fill(0); eng.renderInt32(buf, 22050);
  const flat = period(buf);

  eng.synth.bendQ16 = bendQ16For(8192);    // +2 semitones
  eng.trigLead(57, 0, 0);
  buf.fill(0); eng.renderInt32(buf, 22050);
  const up = period(buf);

  const ratio = flat / Math.max(1, up);   // a shorter period is a higher pitch
  assert.ok(flat > 40 && up > 40, `the test note must be pitched (periods ${flat}, ${up})`);
  assert.ok(ratio > 1.09 && ratio < 1.16, `+2 st must raise the pitch ~12.2 %, got ${((ratio - 1) * 100).toFixed(1)} %`);
  console.log(`Bend: period ${flat} -> ${up} samples (+${((ratio - 1) * 100).toFixed(1)} % pitch)`);
}

console.log('ALL PITCH-BEND CHECKS PASSED');
