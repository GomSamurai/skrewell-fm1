// SPDX-License-Identifier: GPL-3.0-only
// Macro motion: record the four macros into the pattern steps and have the loop play the gesture back.
// The firmware captures in the main loop and applies in the audio ISR; the JS mirror does the same thing
// in modTick, which is what this test exercises.
import assert from 'node:assert/strict';
import { SkrewellEngine } from '../web/skrewell-engine.js';

const buf = new Int32Array(256 * 2);

// ---- 1. recording writes the macros into the step that is sounding and arms playback
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  for (let s = 0; s < 16; s++) {
    eng.mod.seqStep = s;
    eng.patch.pitchM = 100 + s * 10;
    eng.patch.cutM   = 900 - s * 10;
    eng.patch.delM   = 500;
    eng.patch.flow   = 200 + s * 5;
    eng.recordMotion();
  }
  assert.equal(eng.mod.motionOn, 0x0F, 'recording arms all four macros');
  assert.equal(eng.mod.motion[0][0], 100);
  assert.equal(eng.mod.motion[0][15], 250);
  assert.equal(eng.mod.motion[1][0], 900);
  assert.equal(eng.mod.motion[3][15], 275);
}

// ---- 2. playback: the loop puts the recorded value back into the patch at every step
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  for (let s = 0; s < 16; s++) {
    eng.mod.motion[0][s] = 10 * s;
    eng.mod.motion[1][s] = 1000 - 10 * s;
    eng.mod.motion[2][s] = 400 + s;
    eng.mod.motion[3][s] = 300 + s;
  }
  eng.mod.motionOn = 0x0F;
  eng.mod.seqPlaying = true;
  eng.mod.patLen = 16;

  // run until the sequencer reaches step 5, then check the macros are the step-5 values
  for (let guard = 0; guard < 400 && eng.mod.seqStep !== 5; guard++) {
    eng.renderInt32(buf, 256);
  }
  assert.equal(eng.mod.seqStep, 5, 'the sequencer must reach step 5');
  assert.equal(eng.patch.pitchM, 50, 'PITCH follows the recorded step');
  assert.equal(eng.patch.cutM, 950, 'CUT follows the recorded step');
  assert.equal(eng.patch.delM, 405, 'DEL follows the recorded step');
  assert.equal(eng.patch.flow, 305, 'FLOW follows the recorded step');
}

// ---- 3. a macro with playback off keeps the knob value (the mask is per macro)
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  eng.mod.motion[1][3] = 999;
  eng.mod.motionOn = 0x01;           // only PITCH is driven by motion
  eng.mod.seqPlaying = true;
  eng.mod.patLen = 16;
  eng.patch.cutM = 321;
  for (let guard = 0; guard < 400 && eng.mod.seqStep !== 3; guard++) {
    eng.renderInt32(buf, 256);
  }
  assert.equal(eng.mod.seqStep, 3);
  assert.equal(eng.patch.cutM, 321, 'CUT must keep the knob value when its motion bit is off');
}

console.log('ALL MACRO-MOTION CHECKS PASSED');
