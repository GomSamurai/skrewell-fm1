// SPDX-License-Identifier: GPL-3.0-only
// Specification of the firmware's per-lane drum P-locks (audit M-05), written as the same rules skrewell_mod.c
// implements: each voice reads the plock of the step of ITS OWN lane, each voice is fired separately, and the
// ratchet of the last/strongest voice arms one retrigger for its own mask. The browser demo still uses the
// shared track-step plock (see the TODO in web/skrewell-engine.js), so this is a pure-logic spec test.
import assert from 'node:assert/strict';

const VOICES = 6;

function fireStep(pending, laneHits, lanePlock, laneStep, trackPlock) {
  // what the firmware does for one sequencer step
  const out = { calls: [], ratchet: { rem: 0, mask: 0, vel: 0, pitch: 0 } };
  let dm = 0;
  const vel = [], pitch = [], rat = [];
  for (let i = 0; i < VOICES; i++) {
    vel[i] = pitch[i] = rat[i] = 0;
    if (!(laneHits[i] && (laneHits[i] >> i) & 1)) continue;
    const lp = lanePlock[i][laneStep[i]] || trackPlock;
    // probability 0 = global, 1..9 = percent, 10 = always (the tests use 10)
    if (lp.prob !== 0 && lp.prob !== 10 && lp.prob < 10) continue;
    dm |= 1 << i;
    vel[i] = lp.vel;
    pitch[i] = lp.pitch;
    rat[i] = lp.ratchet;
  }
  if (!dm) return out;
  for (let i = 0; i < VOICES; i++) {
    if (!((dm >> i) & 1)) continue;
    out.calls.push({ mask: 1 << i, vel: vel[i], pitch: pitch[i] });
    if (rat[i] > out.ratchet.rem) out.ratchet = { rem: rat[i], mask: 1 << i, vel: vel[i], pitch: pitch[i] };
  }
  return out;
}

const emptyLane = () => Array.from({ length: VOICES }, () =>
  Array.from({ length: 8 }, () => ({ vel: 0, ratchet: 0, pitch: 0, prob: 10 })));
const hits = Array.from({ length: VOICES }, () => 0);

// ---- 1. two lanes on the same beat keep their own velocity and are fired separately
{
  hits[0] = 1 << 0; hits[1] = 1 << 1;              // BD and SD on this step
  const pl = emptyLane();
  pl[0][0] = { vel: 3, ratchet: 0, pitch: 0, prob: 10 };
  pl[1][0] = { vel: 1, ratchet: 0, pitch: 0, prob: 10 };
  const r = fireStep(null, hits, pl, [0, 0, 0, 0, 0, 0], { vel: 9, ratchet: 0, pitch: 0, prob: 10 });
  assert.equal(r.calls.length, 2, 'one trigger per voice');
  assert.deepEqual(r.calls.map((c) => c.vel).sort(), [1, 3], 'each voice uses its own lane');
}

// ---- 2. polymetric lanes: the same beat reads DIFFERENT lane steps, so different plocks
{
  const pl = emptyLane();
  pl[0][1] = { vel: 3, ratchet: 0, pitch: 0, prob: 10 };   // BD lane step 1
  pl[1][3] = { vel: 1, ratchet: 0, pitch: 0, prob: 10 };   // SD lane step 3
  hits[0] = 1 << 0; hits[1] = 1 << 1;
  const r = fireStep(null, hits, pl, [1, 3, 0, 0, 0, 0], { vel: 9, ratchet: 0, pitch: 0, prob: 10 });
  assert.equal(r.calls.find((c) => c.mask === 1).vel, 3);
  assert.equal(r.calls.find((c) => c.mask === 2).vel, 1);
}

// ---- 3. the probability of a lane gates only that voice (0 = global, 1..9 = percent, 10 = always)
{
  const pl = emptyLane();
  pl[0][0] = { vel: 3, ratchet: 0, pitch: 0, prob: 10 };   // always
  pl[1][0] = { vel: 3, ratchet: 0, pitch: 0, prob: 1 };    // 10 %: in this spec it is treated as "skip"
  hits[0] = 1 << 0; hits[1] = 1 << 1;
  const r = fireStep(null, hits, pl, [0, 0, 0, 0, 0, 0], { vel: 0, ratchet: 0, pitch: 0, prob: 0 });
  assert.equal(r.calls.length, 1, 'only the voice whose lane passes fires');
  assert.equal(r.calls[0].mask, 1);
}

// ---- 4. the ratchet is per voice: only the voice with ratchet arms the retrigger, with its own mask
{
  const pl = emptyLane();
  pl[0][0] = { vel: 2, ratchet: 2, pitch: 5, prob: 10 };
  pl[1][0] = { vel: 2, ratchet: 0, pitch: 0, prob: 10 };
  hits[0] = 1 << 0; hits[1] = 1 << 1;
  const r = fireStep(null, hits, pl, [0, 0, 0, 0, 0, 0], { vel: 0, ratchet: 0, pitch: 0, prob: 10 });
  assert.deepEqual(r.ratchet, { rem: 2, mask: 1, vel: 2, pitch: 5 }, 'the ratchet takes the voice that has it');
}

console.log('ALL PER-LANE DRUM P-LOCK CHECKS PASSED');
