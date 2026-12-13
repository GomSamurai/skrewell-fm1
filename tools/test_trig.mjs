// SPDX-License-Identifier: GPL-3.0-only
// Golden test for per-step trig conditions (the P-lock PROB field doubles as the selector).
// Unit tests for the shared gate, plus one end-to-end check: a FILL step must stay silent until the
// momentary fill is held. The C mirror is skrewell_mod.c (step_gate_ok).
import assert from 'node:assert/strict';
import { SkrewellEngine, condGate, DRM_BIT_BD } from '../web/skrewell-engine.js';

// ---- 1. 1:2 / 1:4 / 1:8 play on the first loop of every N
assert.equal(condGate(11, 0, false, 0), true, '1:2 plays on cycle 0');
assert.equal(condGate(11, 0, false, 1), false, '1:2 is silent on cycle 1');
assert.equal(condGate(11, 0, false, 2), true, '1:2 plays on cycle 2');
assert.equal(condGate(12, 0, false, 3), false, '1:4 is silent on cycle 3');
assert.equal(condGate(12, 0, false, 4), true, '1:4 plays on cycle 4');
assert.equal(condGate(13, 0, false, 4), false, '1:8 is silent on cycle 4');
assert.equal(condGate(13, 0, false, 8), true, '1:8 plays on cycle 8');

// ---- 2. PRE / NEI look at the previous step of the same track
assert.equal(condGate(14, 1, false, 0), true, 'PRE fires after a hit');
assert.equal(condGate(14, 0, false, 0), false, 'PRE stays silent after a rest');
assert.equal(condGate(15, 0, false, 0), true, 'NEI is the gap step');
assert.equal(condGate(15, 1, false, 0), false, 'NEI stays silent after a hit');

// ---- 3. FILL follows the momentary fill, and probability codes are not conditions
assert.equal(condGate(16, 0, false, 0), false, 'FILL is silent without the fill');
assert.equal(condGate(16, 0, true, 0), true, 'FILL sounds with the fill held');
for (let p = 0; p <= 10; p++) assert.equal(condGate(p, 0, false, 0), true, `code ${p} is probability, not a condition`);

// ---- 4. end to end: a FILL step is silent until the fill is held
function rms(buf) {
  let s = 0;
  for (let i = 0; i < buf.length; i++) s += buf[i] * buf[i];
  return Math.sqrt(s / (buf.length / 2));
}
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  eng.mod.trackMuteMask = 0x0D;          // keep only DRUM (bit 1)
  eng.mod.seqPlaying = true;
  eng.mod.seqEnabled = true;
  eng.mod.patLen = 16;
  eng.mod.drumSteps.fill(0);
  eng.mod.drumPlock.forEach((p) => { p.prob = 0; p.vel = 0; p.pitch = 0; p.ratchet = 0; });
  eng.mod.drumSteps[0] = DRM_BIT_BD;     // one kick on step 0
  eng.mod.drumPlock[0].prob = 16;        // ... that only plays on a FILL
  eng.fx.revMix = 0; eng.fx.delayMix = 0; eng.fx.chorusMix = 0; eng.fx.masterGlue = 0;
  const buf = new Int32Array(22050 * 2);

  eng.mod.fillActive = false;
  buf.fill(0); eng.renderInt32(buf, 22050);
  const silent = rms(buf);

  eng.mod.fillActive = true;
  buf.fill(0); eng.renderInt32(buf, 22050);
  const fill = rms(buf);

  assert.ok(silent < 20, `a FILL kick must stay silent without the fill (rms ${silent.toFixed(1)})`);
  assert.ok(fill > 200, `a FILL kick must sound with the fill held (rms ${fill.toFixed(1)})`);
  console.log(`Trigs: FILL step rms ${silent.toFixed(1)} -> ${fill.toFixed(1)} with the fill held`);
}

console.log('ALL TRIG-CONDITION CHECKS PASSED');
