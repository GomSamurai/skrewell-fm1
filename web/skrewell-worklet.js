// SPDX-License-Identifier: GPL-3.0-only
import { SkrewellEngine, SKR_NV, SKR_SCOPE_PTS } from './skrewell-engine.js';

class SkrewellWorklet extends AudioWorkletProcessor {
  constructor() {
    super();
    this.engine = new SkrewellEngine();
    this.running = true;
    this.recording = false;
    this.buf = new Int32Array(128 * 2);
    this.scopeTick = 0;

    this.port.onmessage = (ev) => {
      const msg = ev.data;
      if (!msg || !msg.type) return;
      const e = this.engine, p = e.patch, fx = e.fx, m = e.mod;
      switch (msg.type) {
        case 'setRunning': this.running = !!msg.value; break;
        case 'setRecording': this.recording = !!msg.value; break;
        case 'setMacro':
          if (msg.name === 'pitch') p.macroPitch = msg.value | 0;
          else if (msg.name === 'cutoff') p.macroCutoff = msg.value | 0;
          else if (msg.name === 'delay') p.macroDelay = msg.value | 0;
          else if (msg.name === 'flow') p.flow = msg.value | 0;
          else if (msg.name === 'master') p.masterQ15 = msg.value | 0;
          break;
        case 'setTopo': p.topology = msg.value | 0; break;
        case 'setTranspose': p.transposeSt = msg.value | 0; break;
        case 'setHeldMask': m.heldMask = msg.mask >>> 0; break;
        case 'setVoiceMute': e.voiceMuteMask = msg.mask & 15; break;
        case 'setBar': p.bars[msg.fn | 0][msg.voice | 0] = msg.value | 0; break;
        case 'loadPreset': e.loadPreset(msg.idx | 0); this.sendFullState(); break;
        case 'loadUserPatch':
          if (msg.data) {
            const d = msg.data;
            p.topology = d.topo | 0;
            p.macroPitch = d.macroPitch | 0; p.macroCutoff = d.macroCutoff | 0;
            p.macroDelay = d.macroDelay | 0; p.flow = d.flow | 0;
            if (d.bars) for (let fn = 0; fn < 8; fn++) for (let c = 0; c < 4; c++) p.bars[fn][c] = d.bars[fn][c] | 0;
            if (d.fx) Object.assign(fx, d.fx);
            if (d.drums) Object.assign(e.drums, d.drums);
            if (d.synth) Object.assign(e.synth, d.synth);
            if (d.skrwMixLvl !== undefined) e.skrwMixLvl = d.skrwMixLvl | 0;
            if (d.stereoWidth !== undefined) e.stereoWidth = d.stereoWidth | 0;
            if (d.combFreeze !== undefined) e.combFreeze = !!d.combFreeze;
            e.controlTick(); this.sendFullState();
          }
          break;
        case 'randomize': e.randomize(msg.funcOnly ?? -1); this.sendFullState(); break;
        case 'genPattern': e.genPattern(); this.sendSeqState(); break;
        case 'genTrack': e.genTrack(msg.trackId | 0); this.sendSeqState(); break;
        case 'copyBank': e.copyBank(msg.trackId ?? 4, msg.srcBank ?? 0, msg.dstBank ?? -1); this.sendSeqState(); break;
        case 'clearTrack': e.clearTrack(msg.trackId | 0); this.sendSeqState(); break;
        case 'clearAllPatterns': e.clearAllPatterns(); this.sendSeqState(); break;
        case 'loadDrumKit':
          e.loadDrumKit(msg.kitId | 0);
          if (msg.audition !== undefined) e.triggerDrum(1 << ((msg.audition | 0) % 6), 0);
          this.sendFullState();
          break;
        case 'randDrumVoiceSound':
          e.randDrumVoice((msg.lane | 0) % 6);
          e.triggerDrum(1 << ((msg.lane | 0) % 6), 0);
          this.sendFullState();
          break;
        case 'randDrumKitSound':
          e.randDrumKit();
          e.triggerDrum(1 << ((msg.lane | 0) % 6), 0);
          this.sendFullState();
          break;
        case 'loadBassPreset':
          e.loadBassPreset(msg.idx | 0);
          this.sendFullState();
          break;
        case 'loadLeadPreset':
          e.loadLeadPreset(msg.idx | 0);
          this.sendFullState();
          break;
        case 'randBassSound':
          e.randBassSound();
          this.sendFullState();
          break;
        case 'randLeadSound':
          e.randLeadSound();
          this.sendFullState();
          break;
        case 'setDrumPlock':
          if (m.drumPlock[msg.idx]) Object.assign(m.drumPlock[msg.idx], msg.patch);
          break;
        case 'setEngineParam':
          if (msg.key === 'stereoWidth') e.stereoWidth = msg.value | 0;
          else if (msg.key === 'combFreeze') e.combFreeze = !!msg.value;
          break;
        case 'setTrackMuteMask': m.trackMuteMask = msg.mask & 15; break;
        case 'setFillActive': m.fillActive = !!msg.active; break;
        case 'setLiveRec': m.liveRec = !!msg.active; break;
        case 'trigBass':
          m.bassGateRem = 0;
          e.trigBass(msg.midiNote | 0, msg.accent ? 1 : 0, msg.slide ? 1 : 0);
          if (m.liveRec && m.seqPlaying && msg.noteOfs !== undefined) {
            const bi = m.trkStep[2] & 63;
            m.bassSteps[bi].note = msg.noteOfs | 0;
            m.bassSteps[bi].flags = 1 | (msg.accent ? 4 : 0) | (msg.slide ? 2 : 0);
          }
          break;
        case 'relBass':
          m.bassGateRem = 0;
          e.relBass();
          break;
        case 'trigLead':
          m.leadGateRem = 0;
          e.trigLead(msg.midiNote | 0, msg.chord ? 1 : 0, m.scaleId);
          if (m.liveRec && m.seqPlaying && msg.noteOfs !== undefined) {
            const li = m.trkStep[3] & 63;
            m.leadSteps[li].note = msg.noteOfs | 0;
            m.leadSteps[li].flags = 1 | (msg.chord ? 2 : 0);
          }
          break;
        case 'relLead':
          m.leadGateRem = 0;
          e.relLead(msg.midiNote ?? 0xff);
          break;
        case 'setKbdTarget':
          m.arpTarget = (msg.target === 1 || msg.target === 2) ? msg.target : 0;
          break;
        case 'setMixer':
          if (msg.skrw !== undefined) e.skrwMixLvl = msg.skrw | 0;
          if (msg.drum !== undefined) e.drums.masterLvl = msg.drum | 0;
          if (msg.bass !== undefined) e.synth.bassLvl = msg.bass | 0;
          if (msg.lead !== undefined) e.synth.leadLvl = msg.lead | 0;
          break;
        case 'setDrumParam':
          if (msg.patch) Object.assign(e.drums, msg.patch);
          else if (msg.key && (msg.key in e.drums)) e.drums[msg.key] = msg.value | 0;
          break;
        case 'setDrumVoiceParam': {
          const ln = (msg.lane | 0) % 6;
          if (msg.param && Array.isArray(e.drums[msg.param])) {
            e.drums[msg.param][ln] = Math.max(0, Math.min(1023, msg.value | 0));
          }
          break;
        }
        case 'setLaneLen': {
          const ln = (msg.lane | 0) % 6;
          const v = Math.max(1, Math.min(64, msg.len | 0));
          m.drmLen[ln] = v;
          m.eucl[ln].steps = v;
          this.sendSeqState();
          break;
        }
        case 'setTrkLen': {
          const tk = (msg.track | 0) & 3;
          m.trkLen[tk] = Math.max(1, Math.min(64, msg.len | 0));
          this.sendSeqState();
          break;
        }
        case 'setEuclid': {
          const sl = Math.max(0, Math.min(8, msg.slot | 0));
          const eq = m.eucl[sl];
          if (msg.enabled !== undefined) eq.enabled = msg.enabled ? 1 : 0;
          if (msg.steps !== undefined) eq.steps = Math.max(1, Math.min(64, msg.steps | 0));
          if (msg.pulses !== undefined) eq.pulses = Math.max(0, Math.min(eq.steps, msg.pulses | 0));
          if (msg.rot !== undefined) eq.rot = Math.max(0, Math.min(63, msg.rot | 0));
          if (msg.apply || eq.enabled) e.applyEuclid(sl);
          this.sendSeqState();
          break;
        }
        case 'loadStyle':
          e.loadStyle(msg.styleId | 0, msg.target ?? 4);
          this.sendFullState();
          this.sendSeqState();
          break;
        case 'randDrumLane':
          e.randDrumLane((msg.lane | 0) % 6, msg.density ?? m.randDensity);
          this.sendSeqState();
          break;
        case 'randDrumsFull':
          e.randDrumsFull(msg.density ?? m.randDensity);
          this.sendSeqState();
          break;
        case 'clearDrumLane':
          e.clearDrumLane((msg.lane | 0) % 6);
          this.sendSeqState();
          break;
        case 'syncLengths':
          e.syncLengths(msg.len | 0);
          this.sendSeqState();
          break;
        case 'setRandDensity':
          m.randDensity = Math.max(10, Math.min(100, msg.density | 0));
          break;
        case 'trigDrum':
          e.triggerDrum(msg.mask | 0, msg.accent ? 1 : 0);
          if (m.liveRec && m.seqPlaying && (msg.mask & 0x3f)) {
            for (let lb = 0; lb < 6; lb++) {
              if ((msg.mask >> lb) & 1) {
                m.drumSteps[m.drmStep[lb] & 63] |= (1 << lb) | (msg.accent ? 64 : 0);
              }
            }
          }
          break;
        case 'setSynthParam':
          if (msg.patch) Object.assign(e.synth, msg.patch);
          else if (msg.key && (msg.key in e.synth)) e.synth[msg.key] = msg.value | 0;
          break;
        case 'setRouting':
          if (msg.drumsToFx !== undefined) e.drums.toFx = msg.drumsToFx ? 1 : 0;
          if (msg.synthsToFx !== undefined) e.synth.toFx = msg.synthsToFx ? 1 : 0;
          break;
        case 'setSeqConfig':
          if (msg.patLen !== undefined) m.patLen = msg.patLen | 0;
          if (msg.swing !== undefined) m.swing = msg.swing | 0;
          if (msg.stepProb !== undefined) m.stepProb = msg.stepProb | 0;
          if (msg.chaosDrift !== undefined) m.chaosDrift = msg.chaosDrift | 0;
          break;
        case 'setDrumStep':
          if (msg.idx >= 0 && msg.idx < m.drumSteps.length) m.drumSteps[msg.idx] = msg.val & 0x7f;
          break;
        case 'setBassStep':
          if (m.bassSteps[msg.idx]) Object.assign(m.bassSteps[msg.idx], msg.patch);
          break;
        case 'setLeadStep':
          if (m.leadSteps[msg.idx]) Object.assign(m.leadSteps[msg.idx], msg.patch);
          break;
        case 'setMorph':
          e.morphActive = !!msg.active;
          if (msg.speed !== undefined) e.morphSpeed = msg.speed | 0;
          if (e.morphActive) e.morphTrigger();
          break;
        case 'setFx': if (msg.key in fx) fx[msg.key] = msg.value | 0; break;
        case 'setPerfFlags': fx.perfFlags = msg.flags | 0; break;
        case 'setDrumLiveFx':
          e.drums.liveFxMask = msg.mask | 0;
          if (msg.lane !== undefined) e.drums.ratchetLane = msg.lane | 0;
          break;
        case 'setSynthLiveFx': e.synth.liveFxMask = msg.mask | 0; break;
        case 'setLiveFx': m.manualLiveFx = msg.mode | 0; break;
        case 'setFlowSurge': m.flowSurge = !!msg.active; break;
        case 'setScale': m.scaleId = msg.scaleId | 0; break;
        case 'setLfo': if (m.lfo[msg.idx]) Object.assign(m.lfo[msg.idx], msg.patch); break;
        case 'setEnv': Object.assign(m.env, msg.patch); break;
        case 'trigEnv': e.triggerEnv(); break;
        case 'setArp': Object.assign(m.arp, msg.patch); break;
        case 'setTransport':
          if (msg.playing !== undefined) {
            const wantPlay = !!msg.playing;
            if (wantPlay && !m.seqPlaying) e.startSeq();
            else if (!wantPlay) m.seqPlaying = false;
          }
          if (msg.enabled !== undefined) m.seqEnabled = !!msg.enabled;
          if (msg.bpm !== undefined) m.bpm = msg.bpm | 0;
          break;
        case 'setSeqStep': if (m.steps[msg.idx]) Object.assign(m.steps[msg.idx], msg.patch); break;
        case 'resetAudio': e.resetAudio(); break;
        case 'getPatch': this.sendFullState(); this.sendSeqState(); break;
      }
    };
  }

  sendSeqState() {
    const m = this.engine.mod;
    this.port.postMessage({
      type: 'seqState',
      patLen: m.patLen,
      swing: m.swing,
      stepProb: m.stepProb,
      chaosDrift: m.chaosDrift,
      trackMuteMask: m.trackMuteMask,
      liveRec: m.liveRec,
      drmLen: Array.from(m.drmLen),
      drmStep: Array.from(m.drmStep),
      trkLen: Array.from(m.trkLen),
      trkStep: Array.from(m.trkStep),
      eucl: m.eucl.map((q) => ({ ...q })),
      randDensity: m.randDensity,
      randStyle: m.randStyle,
      steps: m.steps,
      drumSteps: Array.from(m.drumSteps),
      drumPlock: m.drumPlock,
      bassSteps: m.bassSteps,
      leadSteps: m.leadSteps,
    });
  }

  sendFullState() {
    const e = this.engine, p = e.patch;
    this.port.postMessage({
      type: 'patchState',
      topo: p.topology,
      macroPitch: p.macroPitch, macroCutoff: p.macroCutoff, macroDelay: p.macroDelay, flow: p.flow,
      transposeSt: p.transposeSt,
      skrwMixLvl: e.skrwMixLvl,
      stereoWidth: e.stereoWidth,
      combFreeze: e.combFreeze,
      trackMuteMask: e.mod.trackMuteMask,
      bars: p.bars.map((row) => Array.from(row)),
      fx: {
        drive: e.fx.drive, fold: e.fx.fold, crush: e.fx.crush, shimmer: e.fx.shimmer,
        tilt: e.fx.tilt, tiltRes: e.fx.tiltRes,
        chorusRate: e.fx.chorusRate, chorusDepth: e.fx.chorusDepth, chorusMix: e.fx.chorusMix, chorusFbk: e.fx.chorusFbk,
        gateMode: e.fx.gateMode, autopan: e.fx.autopan,
        delaySync: e.fx.delaySync, delayTime: e.fx.delayTime, delayFbk: e.fx.delayFbk, delayDamp: e.fx.delayDamp, delayMix: e.fx.delayMix,
        revSize: e.fx.revSize, revDamp: e.fx.revDamp, revMix: e.fx.revMix,
        masterGlue: e.fx.masterGlue,
      },
      drums: {
        kitId: e.drums.kitId, muteMask: e.drums.muteMask, toFx: e.drums.toFx,
        vTune: Array.from(e.drums.vTune), vDecay: Array.from(e.drums.vDecay),
        vTone: Array.from(e.drums.vTone), vLvl: Array.from(e.drums.vLvl),
        tune: e.drums.tune, drive: e.drums.drive, sidechain: e.drums.sidechain, masterLvl: e.drums.masterLvl,
      },
      synth: {
        bassPreset: e.synth.bassPreset, bassWave: e.synth.bassWave, bassCut: e.synth.bassCut, bassRes: e.synth.bassRes,
        bassAtk: e.synth.bassAtk, bassDec: e.synth.bassDec, bassSus: e.synth.bassSus, bassFEAmt: e.synth.bassFEAmt,
        bassSub: e.synth.bassSub, bassLvl: e.synth.bassLvl, toFx: e.synth.toFx,
        leadPreset: e.synth.leadPreset, leadWave: e.synth.leadWave, leadCut: e.synth.leadCut, leadRes: e.synth.leadRes,
        leadDet: e.synth.leadDet, leadAtk: e.synth.leadAtk, leadRel: e.synth.leadRel, leadFEAmt: e.synth.leadFEAmt,
        leadLvl: e.synth.leadLvl,
      },
    });
  }

  process(_inputs, outputs) {
    const out = outputs[0];
    if (!out || out.length < 2) return true;
    const L = out[0], R = out[1], n = L.length;
    if (!this.running) { L.fill(0); R.fill(0); return true; }
    if (this.buf.length < n * 2) this.buf = new Int32Array(n * 2);
    this.buf.fill(0, 0, n * 2);
    this.engine.renderInt32(this.buf, n);

    for (let i = 0; i < n; i++) {
      L[i] = this.buf[2 * i] / 32768.0;
      R[i] = this.buf[2 * i + 1] / 32768.0;
    }

    if (this.recording) {
      const pcm = new Int16Array(n * 2);
      for (let i = 0; i < n * 2; i++) {
        const v = this.buf[i];
        pcm[i] = v > 32767 ? 32767 : v < -32767 ? -32767 : v;
      }
      this.port.postMessage({ type: 'recChunk', pcm }, [pcm.buffer]);
    }

    this.scopeTick++;
    if ((this.scopeTick & 3) === 0) {
      const ptsX = [], ptsY = [];
      const idx0 = this.engine.scopeIdx;
      for (let k = 0; k < SKR_SCOPE_PTS; k++) {
        const p = (idx0 + k) & (SKR_SCOPE_PTS - 1);
        ptsX.push(Array.from(this.engine.scopeRingX[p]));
        ptsY.push(Array.from(this.engine.scopeRingY[p]));
      }
      const waveL = new Array(64), waveR = new Array(64);
      const step = Math.max(1, n >> 6);
      for (let i = 0; i < 64; i++) {
        const si = Math.min(n - 1, i * step);
        waveL[i] = this.buf[2 * si];
        waveR[i] = this.buf[2 * si + 1];
      }
      this.engine.fx.updateSpec(waveL, waveR);
      this.port.postMessage({
        type: 'telemetry',
        ptsX, ptsY,
        lv: Array.from(this.engine.voiceLvl),
        spec: Array.from(this.engine.fx.specBand),
        waveL, waveR,
        seqStep: this.engine.mod.seqStep,
        drmStep: Array.from(this.engine.mod.drmStep),
        trkStep: Array.from(this.engine.mod.trkStep),
        seqPlaying: this.engine.mod.seqPlaying,
        envLvl: this.engine.mod.env.levelQ15,
        effFlow: Math.max(0, Math.min(1023, this.engine.patch.flow + this.engine.modFlow)),
        liveMode: this.engine.fx.liveMode,
        perfFlags: this.engine.fx.perfFlags,
        bars: this.engine.morphActive ? this.engine.patch.bars.map((r) => Array.from(r)) : null,
      });
    }
    return true;
  }
}

registerProcessor('skrewell-worklet', SkrewellWorklet);
