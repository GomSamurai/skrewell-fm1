// SPDX-License-Identifier: GPL-3.0-only
// Combinable live FX: one exclusive core (stutter/freeze/reverse/tape) chosen by priority plus colour bits
// that add on top. Same contract as skrewell_fx.c (LFX_* mask, skr_fx_live_core).
import assert from 'node:assert/strict';
import {
  SkrewellEngine, liveCore,
  FX_LIVE_OFF, FX_LIVE_STUT_4, FX_LIVE_STUT_16, FX_LIVE_STUT_32,
  FX_LIVE_FREEZE, FX_LIVE_REVERSE, FX_LIVE_TAPE_STOP,
  LFX_STUT4, LFX_STUT16, LFX_STUT32, LFX_FREEZE, LFX_REVERSE, LFX_TAPE,
  LFX_CRUSH, LFX_CHOP, LFX_RING, LFX_LPF, LFX_HPF, LFX_PUMP,
} from '../web/skrewell-engine.js';

// ---- 1. the core is exclusive and chosen by priority; the colours never change it
assert.equal(liveCore(0), FX_LIVE_OFF);
assert.equal(liveCore(LFX_CRUSH | LFX_CHOP), FX_LIVE_OFF, 'colours alone do not start a core');
assert.equal(liveCore(LFX_STUT4), FX_LIVE_STUT_4);
assert.equal(liveCore(LFX_STUT16), FX_LIVE_STUT_16);
assert.equal(liveCore(LFX_STUT32), FX_LIVE_STUT_32);
assert.equal(liveCore(LFX_STUT32 | LFX_CRUSH), FX_LIVE_STUT_32, 'a colour keeps the core');
assert.equal(liveCore(LFX_STUT32 | LFX_FREEZE), FX_LIVE_FREEZE, 'freeze beats stutter');
assert.equal(liveCore(LFX_FREEZE | LFX_REVERSE), FX_LIVE_FREEZE, 'freeze beats reverse');
assert.equal(liveCore(LFX_TAPE | LFX_FREEZE | LFX_STUT4), FX_LIVE_TAPE_STOP, 'tape stop wins');
assert.equal(liveCore(LFX_REVERSE | LFX_STUT16), FX_LIVE_REVERSE, 'reverse beats stutter');

// ---- 2. crush quantises the bus
function makeEngine(mask) {
  const eng = new SkrewellEngine();
  eng.fx.drive = 0; eng.fx.fold = 0; eng.fx.shimmer = 0; eng.fx.crush = 0;
  eng.fx.tilt = 512; eng.fx.modTilt = 0;
  eng.fx.chorusMix = 0; eng.fx.gateMode = 0; eng.fx.autopan = 0;
  eng.fx.delayMix = 0; eng.fx.revMix = 0; eng.fx.masterGlue = 0;
  eng.fx.perfFlags = 0;
  eng.fx.liveMask = mask;
  return eng;
}

function ramp(n) {
  const buf = new Int32Array(n * 2);
  for (let i = 0; i < n; i++) {
    const v = ((i * 251) % 30000) - 15000;
    buf[2 * i] = v; buf[2 * i + 1] = v;
  }
  return buf;
}

{
  const eng = makeEngine(LFX_CRUSH);
  const buf = ramp(256);
  eng.fxProcess(buf, 256);
  let quantised = 0;
  for (let i = 0; i < 256; i++) if (buf[2 * i] % 2048 === 0) quantised++;
  assert.equal(quantised, 256, 'every sample must be on a 2048 grid (crush to 11 bits cleared)');
  assert.ok(buf.some((v) => v !== 0), 'the crush must not silence the bus');
}

// ---- 3. the requested combo: stutter 32 + 8-bit, together
{
  const eng = makeEngine(0);
  // the stutter replays the slice that lies *before* its anchor, so fill the ring first: the first slice
  // it replays after engaging is pre-engagement audio, and from then on it loops what it recorded
  eng.fxProcess(ramp(8192), 8192);
  eng.fx.liveMask = LFX_STUT32 | LFX_CRUSH;
  const n = 12000;
  const buf = ramp(n);
  eng.fxProcess(buf, n);
  let quantised = 0, nonzero = 0;
  const from = n - 2048;                       // the last stretch is fully inside the engaged loop
  for (let i = from; i < n; i++) {
    if (buf[2 * i] % 2048 === 0) quantised++;
    if (buf[2 * i] !== 0) nonzero++;
  }
  assert.equal(quantised, 2048, 'the stutter records the crushed signal, so its replay is quantised too');
  assert.ok(nonzero > 512, 'the stutter loop must carry audio, not silence');
}

// ---- 4. chop gates the bus roughly in half, and it works alone (no core needed)
{
  const eng = makeEngine(LFX_CHOP);
  const n = 22050;
  const buf = ramp(n);
  eng.fxProcess(buf, n);
  let zeros = 0;
  for (let i = 0; i < n; i++) if (buf[2 * i] === 0) zeros++;
  const duty = zeros / n;
  assert.ok(Math.abs(duty - 0.5) < 0.05, `chop should be near 50 % duty, got ${(duty * 100).toFixed(1)} %`);
}

// ---- 5. ring is a full-band modulation: it changes sign and keeps the level
{
  const eng = makeEngine(LFX_RING);
  const n = 4000;
  const buf = new Int32Array(n * 2);
  for (let i = 0; i < n; i++) { buf[2 * i] = 12000; buf[2 * i + 1] = 12000; }  // DC in
  eng.fxProcess(buf, n);
  let pos = 0, neg = 0;
  for (let i = 0; i < n; i++) { if (buf[2 * i] > 0) pos++; else if (buf[2 * i] < 0) neg++; }
  assert.ok(pos > 100 && neg > 100, `ring must swing both ways (pos ${pos}, neg ${neg})`);
}

// ---- 6. a colour alone does not engage a core, and LPF/HPF tint without a core
{
  const eng = makeEngine(LFX_LPF);
  assert.equal(eng.fx.liveMask & (LFX_STUT4 | LFX_FREEZE | LFX_REVERSE | LFX_TAPE), 0);
  const buf = ramp(512);
  eng.fxProcess(buf, 512);
  assert.ok(buf.some((v) => v !== 0));
}

// ---- 7. pump is an amplitude LFO: the level ducks to ~0.6 and comes back to unity
{
  const eng = makeEngine(LFX_PUMP);
  const n = 8000;
  const buf = new Int32Array(n * 2);
  for (let i = 0; i < n; i++) { buf[2 * i] = 20000; buf[2 * i + 1] = 20000; }
  eng.fxProcess(buf, n);
  let mn = 1e9, mx = 0;
  for (let i = 0; i < n; i++) { const a = Math.abs(buf[2 * i]); if (a < mn) mn = a; if (a > mx) mx = a; }
  const ratio = mn / mx;
  assert.ok(ratio > 0.5 && ratio < 0.7, `pump must duck to ~0.6 (got ${ratio.toFixed(2)})`);
  assert.ok(mx > 19000, 'pump must keep the level near unity at its peak');
}

console.log('ALL LIVE-FX (combinable) CHECKS PASSED');
