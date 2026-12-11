import assert from 'node:assert/strict';
import {
  SkrewellEngine, SKR_PRESETS, SKR_SCOPE_PTS, SKR_SPEC_BANDS, SKR_SEQ_STEPS,
  TOPO_LOOP, TOPO_PRE, TOPO_BARE, TOPO_FOLD,
  FX_LIVE_OFF, FX_LIVE_STUT_16, FX_LIVE_FREEZE, FX_LIVE_REVERSE, FX_LIVE_TAPE_STOP,
  PERF_LP_DIVE, PERF_HP_DROP, PERF_CRUSH_BLAST, PERF_ECHO_THROW, quantizeSt,
  DRM_BIT_BD, DRM_BIT_SD, DRM_BIT_CH, DRM_BIT_OH, DRM_BIT_CP, DRM_BIT_PC, DRM_BIT_ACC,
  DRM_FX_FILL, DRM_FX_RATCHET, DRM_FX_CRUSH, DRM_FX_NOKICK, DRM_FX_SLAM,
  SYN_FX_OPEN, SYN_FX_SCREAM, SYN_FX_OCT, SYN_FX_DRIVE, SYN_FX_ECHO,
} from '../web/skrewell-engine.js';

function statsFor(buf) {
  let sumSqL = 0, sumSqR = 0, sumDiff = 0, sumL = 0, sumR = 0;
  let zeroCross = 0, prevL = 0;
  const n = buf.length / 2;
  for (let i = 0; i < n; i++) {
    const l = buf[2 * i], r = buf[2 * i + 1];
    assert(Number.isFinite(l) && Number.isFinite(r), 'non-finite sample');
    assert(l >= -32767 && l <= 32767, `L out of Q15: ${l}`);
    assert(r >= -32767 && r <= 32767, `R out of Q15: ${r}`);
    sumSqL += l * l; sumSqR += r * r; sumDiff += Math.abs(l - r);
    sumL += l; sumR += r;
    if (i > 0 && ((prevL < 0 && l >= 0) || (prevL >= 0 && l < 0))) zeroCross++;
    prevL = l;
  }
  return {
    rmsL: Math.sqrt(sumSqL / n), rmsR: Math.sqrt(sumSqR / n),
    meanDiff: sumDiff / n, dcL: Math.abs(sumL / n), dcR: Math.abs(sumR / n),
    zcr: zeroCross / (n / 44100),
  };
}

const frames = 22050; // 0.5 s per condition
const buf = new Int32Array(frames * 2);

// 1. All 24 presets
assert.equal(SKR_PRESETS.length, 24, 'Expected 24 factory presets');
for (let idx = 0; idx < SKR_PRESETS.length; idx++) {
  const eng = new SkrewellEngine();
  eng.loadPreset(idx);
  buf.fill(0);
  eng.renderInt32(buf, frames);
  const st = statsFor(buf);
  console.log(`Preset ${idx + 1} ${SKR_PRESETS[idx].name}: rmsL=${st.rmsL.toFixed(0)} stereo=${st.meanDiff.toFixed(0)} zcr=${st.zcr.toFixed(0)}Hz`);
  assert(st.rmsL > 400 && st.rmsR > 400, `${SKR_PRESETS[idx].name} silent`);
  assert(st.meanDiff > 200, `${SKR_PRESETS[idx].name} lacks stereo`);
  assert(st.dcL < 1500 && st.dcR < 1500, `${SKR_PRESETS[idx].name} stuck DC`);
}

// 2. FX chain tests: Drive/Fold/Crush, DJ Tilt LP vs HP, Delay, Reverb, Stutter, Freeze, Reverse, TapeStop
{
  const eng = new SkrewellEngine();
  eng.loadPreset(0);
  // Warm up buffer
  buf.fill(0); eng.renderInt32(buf, frames);

  // Tilt LP vs HP spectral shift
  eng.fx.tilt = 120;
  buf.fill(0); eng.renderInt32(buf, frames);
  const lpZcr = statsFor(buf).zcr;
  eng.fx.tilt = 900;
  buf.fill(0); eng.renderInt32(buf, frames);
  const hpZcr = statsFor(buf).zcr;
  console.log(`DJ Tilt Filter: LP zcr=${lpZcr.toFixed(0)}Hz vs HP zcr=${hpZcr.toFixed(0)}Hz`);
  assert(hpZcr > lpZcr + 400, 'Tilt filter HP should raise spectral ZCR over LP');

  // Drive + Wavefold + Crush + PingPong Delay + Reverb
  eng.fx.tilt = 512;
  eng.fx.drive = 600; eng.fx.fold = 400; eng.fx.crush = 300;
  eng.fx.delayMix = 500; eng.fx.revMix = 500;
  buf.fill(0); eng.renderInt32(buf, frames);
  const fxSt = statsFor(buf);
  console.log(`Full FX Rack: rmsL=${fxSt.rmsL.toFixed(0)} stereo=${fxSt.meanDiff.toFixed(0)}`);
  assert(fxSt.rmsL > 800, 'Full FX rack collapsed');

  // Live Stutter, Freeze, Reverse, Tape-Stop
  for (const mode of [FX_LIVE_STUT_16, FX_LIVE_FREEZE, FX_LIVE_REVERSE, FX_LIVE_TAPE_STOP]) {
    eng.mod.manualLiveFx = mode;
    buf.fill(0); eng.renderInt32(buf, frames);
    const lst = statsFor(buf);
    console.log(`Live Mode ${mode}: rmsL=${lst.rmsL.toFixed(0)}`);
    if (mode !== FX_LIVE_TAPE_STOP) assert(lst.rmsL > 300, `Live mode ${mode} silent`);
  }
}

// 3. Dual LFO + ADSR Gate mode + Chaos Arp + 16-Step Seq + Dense 16-pt XY Scope
{
  const eng = new SkrewellEngine();
  eng.mod.env.mode = 1; // GATE
  eng.mod.heldMask = 0; // no keys held
  eng.mod.seqPlaying = false;
  eng.mod.env.levelQ15 = 0;
  eng.mod.env.stage = 0;
  buf.fill(0);
  eng.renderInt32(buf, 4096);
  const silentSt = statsFor(buf);
  assert(silentSt.rmsL < 50, `GATE mode with no keys held should be silent, got ${silentSt.rmsL}`);

  // Hold chord + Chaos Arp + Sequencer + Dual LFOs + Flow Surge
  eng.mod.heldMask = (1 << 12) | (1 << 16) | (1 << 19);
  eng.mod.arp.mode = 5; // CHAOS
  eng.mod.seqPlaying = true;
  eng.mod.lfo[0].depth = 300;
  eng.mod.lfo[1].depth = 250;
  eng.mod.flowSurge = true;
  buf.fill(0);
  eng.renderInt32(buf, frames);
  const activeSt = statsFor(buf);
  console.log(`Mod/Arp/Seq/Gate Active: rmsL=${activeSt.rmsL.toFixed(0)} scopeRing0=[${eng.scopeRingX[0][0]},${eng.scopeRingY[0][0]}]`);
  assert(activeSt.rmsL > 500, 'GATE+Arp+Seq failed to open VCA');
}

// 4. GoM Edition: Chorus, Shimmer, Trance Gate, Auto-Pan, 4 DJ Drops, Voice Mutes, Scale Quantizer, Euclid Gen, 32-pt Scope & 12-band Spectrum
{
  const eng = new SkrewellEngine();
  eng.loadPreset(2); // UNUM
  eng.fx.chorusRate = 480; eng.fx.chorusDepth = 650; eng.fx.chorusMix = 600;
  eng.fx.shimmer = 450;
  eng.fx.autopan = 500;
  for (let gm = 1; gm <= 5; gm++) {
    eng.fx.gateMode = gm;
    buf.fill(0);
    eng.renderInt32(buf, frames);
    const gst = statsFor(buf);
    console.log(`GoM FX Chorus+Shimmer+AutoPan Gate=${gm}: rmsL=${gst.rmsL.toFixed(0)} stereo=${gst.meanDiff.toFixed(0)}`);
    assert(gst.rmsL > 250 && gst.meanDiff > 150, `Gate mode ${gm} collapsed`);
  }
  eng.fx.gateMode = 0;

  // 12-band integer spectrum (computed on wave snapshot outside ISR) & 32-pt XY scope telemetry
  const wl = new Int16Array(64), wr = new Int16Array(64);
  for (let i = 0; i < 64; i++) {
    const si = (frames - 256) + i * 4;
    wl[i] = buf[2 * si]; wr[i] = buf[2 * si + 1];
  }
  eng.fx.updateSpec(wl, wr);
  assert.equal(eng.scopeRingX.length, SKR_SCOPE_PTS, 'scopeRingX should be 32 points');
  assert.equal(eng.scopeRingY.length, SKR_SCOPE_PTS, 'scopeRingY should be 32 points');
  assert.equal(eng.fx.specBand.length, SKR_SPEC_BANDS, 'specBand should have 12 bands');
  const activeBands = Array.from(eng.fx.specBand).filter((v) => v > 0).length;
  console.log(`GoM Spectrum active bands: ${activeBands}/12`);
  assert(activeBands >= 4, `Expected >=4 active spectrum bands, got ${activeBands}`);

  // 4 DJ Drop flags
  eng.fx.perfFlags = PERF_LP_DIVE;
  buf.fill(0); eng.renderInt32(buf, frames);
  const lpDropZcr = statsFor(buf).zcr;

  eng.fx.perfFlags = PERF_HP_DROP;
  buf.fill(0); eng.renderInt32(buf, frames);
  const hpDropZcr = statsFor(buf).zcr;
  console.log(`DJ Drops ZCR: LP_DIVE=${lpDropZcr.toFixed(0)}Hz vs HP_DROP=${hpDropZcr.toFixed(0)}Hz`);
  assert(hpDropZcr > lpDropZcr + 400, 'HP_DROP should have much higher ZCR than LP_DIVE');

  eng.fx.perfFlags = PERF_CRUSH_BLAST | PERF_ECHO_THROW;
  buf.fill(0); eng.renderInt32(buf, frames);
  const crushEchoSt = statsFor(buf);
  assert(crushEchoSt.rmsL > 300, 'CRUSH_BLAST | ECHO_THROW collapsed');
  eng.fx.perfFlags = 0;

  // Voice mutes (all 4 muted -> near silent dry voices)
  eng.voiceMuteMask = 0x0f;
  eng.fx.delayMix = 0; eng.fx.revMix = 0; eng.fx.chorusMix = 0;
  buf.fill(0); eng.renderInt32(buf, frames); // drain feedback
  buf.fill(0); eng.renderInt32(buf, frames);
  const mutedSt = statsFor(buf);
  console.log(`All 4 voices muted RMS: L=${mutedSt.rmsL.toFixed(1)}, R=${mutedSt.rmsR.toFixed(1)}`);
  assert(mutedSt.rmsL < 150 && mutedSt.rmsR < 150, `Expected near-silence when all voices muted, got ${mutedSt.rmsL}`);
  eng.voiceMuteMask = 0;

  // Scale quantizer & Euclidean/Chaos sequencer generator (64 steps)
  assert.equal(quantizeSt(1, 0), 1, 'CHROM keeps semitone');
  assert.equal(quantizeSt(1, 1), 0, 'MINOR snaps C# to C');
  assert.equal(quantizeSt(6, 6), 7, '5THS snaps F# to G');
  assert.equal(SKR_SEQ_STEPS, 64, 'SKR_SEQ_STEPS should be 64');
  eng.genPattern();
  const activeSteps = eng.mod.steps.filter((s) => s.active).length;
  console.log(`Euclid/Chaos generator active steps: ${activeSteps}/64`);
  assert(activeSteps >= 12 && activeSteps <= 64, `Unexpected generated pattern step count: ${activeSteps}`);
}

// 5. Masterpiece 4-Track Groovebox: 6-voice Drum Kit, Acid Bass, Chord Lead & 64-step Banks
{
  const eng = new SkrewellEngine();
  const frames = 256;
  const buf = new Int32Array(frames * 2);

  // Silence Skrewell voice so we isolate Drums & Companion Synths cleanly
  eng.voiceMuteMask = 0x0f;
  eng.fx.delayMix = 0;
  eng.fx.revMix = 0;
  eng.fx.chorusMix = 0;

  // Test all 6 Drum Kits and all 6 voices
  const drumBits = [DRM_BIT_BD, DRM_BIT_SD, DRM_BIT_CH, DRM_BIT_OH, DRM_BIT_CP, DRM_BIT_PC];
  for (let kit = 0; kit < 6; kit++) {
    eng.drums.kitId = kit;
    let kitPeak = 0;
    for (const bit of drumBits) {
      eng.triggerDrum(bit, (bit === DRM_BIT_BD) ? 1 : 0);
      buf.fill(0);
      eng.renderInt32(buf, frames);
      const st = statsFor(buf);
      if (st.rmsL > kitPeak) kitPeak = st.rmsL;
      assert(st.rmsL > 40 && st.rmsR > 40, `Drum kit=${kit} bit=0x${bit.toString(16)} too quiet: ${st.rmsL}`);
    }
    // Let envelopes decay cleanly
    for (let i = 0; i < 40; i++) { buf.fill(0); eng.renderInt32(buf, frames); }
    console.log(`Drum Kit ${kit} peak RMS=${kitPeak.toFixed(0)}`);
  }

  // Test Hi-Hat choke: OH active -> trigger CH sets ohEnv = 0
  eng.triggerDrum(DRM_BIT_OH, 0);
  assert(eng.drums.ohEnv > 0, 'Open Hat should be active');
  eng.triggerDrum(DRM_BIT_CH, 0);
  assert.equal(eng.drums.ohEnv, 0, 'Closed Hat must choke Open Hat');
  for (let i = 0; i < 40; i++) { buf.fill(0); eng.renderInt32(buf, frames); }

  // Test Acid/Sub/Reese Bass (all 5 waveforms + slide convergence + bassSub)
  for (let bw = 0; bw < 5; bw++) {
    eng.synth.bassWave = bw;
    eng.synth.bassDec = 180;
    eng.synth.bassSub = 480;
    eng.trigBass(36, bw & 1, bw === 2 ? 1 : 0);
    buf.fill(0);
    eng.renderInt32(buf, frames);
    const bst = statsFor(buf);
    console.log(`Bass wave=${bw} RMS L=${bst.rmsL.toFixed(0)}`);
    assert(bst.rmsL > 80, `Bass wave=${bw} silent`);
  }
  // Verify slide converges strictly to target increment without truncation stall
  eng.synth.bassDec = 1023;
  eng.trigBass(41, 1, 0);
  eng.trigBass(48, 1, 1);
  for (let i = 0; i < 40; i++) { if (i === 10) eng.trigBass(48, 1, 1); buf.fill(0); eng.renderInt32(buf, frames); }
  assert.equal(eng.synth.bassInc, eng.synth.bassTgtInc, 'Bass slide must converge exactly to target increment');
  eng.synth.bassDec = 180;
  eng.relBass();
  for (let i = 0; i < 80; i++) { buf.fill(0); eng.renderInt32(buf, frames); }
  const bassTail = statsFor(buf);
  assert(bassTail.rmsL < 15, `Bass did not decay to silence after relBass(): ${bassTail.rmsL}`);

  // Test 3-Voice Poly Synth (all 6 patches + leadRes) & clean release decay
  for (let lw = 0; lw < 6; lw++) {
    eng.synth.leadWave = lw;
    eng.synth.leadRes = 520;
    eng.synth.leadAtk = 20;
    eng.synth.leadRel = 160;
    eng.trigLead(60 + lw * 2, lw >= 2 ? 1 : 0, 1);
    buf.fill(0);
    eng.renderInt32(buf, frames);
    const lst = statsFor(buf);
    console.log(`Lead wave=${lw} RMS L=${lst.rmsL.toFixed(0)}, R=${lst.rmsR.toFixed(0)}`);
    assert(lst.rmsL > 80 && lst.rmsR > 80, `Lead wave=${lw} silent`);
  }
  eng.relLead(0xff);
  for (let i = 0; i < 120; i++) { buf.fill(0); eng.renderInt32(buf, frames); }
  const leadTail = statsFor(buf);
  assert(leadTail.rmsL < 20 && leadTail.rmsR < 20, `Lead did not decay to silence after relLead(): ${leadTail.rmsL}`);

  // Test full 4-track Groovebox + 64-step Bank cycling (patLen 16, 32, 48, 64) + Swing + Chaos Drift
  eng.voiceMuteMask = 0;
  eng.skrwMixLvl = 820;
  eng.genTrack(4); // generate all 4 tracks across 64 steps
  assert(eng.mod.drumSteps.some((d) => d > 0), 'Track 2 drum pattern empty');
  assert(eng.mod.bassSteps.some((b) => (b.flags & 1) !== 0), 'Track 3 bass pattern empty');
  assert(eng.mod.leadSteps.some((l) => (l.flags & 1) !== 0), 'Track 4 lead pattern empty');

  eng.mod.seqPlaying = 1;
  eng.mod.patLen = 64;
  eng.mod.swing = 25;
  eng.mod.stepProb = 100;
  eng.mod.chaosDrift = 300;
  eng.mod.bpm = 140;
  eng.mod.seqStep = 63; // wrap from 63 -> 0 across Bank D -> Bank A boundary
  for (let blk = 0; blk < 120; blk++) {
    buf.fill(0);
    eng.renderInt32(buf, frames);
    const st = statsFor(buf);
    assert(st.rmsL > 100 && st.rmsR > 100, `Full 4-track groovebox dropped out at blk ${blk}`);
  }
  assert(eng.mod.seqStep >= 0 && eng.mod.seqStep < 64, 'seqStep wrapped out of 0..63');
  console.log(`Full 4-track 64-step Groovebox wrapped cleanly (seqStep=${eng.mod.seqStep})`);
}

// 6. Phase 1 & 2 Pro Audio & Groovebox Mechanics
{
  const eng = new SkrewellEngine();
  eng.loadPreset(16); // PLASMA (TOPO_FOLD)
  assert.equal(eng.patch.topology, TOPO_FOLD, 'Preset 16 should use TOPO_FOLD');

  // Comb Freeze holds delay ring content stationary
  buf.fill(0); eng.renderInt32(buf, 4096);
  eng.combFreeze = true;
  const snap0 = Array.from(eng.delayBuf[0].slice(0, 64));
  buf.fill(0); eng.renderInt32(buf, 2048);
  const snap1 = Array.from(eng.delayBuf[0].slice(0, 64));
  assert.deepEqual(snap1, snap0, 'combFreeze must freeze delay buffer writes');
  eng.combFreeze = false;

  // Stereo Width 0 -> Mono, 1023 -> Wide
  eng.fx.masterGlue = 0; eng.fx.chorusMix = 0; eng.fx.delayMix = 0; eng.fx.revMix = 0;
  eng.stereoWidth = 0;
  buf.fill(0); eng.renderInt32(buf, frames); // let 46ms DC blocker states equalize
  buf.fill(0); eng.renderInt32(buf, 4096);
  const monoSt = statsFor(buf.subarray(0, 8192));
  assert(monoSt.meanDiff < 5, `stereoWidth=0 should fold cleanly to mono, got meanDiff=${monoSt.meanDiff}`);
  eng.stereoWidth = 1023;
  buf.fill(0); eng.renderInt32(buf, 4096);
  const wideSt = statsFor(buf.subarray(0, 8192));
  assert(wideSt.meanDiff > 400, `stereoWidth=1023 should produce wide stereo: ${wideSt.meanDiff}`);

  // Independent Perc Level & Kick Sidechain Ducking
  eng.mod.trackMuteMask = 1;
  eng.drums.percLvl = 0;
  eng.triggerDrum(DRM_BIT_CP | DRM_BIT_PC, 1);
  buf.fill(0); eng.renderInt32(buf, 512);
  assert.equal(statsFor(buf.subarray(0, 1024)).rmsL, 0, 'percLvl=0 should silence Clap & Perc');
  eng.drums.percLvl = 850;
  eng.triggerDrum(DRM_BIT_CP | DRM_BIT_PC, 1);
  buf.fill(0); eng.renderInt32(buf, 512);
  assert(statsFor(buf.subarray(0, 1024)).rmsL > 200, 'percLvl=850 should produce Clap/Perc signal');
  for (let i = 0; i < 40; i++) { buf.fill(0); eng.renderInt32(buf, 256); }

  eng.mod.trackMuteMask = 0;
  eng.drums.masterLvl = 0; // Mute drum audio output while keeping sidechain envelope active
  eng.drums.sidechain = 0;
  eng.triggerDrum(DRM_BIT_BD, 1);
  buf.fill(0); eng.renderInt32(buf, 1024);
  const noScRms = statsFor(buf.subarray(0, 2048)).rmsL;
  eng.drums.sidechain = 1023;
  eng.triggerDrum(DRM_BIT_BD, 1);
  buf.fill(0); eng.renderInt32(buf, 1024);
  const scRms = statsFor(buf.subarray(0, 2048)).rmsL;
  console.log(`Kick Sidechain Ducking: noSC=${noScRms.toFixed(0)} vs SC=1023 -> ${scRms.toFixed(0)}`);
  assert(scRms < noScRms * 0.75, 'Sidechain should duck Skrewell RMS during Kick transient');

  // Independent Bass-only and Lead-only Track Mutes + ClearTrack + CopyBank + Fill + Delay Sync + Flanger Fbk + Glue
  eng.mod.trackMuteMask = 1 | 2 | 4; // Mute Skrewell, Drums, Bass -> Lead ONLY active
  eng.synth.bassLvl = 800; eng.synth.leadLvl = 800;
  eng.trigBass(36, 1, 0); eng.trigLead(60, 1, 1);
  buf.fill(0); eng.renderInt32(buf, 1024);
  assert(statsFor(buf.subarray(0, 2048)).rmsL > 80, 'Muting Bass only must leave Lead audible');
  for (let i = 0; i < 40; i++) { buf.fill(0); eng.renderInt32(buf, 256); }

  eng.mod.trackMuteMask = 1 | 2 | 8; // Mute Skrewell, Drums, Lead -> Bass ONLY active
  eng.trigBass(36, 1, 0); eng.trigLead(60, 1, 1);
  buf.fill(0); eng.renderInt32(buf, 1024);
  assert(statsFor(buf.subarray(0, 2048)).rmsL > 80, 'Muting Lead only must leave Bass audible');

  eng.mod.trackMuteMask = 0;
  eng.fx.chorusMix = 600; eng.fx.chorusFbk = 650;
  eng.fx.delaySync = 2; eng.fx.delayMix = 500;
  eng.fx.masterGlue = 900;
  eng.drums.masterLvl = 720; eng.drums.sidechain = 300;
  eng.mod.seqPlaying = true; eng.mod.fillActive = true;
  buf.fill(0); eng.renderInt32(buf, 8192);
  const proSt = statsFor(buf.subarray(0, 16384));
  assert(proSt.rmsL > 400 && proSt.rmsR > 400, 'Pro FX (Flanger + SyncDelay + Glue + Fill) collapsed');

  // Copy Bank A -> A..D and Clear Track
  eng.mod.steps[0].active = 1; eng.mod.steps[0].noteOffset = 5;
  eng.copyBank(0, 0, -1);
  assert.equal(eng.mod.steps[16].noteOffset, 5, 'copyBank should mirror Bank A to Bank B');
  assert.equal(eng.mod.steps[48].noteOffset, 5, 'copyBank should mirror Bank A to Bank D');
  eng.clearTrack(0);
  assert.equal(eng.mod.steps[0].active, 0, 'clearTrack should clear track steps');
}

// 7. Regression Checks: Non-Inverted Chamberlin Resonance & Immediate startSeq()
{
  const measureBassRms = (res) => {
    const e = new SkrewellEngine();
    e.voiceMuteMask = 0x0f;
    e.fx.delayMix = 0; e.fx.revMix = 0; e.fx.chorusMix = 0; e.fx.masterGlue = 0;
    e.drums.masterLvl = 0;
    e.synth.bassLvl = 640; e.synth.bassWave = 0; e.synth.bassCut = 320; e.synth.bassFEAmt = 0;
    e.synth.bassDec = 820; e.synth.bassSub = 0; e.synth.bassRes = res;
    e.trigBass(60, 0, 0);
    const b = new Int32Array(2048 * 2);
    e.renderInt32(b, 2048);
    return statsFor(b.subarray(512 * 2)).rmsL;
  };
  const bLowRms = measureBassRms(0);
  const bHighRms = measureBassRms(900);
  console.log(`Bass Resonance Polarity (res=0 vs 900): RMS ${bLowRms.toFixed(1)} -> ${bHighRms.toFixed(1)}`);
  assert(bHighRms > bLowRms * 1.08, `High bassRes must increase resonant amplitude (${bLowRms} vs ${bHighRms})`);

  const measureLeadRms = (res) => {
    const e = new SkrewellEngine();
    e.voiceMuteMask = 0x0f;
    e.fx.delayMix = 0; e.fx.revMix = 0; e.fx.chorusMix = 0; e.fx.masterGlue = 0;
    e.drums.masterLvl = 0; e.synth.bassLvl = 0;
    e.synth.leadLvl = 640; e.synth.leadWave = 0; e.synth.leadCut = 340; e.synth.leadFEAmt = 0;
    e.synth.leadRel = 820; e.synth.leadRes = res;
    e.trigLead(72, 0, 1);
    const b = new Int32Array(2048 * 2);
    e.renderInt32(b, 2048);
    return statsFor(b.subarray(512 * 2)).rmsL;
  };
  const lLowRms = measureLeadRms(0);
  const lHighRms = measureLeadRms(900);
  console.log(`Lead Resonance Polarity (res=0 vs 900): RMS ${lLowRms.toFixed(1)} -> ${lHighRms.toFixed(1)}`);
  assert(lHighRms > lLowRms * 1.15, `High leadRes must increase resonant amplitude (${lLowRms} vs ${lHighRms})`);

  // 7c. startSeq() triggers Step 0 on first audio block and resets stepAcc without burst-skipping
  const seqEng = new SkrewellEngine();
  seqEng.mod.patLen = 32;
  seqEng.mod.bpm = 120;
  seqEng.mod.trackMuteMask = 0;
  seqEng.drums.bdEnv = 0;
  seqEng.synth.bassEnv = 0;
  seqEng.startSeq();

  const b1 = new Int32Array(256 * 2);
  seqEng.renderInt32(b1, 256);
  assert.equal(seqEng.mod.seqStep, 0, 'startSeq() must land on Step 0 after first audio block');
  assert(seqEng.drums.bdEnv > 0 || seqEng.synth.bassEnv > 0, 'startSeq() must trigger Step 0 instruments immediately');

  const b2 = new Int32Array(256 * 2);
  seqEng.renderInt32(b2, 256);
  assert.equal(seqEng.mod.seqStep, 0, 'startSeq() must NOT burst-skip Step 0 into Step 1 on second block');
  console.log(`startSeq() verified: seqStep=${seqEng.mod.seqStep}, stepAcc=${seqEng.mod.stepAcc}`);
}

// 8. Live Drum FX & Live Synth FX Regression Suite
{
  const makeClean = () => {
    const e = new SkrewellEngine();
    e.voiceMuteMask = 0x0f;
    e.fx.delayMix = 0; e.fx.revMix = 0; e.fx.chorusMix = 0; e.fx.masterGlue = 0;
    return e;
  };

  // 8a. DRM_FX_NOKICK removes Kick energy while keeping Snare audible
  const eKickNorm = makeClean();
  eKickNorm.triggerDrum(DRM_BIT_BD, 1);
  const bKickNorm = new Int32Array(1024 * 2);
  eKickNorm.renderInt32(bKickNorm, 1024);
  const rmsKickNorm = statsFor(bKickNorm).rmsL;

  const eNoKick = makeClean();
  eNoKick.drums.liveFxMask = DRM_FX_NOKICK;
  eNoKick.triggerDrum(DRM_BIT_BD, 1);
  const bNoKick = new Int32Array(1024 * 2);
  eNoKick.renderInt32(bNoKick, 1024);
  const rmsNoKickOnly = statsFor(bNoKick).rmsL;
  assert.equal(rmsNoKickOnly, 0, 'DRM_FX_NOKICK must silence Kick-only output');

  const eNoKickSd = makeClean();
  eNoKickSd.drums.liveFxMask = DRM_FX_NOKICK;
  eNoKickSd.triggerDrum(DRM_BIT_BD | DRM_BIT_SD, 1);
  const bNoKickSd = new Int32Array(1024 * 2);
  eNoKickSd.renderInt32(bNoKickSd, 1024);
  const rmsNoKickSd = statsFor(bNoKickSd).rmsL;
  assert(rmsKickNorm > 4000 && rmsNoKickSd > 800, `DRM_FX_NOKICK must keep Snare audible (SD rms=${rmsNoKickSd})`);

  // 8b. DRM_FX_CRUSH & DRM_FX_SLAM produce finite non-silent output
  for (const [label, flag] of [['CRUSH', DRM_FX_CRUSH], ['SLAM', DRM_FX_SLAM]]) {
    const ed = makeClean();
    ed.drums.liveFxMask = flag;
    ed.triggerDrum(DRM_BIT_BD | DRM_BIT_SD | DRM_BIT_CP, 1);
    const bd = new Int32Array(1024 * 2);
    ed.renderInt32(bd, 1024);
    const st = statsFor(bd);
    assert(st.rmsL > 1000 && st.rmsR > 1000, `DRM_FX_${label} output too weak: ${st.rmsL}`);
  }

  // 8c. DRM_FX_RATCHET retriggers ratchetLane even when seqPlaying is false
  const er = makeClean();
  er.mod.seqPlaying = false;
  er.mod.bpm = 120;
  er.drums.ratchetLane = 4; // CP
  er.drums.liveFxMask = DRM_FX_RATCHET;
  const br = new Int32Array(4096 * 2);
  er.renderInt32(br, 4096);
  const stR = statsFor(br);
  assert(stR.rmsL > 300, `DRM_FX_RATCHET must retrigger live lane without sequencer: rms=${stR.rmsL}`);

  // 8d. SYN_FX_OPEN, SYN_FX_SCREAM, SYN_FX_OCT, SYN_FX_DRIVE on Bass & Lead
  const baseSyn = makeClean();
  baseSyn.drums.masterLvl = 0;
  baseSyn.synth.bassCut = 100; baseSyn.synth.bassRes = 100; baseSyn.synth.bassFEAmt = 0;
  baseSyn.trigBass(36, 0, 0);
  const bBase = new Int32Array(1024 * 2);
  baseSyn.renderInt32(bBase, 1024);
  const stBase = statsFor(bBase);

  const openSyn = makeClean();
  openSyn.drums.masterLvl = 0;
  openSyn.synth.bassCut = 100; openSyn.synth.bassRes = 100; openSyn.synth.bassFEAmt = 0;
  openSyn.synth.liveFxMask = SYN_FX_OPEN | SYN_FX_DRIVE;
  openSyn.trigBass(36, 0, 0);
  const bOpen = new Int32Array(1024 * 2);
  openSyn.renderInt32(bOpen, 1024);
  const stOpen = statsFor(bOpen);
  const hfDiff = (buf) => {
    let s = 0;
    for (let i = 1; i < 1024; i++) s += Math.abs(buf[2 * i] - buf[2 * (i - 1)]);
    return s / 1023;
  };
  const hfBase = hfDiff(bBase), hfOpen = hfDiff(bOpen);
  assert(stOpen.rmsL > stBase.rmsL * 1.25 && hfOpen > hfBase * 1.5,
    `SYN_FX_OPEN+DRIVE must brighten & boost Bass (rms ${stBase.rmsL.toFixed(0)}->${stOpen.rmsL.toFixed(0)}, hf ${hfBase.toFixed(0)}->${hfOpen.toFixed(0)})`);

  const octSynOff = makeClean();
  octSynOff.drums.masterLvl = 0;
  octSynOff.synth.bassWave = 0; octSynOff.synth.bassCut = 900; octSynOff.synth.bassDec = 900; octSynOff.synth.bassSub = 0;
  octSynOff.trigBass(48, 0, 0);
  const bOctOff = new Int32Array(1280 * 2);
  octSynOff.renderInt32(bOctOff, 1280);
  const stOctOff = statsFor(bOctOff.subarray(256 * 2));

  const octSyn = makeClean();
  octSyn.drums.masterLvl = 0;
  octSyn.synth.bassWave = 0; octSyn.synth.bassCut = 900; octSyn.synth.bassDec = 900; octSyn.synth.bassSub = 0;
  octSyn.synth.liveFxMask = SYN_FX_OCT;
  octSyn.trigBass(48, 0, 0);
  const bOct = new Int32Array(1280 * 2);
  octSyn.renderInt32(bOct, 1280);
  const stOct = statsFor(bOct.subarray(256 * 2));
  assert(stOct.zcr > stOctOff.zcr * 1.8 && stOct.rmsL > 2000,
    `SYN_FX_OCT must double Bass frequency cleanly (${stOctOff.zcr.toFixed(1)}Hz -> ${stOct.zcr.toFixed(1)}Hz)`);

  const screamLead = makeClean();
  screamLead.drums.masterLvl = 0; screamLead.synth.bassLvl = 0;
  screamLead.synth.leadCut = 120; screamLead.synth.leadRes = 100;
  screamLead.synth.liveFxMask = SYN_FX_SCREAM | SYN_FX_ECHO;
  screamLead.trigLead(60, 1, 1);
  const bScr = new Int32Array(2048 * 2);
  screamLead.renderInt32(bScr, 2048);
  assert(statsFor(bScr).rmsL > 400, 'SYN_FX_SCREAM+ECHO Lead output collapsed');
  console.log(`Live Drum & Synth FX verified: NoKick/Crush/Slam/Ratchet + Open(${stOpen.zcr.toFixed(0)}Hz)/Oct(${stOct.zcr.toFixed(0)}Hz)/Scream OK`);
}

// 9. Pro Drum Tails, Gate-Held Synth Sustain & 3-Voice Polyphony Suite
{
  const mkDry = () => {
    const e = new SkrewellEngine();
    e.voiceMuteMask = 0x0f;
    e.fx.delayMix = 0; e.fx.revMix = 0; e.fx.chorusMix = 0; e.fx.masterGlue = 0;
    return e;
  };

  // 9a. Kick, Snare, Open Hat & Clap sustain past realistic club tails
  const dk = mkDry();
  dk.triggerDrum(DRM_BIT_BD, 1);
  const bdBuf = new Int32Array(8820 * 2); // 200 ms
  dk.renderInt32(bdBuf, 8820);
  const bdTailRms = statsFor(bdBuf.subarray(6600 * 2, 8800 * 2)).rmsL;
  assert(bdTailRms > 1200, `Kick tail at 150-200ms too short/weak: ${bdTailRms.toFixed(1)}`);

  const ds = mkDry();
  ds.triggerDrum(DRM_BIT_SD, 1);
  const sdBuf = new Int32Array(6615 * 2); // 150 ms
  ds.renderInt32(sdBuf, 6615);
  const sdTail = statsFor(sdBuf.subarray(3300 * 2, 6600 * 2));
  assert(sdTail.rmsL > 450 && sdTail.zcr > 1200, `Snare wires must ring with bright ZCR at 75-150ms (rms=${sdTail.rmsL.toFixed(1)}, zcr=${sdTail.zcr.toFixed(0)})`);

  const doh = mkDry();
  doh.triggerDrum(DRM_BIT_OH, 1);
  const ohBuf = new Int32Array(11025 * 2); // 250 ms
  doh.renderInt32(ohBuf, 11025);
  const ohTail = statsFor(ohBuf.subarray(8800 * 2, 11000 * 2));
  assert(ohTail.rmsL > 300 && ohTail.zcr > 2500, `Open Hat must shimmer past 200ms (rms=${ohTail.rmsL.toFixed(1)}, zcr=${ohTail.zcr.toFixed(0)})`);

  const dcp = mkDry();
  dcp.triggerDrum(DRM_BIT_CP, 1);
  const cpBuf = new Int32Array(8820 * 2); // 200 ms
  dcp.renderInt32(cpBuf, 8820);
  const cpTail = statsFor(cpBuf.subarray(5500 * 2, 8800 * 2)).rmsL;
  assert(cpTail > 250, `Handclap tail at 125-200ms too short: ${cpTail.toFixed(1)}`);

  // 9b. Bass sustains across 400 ms while key held, then decays cleanly on relBass()
  const bs = mkDry();
  bs.drums.masterLvl = 0;
  bs.synth.bassWave = 0; bs.synth.bassCut = 620; bs.synth.bassSus = 780; bs.synth.bassDec = 400;
  bs.trigBass(36, 0, 0);
  const bSus = new Int32Array(17640 * 2); // 400 ms
  bs.renderInt32(bSus, 17640);
  const bSusRms = statsFor(bSus.subarray(13230 * 2, 17640 * 2)).rmsL;
  assert(bSusRms > 3000, `Bass must sustain strongly while held at 300-400ms (rms=${bSusRms.toFixed(1)})`);
  bs.relBass();
  const bRel = new Int32Array(17640 * 2);
  bs.renderInt32(bRel, 17640);
  const bRelEnd = statsFor(bRel.subarray(15000 * 2, 17640 * 2)).rmsL;
  assert(bRelEnd < 50, `Bass must decay after relBass() (end rms=${bRelEnd.toFixed(1)})`);

  // 9c. 3-Voice Polyphonic Lead: hold C4+E4+G4 simultaneously, verify 3 voices active + sustain + individual release
  const ls = mkDry();
  ls.drums.masterLvl = 0; ls.synth.bassLvl = 0;
  ls.synth.leadWave = 0; ls.synth.leadCut = 700; ls.synth.leadRel = 240;
  ls.trigLead(60, 0, 1);
  ls.trigLead(64, 0, 1);
  ls.trigLead(67, 0, 1);
  assert(ls.synth.lv.every((v) => v.stage !== 0), 'All 3 poly Lead voices must be active for triad');
  const lSus = new Int32Array(17640 * 2); // 400 ms
  ls.renderInt32(lSus, 17640);
  const lSusRms = statsFor(lSus.subarray(13230 * 2, 17640 * 2)).rmsL;
  assert(lSusRms > 2500, `Poly Lead must sustain strongly at 300-400ms (rms=${lSusRms.toFixed(1)})`);
  ls.relLead(64);
  assert.equal(ls.synth.lv.filter((v) => v.gate === 1).length, 2, 'Releasing one poly note must leave 2 notes gated');

  console.log(`Suite 9 OK: BD_tail=${bdTailRms.toFixed(0)} SD_tail=${sdTail.rmsL.toFixed(0)}(${sdTail.zcr.toFixed(0)}Hz) OH_tail=${ohTail.rmsL.toFixed(0)} Bass_sus=${bSusRms.toFixed(0)} PolyLead_sus=${lSusRms.toFixed(0)}`);
}

console.log('ALL GoM EDITION MASTERPIECE WORKSTATION DSP CHECKS PASSED');
