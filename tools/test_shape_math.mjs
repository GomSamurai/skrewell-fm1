// SPDX-License-Identifier: GPL-3.0-only
// Specification test for the SHAPE engine: the same formulas as skr_render_shape() in skrewell_dsp.c,
// evaluated with exact math, to prove that each parameter set draws the figure it promises in the XY
// visualizer (which plots L against R over one 32-point scope ring = 256 samples).
import assert from 'node:assert/strict';

const TAU = Math.PI * 2;
const LOBE = [0, 6, 4, 5, 3];              // circle, hexagon, rhombus, star, triangle
const DEPTH = [0, 5200, 9000, 12000, 7000];
const LAX = [1, 3, 5], LAY = [2, 2, 4];

// the C runs one revolution per 32 samples x 8 frames = 256 frames -> 44100/256 = 172.27 Hz
const SHAPE_INC = 1 << 24;
const revHz = (SHAPE_INC / 4294967296) * 44100;
assert.ok(Math.abs(revHz - 172.27) < 0.05, `the ring must hold exactly one revolution (${revHz.toFixed(2)} Hz)`);
const N = 512;                              // samples over one revolution, for the measurement

function figure(shape, size = 900, ampToQ15 = (a) => 8192 + a * 24) {
  const out = [];
  const sizeQ15 = ampToQ15(size);
  for (let i = 0; i < N; i++) {
    const th = (i / N) * TAU;
    let l, r;
    if (shape < 5) {
      let ct = Math.cos(th), st = Math.sin(th);
      const d = DEPTH[shape];
      if (d) {
        const k = LOBE[shape];
        const rad = 32767 + (d * Math.sin(k * th)) / 32767;   // same shape as the fixed-point code
        ct *= rad / 32767;
        st *= rad / 32767;
      }
      l = ct; r = st;
    } else {
      l = Math.sin(LAX[shape - 5] * th);
      r = Math.sin(LAY[shape - 5] * th);
    }
    out.push([l * sizeQ15 / 32767, r * sizeQ15 / 32767]);
  }
  return out;
}

function radiusStats(pts) {
  const rs = pts.map(([l, r]) => Math.hypot(l, r));
  const mean = rs.reduce((a, b) => a + b, 0) / rs.length;
  const dev = Math.sqrt(rs.reduce((a, b) => a + (b - mean) ** 2, 0) / rs.length);
  return { mean, rel: dev / mean };
}

function countPeaks(pts) {                 // radial maxima over one revolution
  const rs = pts.map(([l, r]) => Math.hypot(l, r));
  let n = 0;
  for (let i = 0; i < rs.length; i++) {
    const a = rs[(i - 1 + rs.length) % rs.length], b = rs[i], c = rs[(i + 1) % rs.length];
    if (b > a && b >= c) n++;
  }
  return n;
}

function zeroCrossings(xs) {
  let n = 0;
  for (let i = 0; i < xs.length; i++) {
    const a = xs[i], b = xs[(i + 1) % xs.length];
    if ((a < 0 && b >= 0) || (a >= 0 && b < 0)) n++;
  }
  return n;
}

// ---- the circle is a circle: constant radius
{
  const p = figure(0);
  const st = radiusStats(p);
  assert.ok(st.rel < 0.01, `CIRCLE radius must be constant (relative deviation ${(st.rel * 100).toFixed(2)} %)`);
  console.log(`CIRCLE: radius ${st.mean.toFixed(0)} Q15, deviation ${(st.rel * 100).toFixed(2)} %`);
}

// ---- polygons and star: the number of radial lobes is the figure's point count
for (const [shape, name, lobes] of [[1, 'HEXAGON', 6], [2, 'RHOMBUS', 4], [3, 'STAR', 5], [4, 'TRIANG', 3]]) {
  const peaks = countPeaks(figure(shape));
  assert.equal(peaks, lobes, `${name} must have ${lobes} lobes, got ${peaks}`);
  console.log(`${name}: ${peaks} lobes`);
}

// ---- Lissajous: the ratio of zero crossings is the frequency ratio
for (const [shape, name, a, b] of [[5, 'LISSAJ', 1, 2], [6, 'LISS32', 3, 2], [7, 'ORBIT54', 5, 4]]) {
  const p = figure(shape);
  const zl = zeroCrossings(p.map(([l]) => l));
  const zr = zeroCrossings(p.map(([, r]) => r));
  assert.equal(zl, a * 2, `${name}: L must cross zero ${a * 2} times, got ${zl}`);
  assert.equal(zr, b * 2, `${name}: R must cross zero ${b * 2} times, got ${zr}`);
  console.log(`${name}: L ${zl} / R ${zr} zero crossings (ratio ${a}:${b})`);
}

// ---- and the ENGINE draws it: load CIRCLE and measure the radius of the scope ring it leaves behind
{
  const { SkrewellEngine } = await import('../web/skrewell-engine.js');
  const ringStats = (eng) => {
    const rs = [];
    for (let i = 0; i < 32; i++) rs.push(Math.hypot(eng.scopeRingX[i][0], eng.scopeRingY[i][0]));
    const mean = rs.reduce((a, b) => a + b, 0) / rs.length;
    const dev = Math.sqrt(rs.reduce((a, b) => a + (b - mean) ** 2, 0) / rs.length);
    return { mean, rel: mean > 0 ? dev / mean : 0 };
  };
  const render40 = (eng) => {
    const buf = new Int32Array(256 * 2);
    for (let i = 0; i < 40; i++) { buf.fill(0); eng.renderInt32(buf, 256); }
  };

  const eng = new SkrewellEngine();
  eng.loadPreset(24);                       // CIRCLE
  render40(eng);
  const circle = ringStats(eng);
  assert.ok(circle.mean > 1000, `the circle must have a visible radius (got ${circle.mean.toFixed(0)})`);
  assert.ok(circle.rel < 0.12, `the engine's ring must be circular (relative deviation ${(100 * circle.rel).toFixed(1)} %)`);
  console.log(`ENGINE CIRCLE: radius ${circle.mean.toFixed(0)}, deviation ${(100 * circle.rel).toFixed(1)} %`);

  // ---- the macros are the point: opening CUT must deepen the figure (a preset is a starting point)
  const t1 = new SkrewellEngine();
  t1.loadPreset(28);                        // TRIANG: CUT 650 already gives a lobed figure
  render40(t1);
  const soft = ringStats(t1);
  t1.patch.macroCutoff = 900;               // push the CUT bar toward its maximum
  render40(t1);
  const deep = ringStats(t1);
  assert.ok(deep.rel > soft.rel * 1.2,
    `CUT must open the figure (soft ${(100 * soft.rel).toFixed(1)} % -> deep ${(100 * deep.rel).toFixed(1)} %)`);
  console.log(`ENGINE CUT: ${(100 * soft.rel).toFixed(1)} % -> ${(100 * deep.rel).toFixed(1)} %`);

  // ---- moving DEL must change the figure too (lobes), so the ring no longer matches
  const h = new SkrewellEngine();
  h.loadPreset(25);                         // HEXAGON: TIME 320 -> 6 lobes
  render40(h);
  const six = ringStats(h);
  h.patch.macroDelay = 0;                   // collapse the TIME bar: fewer lobes
  render40(h);
  const three = ringStats(h);
  assert.ok(Math.abs(three.rel - six.rel) > 0.04,
    `DEL must change the figure (rel ${(100 * six.rel).toFixed(1)} % vs ${(100 * three.rel).toFixed(1)} %)`);
  console.log(`ENGINE DEL: ${(100 * six.rel).toFixed(1)} % vs ${(100 * three.rel).toFixed(1)} %`);
}

console.log('ALL SHAPE-MATH CHECKS PASSED');
