// SPDX-License-Identifier: GPL-3.0-only
// Exact JS mirror of src/skrewell_dsp.c + src/skrewell_fx.c + src/skrewell_mod.c ("GoM Edition")
import {
  SKR_TAN_Q14, SKR_TANH_Q15, SKR_EXP2_FRAC_Q15, SKR_PITCH_INC,
  SKR_DEL_SMP_Q8, SKR_QRT_Q15, SKR_ONEPOLE_Q15, SKR_SINE_Q15, SKR_PULSE_Q14,
} from './skrewell-tables.js';

export const SKR_NV = 4;
export const SKR_NLEV = SKR_NV * 2;
export const SKR_DELAY_LEN = 8192;
export const SKR_DELAY_MASK = SKR_DELAY_LEN - 1;
export const SKR_CTRL_N = 32;
export const SKR_NUM_BARS = 8;
export const SKR_SCOPE_PTS = 32;

export const SKR_FX_STUT_LEN = 16384;
export const SKR_FX_STUT_MASK = SKR_FX_STUT_LEN - 1;
export const SKR_FX_DEL_LEN = 16384;
export const SKR_FX_DEL_MASK = SKR_FX_DEL_LEN - 1;
export const SKR_FX_REV_LEN = 10240;
export const SKR_FX_CHORUS_LEN = 512;
export const SKR_FX_CHORUS_MASK = SKR_FX_CHORUS_LEN - 1;
export const SKR_SPEC_BANDS = 12;

export const TOPO_LOOP = 0;
export const TOPO_PRE = 1;
export const TOPO_BARE = 2;
export const TOPO_FOLD = 3;
export const TOPO_SHAPE = 4;          // visual engine: the voice traces a closed figure in L/R
export const SHAPE_INC = 1 << 24;     // one revolution per 32-point scope ring (256 samples, 172.27 Hz)

export const FX_LIVE_OFF = 0;
export const FX_LIVE_STUT_4 = 1;
export const FX_LIVE_STUT_8 = 2;
export const FX_LIVE_STUT_16 = 3;
export const FX_LIVE_STUT_32 = 4;
export const FX_LIVE_FREEZE = 5;
export const FX_LIVE_REVERSE = 6;
export const FX_LIVE_TAPE_STOP = 7;

// Combinable live mask (same bits as skrewell_fx.h). One exclusive core runs at a time, chosen by
// priority; the colour bits add on top of it, which is what allows "stutter 32 + 8-bit".
export const LFX_STUT4 = 1 << 0, LFX_STUT8 = 1 << 1, LFX_STUT16 = 1 << 2, LFX_STUT32 = 1 << 3;
export const LFX_FREEZE = 1 << 4, LFX_REVERSE = 1 << 5, LFX_TAPE = 1 << 6;
export const LFX_CRUSH = 1 << 7, LFX_CHOP = 1 << 8, LFX_RING = 1 << 9, LFX_LPF = 1 << 10, LFX_HPF = 1 << 11;
export const LFX_PUMP = 1 << 12;

export function liveCore(mask) {
  if (mask & LFX_TAPE) return FX_LIVE_TAPE_STOP;
  if (mask & LFX_FREEZE) return FX_LIVE_FREEZE;
  if (mask & LFX_REVERSE) return FX_LIVE_REVERSE;
  if (mask & LFX_STUT32) return FX_LIVE_STUT_32;
  if (mask & LFX_STUT16) return FX_LIVE_STUT_16;
  if (mask & LFX_STUT8) return FX_LIVE_STUT_8;
  if (mask & LFX_STUT4) return FX_LIVE_STUT_4;
  return FX_LIVE_OFF;
}

export const PERF_LP_DIVE = 1 << 0;
export const PERF_HP_DROP = 1 << 1;
export const PERF_CRUSH_BLAST = 1 << 2;
export const PERF_ECHO_THROW = 1 << 3;

export const BAR_NAMES = ['PITCH', 'FM', 'AMP', 'AM', 'CUT/HP', 'TYP/LP', 'TIME', 'FBK'];
export const LFO_WAVES = ['SINE', 'TRI', 'SAW', 'SQR', 'CHAOS'];
export const MOD_DSTS = ['OFF', 'FLOW', 'PITCH', 'CUTOFF', 'DELAY', 'TILT', 'DRIVE', 'BASS CUT', 'LEAD CUT'];
export const ENV_MODES = ['DRONE', 'GATE', 'TRIG'];
export const ARP_MODES = ['OFF', 'UP', 'DOWN', 'UP/DN', 'RAND', 'CHAOS'];
export const SCALE_NAMES = ['CHROM', 'MINOR', 'DORIAN', 'PHRYG', 'PENT', 'WHOLE', '5THS'];
export const GATE_NAMES = ['OFF', '1/8', '1/16', '1/32', 'EUCLID', 'CHAOS'];
export const DSYNC_NAMES = ['FREE', '1/16', '1/8', '3/16', '1/4'];

export const SKR_SEQ_STEPS = 64;
export const SKR_EUCL_SLOTS = 9;
export const SKR_NUM_STYLES = 8;
export const DRM_BIT_BD = 1;
export const DRM_BIT_SD = 2;
export const DRM_BIT_CH = 4;
export const DRM_BIT_OH = 8;
export const DRM_BIT_CP = 16;
export const DRM_BIT_PC = 32;
export const DRM_BIT_ACC = 64;
export const DRUM_KITS = ['MINIML', 'DRKTCH', '909CLB', '808SUB', 'DNBBRK', 'INDUS', 'DUBTCH', 'IDMGLC', 'AMBNT', 'ACIDHR', 'ELCTRO', 'LOFIDB'];
export const STYLE_NAMES = ['MINIMAL', 'DRKTECH', 'DNB', 'DUBTECH', 'INDUS', 'IDM', 'AMBIENT', 'ACID'];
export const EUCL_NAMES = ['BD', 'SD', 'CH', 'OH', 'CP', 'PC', 'SKRW', 'BASS', 'LEAD'];
export const DRUM_LANES = ['BD', 'SD', 'CH', 'OH', 'CP', 'PC'];

export const DRM_FX_FILL = 1 << 0;
export const DRM_FX_RATCHET = 1 << 1;
export const DRM_FX_CRUSH = 1 << 2;
export const DRM_FX_NOKICK = 1 << 3;
export const DRM_FX_SLAM = 1 << 4;

export const SYN_FX_OPEN = 1 << 0;
export const SYN_FX_SCREAM = 1 << 1;
export const SYN_FX_OCT = 1 << 2;
export const SYN_FX_DRIVE = 1 << 3;
export const SYN_FX_ECHO = 1 << 4;

export const STEP_BASS_ACT = 1;
export const STEP_BASS_SLIDE = 2;
export const STEP_BASS_ACC = 4;
export const STEP_LEAD_ACT = 1;
export const STEP_LEAD_CHORD = 2;
export const BASS_WAVES = ['ACID', '303SQ', 'SUB808', 'REESE', 'FMBAS', 'GRITBS'];
export const LEAD_WAVES = ['SUPRSW', 'DRKPAD', 'DUBCHD', 'EPKEYS', 'FMBELL', 'PLUCK', 'ORGAN', 'METSTB'];
export const BASS_PRESET_NAMES = ['ACID303', 'DEEPSUB', 'RUMBLE', 'REESEDB', 'FMLATLY', 'MINPLK', 'DRKSAW', 'HOLLOW', 'SUB808', 'TECHGRT', 'DUBSUB', 'NEURORS', 'DONKFM', 'WOBBLE', 'INDUSBS', 'SILKSUB'];
export const LEAD_PRESET_NAMES = ['DUBSTAB', 'DRKPAD', 'SUPERSW', 'DXRHODS', 'GLASBEL', 'MINPLK', 'CYBORG', 'INDSTAB', 'ICEPAD', 'ACIDLD', 'CHRDTEC', 'BELLPAD', 'ORGAN8', 'RESPLK', 'VOIDDRN', 'IDMKEY'];

const BASS_PRESETS_SPEC = [
  [0,360,640,12,420,340,760,220], [2,420,180,15,520,780,260,480], [0,220,280,45,620,520,420,760], [3,520,320,30,580,860,380,420],
  [4,640,200,10,360,240,780,320], [1,340,420, 8,290,120,680,260], [0,300,480,18,460,440,580,540], [1,440,520,22,480,620,490,360],
  [2,560,120,10,740, 80,180,640], [5,420,580,10,410,380,690,480], [2,320,340,25,540,680,420,720], [3,610,680,20,520,820,620,520],
  [4,720,310, 8,280,140,860,200], [1,480,720,35,600,740,720,460], [5,490,640,10,440,560,780,620], [2,620,220,35,640,880,210,320],
];
const LEAD_PRESETS_SPEC = [
  [2,480,460,420, 12,390,680], [1,440,240,540,320,780,360], [0,690,220,580, 25,480,480], [3,740,160,280, 10,560,640],
  [4,820,220,340, 10,720,760], [5,560,420,320,  8,280,720], [7,610,520,460, 15,420,680], [7,680,680,620,  8,310,790],
  [1,660,360,640,380,840,420], [5,520,760,240, 10,360,840], [2,580,540,480, 10,340,740], [4,680,280,440,180,820,520],
  [6,760,140,240, 12,240,220], [5,440,690,380,  8,320,820], [0,360,380,760,460,880,340], [3,780,320,360,  8,260,710],
];

const DRM_ENV_MAX_Q24 = 32767 << 9;
const DRM_ENV_FLOOR_Q24 = 16 << 9;
const SYN_ENV_MAX_Q24 = 32767 << 9;
const SYN_ENV_FLOOR_Q24 = 12 << 9;
const HAT_OSC_BASE = [19996200, 29648500, 35998900, 50910800, 52595900, 77919900];
const DRM_SEMI_Q15 = [
  16384,17358,18390,19484,20643,21870,23170,24548,26008,27554,29193,30929,
  32768,
  34717,36781,38968,41285,43740,46341,49097,52016,55109,58386,61858,65536,
];

const DRM_KITS_SPEC = [
  { bdMode:0, bdInc:4675152, bdSw:28000000, bdSwR:4200, bdR:440, bdSat:90,  sdMode:4, sdInc:37011600, sdBR:2200, sdNR:1100, sdHpG:2100, hatMode:1, hatPitchQ12:3400, hatHpG:6400,  chR:2600, ohR:360, cpMode:3, cpR:680, cpBpG:2600, cpGap:260, pcMode:4, pcCar:27271700, pcMod:68179250,  pcR:640, defDrv:110 },
  { bdMode:2, bdInc:4382955, bdSw:36000000, bdSwR:3800, bdR:250, bdSat:240, sdMode:3, sdInc:18505800, sdBR:880,  sdNR:420,  sdHpG:2200, hatMode:2, hatPitchQ12:2900, hatHpG:5200,  chR:1650, ohR:240, cpMode:2, cpR:340, cpBpG:1300, cpGap:280, pcMode:2, pcCar:19479800, pcMod:53180000,  pcR:340, defDrv:320 },
  { bdMode:0, bdInc:5259546, bdSw:33000000, bdSwR:3500, bdR:360, bdSat:120, sdMode:0, sdInc:19479800, sdBR:1080, sdNR:480,  sdHpG:3100, hatMode:0, hatPitchQ12:4500, hatHpG:10800, chR:1950, ohR:310, cpMode:0, cpR:390, cpBpG:1950, cpGap:340, pcMode:0, pcCar:14609800, pcMod:29219600,  pcR:430, defDrv:150 },
  { bdMode:1, bdInc:3798560, bdSw:17500000, bdSwR:2300, bdR:125, bdSat:60,  sdMode:1, sdInc:17531800, sdBR:960,  sdNR:440,  sdHpG:4200, hatMode:0, hatPitchQ12:4100, hatHpG:12500, chR:2200, ohR:250, cpMode:1, cpR:330, cpBpG:1450, cpGap:510, pcMode:1, pcCar:52595460, pcMod:77919900,  pcR:420, defDrv:80 },
  { bdMode:3, bdInc:6623132, bdSw:39000000, bdSwR:5200, bdR:680, bdSat:150, sdMode:2, sdInc:22401800, sdBR:1250, sdNR:620,  sdHpG:3800, hatMode:3, hatPitchQ12:4800, hatHpG:9600,  chR:2400, ohR:410, cpMode:0, cpR:520, cpBpG:2400, cpGap:290, pcMode:0, pcCar:17531800, pcMod:35063600,  pcR:620, defDrv:210 },
  { bdMode:2, bdInc:4869950, bdSw:45000000, bdSwR:4400, bdR:290, bdSat:360, sdMode:3, sdInc:21427800, sdBR:760,  sdNR:340,  sdHpG:2600, hatMode:2, hatPitchQ12:2400, hatHpG:4800,  chR:1400, ohR:220, cpMode:2, cpR:290, cpBpG:1150, cpGap:240, pcMode:2, pcCar:23375800, pcMod:64283450,  pcR:290, defDrv:480 },
  { bdMode:5, bdInc:4090758, bdSw:21000000, bdSwR:2800, bdR:260, bdSat:50,  sdMode:4, sdInc:33115600, sdBR:1950, sdNR:900,  sdHpG:1700, hatMode:1, hatPitchQ12:3100, hatHpG:3400,  chR:1850, ohR:210, cpMode:3, cpR:460, cpBpG:1900, cpGap:360, pcMode:5, pcCar:25323700, pcMod:42206166,  pcR:260, defDrv:160 },
  { bdMode:4, bdInc:5843940, bdSw:48000000, bdSwR:5800, bdR:580, bdSat:120, sdMode:5, sdInc:24349700, sdBR:1600, sdNR:850,  sdHpG:5200, hatMode:0, hatPitchQ12:6400, hatHpG:14800, chR:3900, ohR:480, cpMode:0, cpR:660, cpBpG:3200, cpGap:210, pcMode:3, pcCar:42855500, pcMod:108000000, pcR:720, defDrv:190 },
  { bdMode:5, bdInc:3895960, bdSw:14000000, bdSwR:1900, bdR:170, bdSat:20,  sdMode:5, sdInc:16557800, sdBR:920,  sdNR:480,  sdHpG:2400, hatMode:3, hatPitchQ12:3600, hatHpG:4200,  chR:1250, ohR:140, cpMode:3, cpR:310, cpBpG:1200, cpGap:450, pcMode:5, pcCar:21427800, pcMod:35713000,  pcR:210, defDrv:40 },
  { bdMode:2, bdInc:5454344, bdSw:44000000, bdSwR:4900, bdR:330, bdSat:410, sdMode:2, sdInc:20940800, sdBR:1100, sdNR:460,  sdHpG:3400, hatMode:0, hatPitchQ12:5200, hatHpG:11800, chR:2100, ohR:290, cpMode:2, cpR:360, cpBpG:1850, cpGap:260, pcMode:3, pcCar:35063600, pcMod:87659000,  pcR:540, defDrv:520 },
  { bdMode:4, bdInc:5064748, bdSw:36000000, bdSwR:4600, bdR:420, bdSat:100, sdMode:1, sdInc:18505800, sdBR:1050, sdNR:540,  sdHpG:4400, hatMode:0, hatPitchQ12:4900, hatHpG:13200, chR:2350, ohR:320, cpMode:1, cpR:410, cpBpG:1650, cpGap:440, pcMode:1, pcCar:52595460, pcMod:77919900,  pcR:470, defDrv:140 },
  { bdMode:5, bdInc:4285556, bdSw:22000000, bdSwR:3100, bdR:310, bdSat:190, sdMode:4, sdInc:29219700, sdBR:1450, sdNR:660,  sdHpG:1400, hatMode:1, hatPitchQ12:2700, hatHpG:2600,  chR:1750, ohR:260, cpMode:3, cpR:430, cpBpG:1100, cpGap:380, pcMode:4, pcCar:21427800, pcMod:53569500,  pcR:520, defDrv:280 },
];

function drmSineQ15(ph) {
  const p = ph >>> 0, idx = (p >>> 24) & 255, frac = (p >>> 16) & 255;
  const a = SKR_SINE_Q15[idx], b = SKR_SINE_Q15[(idx + 1) & 255];
  return a + (((b - a) * frac) >> 8);
}
function drmPitchMulQ15(v, semiOfs = 0) {
  const val = clamp(v | 0, 0, 1023);
  const base = val <= 512 ? (16384 + (val << 5)) : (32768 + ((val - 512) << 6));
  const si = clamp((semiOfs | 0) + 12, 0, 24);
  return Math.floor((base * DRM_SEMI_Q15[si]) / 32768);
}
function drmFoldQ15(x) {
  let y = x | 0;
  while (y > 32767 || y < -32767) {
    if (y > 32767) y = 65534 - y;
    if (y < -32767) y = -65534 - y;
  }
  return y;
}
function drmDecayRate(baseRate, vDec) {
  const val = clamp(vDec | 0, 0, 1023);
  const multQ8 = val <= 512 ? (768 - val) : (256 - (((val - 512) * 154) >> 9));
  return Math.max(24, (baseRate * multQ8) >> 8);
}

function drmEnvDecay(envQ24, rate) {
  let d = ((envQ24 >>> 10) * rate) >>> 10;
  if (d === 0) d = 1;
  return (envQ24 > d + DRM_ENV_FLOOR_Q24) ? ((envQ24 - d) >>> 0) : 0;
}
function synTanhQ15(x) {
  const neg = x < 0, ax = (neg ? -x : x) >> 1;
  if (ax >= 65536) return neg ? -32767 : 32767;
  const idx = ax >> 8, frac = ax & 255;
  const y = SKR_TANH_Q15[idx] + (((SKR_TANH_Q15[idx + 1] - SKR_TANH_Q15[idx]) * frac) >> 8);
  return neg ? -y : y;
}
function synPolyPulseQ15(ph, inc, pw) {
  const s1 = synPolySawQ15(ph >>> 0, inc >>> 0);
  const s2 = synPolySawQ15((ph + pw) >>> 0, inc >>> 0);
  return clamp((s1 - s2) >> 1, -32767, 32767);
}
function makeSvfCoefDirect(gQ14, kQ14) {
  const g = gQ14 | 0, k = clamp(kQ14 | 0, 1200, 32767);
  const denom = 16384 + Math.floor((g * (g + k)) / 16384);
  const a1 = Math.min(32768, Math.floor((1 << 29) / denom));
  const a2 = Math.min(32768, (g * a1) >> 14);
  return { a1, a2, gQ14: Math.min(32767, g), kQ14: k };
}
function makeSvfCoef(pos0_1023, res0_1023) {
  const p = clamp(pos0_1023 | 0, 0, 1023);
  const q8 = (p * 255) >> 2, idx = q8 >> 8, frac = q8 & 255;
  const ga = SKR_TAN_Q14[idx], gb = SKR_TAN_Q14[idx < 255 ? idx + 1 : 255];
  const g = ga + (((gb - ga) * frac) >> 8);
  const r = clamp(res0_1023 | 0, 0, 1023);
  const kQ14 = 28000 - ((r * 24500) >> 10);
  return makeSvfCoefDirect(g, kQ14);
}
function synAtkStepQ24(knob) {
  const ms = 2 + ((knob * knob) >> 10);
  return Math.max(64, Math.floor(SYN_ENV_MAX_Q24 / Math.max(1, ms * 44)));
}
function synExpRate(knob, minMs) {
  const ms = minMs + ((knob * knob) >> 8);
  return clamp(Math.floor(109500 / Math.max(1, ms)), 18, 12000);
}
function synDecayToward(envQ24, tgtQ24, rate) {
  if (envQ24 <= tgtQ24) return tgtQ24;
  const diff = envQ24 - tgtQ24;
  let d = ((diff >>> 10) * rate) >>> 10;
  if (d === 0) d = 1;
  return (diff > d + SYN_ENV_FLOOR_Q24) ? ((envQ24 - d) >>> 0) : tgtQ24;
}
const SYN_INC_C9 = [
  815363807, 863847862, 915214929, 969636441,
  1027294024, 1088380105, 1153098554, 1221665363,
  1294309365, 1371273005, 1452813141, 1539201906,
];
function synNoteInc(note) {
  const n = clamp(note | 0, 24, 108), oct = Math.floor(n / 12);
  return (SYN_INC_C9[n % 12] >>> (10 - oct)) >>> 0;
}
function synPolySawQ15(ph, inc) {
  const p = ph >>> 0, i = inc >>> 0;
  const naive = (p >>> 16) - 32768;
  const d = (i >>> 8) || 1;
  if (p < i) {
    const t = Math.floor(p / d);
    const corr = (t + t - ((t * t) >> 8) - 256) << 7;
    return clamp(naive - corr, -32767, 32767);
  }
  const wrap = 4294967296 - p;
  if (wrap < i) {
    const t = Math.floor(wrap / d);
    const corr = (t + t - ((t * t) >> 8) - 256) << 7;
    return clamp(naive + corr, -32767, 32767);
  }
  return naive;
}
function synScaleStep(note, scaleId, deg) {
  if (!scaleId || scaleId > 6) return note + (deg === 2 ? 3 : (deg === 4 ? 7 : deg));
  if (scaleId === 6) return note + (deg === 2 ? 7 : (deg === 4 ? 12 : deg * 5));
  const mask = SCALE_MASKS[scaleId];
  let cur = note | 0, rem = deg;
  while (rem > 0 && cur < 108) {
    cur++;
    const oct = Math.floor(cur / 12), semi = cur - oct * 12;
    if ((mask >> semi) & 1) rem--;
  }
  return cur;
}
function drmSatQ15(x) {
  const neg = x < 0, ax = neg ? -x : x;
  if (ax <= 24576) return x | 0;
  if (ax >= 49152) return neg ? -32767 : 32767;
  const e = ax - 24576;
  const y = Math.min(32767, 24576 + (e >> 1) - ((e * e) >> 17));
  return neg ? -y : y;
}

const SCALE_MASKS = [0x0fff, 0x0ab5, 0x0ad5, 0x0ab3, 0x05a9, 0x0555, 0x0081];
const EUCLID_GATE_MASK = 0x9249;
const SPEC_COEF_Q15 = [210, 340, 540, 860, 1360, 2150, 3400, 5300, 8200, 12600, 19000, 28000];

export const SKR_PRESETS = [
  {
    name: 'STAGNUM', topo: TOPO_LOOP, pitchM: 512, cutM: 540, delM: 680, flow: 220,
    bars: [[360, 382, 405, 420], [260, 520, 780, 40], [820, 760, 790, 720], [510, 760, 40, 260], [210, 240, 190, 270], [680, 620, 740, 600], [860, 910, 820, 950], [940, 920, 960, 910]]
  },
  {
    name: 'GRANDO', topo: TOPO_LOOP, pitchM: 560, cutM: 512, delM: 310, flow: 860,
    bars: [[280, 540, 720, 910], [750, 120, 960, 410], [900, 820, 880, 760], [340, 880, 160, 620], [320, 450, 280, 520], [780, 650, 860, 700], [180, 290, 140, 360], [840, 780, 890, 810]]
  },
  {
    name: 'UNUM', topo: TOPO_PRE, pitchM: 512, cutM: 560, delM: 480, flow: 640,
    bars: [[210, 430, 640, 840], [340, 340, 340, 340], [880, 740, 820, 680], [340, 340, 340, 340], [420, 560, 680, 760], [240, 480, 640, 880], [420, 550, 630, 380], [890, 860, 920, 840]]
  },
  {
    name: 'VITRUM', topo: TOPO_PRE, pitchM: 640, cutM: 740, delM: 390, flow: 520,
    bars: [[580, 690, 760, 850], [512, 820, 200, 640], [720, 660, 740, 620], [820, 200, 640, 512], [720, 810, 770, 860], [880, 920, 800, 960], [260, 330, 220, 410], [760, 720, 800, 740]]
  },
  {
    name: 'LIMUS', topo: TOPO_LOOP, pitchM: 360, cutM: 440, delM: 740, flow: 360,
    bars: [[140, 185, 230, 270], [256, 512, 768, 128], [940, 880, 910, 840], [768, 256, 512, 40], [140, 180, 160, 210], [460, 520, 440, 550], [780, 850, 910, 720], [950, 930, 940, 900]]
  },
  {
    name: 'CHORDA', topo: TOPO_BARE, pitchM: 512, cutM: 512, delM: 512, flow: 260,
    bars: [[360, 445, 505, 595], [256, 512, 768, 100], [860, 720, 640, 560], [512, 768, 256, 880], [500, 500, 500, 500], [500, 500, 500, 500], [340, 410, 470, 530], [910, 890, 920, 880]]
  },
  {
    name: 'AETHER', topo: TOPO_PRE, pitchM: 580, cutM: 620, delM: 610, flow: 310,
    bars: [[420, 495, 565, 680], [340, 680, 20, 980], [780, 700, 740, 650], [680, 340, 980, 20], [520, 610, 580, 690], [320, 440, 380, 510], [720, 790, 850, 690], [930, 900, 950, 890]]
  },
  {
    name: 'FERRUM', topo: TOPO_LOOP, pitchM: 540, cutM: 590, delM: 260, flow: 740,
    bars: [[480, 615, 730, 890], [680, 320, 910, 120], [880, 840, 860, 790], [900, 100, 650, 380], [440, 530, 480, 620], [720, 790, 680, 840], [120, 165, 210, 145], [920, 880, 940, 870]]
  },
  {
    name: 'FRACTURA', topo: TOPO_LOOP, pitchM: 450, cutM: 480, delM: 420, flow: 940,
    bars: [[110, 760, 290, 940], [980, 40, 620, 310], [960, 310, 880, 450], [140, 920, 480, 770], [190, 580, 310, 740], [610, 840, 540, 910], [240, 680, 130, 890], [960, 780, 920, 690]]
  },
  {
    name: 'NEBULA', topo: TOPO_BARE, pitchM: 480, cutM: 512, delM: 660, flow: 430,
    bars: [[310, 385, 455, 530], [512, 820, 190, 640], [840, 780, 820, 760], [180, 440, 720, 960], [500, 500, 500, 500], [500, 500, 500, 500], [690, 740, 810, 870], [880, 910, 860, 920]]
  },
  {
    name: 'VORTEX', topo: TOPO_LOOP, pitchM: 512, cutM: 520, delM: 500, flow: 780,
    bars: [[330, 470, 610, 750], [341, 682, 1023, 0], [860, 860, 860, 860], [341, 682, 1023, 0], [290, 390, 490, 590], [660, 720, 780, 840], [380, 460, 540, 620], [910, 910, 910, 910]]
  },
  {
    name: 'CRYSTAL', topo: TOPO_PRE, pitchM: 720, cutM: 780, delM: 320, flow: 480,
    bars: [[640, 720, 810, 910], [80, 940, 380, 640], [790, 740, 820, 710], [640, 380, 940, 80], [640, 710, 790, 850], [490, 620, 750, 880], [160, 210, 270, 320], [880, 850, 910, 830]]
  },
  {
    name: 'FOLDRA', topo: TOPO_FOLD, pitchM: 500, cutM: 560, delM: 460, flow: 540,
    bars: [[320, 440, 560, 680], [420, 840, 180, 620], [860, 820, 780, 740], [210, 640, 480, 900], [310, 420, 380, 490], [610, 690, 580, 740], [320, 410, 360, 470], [900, 880, 920, 860]]
  },
  {
    name: 'ABYSS', topo: TOPO_LOOP, pitchM: 310, cutM: 380, delM: 840, flow: 320,
    bars: [[110, 145, 195, 240], [256, 512, 768, 128], [960, 900, 920, 860], [512, 256, 768, 128], [130, 160, 140, 190], [420, 480, 400, 510], [880, 940, 980, 840], [960, 940, 970, 920]]
  },
  {
    name: 'SOLIS', topo: TOPO_PRE, pitchM: 540, cutM: 660, delM: 520, flow: 240,
    bars: [[390, 460, 530, 600], [120, 380, 640, 900], [840, 790, 810, 760], [340, 680, 40, 512], [520, 590, 560, 630], [260, 340, 300, 420], [460, 530, 490, 580], [920, 900, 940, 880]]
  },
  {
    name: 'KINETIC', topo: TOPO_LOOP, pitchM: 620, cutM: 640, delM: 180, flow: 890,
    bars: [[440, 690, 310, 880], [920, 180, 740, 460], [910, 860, 890, 830], [680, 120, 840, 380], [380, 520, 440, 610], [790, 710, 860, 650], [90, 130, 110, 160], [860, 820, 890, 840]]
  },
  {
    name: 'PLASMA', topo: TOPO_FOLD, pitchM: 560, cutM: 610, delM: 380, flow: 720,
    bars: [[280, 510, 640, 790], [620, 240, 880, 410], [880, 840, 810, 770], [410, 820, 290, 680], [440, 560, 490, 640], [680, 760, 640, 810], [220, 310, 260, 380], [930, 900, 950, 890]]
  },
  {
    name: 'MONOLITH', topo: TOPO_LOOP, pitchM: 400, cutM: 490, delM: 240, flow: 810,
    bars: [[190, 260, 390, 520], [780, 340, 960, 160], [980, 940, 960, 910], [840, 420, 920, 210], [280, 360, 420, 510], [740, 810, 690, 860], [140, 180, 120, 210], [950, 930, 960, 920]]
  },
  {
    name: 'SPECTRA', topo: TOPO_PRE, pitchM: 680, cutM: 710, delM: 290, flow: 410,
    bars: [[520, 650, 740, 870], [320, 680, 940, 180], [780, 720, 760, 690], [640, 240, 860, 420], [610, 690, 740, 810], [420, 510, 460, 580], [190, 240, 290, 340], [890, 860, 910, 840]]
  },
  {
    name: 'PULSAR', topo: TOPO_FOLD, pitchM: 480, cutM: 520, delM: 210, flow: 910,
    bars: [[240, 480, 720, 960], [840, 420, 140, 680], [920, 870, 900, 840], [310, 760, 520, 940], [340, 480, 410, 580], [720, 800, 680, 850], [160, 220, 140, 280], [910, 880, 930, 860]]
  },
  {
    name: 'VELVET', topo: TOPO_BARE, pitchM: 460, cutM: 512, delM: 580, flow: 190,
    bars: [[300, 365, 435, 505], [180, 440, 700, 920], [820, 780, 800, 740], [240, 520, 780, 120], [500, 500, 500, 500], [500, 500, 500, 500], [480, 540, 600, 660], [890, 870, 900, 860]]
  },
  {
    name: 'ACIDIC', topo: TOPO_LOOP, pitchM: 440, cutM: 620, delM: 340, flow: 670,
    bars: [[220, 340, 460, 580], [512, 820, 240, 690], [900, 850, 880, 820], [340, 680, 180, 840], [480, 620, 540, 690], [680, 740, 620, 790], [260, 320, 380, 440], [940, 910, 950, 890]]
  },
  {
    name: 'CYBERIA', topo: TOPO_FOLD, pitchM: 530, cutM: 600, delM: 430, flow: 760,
    bars: [[370, 510, 660, 810], [740, 210, 920, 480], [890, 840, 870, 810], [480, 910, 220, 690], [390, 510, 450, 590], [660, 740, 620, 790], [290, 370, 330, 420], [930, 900, 940, 880]]
  },
  {
    name: 'OMEGA', topo: TOPO_FOLD, pitchM: 410, cutM: 470, delM: 760, flow: 610,
    bars: [[160, 310, 540, 820], [340, 680, 1020, 60], [940, 900, 920, 880], [680, 1020, 60, 340], [210, 320, 430, 540], [590, 680, 640, 740], [640, 760, 840, 920], [970, 950, 980, 940]]
  },
  // ---- the SHAPE family (same eight presets as skrewell_dsp.c): the voice draws a figure in L/R
  {
    name: 'CIRCLE', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [900, 900, 900, 900], [0, 0, 0, 0], [64, 64, 64, 64], [0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0]]
  },
  {
    name: 'HEXAGON', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [880, 880, 880, 880], [0, 0, 0, 0], [750, 750, 750, 750], [0, 0, 0, 0], [320, 320, 320, 320], [0, 0, 0, 0]]
  },
  {
    name: 'RHOMBUS', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [880, 880, 880, 880], [0, 0, 0, 0], [880, 880, 880, 880], [0, 0, 0, 0], [110, 110, 110, 110], [0, 0, 0, 0]]
  },
  {
    name: 'STAR', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [860, 860, 860, 860], [0, 0, 0, 0], [1000, 1000, 1000, 1000], [0, 0, 0, 0], [210, 210, 210, 210], [0, 0, 0, 0]]
  },
  {
    name: 'TRIANG', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [880, 880, 880, 880], [0, 0, 0, 0], [650, 650, 650, 650], [0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0]]
  },
  {
    name: 'LISSAJ', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [900, 900, 900, 900], [0, 0, 0, 0], [64, 64, 64, 64], [1023, 1023, 1023, 1023], [0, 0, 0, 0], [0, 0, 0, 0]]
  },
  {
    name: 'LISS32', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [900, 900, 900, 900], [0, 0, 0, 0], [64, 64, 64, 64], [1023, 1023, 1023, 1023], [256, 256, 256, 256], [0, 0, 0, 0]]
  },
  {
    name: 'GEOMET', topo: TOPO_SHAPE, pitchM: 512, cutM: 512, delM: 512, flow: 512,
    bars: [[512, 512, 512, 512], [0, 0, 0, 0], [920, 820, 880, 840], [0, 0, 0, 0], [64, 750, 1000, 64], [0, 0, 0, 1023], [0, 320, 210, 512], [0, 0, 0, 0]]
  },
];

const REV_COMB_LEN = [887, 997, 1117, 1231, 911, 1021, 1141, 1259];
const REV_COMB_OFS = [0, 887, 1884, 3001, 4232, 5143, 6164, 7305];
const REV_AP_LEN = [241, 347, 263, 367];
const REV_AP_OFS = [8564, 8805, 9152, 9415];

function clamp(v, lo, hi) { return v < lo ? lo : v > hi ? hi : v; }
function mulSr(a, b, shift) { return Math.floor((a * b) / (1 << shift)); }

// Per-step trig condition (the P-lock PROB field doubles as the selector; same codes as skrewell_mod.c):
// 0 = global probability, 1..9 = 10..90 %, 10 = always, 11..13 = 1:2/1:4/1:8, 14 = PRE, 15 = NEI, 16 = FILL.
// The probability part is left to the caller (it owns the RNG); this only answers the condition part.
export function condGate(code, prevHit, fillActive, cycle) {
  if (code <= 10) return true;
  if (code <= 13) { const n = 2 << (code - 11); return (cycle % n) === 0; }
  if (code === 14) return !!prevHit;
  if (code === 15) return !prevHit;
  return !!fillActive;
}

// Pitch-bend multiplier (Q16) for a bend in 1/4096 semitone — the same polynomial as skrewell_synth.c
// (2^x to the square term; error < 0.5 cent at full deflection over BEND_RANGE = 2 semitones).
export function bendQ16For(bendQ12) {
  const st = Math.max(-8192, Math.min(8192, bendQ12 | 0));
  return 65536 + ((3785 * st) >> 12) + ((109 * ((st * st) >> 12)) >> 12);
}

export function quantizeSt(st, scaleId) {  if (!scaleId || scaleId > 6) return st | 0;
  const mask = SCALE_MASKS[scaleId];
  const oct = st >= 0 ? Math.floor(st / 12) : -Math.floor(((-st) + 11) / 12);
  const semi = st - oct * 12;
  let best = 0, bestD = 99;
  for (let d = 0; d < 12; d++) {
    if ((mask >> d) & 1) {
      const dist = Math.abs(d - semi);
      if (dist < bestD) { bestD = dist; best = d; }
    }
  }
  return oct * 12 + best;
}

function lut256(tbl, pos) {
  const p = clamp(pos | 0, 0, 1023);
  const q8 = (p * 255) >> 2, idx = q8 >> 8, frac = q8 & 255;
  const a = tbl[idx], b = tbl[idx + 1];
  return a + Math.floor(((b - a) * frac) / 256);
}

function shapeBar(v, pos) {
  v = clamp(v | 0, 0, 1023); pos = clamp(pos | 0, 0, 1023);
  if (v === 0) return 0; if (v >= 1023) return 1023;
  const vQ15 = ((v << 15) / 1023) | 0;
  let outQ15;
  if (pos <= 512) {
    const v2 = mulSr(vQ15, vQ15, 15), v4 = mulSr(v2, v2, 15);
    outQ15 = v4 + mulSr(vQ15 - v4, pos, 9);
  } else {
    const p2 = pos - 512, q8 = (vQ15 * 256) >> 15, qidx = q8 > 255 ? 255 : q8, qsub = vQ15 - (qidx << 7);
    const vqQ15 = SKR_QRT_Q15[qidx] + (((SKR_QRT_Q15[qidx + 1] - SKR_QRT_Q15[qidx]) * qsub) >> 7);
    outQ15 = vQ15 + (((vqQ15 - vQ15) * p2) >> 9);
  }
  return ((outQ15 * 1023) >> 15) | 0;
}

function skrExp2Q15(xQ12) {
  xQ12 = clamp(xQ12 | 0, -24576, 24576);
  const ipart = xQ12 >= 0 ? (xQ12 >> 12) : -(((-xQ12) + 4095) >> 12);
  const fQ12 = xQ12 - ipart * 4096, idx = fQ12 >> 4, sub = fQ12 & 15;
  const fracQ15 = SKR_EXP2_FRAC_Q15[idx] + (((SKR_EXP2_FRAC_Q15[idx + 1] - SKR_EXP2_FRAC_Q15[idx]) * sub) >> 4);
  if (ipart >= 0) return fracQ15 * (1 << ipart);
  return Math.floor(fracQ15 / (1 << -ipart));
}

function skrTanhQ15(xQ14) {
  const neg = xQ14 < 0, ax = neg ? -xQ14 : xQ14;
  if (ax >= 65536) return neg ? -32767 : 32767;
  const idx = ax >> 8, frac = ax & 255;
  const y = SKR_TANH_Q15[idx] + (((SKR_TANH_Q15[idx + 1] - SKR_TANH_Q15[idx]) * frac) >> 8);
  return neg ? -y : y;
}
function skrTanhQ14(xQ14) { return skrTanhQ15(xQ14) >> 1; }

function skrFoldQ14(x) {
  let v = x + (x >> 1);
  for (let pass = 0; pass < 4; pass++) {
    if (v > 16384) v = 32768 - v;
    else if (v < -16384) v = -32768 - v;
    else break;
  }
  return clamp(v, -16384, 16384);
}

function fastSatQ14(x) {
  const neg = x < 0, ax = neg ? -x : x;
  if (ax <= 12288) return x | 0;
  if (ax >= 20480) return neg ? -16384 : 16384;
  const e = ax - 12288;
  const y = 12288 + e - ((e * e) >> 14);
  return neg ? -y : y;
}

export class SkrewellEngine {
  constructor(seed = 0x534b5257) {
    this.rng = seed >>> 0;
    this.patch = {
      bars: Array.from({ length: SKR_NUM_BARS }, () => new Uint16Array(SKR_NV)),
      macroPitch: 512, macroCutoff: 512, macroDelay: 512, flow: 220,
      topology: TOPO_LOOP, transposeSt: 0, masterQ15: 24576,
    };
    this.modPitch = 0; this.modCutoff = 0; this.modDelay = 0; this.modFlow = 0;
    this.modTranspose = 0; this.modAmpQ15 = 32767;
    this.voiceMuteMask = 0;
    this.stereoWidth = 640;
    this.combFreeze = false;

    this.morphActive = false; this.morphSpeed = 240;
    this.morphTarget = Array.from({ length: SKR_NUM_BARS }, () => new Uint16Array(SKR_NV));
    this.morphQ16 = Array.from({ length: SKR_NUM_BARS }, () => new Uint32Array(SKR_NV));

    this.baseInc = new Uint32Array(SKR_NV); this.delSmpQ8 = new Uint32Array(SKR_NV);
    this.ampQ14 = new Int32Array(SKR_NV); this.fbkQ14 = new Int32Array(SKR_NV);
    this.typQ12 = new Int32Array(SKR_NV); this.fmPosQ12 = new Int32Array(SKR_NV);
    this.amPosQ12 = new Int32Array(SKR_NV); this.cutGQ14 = new Uint16Array(SKR_NV);
    this.lpGQ14 = new Uint16Array(SKR_NV);
    this.cutC = Array.from({ length: SKR_NV }, () => ({ a1: 0, a2: 0, a3: 0, kQ14: 16384 }));
    this.lpC = Array.from({ length: SKR_NV }, () => ({ a1: 0, a2: 0, a3: 0, kQ14: 16384 }));

    this.fmLogQ12 = 0; this.amDepthQ12 = 0; this.filtKQ14 = 16384; this.nrmFloorQ14 = 16384;
    this.relCoefQ15 = 32700; this.smCoefQ15 = 128;

    this.phase = new Uint32Array(SKR_NLEV);
    this.y = new Int32Array(SKR_NLEV); this.yPrev = new Int32Array(SKR_NLEV);
    this.svfA = Array.from({ length: SKR_NLEV }, () => ({ ic1: 0, ic2: 0, lp: 0, bp: 0, hp: 0 }));
    this.svfB = Array.from({ length: SKR_NLEV }, () => ({ ic1: 0, ic2: 0, lp: 0, bp: 0, hp: 0 }));
    this.normEnv = new Int32Array(SKR_NLEV); this.normSm = new Int32Array(SKR_NLEV);
    this.normInvQ15 = new Int32Array(SKR_NLEV);
    this.delW = new Uint16Array(SKR_NLEV);
    this.delayBuf = Array.from({ length: SKR_NLEV }, () => new Int16Array(SKR_DELAY_LEN));
    this.dcxL = 0; this.dcyL = 0; this.dcxR = 0; this.dcyR = 0;

    this.scopeLpX = new Int32Array(SKR_NV);
    this.scopeLpY = new Int32Array(SKR_NV);
    this.scopeX = new Int16Array(SKR_NV); this.scopeY = new Int16Array(SKR_NV);
    this.scopeRingX = Array.from({ length: SKR_SCOPE_PTS }, () => new Int16Array(SKR_NV));
    this.scopeRingY = Array.from({ length: SKR_SCOPE_PTS }, () => new Int16Array(SKR_NV));
    this.scopeIdx = 0; this.voiceLvl = new Uint16Array(SKR_NV); this.ctrlRem = 0;

    this.fx = {
      busEnvQ15: 0, busPeak: 0,
      drive: 0, fold: 0, crush: 0, shimmer: 0, modDrive: 0,
      tilt: 512, tiltRes: 280, modTilt: 0,
      chorusRate: 260, chorusDepth: 480, chorusMix: 0, chorusFbk: 0,
      gateMode: 0, autopan: 0,
      liveMode: FX_LIVE_OFF, livePrevMode: FX_LIVE_OFF, perfFlags: 0,
      liveMask: 0, chopPh: 0, ringPh: 0, pumpPh: 0,
      delaySync: 0, delayTime: 360, delayFbk: 380, delayDamp: 450, delayMix: 0,
      revSize: 680, revDamp: 420, revMix: 0,
      masterGlue: 320, fxRng: 0x7713beef,
      crushCnt: 0, crushHoldL: 0, crushHoldR: 0,
      shimHpL: 0, shimHpR: 0, shimPrevL: 0, shimPrevR: 0,
      tiltIc1L: 0, tiltIc2L: 0, tiltIc1R: 0, tiltIc2R: 0,
      chorusW: 0, chorusPh: 0, gateAcc: 0, gateStep: 0, gateEnvQ15: 32767, panPh: 0,
      stutW: 0, stutFreezeAnchor: 0, stutPlayPos: 0, stutSliceLen: 5512,
      tapePosQ16: 0, tapeSpdQ16: 65536,
      delW: 0, delCurLQ8: 5000 << 8, delCurRQ8: 3750 << 8, delLpL: 0, delLpR: 0,
      revCombPos: new Uint16Array(8), revCombLp: new Int32Array(8), revApPos: new Uint16Array(4),
      stutBuf: [new Int16Array(SKR_FX_STUT_LEN), new Int16Array(SKR_FX_STUT_LEN)],
      delBuf: [new Int16Array(SKR_FX_DEL_LEN), new Int16Array(SKR_FX_DEL_LEN)],
      revBuf: new Int16Array(SKR_FX_REV_LEN),
      chorusBuf: [new Int16Array(SKR_FX_CHORUS_LEN), new Int16Array(SKR_FX_CHORUS_LEN)],
      specLp: new Int32Array(SKR_SPEC_BANDS), specBand: new Uint16Array(SKR_SPEC_BANDS),
      updateSpec: null,
    };
    this.fx.updateSpec = (waveL, waveR) => {
      const fx = this.fx;
      const len = Math.min(waveL.length, waveR.length);
      for (let n = 0; n < len; n++) {
        const xM = (waveL[n] + waveR[n]) >> 1;
        for (let b = 0; b < SKR_SPEC_BANDS; b++) {
          const diff = clamp(xM - fx.specLp[b], -65534, 65534);
          fx.specLp[b] += mulSr(diff, SPEC_COEF_Q15[b], 15);
          const bs = b === 0 ? fx.specLp[0] : (b === SKR_SPEC_BANDS - 1 ? xM - fx.specLp[b - 1] : fx.specLp[b] - fx.specLp[b - 1]);
          let mag = bs < 0 ? -bs : bs; if (b > 0) mag <<= 1;
          const tgt = mag > 32767 ? 32767 : mag;
          fx.specBand[b] = tgt > fx.specBand[b] ? tgt : ((fx.specBand[b] * 31) >> 5);
        }
      }
    };

    const patSk = [0, 0, 7, 0, 3, 0, 12, -5, 0, 5, 7, 10, 0, -2, 3, 7];
    const patBass = [0, 0, 12, 0, 3, 0, 7, 5, 0, 0, 10, 7, -2, 0, 3, 5];
    const bAct = [1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 1, 0, 1, 1];

    this.skrwMixLvl = 720;
    this.drums = {
      kitId: 0, muteMask: 0, toFx: 1,
      liveFxMask: 0, ratchetLane: 0, crushCnt: 0, ratchetAcc: 0,
      vTune: [512, 512, 512, 512, 512, 512],
      vDecay: [512, 512, 512, 512, 512, 512],
      vTone: [512, 512, 512, 512, 512, 512],
      vLvl: [940, 880, 780, 800, 820, 840],
      stepPitch: [0, 0, 0, 0, 0, 0],
      tune: 512, drive: 110, sidechain: 0, masterLvl: 880,
      rng: 0xb00b5723, noisePrev: 0, noiseLp: 0,
      bdPh: 0, bdClickPh: 0, bdSweepQ24: 0, bdSubSwQ24: 0, bdEnvQ24: 0, bdClickQ24: 0, bdEnv: 0,
      sdPh1: 0, sdPh2: 0, sdSweepQ24: 0, sdEnvQ24: 0, sdNEnvQ24: 0, sdCrackQ24: 0, sdEnv: 0, sdNEnv: 0, sdIc1: 0, sdIc2: 0,
      hatP: new Uint32Array(6), chEnvQ24: 0, ohEnvQ24: 0, chEnv: 0, ohEnv: 0, hatIc1: 0, hatIc2: 0,
      cpTick: 0, cpPh: 0, cpEnvQ24: 0, cpSlapQ24: 0, cpEnv: 0, cpIc1: 0, cpIc2: 0,
      pcPh: 0, pcModPh: 0, pcSweepQ24: 0, pcEnvQ24: 0, pcEnv: 0, pcIc1: 0, pcIc2: 0,
      hpPrevL: 0, hpPrevR: 0, hpYL: 0, hpYR: 0, dcXl: 0, dcYl: 0, dcXr: 0, dcYr: 0, crushHoldL: 0, crushHoldR: 0,
    };
    this.synth = {
      rng: 0xcafe5723, bassPreset: 0, leadPreset: 0,
      bassWave: 0, bassCut: 360, bassRes: 640, bassAtk: 12, bassDec: 420, bassSus: 340, bassFEAmt: 760, bassSub: 220, bassLvl: 840, modBassCut: 0, toFx: 1, liveFxMask: 0,
      leadWave: 2, leadCut: 480, leadRes: 460, leadDet: 420, leadAtk: 12, leadRel: 390, leadFEAmt: 680, leadLvl: 780, modLeadCut: 0,
      bassPh: 0, bassPh2: 0, bassModPh: 0, bassPwmPh: 0, bassInc: synNoteInc(41), bassTgtInc: synNoteInc(41),
      bendQ16: 65536,
      bassStage: 0, bassGate: 0, bassAccQ4: 16, bassEnvQ24: 0, bassFEnvQ24: 0,
      bassEnv: 0, bassFEnv: 0, bassIc1: 0, bassIc2: 0,
      lv: Array.from({ length: 3 }, (_, i) => ({ note: 65, stage: 0, gate: 0, panQ8: i === 0 ? 128 : (i === 1 ? 72 : 184), age: 0, ph0: 0, ph1: 0, ph2: 0, modPh: 0, inc0: synNoteInc(65), inc1: synNoteInc(65), inc2: synNoteInc(65), envQ24: 0, fenvQ24: 0 })),
      leadAgeCtr: 0, leadEnv: 0, leadFEnv: 0,
      leadIc1L: 0, leadIc2L: 0, leadIc1R: 0, leadIc2R: 0,
    };

    const steps = [];
    const drumSteps = new Uint8Array(SKR_SEQ_STEPS);
    const drumPlock = Array.from({ length: SKR_SEQ_STEPS }, () => ({ vel: 0, ratchet: 0, pitch: 0, prob: 0 }));
  // per-lane drum P-locks (audit M-05): a polymetric lane keeps its own velocity/pitch/prob/ratchet
  const drumPlockLane = Array.from({ length: 6 }, () =>
    Array.from({ length: SKR_SEQ_STEPS }, () => ({ vel: 0, ratchet: 0, pitch: 0, prob: 0 })));
    const bassSteps = [];
    const leadSteps = [];
    for (let i = 0; i < SKR_SEQ_STEPS; i++) {
      steps.push({ active: 0, noteOffset: 0, flowLock: -1, stutterLock: 0, accent: 0, gate: 0, prob: 0 });
      drumSteps[i] = 0;
      bassSteps.push({ flags: 0, note: 0, gate: 0, prob: 0 });
      leadSteps.push({ flags: 0, note: 0, gate: 0, prob: 0 });
    }

    const defPulses = [4, 2, 8, 2, 2, 3, 6, 7, 3];
    this.mod = {
      lfo: [
        { wave: 0, dst: 1, rate: 180, depth: 0, phase: 0, shVal: 0, outQ15: 0 },
        { wave: 1, dst: 3, rate: 320, depth: 0, phase: 0, shVal: 0, outQ15: 0 },
      ],
      env: { mode: 0, stage: 3, attack: 80, decay: 350, sustain: 760, release: 420, envToFlow: 180, levelQ15: 32767, gateHeld: 0 },
      arp: { mode: 0, divIdx: 2, octaves: 1, curPos: 0, dir: 1, curOct: 0, outSt: 0 },
      scaleId: 1,
      seqPlaying: false, seqEnabled: true, bpm: 120, seqStep: 0, stepCount: 0,
      patLen: 16, swing: 0, stepProb: 100, bankFollow: false, chaosDrift: 0,
      drmLen: [16, 16, 16, 16, 16, 16], drmStep: [0, 0, 0, 0, 0, 0],
      drmNudge: new Uint8Array(SKR_SEQ_STEPS),
      drumPendLeft: 0, drumPendMask: 0,
      drumPendVel: [0, 0, 0, 0, 0, 0], drumPendPitch: [0, 0, 0, 0, 0, 0], drumPendRatchet: [0, 0, 0, 0, 0, 0],
      trkLen: [16, 16, 16, 16], trkStep: [0, 0, 0, 0],
      eucl: defPulses.map((p) => ({ enabled: 0, pulses: p, steps: 16, rot: 0 })),
      randDensity: 50, randStyle: 0,
      trackMuteMask: 0, fillActive: false, liveRec: false,
      lastHit: [0, 0, 0, 0],
      motion: [new Uint16Array(SKR_SEQ_STEPS), new Uint16Array(SKR_SEQ_STEPS),
               new Uint16Array(SKR_SEQ_STEPS), new Uint16Array(SKR_SEQ_STEPS)],
      motionOn: 0, motionRec: 0,
      stepAcc: 0, arpAcc: 0, driftAcc: 0, fillAcc: 0,
      retrigAcc: 0, retrigDiv: 1000, retrigRem: 0, retrigMask: 0, retrigVel: 0, retrigPitch: 0,
      steps, drumSteps, drumPlock, drumPlockLane, bassSteps, leadSteps,
      heldMask: 0, prevHeldMask: 0, flowSurge: false, manualLiveFx: FX_LIVE_OFF,
      arpTarget: 0, skrwGateRem: 0, bassGateRem: 0, leadGateRem: 0,
    };

    this.loadDrumKit(0);
    this.loadBassPreset(0);
    this.loadLeadPreset(0);
    this.clearAllPatterns();
    this.resetAudio();
    this.loadPreset(0);
    for (let i = 0; i < 16; i++) this.controlTick();
  }

  xorshift32() {
    let x = this.rng >>> 0;
    if (!x) x = 0x13579bdf;
    x ^= (x << 13) >>> 0; x ^= x >>> 17; x ^= (x << 5) >>> 0;
    this.rng = x >>> 0;
    return this.rng;
  }

  resetAudio() {
    for (let i = 0; i < SKR_NLEV; i++) {
      this.svfA[i] = { ic1: 0, ic2: 0, lp: 0, bp: 0, hp: 0 };
      this.svfB[i] = { ic1: 0, ic2: 0, lp: 0, bp: 0, hp: 0 };
      this.delW[i] = 0; this.delayBuf[i].fill(0);
      this.phase[i] = (i * (0x80000000 / (SKR_NLEV >> 1))) >>> 0;
      this.y[i] = 0; this.yPrev[i] = 0; this.normEnv[i] = 0; this.normSm[i] = 16384;
      this.normInvQ15[i] = 32768;
    }
    this.scopeLpX.fill(0); this.scopeLpY.fill(0);
    this.dcxL = this.dcyL = this.dcxR = this.dcyR = 0;
    this.ctrlRem = 0; this.scopeIdx = 0;
    const fx = this.fx;
    fx.crushCnt = 0; fx.crushHoldL = fx.crushHoldR = 0;
    fx.shimHpL = fx.shimHpR = fx.shimPrevL = fx.shimPrevR = 0;
    fx.tiltIc1L = fx.tiltIc2L = fx.tiltIc1R = fx.tiltIc2R = 0;
    fx.chorusW = 0; fx.chorusPh = 0; fx.gateAcc = 0; fx.gateStep = 0; fx.gateEnvQ15 = 32767; fx.panPh = 0;
    fx.stutW = 0; fx.stutPlayPos = 0; fx.tapeSpdQ16 = 65536;
    fx.delW = 0; fx.delCurLQ8 = 5000 << 8; fx.delCurRQ8 = 3750 << 8; fx.delLpL = fx.delLpR = 0;
    fx.stutBuf[0].fill(0); fx.stutBuf[1].fill(0);
    fx.delBuf[0].fill(0); fx.delBuf[1].fill(0);
    fx.chorusBuf[0].fill(0); fx.chorusBuf[1].fill(0);
    fx.revBuf.fill(0); fx.revCombPos.fill(0); fx.revCombLp.fill(0); fx.revApPos.fill(0);
    fx.specLp.fill(0); fx.specBand.fill(0);
    if (this.drums) {
      const d = this.drums;
      d.noisePrev = 0; d.noiseLp = 0;
      d.bdPh = d.bdClickPh = d.sdPh1 = d.sdPh2 = d.cpPh = d.pcPh = d.pcModPh = d.cpTick = 0;
      d.hatP.fill(0); d.stepPitch.fill(0);
      d.bdSweepQ24 = d.bdSubSwQ24 = d.bdEnvQ24 = d.bdClickQ24 = 0;
      d.sdSweepQ24 = d.sdEnvQ24 = d.sdNEnvQ24 = d.sdCrackQ24 = 0;
      d.chEnvQ24 = d.ohEnvQ24 = d.cpEnvQ24 = d.cpSlapQ24 = d.pcSweepQ24 = d.pcEnvQ24 = 0;
      d.bdEnv = d.sdEnv = d.sdNEnv = d.chEnv = d.ohEnv = d.cpEnv = d.pcEnv = 0;
      d.sdIc1 = d.sdIc2 = d.hatIc1 = d.hatIc2 = d.cpIc1 = d.cpIc2 = d.pcIc1 = d.pcIc2 = 0;
      d.hpPrevL = d.hpPrevR = d.hpYL = d.hpYR = d.dcXl = d.dcYl = d.dcXr = d.dcYr = d.crushHoldL = d.crushHoldR = 0;
      d.crushCnt = 0; d.ratchetAcc = 0;
    }
    if (this.synth) {
      const s = this.synth;
      s.bassPh = s.bassPh2 = s.bassModPh = s.bassPwmPh = 0;
      s.bassStage = 0; s.bassGate = 0; s.bassEnvQ24 = s.bassFEnvQ24 = 0;
      s.bassEnv = s.bassFEnv = s.bassIc1 = s.bassIc2 = 0;
      for (const v of s.lv) { v.stage = 0; v.gate = 0; v.ph0 = 0; v.ph1 = 0; v.ph2 = 0; v.modPh = 0; v.envQ24 = 0; v.fenvQ24 = 0; }
      s.leadEnv = s.leadFEnv = 0;
      s.leadIc1L = s.leadIc2L = s.leadIc1R = s.leadIc2R = 0;
    }
  }

  loadPreset(idx) {
    const p = SKR_PRESETS[idx % SKR_PRESETS.length];
    this.patch.topology = p.topo;
    this.patch.macroPitch = p.pitchM; this.patch.macroCutoff = p.cutM;
    this.patch.macroDelay = p.delM; this.patch.flow = p.flow;
    this.morphActive = false;
    for (let fn = 0; fn < SKR_NUM_BARS; fn++) {
      for (let c = 0; c < SKR_NV; c++) {
        const v = p.bars[fn][c];
        this.patch.bars[fn][c] = v; this.morphTarget[fn][c] = v;
        this.morphQ16[fn][c] = (v << 16) >>> 0;
      }
    }
    this.controlTick();
  }

  randomize(funcOnly = -1) {
    const starMode = (this.xorshift32() & 3) === 0;
    const starSrc = (this.xorshift32() % SKR_NV) * Math.floor(1023 / (SKR_NV - 1));
    for (let fn = 0; fn < SKR_NUM_BARS; fn++) {
      if (funcOnly >= 0 && fn !== funcOnly) continue;
      for (let c = 0; c < SKR_NV; c++) {
        let r = this.xorshift32() & 1023;
        if (fn === 7) r = 560 + ((r * 440) >> 10);
        else if (fn === 2) r = 420 + ((r * 580) >> 10);
        else if (fn === 1 && starMode) r = starSrc;
        this.patch.bars[fn][c] = r;
        this.morphQ16[fn][c] = (r << 16) >>> 0;
      }
    }
  }

  morphTrigger() {
    for (let fn = 0; fn < SKR_NUM_BARS; fn++) {
      for (let c = 0; c < SKR_NV; c++) {
        let r = this.xorshift32() & 1023;
        if (fn === 7) r = 620 + ((r * 380) >> 10);
        else if (fn === 2) r = 450 + ((r * 550) >> 10);
        this.morphTarget[fn][c] = r;
        this.morphQ16[fn][c] = (this.patch.bars[fn][c] << 16) >>> 0;
      }
    }
  }

  applyEuclid(slot) {
    const m = this.mod;
    if (slot < 0 || slot >= SKR_EUCL_SLOTS) return;
    const eq = m.eucl[slot];
    const n = clamp(eq.steps | 0, 1, SKR_SEQ_STEPS);
    const k = clamp(eq.pulses | 0, 0, n);
    const r = ((eq.rot | 0) % n + n) % n;
    eq.steps = n; eq.pulses = k; eq.rot = r;
    if (slot < 6) m.drmLen[slot] = n;
    else if (slot === 6) m.trkLen[0] = n;
    else if (slot === 7) m.trkLen[2] = n;
    else m.trkLen[3] = n;
    for (let i = 0; i < SKR_SEQ_STEPS; i++) {
      if (i >= n || k === 0) continue;   // beyond the length: the other banks keep what they had
      let hit = 0;
      {
        const pos = (i + n - r) % n;
        if (((pos * k) % n) < k) hit = 1;
      }
      if (slot < 6) {
        const bit = 1 << slot;
        if (hit) m.drumSteps[i] |= bit; else m.drumSteps[i] &= ~bit;
      } else if (slot === 6) {
        m.steps[i].active = hit;
      } else if (slot === 7) {
        if (hit) m.bassSteps[i].flags |= STEP_BASS_ACT; else m.bassSteps[i].flags &= ~STEP_BASS_ACT;
      } else {
        if (hit) m.leadSteps[i].flags |= STEP_LEAD_ACT; else m.leadSteps[i].flags &= ~STEP_LEAD_ACT;
      }
    }
  }

  syncLengths(len) {
    const m = this.mod, n = clamp(len | 0, 1, SKR_SEQ_STEPS);
    m.patLen = (n >= 16 && (n & 15) === 0) ? n : 32;
    for (let i = 0; i < 6; i++) m.drmLen[i] = n;
    for (let i = 0; i < 4; i++) m.trkLen[i] = n;
    for (let i = 0; i < SKR_EUCL_SLOTS; i++) m.eucl[i].steps = n;
  }

  clearDrumLane(lane) {
    if (lane < 0 || lane >= 6) return;
    const bit = 1 << lane;
    for (let i = 0; i < SKR_SEQ_STEPS; i++) this.mod.drumSteps[i] &= ~bit;
  }

  randDrumLane(lane, density = 55) {
    const m = this.mod;
    if (lane < 0 || lane >= 6) return;
    const d = clamp(density | 0, 10, 100);
    const len = clamp(m.drmLen[lane] || 16, 1, SKR_SEQ_STEPS);
    const bit = 1 << lane;
    m.eucl[lane].enabled = 0;
    for (let i = 0; i < SKR_SEQ_STEPS; i++) {
      const s = i & 15, r = this.xorshift32();
      let p = 0, hit = 0;
      if (i < len) {
        if (lane === 0) p = (s & 3) === 0 ? 75 : (s === 3 || s === 6 || s === 10 || s === 14 ? 32 : 8);
        else if (lane === 1) p = (s === 4 || s === 12) ? 82 : (s === 7 || s === 9 || s === 15 ? 28 : 6);
        else if (lane === 2) p = (s & 1) === 1 ? 68 : ((s & 3) === 2 ? 52 : 24);
        else if (lane === 3) p = (s & 3) === 2 ? 48 : 10;
        else if (lane === 4) p = (s === 4 || s === 12) ? 65 : (s === 15 ? 22 : 5);
        else p = (s === 0 || s === 3 || s === 6 || s === 11 || s === 14) ? 42 : 14;
        p = Math.min(96, Math.floor((p * d) / 55));
        hit = ((r % 100) < p) ? 1 : 0;
        if (hit && lane === 0 && s === 0) m.drumSteps[i] |= DRM_BIT_ACC;
      }
      if (i < len) {
        if (hit) {
          m.drumSteps[i] |= bit;
          if (((r >>> 8) & 7) === 0) m.drumSteps[i] |= DRM_BIT_ACC;
        } else {
          m.drumSteps[i] &= ~bit;
        }
      }
      // beyond the lane length: the other banks stay as they are
    }
    if (lane === 0 && d >= 35 && !(m.drumSteps[0] & DRM_BIT_BD)) {
      m.drumSteps[0] |= (DRM_BIT_BD | DRM_BIT_ACC);
    }
  }

  randDrumsFull(density = 55) {
    for (let l = 0; l < 6; l++) this.randDrumLane(l, density);
    for (let i = 0; i < SKR_SEQ_STEPS; i++) {
      if (this.mod.drumSteps[i] & DRM_BIT_OH) this.mod.drumSteps[i] &= ~DRM_BIT_CH;
    }
  }

  loadStyle(styleId = 0, target = 4) {
    const m = this.mod, st = ((styleId | 0) % SKR_NUM_STYLES + SKR_NUM_STYLES) % SKR_NUM_STYLES;
    m.randStyle = st;
    let kit = 0;
    const dl = [16, 16, 16, 16, 16, 16], tl = [32, 32, 32, 32];
    if (st === 0) { kit = 0; dl[5] = 12; }
    else if (st === 1) { kit = 1; dl[5] = 14; }
    else if (st === 2) { kit = 4; }
    else if (st === 3) { kit = 6; dl[5] = 15; }
    else if (st === 4) { kit = 5; }
    else if (st === 5) { kit = 7; dl[0] = 16; dl[1] = 15; dl[2] = 11; dl[3] = 13; dl[4] = 16; dl[5] = 7; tl[0] = 14; tl[1] = 16; tl[2] = 14; tl[3] = 12; }
    else if (st === 6) { kit = 8; dl[0] = 32; dl[1] = 32; dl[2] = 13; dl[3] = 24; dl[4] = 32; dl[5] = 11; tl[0] = 32; tl[1] = 32; tl[2] = 32; tl[3] = 24; }
    else { kit = 9; dl[5] = 12; }
    if (this.drums && (target === 1 || target >= 4)) this.loadDrumKit(kit);

    if (target === 0 || target >= 4) {
      const skNotes = [
        [0, 0, 7, 0, 3, 0, 12, 0, 0, 0, 7, 0, 5, 0, 10, 0],
        [0, 0, 0, 1, 0, 0, 7, 0, 0, 1, 0, 3, 0, 0, 8, 7],
        [0, 0, 7, 0, 10, 0, 3, 0, 0, 12, 7, 0, 5, 0, 1, 0],
        [0, 0, 3, 0, 0, 7, 0, 10, 0, 0, 3, 0, 0, -2, 0, 0],
        [0, 0, 1, 0, 7, 0, 1, 0, 0, 0, 7, 1, 0, 12, 1, 0],
        [0, 7, 3, 10, 0, 12, 5, 0, 1, 8, 3, 12, 7, 0, 5, 10],
        [0, 0, 0, 0, 7, 0, 0, 0, 3, 0, 0, 0, 10, 0, 0, 0],
        [0, 12, 0, 3, 7, 0, 10, 0, 0, 12, 1, 0, 7, 3, 12, 0],
      ];
      m.trkLen[0] = tl[0]; m.eucl[6].enabled = st === 5 ? 1 : 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const s = i & 15;
        let act = 0, note = skNotes[st][s];
        if (st === 6) act = (i === 0 || i === 12 || i === 20) ? 1 : 0;
        else if (st === 3) act = (s === 2 || s === 10) ? 1 : 0;
        else if (st === 5) act = (i < 14 && (i === 0 || i === 3 || i === 5 || i === 8 || i === 11)) ? 1 : 0;
        else act = (s === 0 || s === 6 || s === 10 || (st === 4 && (s & 3) === 0)) ? 1 : 0;
        if ((i >> 4) === 1 && s >= 12) note += 5;
        if ((i >> 4) === 3 && s >= 12) note += 7;
        m.steps[i].active = act; m.steps[i].noteOffset = note;
        m.steps[i].flowLock = (st === 5 && (i & 3) === 0) ? (300 + ((i * 53) & 511)) : -1;
        m.steps[i].stutterLock = (st === 5 && i === 11) ? 3 : 0;
        m.steps[i].accent = (s === 0 || s === 10) ? 1 : 0;
      }
    }
    if (target === 1 || target >= 4) {
      m.trkLen[1] = tl[1];
      for (let i = 0; i < 6; i++) { m.drmLen[i] = dl[i]; m.eucl[i].enabled = 0; m.eucl[i].steps = dl[i]; }
      if (st === 5) {
        const idmK = [5, 4, 7, 3, 2, 3], idmR = [0, 3, 0, 2, 4, 1];
        for (let i = 0; i < 6; i++) {
          m.eucl[i].enabled = 1; m.eucl[i].pulses = idmK[i]; m.eucl[i].steps = dl[i]; m.eucl[i].rot = idmR[i];
          this.applyEuclid(i);
        }
      } else {
        for (let i = 0; i < SKR_SEQ_STEPS; i++) {
          const s = i & 15, bar = (i >> 4) & 3;
          let dm = 0;
          if (st === 0) {
            if ((s & 3) === 0 || (bar === 3 && s === 15)) dm |= DRM_BIT_BD;
            if ((bar & 1) && (s === 7 || s === 11)) dm |= DRM_BIT_SD;
            if (bar === 3 && s === 14) dm |= DRM_BIT_SD;
            if (s === 4 || s === 12) dm |= DRM_BIT_CP;
            if ((s & 1) === 1 || s === 2 || s === 10) dm |= DRM_BIT_CH;
            if (s === 2 || s === 10) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            const ps = i % dl[5]; if (ps === 0 || ps === 3 || ps === 7 || ps === 10) dm |= DRM_BIT_PC;
            if (s === 0 || s === 12) dm |= DRM_BIT_ACC;
          } else if (st === 1) {
            if ((s & 3) === 0 || (bar === 3 && s === 3)) dm |= DRM_BIT_BD;
            if (s === 4 || s === 12 || ((bar & 1) && s === 9)) dm |= DRM_BIT_SD;
            if ((s & 1) === 1) dm |= DRM_BIT_CH;
            if ((s & 3) === 2) dm |= DRM_BIT_OH;
            if (s === 4 || s === 12 || (bar === 3 && s === 15)) dm |= DRM_BIT_CP;
            const ps = i % dl[5]; if (ps === 0 || ps === 5 || ps === 10) dm |= DRM_BIT_PC;
            if (s === 0 || s === 8 || s === 12) dm |= DRM_BIT_ACC;
          } else if (st === 2) {
            if (s === 0 || s === 10 || ((bar & 1) && s === 6) || (bar === 3 && s === 14)) dm |= DRM_BIT_BD;
            if (s === 4 || s === 12 || s === 7 || s === 9 || s === 15) dm |= DRM_BIT_SD;
            if (s !== 4 && s !== 12 && s !== 7) dm |= DRM_BIT_CH;
            if (s === 2 || s === 8) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            if (s === 12) dm |= DRM_BIT_CP;
            if ((bar & 1) && (s === 14 || s === 15)) dm |= DRM_BIT_PC;
            if (s === 0 || s === 4 || s === 12) dm |= DRM_BIT_ACC;
          } else if (st === 3) {
            if (s === 0 || s === 10 || ((bar & 1) && s === 6)) dm |= DRM_BIT_BD;
            if (s === 12 || ((bar & 1) && s === 4)) dm |= DRM_BIT_SD;
            if (s === 2 || s === 5 || s === 7 || s === 10 || s === 13 || s === 15) dm |= DRM_BIT_CH;
            if (s === 6 || s === 14) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            if (s === 12) dm |= DRM_BIT_CP;
            const ps = i % dl[5]; if (ps === 0 || ps === 3 || ps === 8 || ps === 11) dm |= DRM_BIT_PC;
            if (s === 0) dm |= DRM_BIT_ACC;
          } else if (st === 4) {
            if ((s & 3) === 0 || (bar === 3 && (s === 14 || s === 15))) dm |= DRM_BIT_BD;
            if (s === 4 || s === 12 || s === 11) dm |= DRM_BIT_SD;
            if ((s & 1) === 0) dm |= DRM_BIT_CH;
            if (s === 2 || s === 10) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            if (s === 4 || s === 12 || s === 15) dm |= DRM_BIT_CP;
            if (s === 0 || s === 3 || s === 6 || s === 8 || s === 11 || s === 14) dm |= DRM_BIT_PC;
            if ((s & 3) === 0) dm |= DRM_BIT_ACC;
          } else if (st === 6) {
            if (i === 0 || i === 18) dm |= (DRM_BIT_BD | DRM_BIT_ACC);
            if (i === 12 || i === 28) dm |= DRM_BIT_SD;
            const c = i % dl[2], p = i % dl[5];
            if (c === 0 || c === 5 || c === 9) dm |= DRM_BIT_CH;
            if (i === 8 || i === 20) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            if (p === 0 || p === 7) dm |= DRM_BIT_PC;
          } else {
            if (s === 0 || s === 6 || s === 10 || (bar === 3 && s === 14)) dm |= DRM_BIT_BD;
            if (s === 4 || s === 12) dm |= (DRM_BIT_SD | DRM_BIT_CP);
            if (s === 2 || s === 5 || s === 7 || s === 9 || s === 11 || s === 13 || s === 15) dm |= DRM_BIT_CH;
            if (s === 2 || s === 10) dm = (dm & ~DRM_BIT_CH) | DRM_BIT_OH;
            const ps = i % dl[5]; if (ps === 3 || ps === 8 || ps === 11) dm |= DRM_BIT_PC;
            if (s === 0 || s === 10) dm |= DRM_BIT_ACC;
          }
          m.drumSteps[i] = dm;
        }
      }
    }
    if (target === 2 || target >= 4) {
      const bsNotes = [
        [0, 0, 0, 0, 0, 0, 12, 0, 0, 0, 3, 0, 0, 7, 0, 10],
        [0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 3, 0, 0, 0, 1, 0],
        [0, 0, 0, 3, 0, 1, 0, 0, 0, 0, 5, 3, 0, -2, 0, 1],
        [0, 0, 0, 7, 0, 0, 3, 0, 0, 0, 0, 5, 0, -2, 0, 0],
        [0, 0, 12, 0, 0, 12, 1, 0, 0, 0, 12, 0, 3, 0, 7, 1],
        [0, 3, 7, 12, 1, 0, 10, 5, 0, -2, 3, 8, 7, 0, 0, 0],
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
        [0, 12, 0, 0, 3, 12, 7, 0, 0, 10, 0, 12, 1, 0, -2, 7],
      ];
      const bsAct = [0x5455, 0xd77f, 0x2d37, 0x2449, 0xffff, 0x35b5, 0x0101, 0xb6db];
      const bsSld = [0x4040, 0x0420, 0x0822, 0x0040, 0x0000, 0x0410, 0x0000, 0x2424];
      const bsAcc = [0x0041, 0x0401, 0x0401, 0x0041, 0x1111, 0x0809, 0x0001, 0x1421];
      m.trkLen[2] = tl[2]; m.eucl[7].enabled = 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const s = i & 15;
        let fl = ((bsAct[st] >>> s) & 1) ? STEP_BASS_ACT : 0;
        if (st === 6) fl = (i === 0 || i === 16) ? STEP_BASS_ACT : 0;
        if (fl && ((bsSld[st] >>> s) & 1)) fl |= STEP_BASS_SLIDE;
        if (fl && ((bsAcc[st] >>> s) & 1)) fl |= STEP_BASS_ACC;
        m.bassSteps[i].flags = fl; m.bassSteps[i].note = bsNotes[st][s];
      }
    }
    if (target === 3 || target >= 4) {
      m.trkLen[3] = tl[3]; m.eucl[8].enabled = 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const s = i & 15;
        let fl = 0, note = 0;
        if (st === 0 || st === 3) {
          if (i === 2 || i === 10 || i === 18 || i === 26 || i === 34 || i === 42 || i === 50 || i === 58) {
            fl = STEP_LEAD_ACT | STEP_LEAD_CHORD; note = s === 10 ? 5 : 0;
          }
        } else if (st === 1 || st === 4) {
          if (s === 0 || s === 10) { fl = STEP_LEAD_ACT | STEP_LEAD_CHORD; note = s === 10 ? 1 : 0; }
        } else if (st === 2) {
          if (i === 0 || i === 26 || i === 32 || i === 58) { fl = STEP_LEAD_ACT | STEP_LEAD_CHORD; note = i >= 32 ? 3 : 0; }
        } else if (st === 5) {
          const ls = i % tl[3];
          if (ls === 0 || ls === 3 || ls === 7 || ls === 10) {
            fl = STEP_LEAD_ACT | (ls === 0 ? STEP_LEAD_CHORD : 0);
            note = ls === 3 ? 7 : (ls === 7 ? 10 : (ls === 10 ? 3 : 0));
          }
        } else if (st === 6) {
          if (i === 0 || i === 12) { fl = STEP_LEAD_ACT | STEP_LEAD_CHORD; note = i === 12 ? 3 : 0; }
        } else {
          if (s === 2 || s === 14) { fl = STEP_LEAD_ACT | STEP_LEAD_CHORD; note = s === 14 ? 7 : 0; }
        }
        m.leadSteps[i].flags = fl; m.leadSteps[i].note = note;
      }
    }
  }

  genTrack(trackId = 0) {
    const m = this.mod, sc = m.scaleId || 1;
    const dens = clamp(m.randDensity | 0, 10, 100);
    if (trackId === 0 || trackId >= 4) {
      const slen = clamp(m.trkLen[0] || 16, 1, SKR_SEQ_STEPS);
      const pulses = Math.min(slen, 2 + Math.floor((slen * dens) / 150)), rot = this.xorshift32() % slen;
      let bucket = 0;
      m.eucl[6].enabled = 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const r = this.xorshift32();
        if (i < slen) {
          const idx = (i + rot) % slen;
          bucket += pulses;
          if (bucket >= slen) { bucket -= slen; m.steps[idx].active = 1; } else { m.steps[idx].active = 0; }
          m.steps[idx].noteOffset = quantizeSt((r % 25) - 12, sc);
          m.steps[idx].accent = ((r >>> 8) & 3) === 0 ? 1 : 0;
          m.steps[idx].flowLock = ((r >>> 12) & 7) === 0 ? ((r >>> 16) & 1023) : -1;
          m.steps[idx].stutterLock = ((r >>> 26) & 15) === 0 ? (1 + (r & 3)) : 0;
        }
        // beyond the track length: the other banks stay as they are
      }
    }
    if (trackId === 1 || trackId >= 4) {
      this.randDrumsFull(dens);
    }
    if (trackId === 2 || trackId >= 4) {
      const darkPool = [0, 0, 0, 3, 5, 7, 10, -2];
      const blen = clamp(m.trkLen[2] || 16, 1, SKR_SEQ_STEPS);
      m.eucl[7].enabled = 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const r = this.xorshift32();
        if (i < blen) {
          const hit = ((r % 100) < dens) || (i === 0);
          let fl = hit ? STEP_BASS_ACT : 0;
          if (hit && ((r >>> 12) & 7) === 0) fl |= STEP_BASS_SLIDE;
          if (hit && (((r >>> 16) & 7) === 0 || i === 0)) fl |= STEP_BASS_ACC;
          m.bassSteps[i].flags = fl;
          m.bassSteps[i].note = quantizeSt(darkPool[(r >>> 4) & 7] + (((r >>> 8) & 3) === 0 ? 12 : 0), sc);
        }
        // beyond the track length: leave the other banks untouched
      }
    }
    if (trackId === 3 || trackId >= 4) {
      const leadPool = [0, 3, 7, 10, 12, -5, 5, 0];
      const llen = clamp(m.trkLen[3] || 16, 1, SKR_SEQ_STEPS);
      const leadP = Math.max(12, Math.floor((dens * 45) / 100));
      m.eucl[8].enabled = 0;
      for (let i = 0; i < SKR_SEQ_STEPS; i++) {
        const r = this.xorshift32();
        if (i < llen) {
          const act = ((r % 100) < leadP) || ((i & 15) === 0);
          m.leadSteps[i].flags = act ? (STEP_LEAD_ACT | (((r >>> 2) & 1) ? STEP_LEAD_CHORD : 0)) : 0;
          m.leadSteps[i].note = quantizeSt(leadPool[(r >>> 6) & 7], sc);
        }
        // beyond the track length: leave the other banks untouched
      }
    }
  }

  genPattern() { this.genTrack(0); }

  copyBank(trackId = 4, srcBank = 0, dstBank = -1) {
    const m = this.mod, sb = srcBank & 3, srcOfs = sb * 16;
    for (let b = 0; b < 4; b++) {
      if (b === sb) continue;
      if (dstBank >= 0 && dstBank !== b) continue;
      const dstOfs = b * 16;
      for (let i = 0; i < 16; i++) {
        if (trackId === 0 || trackId >= 4) m.steps[dstOfs + i] = { ...m.steps[srcOfs + i] };
        if (trackId === 1 || trackId >= 4) m.drumSteps[dstOfs + i] = m.drumSteps[srcOfs + i];
        if (trackId === 2 || trackId >= 4) m.bassSteps[dstOfs + i] = { ...m.bassSteps[srcOfs + i] };
        if (trackId === 3 || trackId >= 4) m.leadSteps[dstOfs + i] = { ...m.leadSteps[srcOfs + i] };
      }
    }
  }

  clearTrack(trackId = 0) {
    const m = this.mod;
    for (let i = 0; i < SKR_SEQ_STEPS; i++) {
      if (trackId === 0 || trackId >= 4) { m.steps[i] = { active: 0, noteOffset: 0, flowLock: -1, stutterLock: 0, accent: 0, gate: 0, prob: 0 }; }
      if (trackId === 1 || trackId >= 4) { m.drumSteps[i] = 0; m.drumPlock[i] = { vel: 0, ratchet: 0, pitch: 0, prob: 0 }; }
      if (trackId === 2 || trackId >= 4) { m.bassSteps[i] = { flags: 0, note: 0, gate: 0, prob: 0 }; }
      if (trackId === 3 || trackId >= 4) { m.leadSteps[i] = { flags: 0, note: 0, gate: 0, prob: 0 }; }
    }
    if (trackId === 0) m.eucl[6].enabled = 0;
    else if (trackId === 1) { for (let i = 0; i < 6; i++) m.eucl[i].enabled = 0; }
    else if (trackId === 2) m.eucl[7].enabled = 0;
    else if (trackId === 3) m.eucl[8].enabled = 0;
    else { for (let i = 0; i < SKR_EUCL_SLOTS; i++) m.eucl[i].enabled = 0; }
  }

  clearAllPatterns() {
    this.clearTrack(4);
    this.mod.skrwGateRem = 0;
    this.mod.bassGateRem = 0;
    this.mod.leadGateRem = 0;
    this.mod.retrigRem = 0;
  }

  loadDrumKit(kitId) {
    const d = this.drums;
    d.kitId = ((kitId | 0) % DRUM_KITS.length + DRUM_KITS.length) % DRUM_KITS.length;
    for (let i = 0; i < 6; i++) { d.vTune[i] = 512; d.vDecay[i] = 512; d.vTone[i] = 512; }
    d.drive = DRM_KITS_SPEC[d.kitId].defDrv;
  }

  randDrumVoice(lane) {
    const d = this.drums, l = ((lane | 0) % 6 + 6) % 6;
    d.vTune[l]  = 240 + (this.xorshift32() % 545);
    d.vDecay[l] = 200 + (this.xorshift32() % 640);
    d.vTone[l]  = 180 + (this.xorshift32() % 700);
    d.vLvl[l]   = 720 + (this.xorshift32() % 260);
  }

  randDrumKit() {
    this.drums.kitId = this.xorshift32() % DRUM_KITS.length;
    for (let i = 0; i < 6; i++) this.randDrumVoice(i);
    this.drums.vTune[0] = 380 + (this.xorshift32() % 260);
    this.drums.drive = 60 + (this.xorshift32() % 480);
  }

  loadBassPreset(idx) {
    const s = this.synth, i = ((idx | 0) % BASS_PRESETS_SPEC.length + BASS_PRESETS_SPEC.length) % BASS_PRESETS_SPEC.length;
    const p = BASS_PRESETS_SPEC[i];
    s.bassPreset = i; s.bassWave = p[0]; s.bassCut = p[1]; s.bassRes = p[2];
    s.bassAtk = p[3]; s.bassDec = p[4]; s.bassSus = p[5]; s.bassFEAmt = p[6]; s.bassSub = p[7];
  }

  loadLeadPreset(idx) {
    const s = this.synth, i = ((idx | 0) % LEAD_PRESETS_SPEC.length + LEAD_PRESETS_SPEC.length) % LEAD_PRESETS_SPEC.length;
    const p = LEAD_PRESETS_SPEC[i];
    s.leadPreset = i; s.leadWave = p[0]; s.leadCut = p[1]; s.leadRes = p[2];
    s.leadDet = p[3]; s.leadAtk = p[4]; s.leadRel = p[5]; s.leadFEAmt = p[6];
  }

  randBassSound() {
    const s = this.synth;
    s.bassWave = this.xorshift32() % BASS_WAVES.length;
    s.bassCut = 240 + (this.xorshift32() % 580); s.bassRes = 120 + (this.xorshift32() % 640);
    s.bassAtk = 6 + (this.xorshift32() % 45);    s.bassDec = 240 + (this.xorshift32() % 480);
    s.bassSus = 120 + (this.xorshift32() % 700); s.bassFEAmt = 240 + (this.xorshift32() % 680);
    s.bassSub = 160 + (this.xorshift32() % 600);
  }

  randLeadSound() {
    const s = this.synth;
    s.leadWave = this.xorshift32() % LEAD_WAVES.length;
    s.leadCut = 340 + (this.xorshift32() % 580); s.leadRes = 100 + (this.xorshift32() % 580);
    s.leadDet = 180 + (this.xorshift32() % 580);
    s.leadAtk = s.leadWave === 1 ? (120 + (this.xorshift32() % 380)) : (6 + (this.xorshift32() % 90));
    s.leadRel = 240 + (this.xorshift32() % 600); s.leadFEAmt = 220 + (this.xorshift32() % 660);
  }

  triggerDrumPlock(mask, velLevel = 0, pitchOfs = 0) {
    const d = this.drums;
    const po = clamp(pitchOfs | 0, -12, 12);
    const ampQ24 = velLevel === 1 ? (DRM_ENV_MAX_Q24 >>> 1) : (velLevel >= 2 ? DRM_ENV_MAX_Q24 : ((DRM_ENV_MAX_Q24 >>> 4) * 13));
    const act = mask & ~d.muteMask;
    if (act & DRM_BIT_BD) {
      d.stepPitch[0] = po; d.bdPh = 0; d.bdClickPh = 0; d.bdSweepQ24 = DRM_ENV_MAX_Q24; d.bdSubSwQ24 = DRM_ENV_MAX_Q24;
      d.bdEnvQ24 = ampQ24; d.bdClickQ24 = (((velLevel >= 3 ? 14000 : 10000) + d.vTone[0] * 20) << 9) >>> 0;
      d.bdEnv = ampQ24 >>> 9;
    }
    if (act & DRM_BIT_SD) {
      d.stepPitch[1] = po; d.sdPh1 = 0; d.sdPh2 = 0; d.sdSweepQ24 = DRM_ENV_MAX_Q24;
      d.sdEnvQ24 = Math.floor((ampQ24 * 3) / 4); d.sdNEnvQ24 = ampQ24;
      d.sdCrackQ24 = velLevel >= 2 ? DRM_ENV_MAX_Q24 : Math.floor((DRM_ENV_MAX_Q24 * 3) / 4);
      d.sdEnv = d.sdEnvQ24 >>> 9; d.sdNEnv = d.sdNEnvQ24 >>> 9;
    }
    if (act & DRM_BIT_CH) { d.stepPitch[2] = po; d.chEnvQ24 = ampQ24; d.ohEnvQ24 = 0; d.chEnv = ampQ24 >>> 9; d.ohEnv = 0; }
    if ((act & DRM_BIT_OH) && !(act & DRM_BIT_CH)) { d.stepPitch[3] = po; d.ohEnvQ24 = ampQ24; d.ohEnv = ampQ24 >>> 9; }
    if (act & DRM_BIT_CP) { d.stepPitch[4] = po; d.cpTick = 0; d.cpPh = 0; d.cpSlapQ24 = DRM_ENV_MAX_Q24; d.cpEnvQ24 = ampQ24; d.cpEnv = ampQ24 >>> 9; }
    if (act & DRM_BIT_PC) { d.stepPitch[5] = po; d.pcPh = 0; d.pcModPh = 0; d.pcSweepQ24 = DRM_ENV_MAX_Q24; d.pcEnvQ24 = ampQ24; d.pcEnv = ampQ24 >>> 9; }
  }

  triggerDrum(mask, accent = 0) {
    this.triggerDrumPlock(mask, accent ? 2 : 0, 0);
  }

  // Capture the four macros at the current step (the firmware does this every main-loop pass while REC
  // is armed); arming playback at the same time means you hear the gesture you are recording.
  recordMotion() {
    const m = this.mod, ms = (m.seqStep | 0) & 63;
    m.motion[0][ms] = this.patch.pitchM;
    m.motion[1][ms] = this.patch.cutM;
    m.motion[2][ms] = this.patch.delM;
    m.motion[3][ms] = this.patch.flow;
    m.motionOn = 0x0F;
  }

  trigBass(midiNote, accent, slide) {
    const s = this.synth, inc = synNoteInc(midiNote);
    s.bassTgtInc = inc;
    s.bassAccQ4 = accent ? 20 : 16;
    if (!slide || !s.bassInc) s.bassInc = inc;
    if (!slide || s.bassStage === 0 || s.bassStage === 4) {
      s.bassStage = 1;
      s.bassFEnvQ24 = accent ? SYN_ENV_MAX_Q24 : Math.floor((SYN_ENV_MAX_Q24 * 3) / 4);
    } else if (accent) {
      s.bassFEnvQ24 = SYN_ENV_MAX_Q24;
    }
    s.bassGate = 1;
    s.bassEnv = Math.max(s.bassEnv, accent ? 32767 : 26500);
  }

  relBass() {
    const s = this.synth;
    s.bassGate = 0;
    if (s.bassStage !== 0) s.bassStage = 4;
  }

  _leadAllocVoice(midiNote) {
    const s = this.synth;
    let pick = 0, bestScore = 0xffffffff;
    for (let i = 0; i < 3; i++) {
      const v = s.lv[i];
      if (v.stage !== 0 && v.note === midiNote) { pick = i; break; }
      const score = (v.stage === 0 ? 0 : (v.stage === 4 ? 0x40000000 : 0x80000000)) + v.age;
      if (score < bestScore) { bestScore = score; pick = i; }
    }
    const v = s.lv[pick];
    const base = synNoteInc(midiNote);
    const detQ15 = 64 + ((s.leadDet * 520) >> 10);
    v.note = clamp(midiNote | 0, 24, 108);
    v.stage = 1; v.gate = 1; v.age = ++s.leadAgeCtr;
    v.inc0 = base; v.inc1 = Math.floor((base * (32768 + detQ15)) / 32768) >>> 0;
    v.inc2 = Math.floor((base * (32768 - ((detQ15 * 7) >> 3))) / 32768) >>> 0;
    v.fenvQ24 = SYN_ENV_MAX_Q24;
    if (v.envQ24 < (1024 << 9)) v.envQ24 = 0;
  }

  trigLead(midiNote, chordFlag, scaleId = 0) {
    const s = this.synth;
    if (chordFlag) {
      const notes = [midiNote | 0, synScaleStep(midiNote, scaleId, 2), synScaleStep(midiNote, scaleId, 4)];
      const detQ15 = 64 + ((s.leadDet * 520) >> 10);
      for (let i = 0; i < 3; i++) {
        const v = s.lv[i], base = synNoteInc(notes[i]);
        v.note = clamp(notes[i], 24, 108);
        v.stage = 1; v.gate = 1; v.age = ++s.leadAgeCtr;
        v.inc0 = base; v.inc1 = Math.floor((base * (32768 + detQ15)) / 32768) >>> 0;
        v.inc2 = Math.floor((base * (32768 - ((detQ15 * 7) >> 3))) / 32768) >>> 0;
        v.fenvQ24 = SYN_ENV_MAX_Q24;
        if (v.envQ24 < (1024 << 9)) v.envQ24 = 0;
      }
    } else {
      this._leadAllocVoice(midiNote | 0);
    }
    s.leadEnv = Math.max(s.leadEnv, 28500);
  }

  relLead(midiNote = 0xff) {
    const s = this.synth;
    for (const v of s.lv) {
      if (v.stage !== 0 && (midiNote === 0xff || v.note === (midiNote | 0))) {
        v.gate = 0; v.stage = 4;
      }
    }
  }

  startSeq() {
    const m = this.mod;
    const safeLen = (m.patLen >= 16 && m.patLen <= SKR_SEQ_STEPS) ? m.patLen : 32;
    m.stepCount = 0xffffffff;
    m.seqStep = safeLen - 1;
    for (let i = 0; i < 6; i++) m.drmStep[i] = clamp(m.drmLen[i] || 16, 1, SKR_SEQ_STEPS) - 1;
    for (let i = 0; i < 4; i++) m.trkStep[i] = clamp(m.trkLen[i] || safeLen, 1, SKR_SEQ_STEPS) - 1;
    m.stepAcc = 100000;
    m.seqPlaying = true;
  }

  svfComputeCoefs(coef, gQ14, kQ14) {
    const g = gQ14 | 0, gk = g + kQ14;
    const denomQ14 = 16384 + Math.floor((g * gk) / 16384);
    const a1 = Math.floor((1 << 29) / denomQ14);
    const a2 = Math.floor((g * a1) / 16384);
    const a3 = Math.floor((g * a2) / 16384);
    coef.a1 = a1 > 32768 ? 32768 : a1; coef.a2 = a2 > 32768 ? 32768 : a2; coef.a3 = a3 > 32768 ? 32768 : a3;
    coef.kQ14 = clamp(kQ14, 800, 32767);
  }

  controlTick() {
    const flow = clamp(this.patch.flow + this.modFlow, 0, 1023);
    const mPitch = clamp(this.patch.macroPitch + this.modPitch, 0, 1023);
    const mCut = clamp(this.patch.macroCutoff + this.modCutoff, 0, 1023);
    const mDel = clamp(this.patch.macroDelay + this.modDelay, 0, 1023);

    if (this.morphActive) {
      const stepQ16 = 64 + (this.morphSpeed << 3);
      let arrived = true;
      for (let fn = 0; fn < SKR_NUM_BARS; fn++) {
        for (let c = 0; c < SKR_NV; c++) {
          let cur = this.morphQ16[fn][c];
          const tgt = (this.morphTarget[fn][c] << 16) >>> 0;
          if (cur < tgt) { cur = (tgt - cur <= stepQ16) ? tgt : cur + stepQ16; arrived = false; }
          else if (cur > tgt) { cur = (cur - tgt <= stepQ16) ? tgt : cur - stepQ16; arrived = false; }
          this.morphQ16[fn][c] = cur >>> 0;
          this.patch.bars[fn][c] = cur >>> 16;
        }
      }
      if (arrived) this.morphTrigger();
    }

    this.fmLogQ12 = Math.floor((flow * 16384) / 1023);
    this.amDepthQ12 = Math.floor((flow * 20480) / 1023);
    const resQ14 = 14745 - Math.floor((flow * 9830) / 1023);
    this.filtKQ14 = 2 * (16384 - resQ14);
    this.nrmFloorQ14 = 16384 - Math.floor((flow * 15893) / 1023);

    const totalSt = clamp(this.patch.transposeSt + this.modTranspose, -36, 36);
    const transQ12 = Math.trunc((totalSt * 4096) / 12);
    const transRatioQ15 = skrExp2Q15(transQ12);
    const delTransQ15 = skrExp2Q15(-transQ12);

    const smtIdx = 60 + ((flow * 160) >> 10);
    const cGlide = Math.min(30000, SKR_ONEPOLE_Q15[smtIdx > 255 ? 255 : smtIdx] * SKR_CTRL_N);
    const dGlide = Math.min(24000, SKR_ONEPOLE_Q15[(smtIdx >> 1) + 20] * SKR_CTRL_N);

    let meanDelPos = 0;
    for (let c = 0; c < SKR_NV; c++) {
      const pBar = shapeBar(this.patch.bars[0][c], mPitch);
      const cutBar = shapeBar(this.patch.bars[4][c], mCut);
      const typBar = this.patch.bars[5][c];
      const delBar = shapeBar(this.patch.bars[6][c], mDel);

      const tgtInc = clamp(Math.floor((lut256(SKR_PITCH_INC, pBar) * transRatioQ15) / 32768), 100, 0x70000000);
      const tgtDel = clamp(Math.floor((lut256(SKR_DEL_SMP_Q8, delBar) * delTransQ15) / 32768), 256, (SKR_DELAY_LEN - 2) << 8);
      const tgtAmp = Math.floor((this.patch.bars[2][c] << 14) / 1023);
      const tgtFbk = Math.floor((this.patch.bars[7][c] << 14) / 1023);
      const tgtTyp = Math.floor((typBar << 13) / 1023);
      const tgtFmPos = Math.floor((this.patch.bars[1][c] * ((SKR_NV - 1) * 4096)) / 1023);
      const tgtAmPos = Math.floor((this.patch.bars[3][c] * ((SKR_NV - 1) * 4096)) / 1023);
      meanDelPos += delBar;

      let tgtCutG, tgtLpG;
      if (this.patch.topology === TOPO_LOOP) {
        const lpNorm = ((cutBar * (1023 - typBar)) >> 11) + typBar;
        const hpNorm = (lpNorm * typBar) >> 10;
        tgtCutG = lut256(SKR_TAN_Q14, hpNorm > 1023 ? 1023 : hpNorm);
        tgtLpG = lut256(SKR_TAN_Q14, lpNorm > 1023 ? 1023 : lpNorm);
      } else {
        tgtCutG = lut256(SKR_TAN_Q14, cutBar);
        tgtLpG = tgtCutG;
      }

      this.baseInc[c] = (this.baseInc[c] + mulSr(tgtInc - this.baseInc[c], cGlide, 15)) >>> 0;
      this.delSmpQ8[c] = (this.delSmpQ8[c] + mulSr(tgtDel - this.delSmpQ8[c], dGlide, 15)) >>> 0;
      this.ampQ14[c] += mulSr(tgtAmp - this.ampQ14[c], dGlide, 15);
      this.fbkQ14[c] += mulSr(tgtFbk - this.fbkQ14[c], dGlide, 15);
      this.typQ12[c] += mulSr(tgtTyp - this.typQ12[c], dGlide, 15);
      this.fmPosQ12[c] += mulSr(tgtFmPos - this.fmPosQ12[c], dGlide, 15);
      this.amPosQ12[c] += mulSr(tgtAmPos - this.amPosQ12[c], dGlide, 15);
      this.cutGQ14[c] += mulSr(tgtCutG - this.cutGQ14[c], dGlide, 15);
      this.lpGQ14[c] += mulSr(tgtLpG - this.lpGQ14[c], dGlide, 15);

      this.svfComputeCoefs(this.cutC[c], this.cutGQ14[c], this.filtKQ14);
      this.svfComputeCoefs(this.lpC[c], this.lpGQ14[c], this.filtKQ14);
    }

    const avgDel = Math.floor(meanDelPos / SKR_NV);
    let nrmSpeed = 60 + ((flow * 140) >> 10) + (((1023 - avgDel) * 40) >> 10);
    if (nrmSpeed > 255) nrmSpeed = 255;
    this.smCoefQ15 = SKR_ONEPOLE_Q15[nrmSpeed];
    this.relCoefQ15 = Math.min(32766, 32768 - (this.smCoefQ15 >> 2));
  }

  svfProcess(s, v0, coef) {
    const v3 = clamp(v0 - s.ic2, -32767, 32767);
    const bp = clamp(Math.floor((coef.a1 * s.ic1 + coef.a2 * v3) / 32768), -32767, 32767);
    const lp = clamp(s.ic2 + Math.floor((coef.a2 * s.ic1 + coef.a3 * v3) / 32768), -32767, 32767);
    const hp = clamp(v0 - mulSr(coef.kQ14, bp, 14) - lp, -32767, 32767);
    s.bp = bp; s.lp = lp; s.hp = hp;
    s.ic1 = fastSatQ14(bp + bp - s.ic1);
    s.ic2 = fastSatQ14(lp + lp - s.ic2);
  }

  svfMorph(s, typQ12) {
    if (typQ12 <= 4096) return s.lp + mulSr(s.bp - s.lp, typQ12, 12);
    return s.bp + mulSr(s.hp - s.bp, typQ12 - 4096, 12);
  }

  readDelay(buf, w, dQ8) {
    let i = clamp(dQ8 >>> 8, 1, SKR_DELAY_LEN - 2);
    const frac = dQ8 & 255;
    const a = buf[(w - i) & SKR_DELAY_MASK], b = buf[(w - i - 1) & SKR_DELAY_MASK];
    return a + (((b - a) * frac) >> 8);
  }

  envRateStep(knob, nFrames) {
    const ms = 3 + ((knob * knob) >> 8), total = ms * 44;
    return Math.max(1, Math.floor((32767 * nFrames) / (total || 1)));
  }

  triggerEnv() { this.mod.env.stage = 1; this.mod.env.gateHeld = 1; }

  modTick(nFrames) {
    const m = this.mod, bpm = clamp(m.bpm | 0, 40, 240);
    const base16 = Math.floor((44100 * 15) / bpm);
    const sw = clamp(m.swing | 0, 0, 50);
    const swOfs = Math.floor((base16 * sw) / 150);
    const step16Smp = Math.max(256, (m.seqStep & 1) === 0 ? (base16 + swOfs) : (base16 - swOfs));
    const safeLen = (m.patLen >= 16 && m.patLen <= SKR_SEQ_STEPS) ? (m.patLen | 0) : 32;
    let arpDivSmp = Math.floor((44100 * 60) / bpm);
    if (m.arp.divIdx === 1) arpDivSmp >>= 1;
    else if (m.arp.divIdx === 2) arpDivSmp >>= 2;
    else if (m.arp.divIdx >= 3) arpDivSmp >>= 3;

    const newKeys = (m.heldMask & ~m.prevHeldMask) >>> 0;
    let hasGate = m.heldMask !== 0 ? 1 : 0;
    let modPitch = 0, modCut = 0, modDel = 0, modFlow = 0, modTilt = 0, modDrv = 0;
    let modBassCut = 0, modLeadCut = 0, arpChaos = 0;

    if (newKeys) {
      if (m.env.mode === 2) this.triggerEnv();
      if (m.arp.mode === 0 && !m.arpTarget) {
        for (let k = 0; k < 27; k++) {
          if ((newKeys >>> k) & 1) { this.patch.transposeSt = k - 12; break; }
        }
      }
    }
    m.prevHeldMask = m.heldMask;

    if (m.bassGateRem > 0) {
      if (m.bassGateRem <= nFrames) { m.bassGateRem = 0; this.relBass(); }
      else m.bassGateRem -= nFrames;
    }
    if (m.leadGateRem > 0) {
      if (m.leadGateRem <= nFrames) { m.leadGateRem = 0; this.relLead(0xff); }
      else m.leadGateRem -= nFrames;
    }

    if (m.chaosDrift > 0) {
      m.driftAcc += nFrames;
      if (m.driftAcc >= 22050) {
        const r = this.xorshift32(), fn = r & 7, vc = (r >>> 3) & 3;
        const span = 4 + (m.chaosDrift >> 5);
        const delta = ((r >>> 8) % (span * 2 + 1)) - span;
        this.patch.bars[fn][vc] = clamp(this.patch.bars[fn][vc] + delta, 0, 1023);
        m.driftAcc = 0;
      }
    }

    if (m.arp.mode !== 0 && m.heldMask !== 0) {
      m.arpAcc += nFrames;
      if (m.arpAcc >= arpDivSmp) {
        m.arpAcc -= arpDivSmp;
        const notes = [];
        for (let k = 0; k < 27; k++) if ((m.heldMask >>> k) & 1) notes.push(k - 12);
        const a = m.arp, octs = a.octaves || 1;
        if (a.mode === 1) { a.curPos++; if (a.curPos >= notes.length) { a.curPos = 0; a.curOct = (a.curOct + 1) % octs; } }
        else if (a.mode === 2) { if (a.curPos <= 0) { a.curPos = notes.length - 1; a.curOct = (a.curOct + 1) % octs; } else a.curPos--; }
        else if (a.mode === 3) {
          if (notes.length === 1) { a.curPos = 0; a.curOct = (a.curOct + 1) % octs; }
          else {
            let nxt = a.curPos + a.dir;
            if (nxt >= notes.length) { a.dir = -1; nxt = notes.length - 2; }
            else if (nxt < 0) { a.dir = 1; nxt = 1; a.curOct = (a.curOct + 1) % octs; }
            a.curPos = nxt;
          }
        } else { a.curPos = this.xorshift32() % notes.length; a.curOct = this.xorshift32() % octs; }
        a.curPos = clamp(a.curPos, 0, notes.length - 1);
        a.outSt = notes[a.curPos] + a.curOct * 12;
        if (m.env.mode === 2) this.triggerEnv();
        if (m.arpTarget === 1 && !(m.trackMuteMask & 4)) {
          this.trigBass(clamp(41 + this.patch.transposeSt + a.outSt, 24, 84), 0, 0);
          m.bassGateRem = (arpDivSmp * 5) >> 3;
        } else if (m.arpTarget === 2 && !(m.trackMuteMask & 8)) {
          this.trigLead(clamp(65 + this.patch.transposeSt + a.outSt, 36, 100), 0, m.scaleId);
          m.leadGateRem = (arpDivSmp * 3) >> 2;
        }
      }
      if (m.arp.mode === 5) arpChaos = (this.xorshift32() & 255) - 64;
    } else { m.arpAcc = 0; m.arp.outSt = 0; }

    if (this.drums && !(m.trackMuteMask & 2)) {
      const fdiv = Math.max(128, base16 >> 1);
      if (m.fillActive || (this.drums.liveFxMask & DRM_FX_FILL)) {
        m.fillAcc += nFrames;
        if (m.fillAcc >= fdiv) {
          m.fillAcc -= fdiv;
          this.triggerDrum(DRM_BIT_SD | DRM_BIT_CH | DRM_BIT_PC, 1);
        }
      } else {
        m.fillAcc = 0;
      }
      if (this.drums.liveFxMask & DRM_FX_RATCHET) {
        this.drums.ratchetAcc += nFrames;
        if (this.drums.ratchetAcc >= fdiv) {
          this.drums.ratchetAcc -= fdiv;
          this.triggerDrum(1 << (this.drums.ratchetLane % 6), 1);
        }
      } else {
        this.drums.ratchetAcc = 0;
      }
      if (m.retrigRem > 0) {
        m.retrigAcc += nFrames;
        if (m.retrigAcc >= m.retrigDiv) {
          m.retrigAcc -= m.retrigDiv;
          m.retrigRem--;
          this.triggerDrumPlock(m.retrigMask, m.retrigVel, m.retrigPitch);
        }
      } else {
        m.retrigAcc = 0;
      }
    } else {
      m.fillAcc = 0; m.retrigRem = 0;
      if (this.drums) this.drums.ratchetAcc = 0;
    }

    if (m.skrwGateRem > 0) {
      if (m.skrwGateRem <= nFrames) m.skrwGateRem = 0;
      else m.skrwGateRem -= nFrames;
    }

    if (m.seqPlaying) {
      // a microtimed drum hit scheduled by the previous step fires as soon as its block arrives
      if (m.drumPendLeft > 0) {
        if (m.drumPendLeft <= nFrames) {
          m.drumPendLeft = 0;
          for (let v = 0; v < 6; v++) if ((m.drumPendMask >> v) & 1)
            this.triggerDrumPlock(1 << v, m.drumPendVel[v], m.drumPendPitch[v]);
        } else {
          m.drumPendLeft -= nFrames;
        }
      }
      m.stepAcc += nFrames;
      if (m.stepAcc >= step16Smp) {
        m.stepAcc -= step16Smp;        if (m.stepAcc >= step16Smp) m.stepAcc = 0;
        m.stepCount = (m.stepCount + 1) >>> 0;
        m.seqStep = m.stepCount % safeLen;
        // macro motion playback: the recorded gesture drives the macros while the pattern runs
        if (m.motionOn) {
          const ms = m.seqStep & 63;
          if (m.motionOn & 1) this.patch.pitchM = m.motion[0][ms];
          if (m.motionOn & 2) this.patch.cutM   = m.motion[1][ms];
          if (m.motionOn & 4) this.patch.delM   = m.motion[2][ms];
          if (m.motionOn & 8) this.patch.flow   = m.motion[3][ms];
        }
        for (let i = 0; i < 4; i++) m.trkStep[i] = m.stepCount % clamp(m.trkLen[i] || safeLen, 1, SKR_SEQ_STEPS);
        for (let i = 0; i < 6; i++) m.drmStep[i] = m.stepCount % clamp(m.drmLen[i] || 16, 1, SKR_SEQ_STEPS);
        const pass = m.stepProb >= 100 || ((this.xorshift32() % 100) < m.stepProb);
        if (pass) {
          const skIdx = m.trkStep[0] & 63, dIdx = m.trkStep[1] & 63, bIdx = m.trkStep[2] & 63, lIdx = m.trkStep[3] & 63;
          const bLen = clamp(m.trkLen[2] || safeLen, 1, SKR_SEQ_STEPS);
          const ss = m.steps[skIdx], bs = m.bassSteps[bIdx], ls = m.leadSteps[lIdx], dp = m.drumPlock[dIdx];
          if (m.seqEnabled && !(m.trackMuteMask & 1) && ss.active) {
            const prevSk = m.lastHit[0]; m.lastHit[0] = 0;
            const spOk = ss.prob < 10
              ? (!ss.prob || ((this.xorshift32() % 100) < ss.prob * 10))
              : (ss.prob === 10 ? true : condGate(ss.prob, prevSk, m.fillActive, Math.floor(m.stepCount / safeLen)));
            if (spOk) {
              m.lastHit[0] = 1;
              m.skrwGateRem = ss.gate === 1 ? (step16Smp >> 2) : ss.gate === 2 ? (step16Smp >> 1)
                            : ss.gate === 3 ? step16Smp : ss.gate === 4 ? (step16Smp << 1)
                            : ss.gate >= 5 ? (step16Smp << 2) : ((step16Smp * 3) >> 2);
              if (m.env.mode === 2) this.triggerEnv();
            }
          }
          let dmOut = 0, dacc = (this.drums.liveFxMask & DRM_FX_SLAM) ? 1 : 0;
          const prevDr = m.lastHit[1]; m.lastHit[1] = 0;
          const laneVel = [0, 0, 0, 0, 0, 0], lanePitch = [0, 0, 0, 0, 0, 0], laneRat = [0, 0, 0, 0, 0, 0];
          for (let i = 0; i < 6; i++) {
            const dstep = m.drmStep[i] & 63, ds = m.drumSteps[dstep];
            // TODO(parity): the firmware reads drumPlockLane[i][dstep] (audit M-05). The demo still uses the
            // shared track-step plock; the per-lane table is already in the state so the port is mechanical.
            const lp = m.drumPlock[dstep];
            if ((ds >> i) & 1) {
              const pr = lp.prob;
              const prOk = pr < 10
                ? (!pr || ((this.xorshift32() % 100) < pr * 10))
                : (pr === 10 ? true : condGate(pr, prevDr, m.fillActive, Math.floor(m.stepCount / safeLen)));
              if (prOk) {
                dmOut |= (1 << i);
                laneVel[i] = lp.vel ? lp.vel : ((dacc || (ds & DRM_BIT_ACC)) ? 2 : 0);
                lanePitch[i] = lp.pitch;
                laneRat[i] = lp.ratchet;
              }
            }
          }
          if (dmOut) m.lastHit[1] = 1;
          if (!(m.trackMuteMask & 2) && dmOut) {
            // microtiming: a per-step delay (1/24 of a step) lands on a later block, never early
            const dly = Math.floor((m.drmNudge[dIdx] * step16Smp) / 24);
            if (dly > 0 && dly < step16Smp) {
              m.drumPendLeft = dly;
              m.drumPendMask = dmOut;
              m.drumPendVel = laneVel.slice();
              m.drumPendPitch = lanePitch.slice();
              m.drumPendRatchet = laneRat.slice();
            } else {
              let rat = 0, ratMask = 0, ratVel = 0, ratPitch = 0;
              for (let i = 0; i < 6; i++) if ((dmOut >> i) & 1) {
                this.triggerDrumPlock(1 << i, laneVel[i], lanePitch[i]);
                if (laneRat[i] > rat) { rat = laneRat[i]; ratMask = 1 << i; ratVel = laneVel[i]; ratPitch = lanePitch[i]; }
              }
              if (rat > 0) {
                const rc = Math.min(3, rat | 0);
                m.retrigRem = rc; m.retrigMask = ratMask; m.retrigVel = ratVel; m.retrigPitch = ratPitch;
                m.retrigDiv = Math.max(180, Math.floor(step16Smp / (rc + 1)));
                m.retrigAcc = 0;
              }
            }
          }
          if (!(m.trackMuteMask & 4) && (bs.flags & STEP_BASS_ACT)) {
            const prevBs = m.lastHit[2]; m.lastHit[2] = 0;
            const bpOk = bs.prob < 10
              ? (!bs.prob || ((this.xorshift32() % 100) < bs.prob * 10))
              : (bs.prob === 10 ? true : condGate(bs.prob, prevBs, m.fillActive, Math.floor(m.stepCount / safeLen)));
            if (bpOk) {
              m.lastHit[2] = 1;
              const nxt = (bIdx + 1) % bLen;
              const leg = (m.bassSteps[nxt].flags & (STEP_BASS_ACT | STEP_BASS_SLIDE)) === (STEP_BASS_ACT | STEP_BASS_SLIDE);
              const bnote = clamp(41 + this.patch.transposeSt + quantizeSt(bs.note, m.scaleId), 24, 84);
              this.trigBass(bnote, (bs.flags & STEP_BASS_ACC) ? 1 : 0, (bs.flags & STEP_BASS_SLIDE) ? 1 : 0);
              m.bassGateRem = bs.gate === 1 ? (step16Smp >> 2) : bs.gate === 2 ? (step16Smp >> 1)
                            : bs.gate === 3 ? ((step16Smp * 15) >> 4) : bs.gate === 4 ? (step16Smp << 1)
                            : bs.gate >= 5 ? (step16Smp << 2) : (leg ? ((step16Smp * 10) >> 3) : ((step16Smp * 5) >> 3));
            }
          }
          if (!(m.trackMuteMask & 8) && (ls.flags & STEP_LEAD_ACT)) {
            const prevLd = m.lastHit[3]; m.lastHit[3] = 0;
            const lpOk = ls.prob < 10
              ? (!ls.prob || ((this.xorshift32() % 100) < ls.prob * 10))
              : (ls.prob === 10 ? true : condGate(ls.prob, prevLd, m.fillActive, Math.floor(m.stepCount / safeLen)));
            if (lpOk) {
              m.lastHit[3] = 1;
              const lnote = clamp(65 + this.patch.transposeSt + quantizeSt(ls.note, m.scaleId), 36, 100);
              this.trigLead(lnote, (ls.flags & STEP_LEAD_CHORD) ? 1 : 0, m.scaleId);
              m.leadGateRem = ls.gate === 1 ? (step16Smp >> 2) : ls.gate === 2 ? (step16Smp >> 1)
                            : ls.gate === 3 ? step16Smp : ls.gate === 4 ? (step16Smp << 1)
                            : ls.gate >= 5 ? (step16Smp << 2) : (this.synth.leadWave === 1 ? step16Smp : ((step16Smp * 3) >> 2));
            }
          }
        }
      }
      if (m.seqEnabled) {
        const st = m.steps[m.trkStep[0] & 63];
        hasGate |= m.skrwGateRem > 0 ? 1 : 0;
        this.modTranspose = quantizeSt(m.arp.outSt + (st.active ? st.noteOffset : 0), m.scaleId);
        if (st.active && st.flowLock >= 0) modFlow += st.flowLock - this.patch.flow;
        if (st.active && st.accent) modFlow += 180;
        this.fx.liveMode = (m.manualLiveFx === 0 && st.active && st.stutterLock > 0) ? st.stutterLock : m.manualLiveFx;
      } else {
        this.modTranspose = quantizeSt(m.arp.outSt, m.scaleId);
        this.fx.liveMode = m.manualLiveFx;
      }
    } else {
      this.modTranspose = quantizeSt(m.arp.outSt, m.scaleId);
      this.fx.liveMode = m.manualLiveFx;
    }

    for (let i = 0; i < 2; i++) {
      const l = m.lfo[i], r2 = (l.rate * l.rate) >> 6, inc = (4868 + r2 * 119) >>> 0;
      const prev = l.phase >>> 0, ph = (prev + inc * nFrames) >>> 0;
      l.phase = ph;
      if (ph < prev) l.shVal = (this.xorshift32() & 0xffff) - 32768;
      if (l.wave === 0) l.outQ15 = SKR_SINE_Q15[(ph >>> 24) & 255];
      else if (l.wave === 1) { const t = ph >>> 16; l.outQ15 = t < 32768 ? (t * 2 - 32767) : (98302 - t * 2); }
      else if (l.wave === 2) l.outQ15 = (ph >>> 16) - 32768;
      else if (l.wave === 3) l.outQ15 = ph < 0x80000000 ? 32767 : -32767;
      else l.outQ15 = l.shVal;
      const val = (l.outQ15 * l.depth) >> 15;
      if (l.dst === 1) modFlow += val; else if (l.dst === 2) modPitch += val;
      else if (l.dst === 3) modCut += val; else if (l.dst === 4) modDel += val;
      else if (l.dst === 5) modTilt += val; else if (l.dst === 6) modDrv += val;
      else if (l.dst === 7) modBassCut += val; else if (l.dst === 8) modLeadCut += val;
    }

    const env = m.env, susQ15 = Math.floor((env.sustain << 15) / 1023);
    if (env.mode === 0) { env.levelQ15 = 32767; env.stage = 3; }
    else {
      if (env.mode === 1) {
        if (hasGate && !env.gateHeld) { env.gateHeld = 1; env.stage = 1; }
        else if (!hasGate && (env.gateHeld || (env.stage !== 0 && env.stage !== 4))) { env.gateHeld = 0; env.stage = 4; }
      }
      if (env.stage === 1) { env.levelQ15 += this.envRateStep(env.attack, nFrames); if (env.levelQ15 >= 32767) { env.levelQ15 = 32767; env.stage = 2; } }
      else if (env.stage === 2) { const st = this.envRateStep(env.decay, nFrames); if (env.levelQ15 > susQ15 + st) env.levelQ15 -= st; else { env.levelQ15 = susQ15; env.stage = env.mode === 2 ? 4 : 3; } }
      else if (env.stage === 3) env.levelQ15 = susQ15;
      else if (env.stage === 4) { const st = this.envRateStep(env.release, nFrames); if (env.levelQ15 > st) env.levelQ15 -= st; else { env.levelQ15 = 0; env.stage = 0; } }
      else env.levelQ15 = 0;
    }

    modFlow += (env.levelQ15 * env.envToFlow) >> 15;
    if (m.flowSurge) modFlow += 512;
    modFlow += arpChaos;

    this.modPitch = modPitch | 0; this.modCutoff = modCut | 0; this.modDelay = modDel | 0;
    this.modFlow = modFlow | 0; this.modAmpQ15 = env.levelQ15 | 0;
    this.fx.modTilt = modTilt | 0; this.fx.modDrive = modDrv | 0;
    this.synth.modBassCut = modBassCut | 0; this.synth.modLeadCut = modLeadCut | 0;
  }

  drumsRender(outLR, nFrames) {
    const d = this.drums;
    if (!d.masterLvl) return;
    if ((d.bdEnvQ24 | d.sdEnvQ24 | d.sdNEnvQ24 | d.chEnvQ24 | d.ohEnvQ24 | d.cpEnvQ24 | d.pcEnvQ24) === 0) {
      d.bdEnv = d.sdEnv = d.sdNEnv = d.chEnv = d.ohEnv = d.cpEnv = d.pcEnv = 0;
      return;
    }
    const k = DRM_KITS_SPEC[d.kitId % DRM_KITS_SPEC.length];
    const masterQ15 = d.masterLvl << 5;
    const bdG = d.vLvl[0] << 5, sdG = d.vLvl[1] << 5, chG = d.vLvl[2] << 5, ohG = d.vLvl[3] << 5, cpG = d.vLvl[4] << 5, pcG = d.vLvl[5] << 5;
    const tuneQ15 = 23170 + ((d.tune * 23170) >> 10);
    const bdTQ15 = Math.floor((tuneQ15 * drmPitchMulQ15(d.vTune[0], d.stepPitch[0])) / 32768);
    const sdTQ15 = Math.floor((tuneQ15 * drmPitchMulQ15(d.vTune[1], d.stepPitch[1])) / 32768);
    const cpTQ15 = Math.floor((tuneQ15 * drmPitchMulQ15(d.vTune[4], d.stepPitch[4])) / 32768);
    const pcTQ15 = Math.floor((tuneQ15 * drmPitchMulQ15(d.vTune[5], d.stepPitch[5])) / 32768);
    let effDrv = d.drive | 0;
    if (d.liveFxMask & DRM_FX_CRUSH) effDrv += 360;
    if (d.liveFxMask & DRM_FX_SLAM) effDrv += 450;
    if (effDrv > 1023) effDrv = 1023;
    const drvGain = 1024 + effDrv * 3;
    const bdRate = drmDecayRate(k.bdR, d.vDecay[0]);
    const bdSwSpan = Math.floor((k.bdSw * (16384 + (d.vTone[0] << 4))) / 32768);
    const bdClickInc = (146000000 + d.vTone[0] * 140000) >>> 0;
    const bdSatAmt = k.bdSat + (d.vTone[0] >> 2);
    const sdBodyR = drmDecayRate(k.sdBR, d.vDecay[1]), sdNoiseR = drmDecayRate(k.sdNR, d.vDecay[1]);
    const sdSvf = makeSvfCoefDirect(Math.min(19000, (k.sdHpG * (256 + (d.vTone[1] >> 1))) >> 9), k.sdMode === 5 ? 7500 : 13000);
    const snapGainQ10 = 640 + ((d.vTone[1] * 1100) >> 10);
    const chR = drmDecayRate(k.chR, d.vDecay[2]), ohR = drmDecayRate(k.ohR, d.vDecay[3]);
    const hatLane = d.chEnvQ24 > 0 ? 2 : 3;
    const hg = clamp((k.hatHpG * (192 + (d.vTone[hatLane] >> 1))) >> 9, 900, 21000);
    const hatSvf = makeSvfCoefDirect(hg, k.hatMode === 1 ? 7200 : 11200);
    const hScaleQ15 = Math.floor((drmPitchMulQ15(d.vTune[hatLane], d.stepPitch[hatLane]) * k.hatPitchQ12) / 4096);
    const hatInc = HAT_OSC_BASE.map((f) => Math.floor((f * hScaleQ15) / 32768) >>> 0);
    const cpR = drmDecayRate(k.cpR, d.vDecay[4]);
    const cpGRaw = (k.cpBpG * (256 + (d.vTone[4] >> 1))) >> 9;
    const cpBpG = clamp(Math.floor((cpGRaw * cpTQ15) / 32768), 450, 11000);
    const cpSvf = makeSvfCoefDirect(cpBpG, k.cpMode === 1 ? 8800 : 11200);
    const cpSnapInc = Math.floor((175318000 * cpTQ15) / 32768) >>> 0;
    const pcR = drmDecayRate(k.pcR, d.vDecay[5]);

    for (let n = 0; n < nFrames; n++) {
      let accL = 0, accR = 0;
      let rx = d.rng >>> 0; if (!rx) rx = 0xd41b9123;
      rx ^= (rx << 13) >>> 0; rx ^= rx >>> 17; rx ^= (rx << 5) >>> 0; d.rng = rx >>> 0;
      const noise = (rx >>> 16) - 32768;
      const hpNoise = (noise - d.noisePrev) >> 1;
      d.noisePrev = noise;
      d.noiseLp += (noise - d.noiseLp) >> 2;

      if (d.bdEnvQ24 > 0) {
        const sw1 = Math.floor((bdSwSpan * (d.bdSweepQ24 >>> 9)) / 32768);
        const sw2 = Math.floor(((k.bdInc >>> 1) * (d.bdSubSwQ24 >>> 9)) / 32768);
        const inc = Math.floor(((k.bdInc + sw1 + sw2) * bdTQ15) / 32768) >>> 0;
        d.bdPh = (d.bdPh + inc) >>> 0;
        d.bdClickPh = (d.bdClickPh + bdClickInc) >>> 0;
        let sine;
        if (k.bdMode === 4) {
          const fm = mulSr(drmSineQ15((d.bdPh * 2) >>> 0), d.bdSweepQ24 >>> 9, 15);
          sine = drmSineQ15((d.bdPh + ((fm << 18) | 0)) >>> 0);
        } else {
          sine = drmSineQ15(d.bdPh);
        }
        const clickOsc = drmSineQ15(d.bdClickPh);
        const click = k.bdMode === 1 ? ((clickOsc * (d.bdClickQ24 >>> 10)) >> 15)
                    : k.bdMode === 5 ? ((((clickOsc + d.noiseLp) >> 2) * (d.bdClickQ24 >>> 10)) >> 15)
                    : ((((clickOsc * 3 + hpNoise) >> 2) * (d.bdClickQ24 >>> 9)) >> 15);
        let body = mulSr(sine, d.bdEnvQ24 >>> 9, 15) + click;
        if (k.bdMode === 2) {
          body = synTanhQ15(drmFoldQ15((body * (256 + bdSatAmt)) >> 8) + (body >> 2));
        } else if (k.bdMode === 5) {
          body = (body * 22000 + d.hpPrevL * 10767) >> 15;
        } else if (bdSatAmt > 0) {
          body = synTanhQ15(body + ((body * bdSatAmt) >> 8));
        }
        body = mulSr(body, bdG, 15);
        if (!(d.liveFxMask & DRM_FX_NOKICK)) { accL += body; accR += body; }
        d.bdSweepQ24 = drmEnvDecay(d.bdSweepQ24, k.bdSwR);
        d.bdSubSwQ24 = drmEnvDecay(d.bdSubSwQ24, 1200);
        d.bdClickQ24 = drmEnvDecay(d.bdClickQ24, 34000);
        d.bdEnvQ24 = drmEnvDecay(d.bdEnvQ24, bdRate);
      }

      if (d.sdEnvQ24 > 0 || d.sdNEnvQ24 > 0) {
        let tone = 0, crack = 0;
        if (d.sdEnvQ24 > 0) {
          const sw = Math.floor(((k.sdInc >>> 1) * (d.sdSweepQ24 >>> 9)) / 32768);
          const inc1 = Math.floor(((k.sdInc + sw) * sdTQ15) / 32768) >>> 0;
          const inc2 = Math.floor((inc1 * (k.sdMode === 4 ? 275 : 189)) / 128) >>> 0;
          d.sdPh1 = (d.sdPh1 + inc1) >>> 0; d.sdPh2 = (d.sdPh2 + inc2) >>> 0;
          const e15 = d.sdEnvQ24 >>> 9;
          if (k.sdMode === 3) {
            const m = mulSr(drmSineQ15(d.sdPh2), e15, 15);
            tone = mulSr(drmSineQ15((d.sdPh1 + ((m << 18) | 0)) >>> 0), e15, 15);
          } else {
            const sh1 = drmSineQ15(d.sdPh1), sh2 = drmSineQ15(d.sdPh2);
            tone = (((sh1 * 3 + sh2) >> 2) * e15) >> 15;
          }
          d.sdSweepQ24 = drmEnvDecay(d.sdSweepQ24, k.sdMode === 2 ? 7500 : 5200);
          d.sdEnvQ24 = drmEnvDecay(d.sdEnvQ24, sdBodyR);
        }
        if (d.sdCrackQ24 > 0) {
          crack = ((hpNoise >> 1) * (d.sdCrackQ24 >>> 9)) >> 15;
          d.sdCrackQ24 = drmEnvDecay(d.sdCrackQ24, 26000);
        }
        const v3 = clamp(noise - d.sdIc2, -32767, 32767);
        const bp = clamp(Math.floor((sdSvf.a1 * d.sdIc1 + sdSvf.a2 * v3) / 32768), -32767, 32767);
        const lp = clamp(d.sdIc2 + Math.floor((sdSvf.gQ14 * bp) / 16384), -32767, 32767);
        const hp = clamp(noise - mulSr(sdSvf.kQ14, bp, 14) - lp, -32767, 32767);
        d.sdIc1 = clamp(bp + bp - d.sdIc1, -24576, 24576); d.sdIc2 = clamp(lp + lp - d.sdIc2, -24576, 24576);
        let snrRaw;
        if (k.sdMode === 4) {
          const wires = (bp * snapGainQ10) >> 12;
          snrRaw = clamp(tone + (tone >> 1) + crack + mulSr(wires, d.sdNEnvQ24 >>> 9, 15), -32767, 32767);
        } else if (k.sdMode === 5) {
          const wires = mulSr(clamp(((bp * 2 + hp) * snapGainQ10) >> 11, -32767, 32767), d.sdNEnvQ24 >>> 9, 15);
          snrRaw = clamp((tone >> 1) + wires, -32767, 32767);
        } else {
          let wires = mulSr(clamp(((hp + bp) * snapGainQ10) >> 10, -32767, 32767), d.sdNEnvQ24 >>> 9, 15);
          if (k.sdMode === 3) wires = synTanhQ15(wires + (wires >> 1));
          snrRaw = clamp(tone + crack + wires, -32767, 32767);
        }
        const snr = mulSr(snrRaw, sdG, 15);
        accL += snr; accR += (snr * 31600) >> 15;
        if (d.sdNEnvQ24 > 0) d.sdNEnvQ24 = drmEnvDecay(d.sdNEnvQ24, sdNoiseR);
      }

      if (d.chEnvQ24 > 0 || d.ohEnvQ24 > 0) {
        const envQ24 = d.chEnvQ24 > d.ohEnvQ24 ? d.chEnvQ24 : d.ohEnvQ24;
        const hG = d.chEnvQ24 > 0 ? chG : ohG;
        for (let i = 0; i < 6; i++) d.hatP[i] = (d.hatP[i] + hatInc[i]) >>> 0;
        let met;
        if (k.hatMode === 2) {
          const o0 = (d.hatP[0] & 0x80000000) ? 16384 : -16384;
          const o1 = (d.hatP[1] & 0x80000000) ? 16384 : -16384;
          const o2 = (d.hatP[2] & 0x80000000) ? 16384 : -16384;
          const o3 = (d.hatP[4] & 0x80000000) ? 16384 : -16384;
          met = ((((o0 * o2) >> 15) + ((o1 * o3) >> 15)) * 3 + hpNoise) >> 2;
        } else if (k.hatMode === 3) {
          let oscSum = 0; for (let i = 0; i < 6; i++) oscSum += (d.hatP[i] & 0x80000000) ? 1400 : -1400;
          met = (noise * 3 + oscSum) >> 2;
        } else {
          let oscSum = 0; for (let i = 0; i < 6; i++) oscSum += (d.hatP[i] & 0x80000000) ? 3800 : -3800;
          met = (oscSum * 3 + noise) >> 2;
        }
        const v3 = clamp(met - d.hatIc2, -32767, 32767);
        const bp = clamp(Math.floor((hatSvf.a1 * d.hatIc1 + hatSvf.a2 * v3) / 32768), -32767, 32767);
        const lp = clamp(d.hatIc2 + Math.floor((hatSvf.gQ14 * bp) / 16384), -32767, 32767);
        const hp = clamp(met - mulSr(hatSvf.kQ14, bp, 14) - lp, -32767, 32767);
        d.hatIc1 = clamp(bp + bp - d.hatIc1, -24576, 24576); d.hatIc2 = clamp(lp + lp - d.hatIc2, -24576, 24576);
        const hatRaw = k.hatMode === 1 ? clamp(bp + (bp >> 1) + (hp >> 3), -32767, 32767)
                     : k.hatMode === 3 ? clamp(bp + (hp >> 1), -32767, 32767)
                     : clamp(hp + (bp >> 1), -32767, 32767);
        const hat = mulSr(mulSr(hatRaw, envQ24 >>> 9, 15), hG, 15);
        accL += hat; accR += (hat * 29600) >> 15;
        if (d.chEnvQ24 > 0) d.chEnvQ24 = drmEnvDecay(d.chEnvQ24, chR);
        if (d.ohEnvQ24 > 0) d.ohEnvQ24 = drmEnvDecay(d.ohEnvQ24, ohR);
      }

      if (d.cpEnvQ24 > 0) {
        let cp;
        if (k.cpMode === 3) {
          d.cpPh = (d.cpPh + cpSnapInc) >>> 0;
          const v3 = clamp(hpNoise - d.cpIc2, -32767, 32767);
          const bp = clamp(Math.floor((cpSvf.a1 * d.cpIc1 + cpSvf.a2 * v3) / 32768), -32767, 32767);
          const lp = clamp(d.cpIc2 + Math.floor((cpSvf.gQ14 * bp) / 16384), -32767, 32767);
          d.cpIc1 = clamp(bp + bp - d.cpIc1, -24576, 24576); d.cpIc2 = clamp(lp + lp - d.cpIc2, -24576, 24576);
          const cpRaw = clamp(((drmSineQ15(d.cpPh) * 3) >> 2) + (bp >> 1), -32767, 32767);
          cp = mulSr(mulSr(cpRaw, d.cpEnvQ24 >>> 9, 15), cpG, 15);
          d.cpEnvQ24 = drmEnvDecay(d.cpEnvQ24, cpR);
        } else {
          const gap = k.cpGap;
          if (d.cpTick === gap || d.cpTick === gap * 2 || d.cpTick === gap * 3) d.cpSlapQ24 = DRM_ENV_MAX_Q24;
          d.cpTick++;
          const v3 = clamp(noise - d.cpIc2, -32767, 32767);
          const bp = clamp(Math.floor((cpSvf.a1 * d.cpIc1 + cpSvf.a2 * v3) / 32768), -32767, 32767);
          const lp = clamp(d.cpIc2 + Math.floor((cpSvf.gQ14 * bp) / 16384), -32767, 32767);
          const hp = clamp(noise - mulSr(cpSvf.kQ14, bp, 14) - lp, -32767, 32767);
          d.cpIc1 = clamp(bp + bp - d.cpIc1, -24576, 24576); d.cpIc2 = clamp(lp + lp - d.cpIc2, -24576, 24576);
          let cpRaw = clamp(bp + (bp >> 1) + (hp >> 2), -32767, 32767);
          if (k.cpMode === 2) cpRaw = synTanhQ15(cpRaw + (cpRaw >> 1));
          const clapEnv = Math.max(d.cpSlapQ24, d.cpEnvQ24 >>> 1) >>> 9;
          cp = mulSr(mulSr(cpRaw, clapEnv, 15), cpG, 15);
          if (d.cpSlapQ24 > 0) d.cpSlapQ24 = drmEnvDecay(d.cpSlapQ24, 13200);
          d.cpEnvQ24 = drmEnvDecay(d.cpEnvQ24, cpR);
        }
        accL += (cp * 27600) >> 15; accR += cp;
      }

      if (d.pcEnvQ24 > 0) {
        let sig = 0;
        if (k.pcMode === 0) {
          const sw = Math.floor((k.pcCar * (d.pcSweepQ24 >>> 9)) / 32768);
          const swS = Math.floor((sw * (16384 + (d.vTone[5] << 4))) / 32768);
          d.pcPh = (d.pcPh + Math.floor(((k.pcCar + swS) * pcTQ15) / 32768)) >>> 0;
          sig = drmSineQ15(d.pcPh);
          d.pcSweepQ24 = drmEnvDecay(d.pcSweepQ24, 2400);
        } else if (k.pcMode === 1) {
          d.pcPh = (d.pcPh + Math.floor((k.pcCar * pcTQ15) / 32768)) >>> 0;
          d.pcModPh = (d.pcModPh + Math.floor((k.pcMod * pcTQ15) / 32768)) >>> 0;
          const mixSq = (((d.pcPh & 0x80000000) ? 16384 : -16384) + ((d.pcModPh & 0x80000000) ? 16384 : -16384)) >> 1;
          const v3 = clamp(mixSq - d.pcIc2, -32767, 32767);
          const bp = clamp(Math.floor((cpSvf.a1 * d.pcIc1 + cpSvf.a2 * v3) / 32768), -32767, 32767);
          const lp = clamp(d.pcIc2 + Math.floor((cpSvf.gQ14 * bp) / 16384), -32767, 32767);
          d.pcIc1 = clamp(bp + bp - d.pcIc1, -24576, 24576); d.pcIc2 = clamp(lp + lp - d.pcIc2, -24576, 24576);
          sig = clamp(bp + (bp >> 1), -32767, 32767);
        } else if (k.pcMode === 2) {
          const fmDepth = 12000 + d.vTone[5] * 20;
          d.pcModPh = (d.pcModPh + Math.floor((k.pcMod * pcTQ15) / 32768)) >>> 0;
          d.pcPh = (d.pcPh + Math.floor((k.pcCar * pcTQ15) / 32768)) >>> 0;
          const m = (mulSr(drmSineQ15(d.pcModPh), d.pcEnvQ24 >>> 9, 15) * fmDepth) >> 15;
          sig = drmSineQ15((d.pcPh + ((m << 18) | 0)) >>> 0);
        } else if (k.pcMode === 3) {
          const sw = Math.floor((k.pcCar * (d.pcSweepQ24 >>> 9)) / 16384);
          d.pcModPh = (d.pcModPh + Math.floor((k.pcMod * pcTQ15) / 32768)) >>> 0;
          d.pcPh = (d.pcPh + Math.floor(((k.pcCar + sw) * pcTQ15) / 32768)) >>> 0;
          const m = mulSr(drmSineQ15(d.pcModPh), d.pcSweepQ24 >>> 9, 15);
          sig = drmSineQ15((d.pcPh + ((m << (17 + (d.vTone[5] >> 8))) | 0)) >>> 0);
          d.pcSweepQ24 = drmEnvDecay(d.pcSweepQ24, 5800);
        } else if (k.pcMode === 4) {
          d.pcPh = (d.pcPh + Math.floor((k.pcCar * pcTQ15) / 32768)) >>> 0;
          d.pcModPh = (d.pcModPh + Math.floor((k.pcMod * pcTQ15) / 32768)) >>> 0;
          const s1 = drmSineQ15(d.pcPh);
          const s2 = mulSr(drmSineQ15(d.pcModPh), d.pcSweepQ24 >>> 9, 15);
          sig = clamp((s1 * 3 + s2) >> 2, -32767, 32767);
          d.pcSweepQ24 = drmEnvDecay(d.pcSweepQ24, 4800);
        } else {
          d.pcPh = (d.pcPh + Math.floor((k.pcCar * pcTQ15) / 32768)) >>> 0;
          d.pcModPh = (d.pcModPh + Math.floor((k.pcMod * pcTQ15) / 32768)) >>> 0;
          const mx = (drmSineQ15(d.pcPh) + drmSineQ15(d.pcModPh)) >> 1;
          const v3 = clamp(mx - d.pcIc2, -32767, 32767);
          const bp = clamp(Math.floor((cpSvf.a1 * d.pcIc1 + cpSvf.a2 * v3) / 32768), -32767, 32767);
          const lp = clamp(d.pcIc2 + Math.floor((cpSvf.gQ14 * bp) / 16384), -32767, 32767);
          d.pcIc1 = clamp(bp + bp - d.pcIc1, -24576, 24576); d.pcIc2 = clamp(lp + lp - d.pcIc2, -24576, 24576);
          sig = clamp(lp + (bp >> 1), -32767, 32767);
        }
        const pc = mulSr(mulSr(sig, d.pcEnvQ24 >>> 9, 15), pcG, 15);
        accL += pc; accR += (pc * 26500) >> 15;
        d.pcEnvQ24 = drmEnvDecay(d.pcEnvQ24, pcR);
      }

      const dl = accL - d.dcXl + ((d.dcYl * 32600) >> 15);
      const dr = accR - d.dcXr + ((d.dcYr * 32600) >> 15);
      d.dcXl = accL; d.dcXr = accR;
      accL = d.dcYl = clamp(dl, -32767, 32767);
      accR = d.dcYr = clamp(dr, -32767, 32767);

      if (d.liveFxMask & DRM_FX_NOKICK) {
        const hl = accL - d.hpPrevL + ((d.hpYL * 28200) >> 15);
        const hr = accR - d.hpPrevR + ((d.hpYR * 28200) >> 15);
        d.hpPrevL = accL; d.hpPrevR = accR;
        accL = d.hpYL = clamp(hl, -32767, 32767);
        accR = d.hpYR = clamp(hr, -32767, 32767);
      } else {
        d.hpPrevL = accL; d.hpPrevR = accR; d.hpYL = d.hpYR = 0;
      }
      if (d.liveFxMask & DRM_FX_CRUSH) {
        if ((d.crushCnt & 3) === 0) {
          d.crushHoldL = accL & ~0x03ff;
          d.crushHoldR = accR & ~0x03ff;
        }
        d.crushCnt = (d.crushCnt + 1) & 255;
        accL = d.crushHoldL; accR = d.crushHoldR;
      }
      if (effDrv > 0) { accL = synTanhQ15((accL * drvGain) >> 10); accR = synTanhQ15((accR * drvGain) >> 10); }
      accL = (clamp(accL, -32767, 32767) * masterQ15) >> 15;
      accR = (clamp(accR, -32767, 32767) * masterQ15) >> 15;
      outLR[2 * n] = clamp(outLR[2 * n] + accL, -32767, 32767);
      outLR[2 * n + 1] = clamp(outLR[2 * n + 1] + accR, -32767, 32767);
    }
    d.bdEnv = d.bdEnvQ24 >>> 9; d.sdEnv = d.sdEnvQ24 >>> 9; d.sdNEnv = d.sdNEnvQ24 >>> 9;
    d.chEnv = d.chEnvQ24 >>> 9; d.ohEnv = d.ohEnvQ24 >>> 9; d.cpEnv = d.cpEnvQ24 >>> 9; d.pcEnv = d.pcEnvQ24 >>> 9;
  }

  synthRender(outLR, nFrames, muteBass = false, muteLead = false) {
    const s = this.synth;
    const doBass = !muteBass && s.bassLvl > 0 && s.bassStage !== 0;
    const doLead = !muteLead && s.leadLvl > 0 && s.lv.some((v) => v.stage !== 0);
    if (!doBass && !doLead) {
      s.bassEnv = s.bassFEnv = s.leadEnv = s.leadFEnv = 0;
      return;
    }

    const octUp = (s.liveFxMask & SYN_FX_OCT) !== 0;
    const bLvl = s.bassLvl << 5, bSubG = s.bassSub << 4;
    const bAtkSt = synAtkStepQ24(s.bassAtk), bDecR = synExpRate(s.bassDec, 40), bRelR = synExpRate(s.bassDec >> 1, 35), bFR = synExpRate(s.bassDec, 65);
    const bSusQ24 = (s.bassSus * (SYN_ENV_MAX_Q24 >>> 10)) >>> 0;
    const bRes = clamp(s.bassRes + ((s.liveFxMask & SYN_FX_SCREAM) ? 380 : 0), 0, 1023);
    const bBaseCut = clamp(460 + (((s.bassCut + s.modBassCut + ((s.liveFxMask & SYN_FX_OPEN) ? 360 : 0)) * 555) >> 10), 0, 1023);

    const lLvl = s.leadLvl << 5;
    const effAtk = s.leadAtk, effRel = s.leadRel;
    const lAtkSt = synAtkStepQ24(effAtk);
    let lSusQ24, lDecR, lRelR, lFR;
    if (s.leadWave === 5 || s.leadWave === 2 || s.leadWave === 7) {
      lSusQ24 = SYN_ENV_MAX_Q24 >>> 3;
      lDecR = synExpRate(effRel >> 1, 65); lRelR = synExpRate(effRel, 90); lFR = synExpRate(effRel >> 1, 55);
    } else if (s.leadWave === 3 || s.leadWave === 4) {
      lSusQ24 = (s.leadWave === 4) ? (SYN_ENV_MAX_Q24 >>> 3) : (SYN_ENV_MAX_Q24 >>> 1);
      lDecR = synExpRate(effRel, 180); lRelR = synExpRate(effRel, 120); lFR = synExpRate(effRel >> 1, 70);
    } else {
      lSusQ24 = Math.floor((SYN_ENV_MAX_Q24 * 7) / 8);
      lDecR = synExpRate(effRel, 140); lRelR = synExpRate(effRel, s.leadWave === 6 ? 45 : 130); lFR = synExpRate(effRel, 120);
    }
    const lRes = clamp(s.leadRes + ((s.liveFxMask & SYN_FX_SCREAM) ? 380 : 0), 0, 1023);
    const lBaseCut = clamp(480 + (((s.leadCut + s.modLeadCut + ((s.liveFxMask & SYN_FX_OPEN) ? 360 : 0)) * 540) >> 10), 0, 1023);

    let bSvf = makeSvfCoef(bBaseCut, bRes), lSvf = makeSvfCoef(lBaseCut, lRes);

    for (let n = 0; n < nFrames; n++) {
      let mixL = 0, mixR = 0;
      if ((n & 15) === 0) {
        if (doBass) {
          const fmod = ((s.bassFEnvQ24 >>> 9) * s.bassFEAmt) >> 15;
          bSvf = makeSvfCoef(bBaseCut + ((fmod * 480) >> 10), bRes);
        }
        if (doLead) {
          let maxFe = 0;
          for (const v of s.lv) if (v.fenvQ24 > maxFe) maxFe = v.fenvQ24;
          const fmod = ((maxFe >>> 9) * s.leadFEAmt) >> 15;
          lSvf = makeSvfCoef(lBaseCut + ((fmod * 480) >> 10), lRes);
        }
      }

      if (doBass && s.bassStage !== 0) {
        if (s.bassStage === 1) {
          s.bassEnvQ24 += bAtkSt;
          if (s.bassEnvQ24 >= SYN_ENV_MAX_Q24) { s.bassEnvQ24 = SYN_ENV_MAX_Q24; s.bassStage = 2; }
        } else if (s.bassStage === 2) {
          s.bassEnvQ24 = synDecayToward(s.bassEnvQ24, bSusQ24, bDecR);
          if (s.bassEnvQ24 <= bSusQ24) s.bassStage = s.bassGate ? 3 : 4;
        } else if (s.bassStage === 3) {
          s.bassEnvQ24 = bSusQ24;
          if (!s.bassGate) s.bassStage = 4;
        } else {
          s.bassEnvQ24 = synDecayToward(s.bassEnvQ24, 0, bRelR);
          if (s.bassEnvQ24 === 0) s.bassStage = 0;
        }
        s.bassFEnvQ24 = synDecayToward(s.bassFEnvQ24, 0, bFR);

        if (s.bassStage !== 0) {
          if (s.bassInc !== s.bassTgtInc) {
            const diff = (s.bassTgtInc | 0) - (s.bassInc | 0), step = diff >> 8;
            s.bassInc = step === 0 ? s.bassTgtInc : (((s.bassInc | 0) + step) >>> 0);
          }
          let bInc = octUp ? ((s.bassInc << 1) >>> 0) : s.bassInc;
      bInc = Math.floor((bInc * (s.bendQ16 || 65536)) / 65536) >>> 0;
          s.bassPh = (s.bassPh + bInc) >>> 0;
          s.bassPh2 = (s.bassPh2 + (bInc >>> 1)) >>> 0;
          s.bassPwmPh = (s.bassPwmPh + 110000) >>> 0;
          let oscL = 0, oscR = 0;
          if (s.bassWave === 0) { oscL = oscR = synPolySawQ15(s.bassPh, bInc); }
          else if (s.bassWave === 1) {
            const pw = (0x58000000 + (drmSineQ15(s.bassPwmPh) << 14)) >>> 0;
            oscL = oscR = synPolyPulseQ15(s.bassPh, bInc, pw);
          } else if (s.bassWave === 2) {
            const sw = drmSineQ15(s.bassPh), s2 = drmSineQ15((s.bassPh * 2) >>> 0);
            oscL = oscR = synTanhQ15(sw + (s2 >> 2));
          } else if (s.bassWave === 3) {
            const inc2 = (bInc + (bInc >>> 7)) >>> 0;
            const s1 = synPolySawQ15(s.bassPh, bInc);
            s.bassModPh = (s.bassModPh + inc2) >>> 0;
            const s2 = synPolySawQ15(s.bassModPh, inc2);
            oscL = (s1 * 3 + s2) >> 2; oscR = (s2 * 3 + s1) >> 2;
          } else if (s.bassWave === 4) {
            s.bassModPh = (s.bassModPh + (bInc << 1)) >>> 0;
            const m = (drmSineQ15(s.bassModPh) * (6000 + (s.bassFEnvQ24 >>> 9))) >> 15;
            oscL = oscR = drmSineQ15((s.bassPh + ((m << 17) | 0)) >>> 0);
          } else {
            const sw = synPolySawQ15(s.bassPh, bInc), sb = drmSineQ15(s.bassPh2);
            oscL = oscR = synTanhQ15(drmFoldQ15((sw * 3 + sb) >> 1));
          }
          if (bSubG > 0 && s.bassWave !== 2) {
            const add = (drmSineQ15(s.bassPh2) * bSubG) >> 15;
            oscL = clamp(oscL + add, -32767, 32767); oscR = clamp(oscR + add, -32767, 32767);
          }
          const mono = (oscL + oscR) >> 1;
          const v3 = clamp(mono - s.bassIc2, -32767, 32767);
          const bp = clamp(Math.floor((bSvf.a1 * s.bassIc1 + bSvf.a2 * v3) / 32768), -32767, 32767);
          const lp = clamp(s.bassIc2 + Math.floor((bSvf.gQ14 * bp) / 16384), -32767, 32767);
          s.bassIc1 = drmSatQ15(bp + bp - s.bassIc1); s.bassIc2 = clamp(lp + lp - s.bassIc2, -32767, 32767);
          const bEnv15 = s.bassEnvQ24 >>> 9;
          const outB = (mulSr(mulSr(lp, bEnv15, 15), bLvl, 15) * s.bassAccQ4) >> 4;
          if (s.bassWave === 3) {
            const diff = mulSr(mulSr((oscL - oscR) >> 2, bEnv15, 15), bLvl, 15);
            mixL += clamp(outB + diff, -32767, 32767); mixR += clamp(outB - diff, -32767, 32767);
          } else { mixL += outB; mixR += outB; }
        }
      }

      if (doLead) {
        let sumL = 0, sumR = 0;
        for (const v of s.lv) {
          if (v.stage === 0) continue;
          if (v.stage === 1) { v.envQ24 += lAtkSt; if (v.envQ24 >= SYN_ENV_MAX_Q24) { v.envQ24 = SYN_ENV_MAX_Q24; v.stage = 2; } }
          else if (v.stage === 2) { v.envQ24 = synDecayToward(v.envQ24, lSusQ24, lDecR); if (v.envQ24 <= lSusQ24) v.stage = v.gate ? 3 : 4; }
          else if (v.stage === 3) { v.envQ24 = lSusQ24; if (!v.gate) v.stage = 4; }
          else { v.envQ24 = synDecayToward(v.envQ24, 0, lRelR); if (v.envQ24 === 0) { v.stage = 0; continue; } }
          v.fenvQ24 = synDecayToward(v.fenvQ24, 0, lFR);

          const bendMul = s.bendQ16 || 65536;
          let i0 = octUp ? ((v.inc0 << 1) >>> 0) : v.inc0;
          let i1 = octUp ? ((v.inc1 << 1) >>> 0) : v.inc1;
          let i2 = octUp ? (((v.inc2 || v.inc0) << 1) >>> 0) : (v.inc2 || v.inc0);
          if (bendMul !== 65536) {
            i0 = Math.floor((i0 * bendMul) / 65536) >>> 0;
            i1 = Math.floor((i1 * bendMul) / 65536) >>> 0;
            i2 = Math.floor((i2 * bendMul) / 65536) >>> 0;
          }
          v.ph0 = (v.ph0 + i0) >>> 0; v.ph1 = (v.ph1 + i1) >>> 0; v.ph2 = (v.ph2 + i2) >>> 0;
          let voL = 0, voR = 0;
          if (s.leadWave === 0) {
            const s0 = synPolySawQ15(v.ph0, i0), s1 = synPolySawQ15(v.ph1, i1), s2 = synPolySawQ15(v.ph2, i2);
            voL = Math.trunc((s0 * 2 + s1 * 2 + s2) / 5);
            voR = Math.trunc((s0 * 2 + s2 * 2 + s1) / 5);
          } else if (s.leadWave === 1) {
            const s0 = synPolySawQ15(v.ph0, i0), s1 = synPolySawQ15(v.ph1, i1);
            const tRaw = v.ph2 >>> 16, tri = tRaw < 32768 ? (tRaw * 2 - 32767) : (98302 - tRaw * 2);
            voL = Math.trunc((s0 + s1 + tri) / 3); voR = voL;
          } else if (s.leadWave === 2) {
            const p1 = synPolyPulseQ15(v.ph0, i0, 0x58000000), p2 = synPolySawQ15(v.ph1, i1), p3 = synPolyPulseQ15(v.ph2, i2, 0x70000000);
            voL = (p1 + p2) >> 1; voR = (p1 + p3) >> 1;
          } else if (s.leadWave === 3) {
            v.modPh = (v.modPh + i0 * 7) >>> 0;
            const m = (drmSineQ15(v.modPh) * (v.fenvQ24 >>> 9)) >> 15;
            const body = drmSineQ15((v.ph0 + ((m << 16) | 0)) >>> 0);
            voL = voR = clamp((body * 3 + drmSineQ15(v.ph1)) >> 2, -32767, 32767);
          } else if (s.leadWave === 4) {
            v.modPh = (v.modPh + ((i0 * 7) >>> 1)) >>> 0;
            const m = (drmSineQ15(v.modPh) * (v.fenvQ24 >>> 9)) >> 15;
            voL = drmSineQ15((v.ph0 + ((m << 17) | 0)) >>> 0);
            voR = drmSineQ15((v.ph1 + ((m << 17) | 0)) >>> 0);
          } else if (s.leadWave === 5) {
            voL = voR = (synPolySawQ15(v.ph0, i0) + synPolyPulseQ15(v.ph1, i1, 0x60000000)) >> 1;
          } else if (s.leadWave === 6) {
            const p = v.ph0;
            const d16 = drmSineQ15(p >>> 1), d8 = drmSineQ15(p), d4 = drmSineQ15((p * 2) >>> 0), d22 = drmSineQ15((p * 3) >>> 0);
            voL = voR = (d16 + d8 * 2 + d4 + (d22 >> 1)) >> 2;
          } else {
            v.modPh = (v.modPh + ((i0 * 309) >>> 7)) >>> 0;
            const m = (drmSineQ15(v.modPh) * (8192 + (v.fenvQ24 >>> 9))) >> 15;
            voL = synTanhQ15(drmSineQ15((v.ph0 + ((m << 17) | 0)) >>> 0));
            voR = synTanhQ15(drmSineQ15((v.ph1 + ((m << 17) | 0)) >>> 0));
          }
          const e15 = v.envQ24 >>> 9;
          voL = mulSr(voL, e15, 15); voR = mulSr(voR, e15, 15);
          sumL += (voL * (256 - v.panQ8)) >> 8; sumR += (voR * v.panQ8) >> 8;
        }
        const inL = clamp(sumL, -32767, 32767), inR = clamp(sumR, -32767, 32767);
        const v3L = clamp(inL - s.leadIc2L, -32767, 32767);
        const bpL = clamp(Math.floor((lSvf.a1 * s.leadIc1L + lSvf.a2 * v3L) / 32768), -32767, 32767);
        const lpL = clamp(s.leadIc2L + Math.floor((lSvf.gQ14 * bpL) / 16384), -32767, 32767);
        s.leadIc1L = drmSatQ15(bpL + bpL - s.leadIc1L); s.leadIc2L = clamp(lpL + lpL - s.leadIc2L, -32767, 32767);

        const v3R = clamp(inR - s.leadIc2R, -32767, 32767);
        const bpR = clamp(Math.floor((lSvf.a1 * s.leadIc1R + lSvf.a2 * v3R) / 32768), -32767, 32767);
        const lpR = clamp(s.leadIc2R + Math.floor((lSvf.gQ14 * bpR) / 16384), -32767, 32767);
        s.leadIc1R = drmSatQ15(bpR + bpR - s.leadIc1R); s.leadIc2R = clamp(lpR + lpR - s.leadIc2R, -32767, 32767);

        mixL += mulSr(lpL, lLvl, 15); mixR += mulSr(lpR, lLvl, 15);
      }

      if (s.liveFxMask & SYN_FX_DRIVE) {
        mixL = synTanhQ15((mixL * 7) >> 2); mixR = synTanhQ15((mixR * 7) >> 2);
      }
      outLR[2 * n] = clamp(outLR[2 * n] + mixL, -32767, 32767);
      outLR[2 * n + 1] = clamp(outLR[2 * n + 1] + mixR, -32767, 32767);
    }

    s.bassEnv = s.bassEnvQ24 >>> 9; s.bassFEnv = s.bassFEnvQ24 >>> 9;
    let maxE = 0, maxFe = 0;
    for (const v of s.lv) { if (v.envQ24 > maxE) maxE = v.envQ24; if (v.fenvQ24 > maxFe) maxFe = v.fenvQ24; }
    s.leadEnv = maxE >>> 9; s.leadFEnv = maxFe >>> 9;
  }

  // Same as skr_fx_bus_limit: the four tracks can sum far over full scale, and the delay/reverb would
  // record that clipped signal. Only trims while the bus is hot; busPeak keeps the pre-limiter peak for tests.
  busLimit(outLR, nFrames) {
    const fx = this.fx;
    let env = fx.busEnvQ15 | 0, peak = 0;
    for (let i = 0; i < nFrames; i++) {
      let l = outLR[2 * i], r = outLR[2 * i + 1];
      const al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
      const pk = al > ar ? al : ar;
      if (pk > peak) peak = pk;
      if (pk > env) env += (pk - env) >> 1; else env -= (env - pk) >> 7;
      if (env > 32767) {
        const g = Math.floor((32767 * 32768) / env);
        l = (l * g) >> 15; r = (r * g) >> 15;
      }
      outLR[2 * i] = clamp(l, -32767, 32767);
      outLR[2 * i + 1] = clamp(r, -32767, 32767);
    }
    fx.busEnvQ15 = env; fx.busPeak = peak;
  }

  fxProcess(outLR, nFrames) {
    const fx = this.fx, bpm = clamp(this.mod.bpm | 0, 40, 240);
    const effDrive = clamp(fx.drive + fx.modDrive, 0, 1023);
    let effCrush = (fx.perfFlags & PERF_CRUSH_BLAST) ? 760 : fx.crush;
    let effTilt = clamp(fx.tilt + fx.modTilt, 0, 1023), effTres = fx.tiltRes;
    if (fx.perfFlags & PERF_LP_DIVE) { effTilt = 110; effTres = 760; }
    else if (fx.perfFlags & PERF_HP_DROP) { effTilt = 910; effTres = 760; }
    // combinable live mask: the exclusive core comes from the mask; the colours reuse crush and tilt
    if (fx.liveMask) fx.liveMode = liveCore(fx.liveMask);
    if (fx.liveMask & LFX_LPF) { effTilt = 150; effTres = 760; }
    if (fx.liveMask & LFX_HPF) { effTilt = 880; effTres = 760; }

    const tiltActive = (effTilt < 490 || effTilt > 534), tiltIsHp = effTilt > 534;
    let a1T = 0, a2T = 0, a3T = 0, kT = 16384;
    if (tiltActive) {
      const resQ14 = 3276 + ((effTres * 11500) >> 10), k = 2 * (16384 - resQ14);
      const cutPos = !tiltIsHp ? (240 + Math.floor((effTilt * 740) / 490)) : (120 + Math.floor(((effTilt - 535) * 760) / 488));
      const g = lut256(SKR_TAN_Q14, cutPos), denom = 16384 + Math.floor((g * (g + k)) / 16384);
      a1T = Math.floor((1 << 29) / denom); a2T = Math.floor((g * a1T) / 16384); a3T = Math.floor((g * a2T) / 16384); kT = k;
    }

    const beatSmp = Math.floor((44100 * 60) / bpm);
    if (fx.liveMode !== fx.livePrevMode) {
      let slice = beatSmp;
      if (fx.liveMode === FX_LIVE_STUT_8) slice = beatSmp >> 1;
      if (fx.liveMode === FX_LIVE_STUT_16) slice = beatSmp >> 2;
      if (fx.liveMode === FX_LIVE_STUT_32) slice = beatSmp >> 3;
      if (fx.liveMode === FX_LIVE_FREEZE) slice = 6000;
      if (fx.liveMode === FX_LIVE_REVERSE) slice = 16000;
      // The ring is 371 ms: halve the slice until it fits (1/4 -> 1/8 -> 1/16) instead of clamping
      // to a length that is not on the grid. Same rule as skrewell_fx.c.
      while (slice > SKR_FX_STUT_LEN - 8) slice >>= 1;
      slice = clamp(slice, 400, SKR_FX_STUT_LEN - 8);
      if (fx.livePrevMode === FX_LIVE_OFF && fx.liveMode !== FX_LIVE_OFF) {
        fx.stutFreezeAnchor = fx.stutW; fx.stutPlayPos = 0;
        fx.tapePosQ16 = (fx.stutW & SKR_FX_STUT_MASK) << 16; fx.tapeSpdQ16 = 65536;
      }
      fx.stutSliceLen = slice; fx.livePrevMode = fx.liveMode;
    }

    const chInc = (14600 + ((fx.chorusRate * fx.chorusRate) >> 1)) >>> 0;
    const chDepthSmp = 20 + ((fx.chorusDepth * 180) >> 10), chMixQ15 = fx.chorusMix << 4;
    const chFbkQ15 = (fx.chorusFbk > 800 ? 800 : fx.chorusFbk) << 5;
    let gateDivSmp = beatSmp >> 1;
    if (fx.gateMode === 2 || fx.gateMode === 4 || fx.gateMode === 5) gateDivSmp = beatSmp >> 2;
    else if (fx.gateMode === 3) gateDivSmp = beatSmp >> 3;
    if (gateDivSmp < 256) gateDivSmp = 256;
    const panInc = (20000 + ((fx.autopan * 180000) >> 10)) >>> 0;

    const effDelMix = (fx.perfFlags & PERF_ECHO_THROW) ? 840 : fx.delayMix;
    const effDelFbk = (fx.perfFlags & PERF_ECHO_THROW) ? 840 : fx.delayFbk;
    let delSmpL = 1200 + ((fx.delayTime * 14800) >> 10);
    if (fx.delaySync === 1) delSmpL = beatSmp >> 2;
    else if (fx.delaySync === 2) delSmpL = beatSmp >> 1;
    else if (fx.delaySync === 3) delSmpL = (beatSmp * 3) >> 2;
    else if (fx.delaySync >= 4) delSmpL = beatSmp;
    // Same rule as the firmware: the longest on-grid subdivision that fits in the 371 ms line.
    while (delSmpL > SKR_FX_DEL_LEN - 8) delSmpL >>= 1;
    delSmpL = clamp(delSmpL, 256, SKR_FX_DEL_LEN - 8);
    const delSmpR = (delSmpL * 3) >> 2;
    const delTgtLQ8 = delSmpL << 8, delTgtRQ8 = delSmpR << 8;
    const delFbkQ15 = effDelFbk << 5, delDampQ15 = 32767 - fx.delayDamp * 28, delMixQ15 = effDelMix << 5;
    const revFbkQ15 = 24000 + fx.revSize * 7, revDampQ15 = fx.revDamp * 26, revMixQ15 = fx.revMix << 5;

    for (let n = 0; n < nFrames; n++) {
      let l = clamp(outLR[2 * n], -32767, 32767), r = clamp(outLR[2 * n + 1], -32767, 32767);

      if (effDrive > 0) {
        const gain = 4096 + effDrive * 16;
        const dl = skrTanhQ15(mulSr(l, gain, 13)), dr = skrTanhQ15(mulSr(r, gain, 13)), amt = effDrive << 4;
        l += mulSr(dl - l, amt, 14); r += mulSr(dr - r, amt, 14);
      }
      if (fx.fold > 0) {
        const gainQ10 = 1024 + fx.fold * 3;
        let fl = mulSr(l, gainQ10, 10), fr = mulSr(r, gainQ10, 10);
        while (fl > 32767 || fl < -32767) { if (fl > 32767) fl = 65534 - fl; if (fl < -32767) fl = -65534 - fl; }
        while (fr > 32767 || fr < -32767) { if (fr > 32767) fr = 65534 - fr; if (fr < -32767) fr = -65534 - fr; }
        const amt = fx.fold << 4; l += mulSr(fl - l, amt, 14); r += mulSr(fr - r, amt, 14);
      }
      if (fx.shimmer > 0) {
        const al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
        const dAl = al - fx.shimPrevL, dAr = ar - fx.shimPrevR, amt = fx.shimmer << 4;
        let lkL = fx.shimHpL >> 5, lkR = fx.shimHpR >> 5;
        if (fx.shimHpL > 0 && !lkL) lkL = 1;
        if (fx.shimHpR > 0 && !lkR) lkR = 1;
        fx.shimPrevL = al; fx.shimPrevR = ar;
        fx.shimHpL = clamp(dAl + fx.shimHpL - lkL, -32767, 32767);
        fx.shimHpR = clamp(dAr + fx.shimHpR - lkR, -32767, 32767);
        l = clamp(l + mulSr(fx.shimHpL, amt, 15), -32767, 32767);
        r = clamp(r + mulSr(fx.shimHpR, amt, 15), -32767, 32767);
      }
      if (effCrush > 0) {
        const holdN = 1 + (effCrush >> 6), shift = effCrush >> 7;
        if (fx.crushCnt === 0) {
          if (shift > 0) { const mask = ~((1 << (shift + 4)) - 1); fx.crushHoldL = l & mask; fx.crushHoldR = r & mask; }
          else { fx.crushHoldL = l; fx.crushHoldR = r; }
        }
        fx.crushCnt++; if (fx.crushCnt >= holdN) fx.crushCnt = 0;
        l = fx.crushHoldL; r = fx.crushHoldR;
      }

      if (tiltActive) {
        const v0l = l >> 1, v0r = r >> 1, v3l = v0l - fx.tiltIc2L;
        const bpl = Math.floor((a1T * fx.tiltIc1L + a2T * v3l) / 32768);
        const lpl = fx.tiltIc2L + Math.floor((a2T * fx.tiltIc1L + a3T * v3l) / 32768);
        const hpl = v0l - mulSr(kT, bpl, 14) - lpl;
        fx.tiltIc1L = clamp(bpl + bpl - fx.tiltIc1L, -32767, 32767); fx.tiltIc2L = clamp(lpl + lpl - fx.tiltIc2L, -32767, 32767);
        const v3r = v0r - fx.tiltIc2R;
        const bpr = Math.floor((a1T * fx.tiltIc1R + a2T * v3r) / 32768);
        const lpr = fx.tiltIc2R + Math.floor((a2T * fx.tiltIc1R + a3T * v3r) / 32768);
        const hpr = v0r - mulSr(kT, bpr, 14) - lpr;
        fx.tiltIc1R = clamp(bpr + bpr - fx.tiltIc1R, -32767, 32767); fx.tiltIc2R = clamp(lpr + lpr - fx.tiltIc2R, -32767, 32767);
        l = clamp((tiltIsHp ? hpl : lpl) << 1, -32767, 32767); r = clamp((tiltIsHp ? hpr : lpr) << 1, -32767, 32767);
      }

      if (fx.chorusMix > 0) {
        const cw = (fx.chorusW + 1) & SKR_FX_CHORUS_MASK;
        const sL = SKR_SINE_Q15[(fx.chorusPh >>> 24) & 255], sR = SKR_SINE_Q15[((fx.chorusPh >>> 24) + 64) & 255];
        const dLQ8 = ((40 + chDepthSmp) << 8) + (((sL + 32768) * chDepthSmp) >> 8);
        const dRQ8 = ((40 + chDepthSmp) << 8) + (((sR + 32768) * chDepthSmp) >> 8);
        const iL = dLQ8 >>> 8, fL = dLQ8 & 255, iR = dRQ8 >>> 8, fR = dRQ8 & 255;
        const l0 = fx.chorusBuf[0][(cw - iL) & SKR_FX_CHORUS_MASK], l1 = fx.chorusBuf[0][(cw - iL - 1) & SKR_FX_CHORUS_MASK];
        const r0 = fx.chorusBuf[1][(cw - iR) & SKR_FX_CHORUS_MASK], r1 = fx.chorusBuf[1][(cw - iR - 1) & SKR_FX_CHORUS_MASK];
        const wetL = l0 + (((l1 - l0) * fL) >> 8), wetR = r0 + (((r1 - r0) * fR) >> 8);
        fx.chorusBuf[0][cw] = clamp(l + ((wetL * chFbkQ15) >> 15), -32767, 32767);
        fx.chorusBuf[1][cw] = clamp(r + ((wetR * chFbkQ15) >> 15), -32767, 32767);
        fx.chorusW = cw; fx.chorusPh = (fx.chorusPh + chInc) >>> 0;
        l = clamp(l + mulSr(wetL - l, chMixQ15, 15), -32767, 32767);
        r = clamp(r + mulSr(wetR - r, chMixQ15, 15), -32767, 32767);
      }

      if (fx.gateMode > 0) {
        fx.gateAcc++; if (fx.gateAcc >= gateDivSmp) { fx.gateAcc = 0; fx.gateStep = (fx.gateStep + 1) & 15; }
        let open;
        if (fx.gateMode === 4) open = (EUCLID_GATE_MASK >> fx.gateStep) & 1;
        else if (fx.gateMode === 5) { if (fx.gateAcc === 0) fx.gateStep = this.xorshift32() & 1; open = fx.gateStep; }
        else open = fx.gateAcc < (gateDivSmp >> 1) ? 1 : 0;
        fx.gateEnvQ15 = open ? Math.min(32767, fx.gateEnvQ15 + 360) : Math.max(0, fx.gateEnvQ15 - 180);
        l = mulSr(l, fx.gateEnvQ15, 15); r = mulSr(r, fx.gateEnvQ15, 15);
      }
      if (fx.autopan > 0) {
        const sv = SKR_SINE_Q15[(fx.panPh >>> 24) & 255], dsv = mulSr(sv, fx.autopan, 10);
        const gl = 32767 - (dsv > 0 ? dsv : 0), gr = 32767 + (dsv < 0 ? dsv : 0);
        fx.panPh = (fx.panPh + panInc) >>> 0;
        l = mulSr(l, gl, 15); r = mulSr(r, gr, 15);
      }

      if (fx.liveMode === FX_LIVE_OFF) {
        const w = (fx.stutW + 1) & SKR_FX_STUT_MASK; fx.stutW = w; fx.stutBuf[0][w] = l; fx.stutBuf[1][w] = r;
        if (fx.tapeSpdQ16 < 65536) fx.tapeSpdQ16 = Math.min(65536, fx.tapeSpdQ16 + 16);
      } else if (fx.liveMode === FX_LIVE_TAPE_STOP) {
        const idx0 = (fx.tapePosQ16 >> 16) & SKR_FX_STUT_MASK, idx1 = (idx0 + 1) & SKR_FX_STUT_MASK, frac = (fx.tapePosQ16 >> 8) & 255;
        l = mulSr(fx.stutBuf[0][idx0] + (((fx.stutBuf[0][idx1] - fx.stutBuf[0][idx0]) * frac) >> 8), fx.tapeSpdQ16, 16);
        r = mulSr(fx.stutBuf[1][idx0] + (((fx.stutBuf[1][idx1] - fx.stutBuf[1][idx0]) * frac) >> 8), fx.tapeSpdQ16, 16);
        fx.tapePosQ16 += fx.tapeSpdQ16; if (fx.tapeSpdQ16 > 0) fx.tapeSpdQ16 = Math.max(0, fx.tapeSpdQ16 - 5);
      } else if (fx.liveMode === FX_LIVE_REVERSE) {
        const sl = fx.stutSliceLen, rp = (fx.stutFreezeAnchor - fx.stutPlayPos) & SKR_FX_STUT_MASK;
        l = fx.stutBuf[0][rp]; r = fx.stutBuf[1][rp];
        if (fx.stutPlayPos < 64) { l = (l * fx.stutPlayPos) >> 6; r = (r * fx.stutPlayPos) >> 6; }
        else if (sl - fx.stutPlayPos < 64) { const f = sl - fx.stutPlayPos; l = (l * f) >> 6; r = (r * f) >> 6; }
        fx.stutPlayPos = (fx.stutPlayPos + 1 >= sl) ? 0 : fx.stutPlayPos + 1;
      } else {
        const sl = fx.stutSliceLen, base = (fx.stutFreezeAnchor - sl) & SKR_FX_STUT_MASK, rp = (base + fx.stutPlayPos) & SKR_FX_STUT_MASK;
        l = fx.stutBuf[0][rp]; r = fx.stutBuf[1][rp];
        if (fx.stutPlayPos < 48) { const f = fx.stutPlayPos * 682; l = (l * f) >> 15; r = (r * f) >> 15; }
        else if (sl - fx.stutPlayPos < 48) { const f = (sl - fx.stutPlayPos) * 682; l = (l * f) >> 15; r = (r * f) >> 15; }
        fx.stutPlayPos = (fx.stutPlayPos + 1 >= sl) ? 0 : fx.stutPlayPos + 1;
      }

      // colour stage, AFTER the core: the crush belongs on the output, not on the input (the stutter ring
      // is not written while a core replays, so a pre-crush would be lost)
      if (fx.liveMask & (LFX_CRUSH | LFX_CHOP | LFX_RING | LFX_PUMP)) {
        if (fx.liveMask & LFX_CRUSH) { l &= ~0x7FF; r &= ~0x7FF; }
        if (fx.liveMask & LFX_CHOP) {
          fx.chopPh = (fx.chopPh + 389566) >>> 0;          // ~2 Hz square gate
          if (fx.chopPh & 0x80000000) { l = 0; r = 0; }
        }
        if (fx.liveMask & LFX_RING) {
          const t = fx.ringPh >>> 16;
          const s = (t < 32768) ? (t * 2 - 32768) : (98304 - t * 2);
          fx.ringPh = (fx.ringPh + 21434000) >>> 0;        // 220 Hz triangle
          l = (l * s) >> 15; r = (r * s) >> 15;
        }
        if (fx.liveMask & LFX_PUMP) {
          const t = fx.pumpPh >>> 16;
          const s = (t < 32768) ? (t * 2 - 32768) : (98304 - t * 2);
          const g = 26214 + ((s * 6553) >> 15);            // 0.8 .. 1.0, ~8 Hz
          fx.pumpPh = (fx.pumpPh + 779000) >>> 0;
          l = (l * g) >> 15; r = (r * g) >> 15;
        }
      }

      if (effDelMix > 0) {
        const dw = (fx.delW + 1) & SKR_FX_DEL_MASK;
        fx.delCurLQ8 = (fx.delCurLQ8 + ((delTgtLQ8 - fx.delCurLQ8) >> 10)) >>> 0;
        fx.delCurRQ8 = (fx.delCurRQ8 + ((delTgtRQ8 - fx.delCurRQ8) >> 10)) >>> 0;
        const il = fx.delCurLQ8 >>> 8, fl = fx.delCurLQ8 & 255;
        const ir = fx.delCurRQ8 >>> 8, fr = fx.delCurRQ8 & 255;
        const l0 = fx.delBuf[0][(dw - il) & SKR_FX_DEL_MASK], l1 = fx.delBuf[0][(dw - il - 1) & SKR_FX_DEL_MASK];
        const r0 = fx.delBuf[1][(dw - ir) & SKR_FX_DEL_MASK], r1 = fx.delBuf[1][(dw - ir - 1) & SKR_FX_DEL_MASK];
        const tapL = l0 + (((l1 - l0) * fl) >> 8), tapR = r0 + (((r1 - r0) * fr) >> 8);
        fx.delLpL += mulSr(tapL - fx.delLpL, delDampQ15, 15); fx.delLpR += mulSr(tapR - fx.delLpR, delDampQ15, 15);
        fx.delW = dw; fx.delBuf[0][dw] = clamp(l + mulSr(fx.delLpR, delFbkQ15, 15), -32767, 32767);
        fx.delBuf[1][dw] = clamp((r >> 1) + mulSr(fx.delLpL, delFbkQ15, 15), -32767, 32767);
        l = clamp(l + mulSr(tapL, delMixQ15, 15), -32767, 32767); r = clamp(r + mulSr(tapR, delMixQ15, 15), -32767, 32767);
      }

      if (fx.revMix > 0) {
        const inM = (l + r) >> 2; let accL = 0, accR = 0;
        for (let i = 0; i < 8; i++) {
          const ofs = REV_COMB_OFS[i], len = REV_COMB_LEN[i]; let pos = fx.revCombPos[i];
          const outC = fx.revBuf[ofs + pos];
          fx.revCombLp[i] = outC + mulSr(fx.revCombLp[i] - outC, revDampQ15, 15);
          fx.revBuf[ofs + pos] = clamp(inM + mulSr(fx.revCombLp[i], revFbkQ15, 15), -32767, 32767);
          pos++; if (pos >= len) pos = 0; fx.revCombPos[i] = pos;
          if (i < 4) accL += outC; else accR += outC;
        }
        accL >>= 1; accR >>= 1;
        for (let i = 0; i < 4; i++) {
          const ofs = REV_AP_OFS[i], len = REV_AP_LEN[i]; let pos = fx.revApPos[i];
          const bufV = fx.revBuf[ofs + pos], x = i < 2 ? accL : accR, y = bufV - x;
          fx.revBuf[ofs + pos] = clamp(x + (bufV >> 1), -32767, 32767);
          pos++; if (pos >= len) pos = 0; fx.revApPos[i] = pos;
          if (i < 2) accL = clamp(y, -32767, 32767); else accR = clamp(y, -32767, 32767);
        }
        l = clamp(l + mulSr(accL, revMixQ15, 15), -32767, 32767); r = clamp(r + mulSr(accR, revMixQ15, 15), -32767, 32767);
      }

      outLR[2 * n] = l; outLR[2 * n + 1] = r;
    }
  }

  // The SHAPE engine (same figures as skr_render_shape in skrewell_dsp.c): the voice traces a closed
  // figure in the L/R plane and the XY visualizer draws it. The macros go through shapeBar() exactly as
  // the chaotic path does, so PTCH moves the phasor, CUT opens the figure and DEL counts its lobes.
  renderShape(outLR, nFrames) {
    const flow = clamp(this.patch.flow + this.modFlow, 0, 1023);
    const mPitch = clamp(this.patch.macroPitch + this.modPitch, 0, 1023);
    const mCut = clamp(this.patch.macroCutoff + this.modCutoff, 0, 1023);
    const mDel = clamp(this.patch.macroDelay + this.modDelay, 0, 1023);
    const g = (this.patch.masterQ15 * this.modAmpQ15) / 32768 / 32768;
    const B = this.patch.bars;
    for (let n = 0; n < nFrames; n++) {
      let sumL = 0, sumR = 0;
      for (let c = 0; c < SKR_NV; c++) {
        const pb = shapeBar(B[0][c], mPitch);
        const cb = shapeBar(B[4][c], mCut);
        const tb = shapeBar(B[6][c], mDel);
        const size = (8192 + B[2][c] * 24) / 32768;
        const lis = B[5][c] >= 512;
        const inc = (((1 << 24) + (pb << 14) + (flow << 13) + (c << 20)) >>> 0);
        this.phase[c * 2] = (this.phase[c * 2] + inc) >>> 0;
        const th = (((this.phase[c * 2] + (c << 28)) >>> 0) / 4294967296) * Math.PI * 2;
        let l, r;
        if (!lis) {
          const k = 3 + ((tb * 10) >> 10);                 // 3..12 lobes
          const depth = (cb * 26) / 32767;                 // 0..~0.8
          let ct = Math.cos(th), st = Math.sin(th);
          if (depth > 0) {
            const rad = 1 + depth * Math.sin(k * th);
            ct *= rad; st *= rad;
          }
          l = ct; r = st;
        } else {
          const a = 1 + (tb >> 7), b = 2 + (cb >> 7);
          l = Math.sin(a * th); r = Math.sin(b * th);
        }
        this.y[c * 2] = clamp(Math.round(l * size * 32767), -32767, 32767);
        this.y[c * 2 + 1] = clamp(Math.round(r * size * 32767), -32767, 32767);
        sumL += this.y[c * 2]; sumR += this.y[c * 2 + 1];
      }
      if ((n & 7) === 0) {
        const sidx = this.scopeIdx & (SKR_SCOPE_PTS - 1);
        for (let c = 0; c < SKR_NV; c++) {
          this.scopeLpX[c] += (this.y[c * 2] - this.scopeLpX[c]) >> 1;
          this.scopeLpY[c] += (this.y[c * 2 + 1] - this.scopeLpY[c]) >> 1;
          this.scopeRingX[sidx][c] = clamp(this.scopeLpX[c], -24576, 24576);
          this.scopeRingY[sidx][c] = clamp(this.scopeLpY[c], -24576, 24576);
        }
        this.scopeIdx = (sidx + 1) & (SKR_SCOPE_PTS - 1);
      }
      outLR[2 * n] += Math.round((sumL / 4) * g);
      outLR[2 * n + 1] += Math.round((sumR / 4) * g);
    }
  }

  renderInt32(outLR, nFrames) {
    this.modTick(nFrames);
    const vca = mulSr(this.patch.masterQ15, this.modAmpQ15, 15), topo = this.patch.topology;
    if (topo === TOPO_SHAPE) { this.renderShape(outLR, nFrames); return; }

    for (let n = 0; n < nFrames; n++) {
      let sumL = 0, sumR = 0;
      const updInv = (n & 15) === 0;
      if (this.ctrlRem === 0) { this.controlTick(); this.ctrlRem = SKR_CTRL_N; }
      this.ctrlRem--;

      for (let k = 0; k < SKR_NLEV; k++) this.yPrev[k] = this.y[k];
      if ((n & 7) === 0) {
        const sidx = this.scopeIdx & (SKR_SCOPE_PTS - 1);
        for (let c = 0; c < SKR_NV; c++) {
          this.scopeLpX[c] += (this.y[c * 2] - this.scopeLpX[c]) >> 1;
          this.scopeLpY[c] += (this.y[c * 2 + 1] - this.scopeLpY[c]) >> 1;
          this.scopeRingX[sidx][c] = clamp(this.scopeLpX[c], -24576, 24576);
          this.scopeRingY[sidx][c] = clamp(this.scopeLpY[c], -24576, 24576);
        }
        this.scopeIdx = (sidx + 1) & (SKR_SCOPE_PTS - 1);
      }

      for (let c = 0; c < SKR_NV; c++) {
        const pf = this.fmPosQ12[c], pa = this.amPosQ12[c];
        const f0 = pf >> 12, f1 = f0 + 1 < SKR_NV ? f0 + 1 : f0, ff = pf & 4095;
        const a0 = pa >> 12, a1 = a0 + 1 < SKR_NV ? a0 + 1 : a0, af = pa & 4095;

        for (let k = 0; k < 2; k++) {
          const lev = c * 2 + k, slot = 1 - k;
          const mf = this.yPrev[f0 * 2 + slot] + mulSr(this.yPrev[f1 * 2 + slot] - this.yPrev[f0 * 2 + slot], ff, 12);
          const ma = this.yPrev[a0 * 2 + slot] + mulSr(this.yPrev[a1 * 2 + slot] - this.yPrev[a0 * 2 + slot], af, 12);
          const ratioQ15 = skrExp2Q15(mulSr(this.fmLogQ12, mf, 14));
          let inc = Math.floor((this.baseInc[c] * ratioQ15) / 32768) >>> 0;
          if (inc > 0x70000000) inc = 0x70000000;
          const ph = (this.phase[lev] + inc) >>> 0; this.phase[lev] = ph;

          let osc;
          if (topo === TOPO_BARE) {
            const x = (ph >>> 17) - 16384, ax = x < 0 ? -x : x;
            osc = Math.floor((x * (16384 - ax)) / 4096);
          } else {
            osc = SKR_PULSE_Q14[ph >>> 24];
          }

          const amMod = clamp(16384 + mulSr(this.amDepthQ12, ma, 12), -49152, 49152);
          osc = clamp(mulSr(mulSr(osc, this.ampQ14[c], 14), amMod, 14), -65536, 65536);

          const d = this.readDelay(this.delayBuf[lev], this.delW[lev], this.delSmpQ8[c]);
          const aAbs = Math.min(32768, d < 0 ? -d : d), envDec = mulSr(this.normEnv[lev], this.relCoefQ15, 15);
          this.normEnv[lev] = aAbs > envDec ? aAbs : envDec;
          const envE = clamp(this.normEnv[lev], this.nrmFloorQ14, 32768);
          this.normSm[lev] += mulSr(envE - this.normSm[lev], this.smCoefQ15, 15);
          if (this.normSm[lev] < 164) this.normSm[lev] = 164;
          if (updInv) {
            this.normInvQ15[lev] = Math.trunc((16384 * 32768) / this.normSm[lev]);
          }

          const r = clamp(Math.trunc((d * this.normInvQ15[lev]) / 32768), -24576, 24576);
          this.y[lev] = r;

          const fbSig = mulSr(r, this.fbkQ14[c], 14);
          let loopSum;
          if (topo === TOPO_PRE) { this.svfProcess(this.svfA[lev], osc, this.cutC[c]); loopSum = this.svfMorph(this.svfA[lev], this.typQ12[c]) + fbSig; }
          else if (topo === TOPO_BARE) { loopSum = osc + fbSig; }
          else if (topo === TOPO_FOLD) { this.svfProcess(this.svfA[lev], skrFoldQ14(osc + fbSig), this.cutC[c]); this.svfProcess(this.svfB[lev], this.svfA[lev].hp, this.lpC[c]); loopSum = this.svfB[lev].lp; }
          else { this.svfProcess(this.svfA[lev], osc + fbSig, this.cutC[c]); this.svfProcess(this.svfB[lev], this.svfA[lev].hp, this.lpC[c]); loopSum = this.svfB[lev].lp; }

          const w = (this.delW[lev] + 1) & SKR_DELAY_MASK;
          this.delW[lev] = w;
          if (!this.combFreeze) this.delayBuf[lev][w] = clamp(loopSum, -32767, 32767);

          if (!((this.voiceMuteMask >> c) & 1)) {
            if (k === 0) sumL += r; else sumR += r;
          }
        }
      }

      if (this.stereoWidth !== 512) {
        const mid = (sumL + sumR) >> 1;
        const side = ((sumL - sumR) * this.stereoWidth) >> 10;
        sumL = mid + side; sumR = mid - side;
      }

      let leakL = this.dcyL >> 11, leakR = this.dcyR >> 11;
      if (this.dcyL > 0 && !leakL) leakL = 1;
      if (this.dcyR > 0 && !leakR) leakR = 1;
      this.dcyL = sumL - this.dcxL + this.dcyL - leakL; this.dcxL = sumL;
      this.dcyR = sumR - this.dcxR + this.dcyR - leakR; this.dcxR = sumR;

      const outL = mulSr(skrTanhQ14(this.dcyL >> 2), vca, 14), outR = mulSr(skrTanhQ14(this.dcyR >> 2), vca, 14);
      outLR[2 * n] += clamp(outL, -32767, 32767); outLR[2 * n + 1] += clamp(outR, -32767, 32767);
    }

    if (this.mod.trackMuteMask & 1) {
      outLR.fill(0);
    } else if (this.skrwMixLvl < 1020) {
      const sm = this.skrwMixLvl << 5;
      for (let i = 0; i < nFrames * 2; i++) outLR[i] = (outLR[i] * sm) >> 15;
    }

    const muteDrm = (this.mod.trackMuteMask & 2) !== 0;
    const muteBass = (this.mod.trackMuteMask & 4) !== 0;
    const muteLead = (this.mod.trackMuteMask & 8) !== 0;

    const scAmt = (this.drums.liveFxMask & DRM_FX_SLAM) ? Math.max(this.drums.sidechain, 760) : this.drums.sidechain;
    if (this.synth.toFx) this.synthRender(outLR, nFrames, muteBass, muteLead);
    if (this.drums.toFx && scAmt > 0 && this.drums.bdEnv > 64) {
      let sc = 32767 - (((this.drums.bdEnv >> 4) * scAmt) >> 6);
      if (sc < 4096) sc = 4096;
      for (let i = 0; i < nFrames * 2; i++) outLR[i] = (outLR[i] * sc) >> 15;
    }
    if (this.drums.toFx && !muteDrm) this.drumsRender(outLR, nFrames);

    const savedPerf = this.fx.perfFlags;
    if (this.synth.liveFxMask & SYN_FX_ECHO) this.fx.perfFlags |= PERF_ECHO_THROW;
    this.busLimit(outLR, nFrames);
    this.fxProcess(outLR, nFrames);
    this.fx.perfFlags = savedPerf;

    if (!this.synth.toFx) this.synthRender(outLR, nFrames, muteBass, muteLead);
    if (!this.drums.toFx && scAmt > 0 && this.drums.bdEnv > 64) {
      let sc = 32767 - (((this.drums.bdEnv >> 4) * scAmt) >> 6);
      if (sc < 4096) sc = 4096;
      for (let i = 0; i < nFrames * 2; i++) outLR[i] = (outLR[i] * sc) >> 15;
    }
    if (!this.drums.toFx && !muteDrm) this.drumsRender(outLR, nFrames);

    this.masterGlueProcess(outLR, nFrames, this.fx.masterGlue);

    for (let c = 0; c < SKR_NV; c++) {
      const vx = this.scopeLpX[c], vy = this.scopeLpY[c];
      this.scopeX[c] = clamp(vx, -24576, 24576); this.scopeY[c] = clamp(vy, -24576, 24576);
      this.voiceLvl[c] = ((this.voiceMuteMask >> c) & 1) ? 0 : (((vx < 0 ? -vx : vx) + (vy < 0 ? -vy : vy)) >> 1);
    }
  }

  masterGlueProcess(outLR, nFrames, glue = this.fx.masterGlue) {
    if (!glue) return;
    const driveQ14 = 16384 + (clamp(glue | 0, 0, 1023) * 5);
    for (let n = 0; n < nFrames * 2; n++) {
      const x = (clamp(outLR[n], -32767, 32767) * driveQ14) >> 14;
      const neg = x < 0;
      let ax = neg ? -x : x;
      if (ax > 24576) {
        if (ax >= 40960) {
          ax = 32767;
        } else {
          const e = ax - 24576;
          ax = Math.min(32767, 24576 + e - ((e * e) >> 15));
        }
      }
      outLR[n] = neg ? -ax : ax;
    }
  }
}
