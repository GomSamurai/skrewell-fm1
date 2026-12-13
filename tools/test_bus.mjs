// SPDX-License-Identifier: GPL-3.0-only
// H3: the four tracks sum well over full scale before the rack, so the delay and reverb used to record a
// clipped signal. skr_fx_bus_limit (and its JS mirror) trims the bus only while it is hot.
// The test proves it from both sides: a hot mix really goes over 32767 at the bus, and the output still
// comes out in range and loud; a normal mix never triggers the limiter.
import assert from 'node:assert/strict';
import { SkrewellEngine } from '../web/skrewell-engine.js';

function range(buf) {
  let peak = 0, sumSq = 0;
  const n = buf.length / 2;
  for (let i = 0; i < buf.length; i++) {
    const a = Math.abs(buf[i]);
    if (a > peak) peak = a;
  }
  for (let i = 0; i < n; i++) { const l = buf[2 * i]; sumSq += l * l; }
  return { peak, rms: Math.sqrt(sumSq / n) };
}

const buf = new Int32Array(44100 * 2);

// ---- 1. a quiet, default mix never reaches the limiter
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  buf.fill(0); eng.renderInt32(buf, 22050);
  assert.ok(eng.fx.busPeak <= 32767, `default mix should not need limiting (pre-limit peak ${eng.fx.busPeak})`);
  const r = range(buf);
  assert.ok(r.peak <= 32767, 'output in range');
  console.log(`Bus: quiet mix pre-limit peak ${eng.fx.busPeak}, out peak ${r.peak}`);
}

// ---- 2. the limiter itself: a 40 000-peak bus comes out in range, and quiet material passes untouched
{
  const eng = new SkrewellEngine();
  const n = 1024, hot = new Int32Array(n * 2);
  for (let i = 0; i < n; i++) {
    const v = Math.round(40000 * Math.sin((2 * Math.PI * i) / 32));
    hot[2 * i] = v; hot[2 * i + 1] = -v;
  }
  eng.fx.busEnvQ15 = 0;
  eng.busLimit(hot, n);
  let peak = 0;
  for (let i = 0; i < hot.length; i++) peak = Math.max(peak, Math.abs(hot[i]));
  assert.ok(eng.fx.busPeak > 39000, `the pre-limit peak must be seen (got ${eng.fx.busPeak})`);
  assert.ok(peak <= 32767, `the limited bus must stay in range (peak ${peak})`);
  assert.ok(peak > 28000, `the limiter must not crush the signal (peak ${peak})`);

  const quiet = new Int32Array(n * 2).fill(8000);
  const before = quiet[10];
  eng.fx.busEnvQ15 = 0;
  eng.busLimit(quiet, n);
  assert.equal(quiet[10], before, 'material below the ceiling must pass untouched');
  console.log(`Bus: 40 000-peak bus -> out peak ${peak}; quiet material untouched`);
}

console.log('ALL BUS-LIMITER (H3) CHECKS PASSED');
