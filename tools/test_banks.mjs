// SPDX-License-Identifier: GPL-3.0-only
// Regression test for M-06: the generative tools must stay inside the length they are generating.
// Randomizing a 16-step lane used to clear that lane's bits in steps 16..63 — i.e. banks B/C/D — so a
// pattern you had written and then shortened was silently destroyed. Same for Euclid and genTrack.
import assert from 'node:assert/strict';
import {
  SkrewellEngine, DRM_BIT_BD, DRM_BIT_SD, STEP_BASS_ACT, STEP_LEAD_ACT,
} from '../web/skrewell-engine.js';

const B = 20;   // a step that lives in bank B (16..31)

// ---- 1. randomizing a 16-step drum lane leaves bank B untouched
{
  const eng = new SkrewellEngine();
  eng.mod.drmLen[0] = 16;
  eng.mod.drumSteps[B] = DRM_BIT_BD | DRM_BIT_SD;
  eng.randDrumLane(0, 55);
  assert.equal(eng.mod.drumSteps[B], DRM_BIT_BD | DRM_BIT_SD, 'bank B must survive a lane randomize');
  let inWindow = 0;
  for (let i = 0; i < 16; i++) if (eng.mod.drumSteps[i] & DRM_BIT_BD) inWindow++;
  assert.ok(inWindow >= 1, 'the 16-step window must actually be regenerated');
}

// ---- 2. generating the SKRW track on a 16-step length keeps bank B
{
  const eng = new SkrewellEngine();
  eng.mod.trkLen[0] = 16;
  eng.mod.steps[B].active = 1;
  eng.mod.steps[B].noteOffset = 7;
  eng.genTrack(0);
  assert.equal(eng.mod.steps[B].active, 1, 'bank B step keeps its note');
  assert.equal(eng.mod.steps[B].noteOffset, 7);
}

// ---- 3. bass and lead too, through the "all tracks" generator
{
  const eng = new SkrewellEngine();
  eng.mod.trkLen[2] = 16; eng.mod.trkLen[3] = 16;
  eng.mod.bassSteps[B].flags = STEP_BASS_ACT;
  eng.mod.leadSteps[B].flags = STEP_LEAD_ACT;
  eng.genTrack(4);
  assert.equal(eng.mod.bassSteps[B].flags, STEP_BASS_ACT, 'bass bank B survives');
  assert.equal(eng.mod.leadSteps[B].flags, STEP_LEAD_ACT, 'lead bank B survives');
}

// ---- 4. a Euclidean applied to a 16-step lane writes E(4,16) and leaves bank B alone
{
  const eng = new SkrewellEngine();
  eng.mod.eucl[0].steps = 16; eng.mod.eucl[0].pulses = 4; eng.mod.eucl[0].rot = 0;
  eng.mod.drumSteps[B] = DRM_BIT_BD;
  eng.applyEuclid(0);
  assert.equal(eng.mod.drumSteps[B], DRM_BIT_BD, 'bank B survives a Euclidean apply');
  let hits = 0;
  for (let i = 0; i < 16; i++) if (eng.mod.drumSteps[i] & DRM_BIT_BD) hits++;
  assert.equal(hits, 4, `E(4,16) must place 4 kicks, got ${hits}`);
}

console.log('ALL BANK-SCOPE (M-06) CHECKS PASSED');
