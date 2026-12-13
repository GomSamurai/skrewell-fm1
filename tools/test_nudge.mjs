// SPDX-License-Identifier: GPL-3.0-only
// Drum microtiming: a per-step delay (1/24 of a step) that can only be LATE, because the sequencer fires on
// 256-frame block boundaries. Same logic as skrewell_mod.c (fire_drums + drum_pend_*).
import assert from 'node:assert/strict';
import { SkrewellEngine, DRM_BIT_BD } from '../web/skrewell-engine.js';

function freshEngine(nudge) {
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  eng.mod.trackMuteMask = 0x0D;          // keep only DRUM
  eng.mod.seqPlaying = true;
  eng.mod.seqEnabled = true;
  eng.mod.patLen = 16;
  eng.mod.drumSteps.fill(0);
  eng.mod.drumPlock.forEach((p) => { p.prob = 0; p.vel = 0; p.pitch = 0; p.ratchet = 0; });
  eng.mod.drumSteps[1] = DRM_BIT_BD;     // one kick on step 1 (a fresh engine starts at step 1)
  eng.mod.drmNudge[1] = nudge;
  eng.fx.revMix = 0; eng.fx.delayMix = 0; eng.fx.chorusMix = 0; eng.fx.masterGlue = 0;
  return eng;
}

const STEP = 5512;                        // a 1/16 at 120 BPM
const buf = new Int32Array(STEP * 2);

// ---- 1. on the grid: the kick fires with the step
{
  const eng = freshEngine(0);
  buf.fill(0); eng.renderInt32(buf, STEP);
  assert.ok(eng.drums.bdEnvQ24 > 0, 'a step with no nudge must fire immediately');
}

// ---- 2. half a step late: the hit is scheduled, not fired, at the step boundary
{
  const eng = freshEngine(12);            // 12/24 = half a step = 2756 samples
  buf.fill(0); eng.renderInt32(buf, STEP);
  assert.equal(eng.drums.bdEnvQ24, 0, 'a delayed hit must not fire with the step');
  assert.ok(eng.mod.drumPendLeft > 0, 'a delayed hit must be scheduled');

  buf.fill(0); eng.renderInt32(buf, 256);  // one more block is not enough (2756 - 256 still > 0)
  assert.equal(eng.drums.bdEnvQ24, 0, 'still waiting');

  for (let i = 0; i < 12 && eng.drums.bdEnvQ24 === 0; i++) eng.renderInt32(buf, 256);
  assert.ok(eng.drums.bdEnvQ24 > 0, 'the delayed hit must fire about half a step later');
  assert.equal(eng.mod.drumPendLeft, 0, 'once fired, nothing is pending');
}

// ---- 3. a nudge of a full step is capped: the delay must stay below one step, so it fires on the grid
{
  const eng = freshEngine(24);            // 24/24 = a full step: not a valid delay
  buf.fill(0); eng.renderInt32(buf, STEP);
  assert.ok(eng.drums.bdEnvQ24 > 0, 'a full-step nudge must be capped to the on-grid path, not skipped');
  assert.equal(eng.mod.drumPendLeft, 0, 'nothing may stay scheduled');
}

console.log('ALL DRUM-MICROTIMING CHECKS PASSED');
