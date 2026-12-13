// SPDX-License-Identifier: GPL-3.0-only
// Golden test for the v8 project store: a simulated SPI NOR with the real semantics (erase -> 0xFF,
// program -> AND only) runs the same algorithm as firmware/src/skrewell_fm1.c (proj_head / proj_read_copy /
// proj_write_copy / proj_read_slot / proj_save_slot / proj_load_slot, plus safe_delete_user's legacy
// tombstone). It does not prove the C compiles the same, but it proves the algorithm: A/B generations,
// header-last commit, CRC fallback, the 1700..4060 length rule and legacy v7 migration.
//
// The container is the REAL one: a frozen 1700-byte v7 trunk, a little-endian uint16 ext_len, then the
// 2358-byte v8 tail (chain 0, macro motion 40, drum nudge 553, fx route 617, sends 618, per-lane drum
// P-locks 630, note LENGTH 2166). The offsets of the pattern fields inside the *trunk* below are a local
// model of the frozen v7 struct; the record length, the tail offsets and the loader rule are the firmware's.
import assert from 'node:assert/strict';

const SECTOR = 0x1000;
const SLOTS_AT = 0x97000;
const SLOT_SECT = 4;
const BLOBS_AT = 0xF4000;
const PROJ_HDR_MAGIC = 0x38524B53;   // "SKR8"
const PROJ_HDR_BYTES = 16;
const PROJ_COPY_OFS = 0x1000;
const SAVE_VER = 8;
const SAVE_VER_V7 = 7;
const LEGACY_LEN = 1700;             // sizeof(skr_save_v7_t), static-asserted in the firmware
const SAVE_EXT = 2358;               // sizeof the v8 reserved tail
const EXT_LEN_AT = LEGACY_LEN;       // uint16, little-endian
const EXT_AT = LEGACY_LEN + 2;       // 1702
const RECORD_LEN = LEGACY_LEN + 2 + SAVE_EXT;   // 4060

// ---- local model of the frozen v7 trunk (offsets inside the 1700 bytes; the store treats it as opaque).
// The fields the old tests never checked (pattern, lengths, tempo, scene) live here and must survive.
const T_BPM_AT = 16;
const T_NAME_AT = 22;
const T_DRM_LEN_AT = 40;
const T_TRK_LEN_AT = 48;
const T_SCENE_AT = 64;
const T_STEPS_AT = 96;
const T_DRUM_STEPS_AT = 160;
const T_BASS_STEPS_AT = 224;
const T_LEAD_STEPS_AT = 288;

// ---- real tail offsets (skrewell_fm1.c EXT_*_AT)
const EXT_CHAIN_AT = 0;
const EXT_MOTION_AT = 40, EXT_MOTION_LEN = 1 + 4 * 64 * 2;   // 513
const EXT_NUDGE_AT = EXT_MOTION_AT + EXT_MOTION_LEN;         // 553
const EXT_NUDGE_LEN = 64;
const EXT_ROUTE_AT = EXT_NUDGE_AT + EXT_NUDGE_LEN;           // 617
const EXT_SENDS_AT = EXT_ROUTE_AT + 1;                       // 618
// ext_pack copies 6 bytes from each of send_del_lvl[3] and send_rev_lvl[3]: 3 x u16 delay + 3 x u16
// reverb = 12 B, so the per-lane P-lock table starts at 630 exactly as the firmware asserts.
// (6 + 6 u16 would be 24 B and would overlap the P-locks; the firmware's `EXT_LANEPL_AT = EXT_SENDS_AT +
// 12u` is the authoritative layout.)
const EXT_SENDS_LEN = 3 * 2 + 3 * 2;                         // 12
const EXT_LANEPL_AT = EXT_SENDS_AT + EXT_SENDS_LEN;          // 630
const EXT_LANEPL_LEN = 6 * 64 * 4;                           // 1536
const EXT_HOLD_AT = EXT_LANEPL_AT + EXT_LANEPL_LEN;          // 2166
const EXT_HOLD_LEN = 3 * 64;                                 // 192

// ---- the flash: a 1 MiB NOR that only clears bits when programmed, and goes to 0xFF when erased
function makeFlash(bytes = 0x100000) {
  const mem = new Uint8Array(bytes).fill(0xFF);
  return {
    mem,
    erase(off) {
      assert.equal(off & (SECTOR - 1), 0, 'erase must be sector aligned');
      assert(off + SECTOR <= mem.length, 'erase out of range');
      mem.fill(0xFF, off, off + SECTOR);
      return 0;
    },
    program(off, src) {
      assert(off + src.length <= mem.length, 'program out of range');
      for (let i = 0; i < src.length; i++) mem[off + i] &= src[i];   // 1 -> 0 only
      return 0;
    },
    read(off, n) {
      assert(off + n <= mem.length, 'read out of range');
      return mem.slice(off, off + n);
    },
  };
}

// ---- crc32 (ISO-HDLC), the same one platform.c uses
const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) c = c & 1 ? (c >>> 1) ^ 0xEDB88320 : c >>> 1;
    t[i] = c >>> 0;
  }
  return t;
})();
function crc32(buf) {
  let c = 0xFFFFFFFF;
  for (const b of buf) c = (CRC_TABLE[(c ^ b) & 0xFF] ^ (c >>> 8)) >>> 0;
  return (~c) >>> 0;
}

// ---- a project: the frozen trunk fields plus the v8 tail fields --------------------------------
const SCENE_FIELDS = ['drive', 'fold', 'crush', 'shimmer', 'tilt', 'tilt_res', 'chorus_rate', 'chorus_depth',
  'chorus_mix', 'chorus_fbk', 'autopan', 'delay_time', 'delay_fbk', 'delay_damp', 'delay_mix', 'reverb_mix'];
const TRUNK_KEYS = ['name', 'bpm', 'drm_len', 'trk_len', 'scene', 'steps', 'drum_steps', 'bass_steps', 'lead_steps'];
const ALL_KEYS = TRUNK_KEYS.concat(['chain', 'motion', 'nudge', 'route', 'sends', 'lane_plocks', 'hold']);
const pick = (o, keys) => Object.fromEntries(keys.map((k) => [k, o[k]]));

function makeProject(name, seed = 1) {
  const scene = {};
  for (let i = 0; i < SCENE_FIELDS.length; i++) scene[SCENE_FIELDS[i]] = (seed * 13 + i * 7 + 3) & 0x3FF;
  const chainLen = 1 + (seed % 4);
  return {
    name,
    bpm: 60 + ((seed * 7) % 180),                       // 60..239, inside 40..240
    drm_len: Array.from({ length: 6 }, (_, i) => 1 + ((seed + i * 5) % 64)),
    trk_len: Array.from({ length: 4 }, (_, i) => 1 + ((seed * 3 + i * 11) % 64)),
    scene,
    steps: Array.from({ length: 64 }, (_, i) => (seed * 11 + i * 3) & 0xFF),
    drum_steps: Array.from({ length: 64 }, (_, i) => (seed * 5 + i * 7) & 0x3F),
    bass_steps: Array.from({ length: 64 }, (_, i) => (seed * 9 + i * 13) & 0x7F),
    lead_steps: Array.from({ length: 64 }, (_, i) => (seed * 17 + i * 19) & 0x7F),
    chain: {
      len: chainLen,
      links: Array.from({ length: 16 }, (_, i) => (i < chainLen
        ? { bank: (seed + i) & 3, reps: 1 + ((seed + i * 3) % 7) }
        : { bank: 0, reps: 1 })),
    },
    motion: {
      on: seed & 0x0F,
      rows: Array.from({ length: 4 }, (_, r) =>
        Array.from({ length: 64 }, (_, i) => (seed * 29 + r * 101 + i * 17) & 0x3FF)),
    },
    nudge: Array.from({ length: 64 }, (_, i) => (seed * 23 + i * 31) & 0xFF),
    route: seed & 7,
    sends: {
      delay: Array.from({ length: 3 }, (_, i) => (seed * 37 + i * 211) & 0x3FF),
      reverb: Array.from({ length: 3 }, (_, i) => (seed * 41 + i * 173) & 0x3FF),
    },
    lane_plocks: Array.from({ length: 6 }, (_, l) =>
      Array.from({ length: 64 }, (_, i) => (seed * 43 + l * 1009 + i * 97) >>> 0)),
    hold: Array.from({ length: 3 }, (_, t) =>
      Array.from({ length: 64 }, (_, i) => (seed * 3 + t * 17 + i) % 65)),   // 0 = AUTO, 1..64
  };
}

const viewOf = (buf) => new DataView(buf.buffer, buf.byteOffset, buf.byteLength);

function encodeTrunk(rec, p) {
  const v = viewOf(rec);
  rec[0] = SAVE_VER;
  v.setUint16(T_BPM_AT, p.bpm, true);
  for (let i = 0; i < 8; i++) rec[T_NAME_AT + i] = (p.name[i] || ' ').charCodeAt(0);
  rec[T_NAME_AT + 8] = 0; rec[T_NAME_AT + 9] = 0;
  for (let i = 0; i < 6; i++) rec[T_DRM_LEN_AT + i] = p.drm_len[i] & 0xFF;
  for (let i = 0; i < 4; i++) rec[T_TRK_LEN_AT + i] = p.trk_len[i] & 0xFF;
  for (let i = 0; i < SCENE_FIELDS.length; i++) v.setUint16(T_SCENE_AT + i * 2, p.scene[SCENE_FIELDS[i]], true);
  for (let i = 0; i < 64; i++) rec[T_STEPS_AT + i] = p.steps[i] & 0xFF;
  for (let i = 0; i < 64; i++) rec[T_DRUM_STEPS_AT + i] = p.drum_steps[i] & 0x3F;
  for (let i = 0; i < 64; i++) rec[T_BASS_STEPS_AT + i] = p.bass_steps[i] & 0x7F;
  for (let i = 0; i < 64; i++) rec[T_LEAD_STEPS_AT + i] = p.lead_steps[i] & 0x7F;
}

function encodeExt(rec, p) {
  const v = viewOf(rec);
  const ex = EXT_AT;
  const n = Math.max(0, Math.min(16, p.chain.len));
  rec[ex + EXT_CHAIN_AT] = n;
  for (let i = 0; i < n; i++) {
    rec[ex + EXT_CHAIN_AT + 1 + i * 2] = p.chain.links[i].bank & 3;
    rec[ex + EXT_CHAIN_AT + 2 + i * 2] = p.chain.links[i].reps || 1;
  }
  rec[ex + EXT_MOTION_AT] = p.motion.on & 0x0F;
  for (let r = 0; r < 4; r++)
    for (let i = 0; i < 64; i++)
      v.setUint16(ex + EXT_MOTION_AT + 1 + r * 64 * 2 + i * 2, p.motion.rows[r][i] & 0x3FF, true);
  for (let i = 0; i < 64; i++) rec[ex + EXT_NUDGE_AT + i] = p.nudge[i] & 0xFF;
  rec[ex + EXT_ROUTE_AT] = p.route & 7;
  for (let i = 0; i < 3; i++) v.setUint16(ex + EXT_SENDS_AT + i * 2, p.sends.delay[i] & 0x3FF, true);
  for (let i = 0; i < 3; i++) v.setUint16(ex + EXT_SENDS_AT + 6 + i * 2, p.sends.reverb[i] & 0x3FF, true);
  for (let l = 0; l < 6; l++)
    for (let i = 0; i < 64; i++)
      v.setUint32(ex + EXT_LANEPL_AT + (l * 64 + i) * 4, p.lane_plocks[l][i] >>> 0, true);
  for (let t = 0; t < 3; t++)
    for (let i = 0; i < 64; i++)
      rec[ex + EXT_HOLD_AT + t * 64 + i] = p.hold[t][i] & 0xFF;
}

const nameOf = (rec) => String.fromCharCode(...rec.subarray(T_NAME_AT, T_NAME_AT + 8)).trim();

// ---- a v8 record: [ver][frozen v7 trunk 1700][uint16 ext_len][ext 2358] = 4060 bytes
function makeRecord(p, ver = SAVE_VER) {
  const rec = new Uint8Array(RECORD_LEN);
  encodeTrunk(rec, p);
  rec[0] = ver;
  encodeExt(rec, p);
  viewOf(rec).setUint16(EXT_LEN_AT, SAVE_EXT, true);   // ext_pack: EXT_HOLD_AT + EXT_HOLD_LEN
  return rec;
}
const makeV7Record = (p) => makeRecord(p, SAVE_VER_V7).slice(0, LEGACY_LEN);

function decodeTrunk(rec) {
  const v = viewOf(rec);
  const scene = {};
  for (let i = 0; i < SCENE_FIELDS.length; i++) scene[SCENE_FIELDS[i]] = v.getUint16(T_SCENE_AT + i * 2, true);
  return {
    name: nameOf(rec),
    bpm: v.getUint16(T_BPM_AT, true),
    drm_len: Array.from(rec.subarray(T_DRM_LEN_AT, T_DRM_LEN_AT + 6)),
    trk_len: Array.from(rec.subarray(T_TRK_LEN_AT, T_TRK_LEN_AT + 4)),
    scene,
    steps: Array.from(rec.subarray(T_STEPS_AT, T_STEPS_AT + 64)),
    drum_steps: Array.from(rec.subarray(T_DRUM_STEPS_AT, T_DRUM_STEPS_AT + 64)),
    bass_steps: Array.from(rec.subarray(T_BASS_STEPS_AT, T_BASS_STEPS_AT + 64)),
    lead_steps: Array.from(rec.subarray(T_LEAD_STEPS_AT, T_LEAD_STEPS_AT + 64)),
  };
}

function decodeExt(rec) {
  const v = viewOf(rec);
  const ex = EXT_AT;
  const n = Math.min(rec[ex + EXT_CHAIN_AT], 16);
  const links = Array.from({ length: 16 }, () => ({ bank: 0, reps: 1 }));
  for (let i = 0; i < n; i++) {
    links[i] = {
      bank: rec[ex + EXT_CHAIN_AT + 1 + i * 2] & 3,
      reps: (rec[ex + EXT_CHAIN_AT + 2 + i * 2] & 7) || 1,
    };
  }
  return {
    chain: { len: n, links },
    motion: {
      on: rec[ex + EXT_MOTION_AT] & 0x0F,
      rows: Array.from({ length: 4 }, (_, r) =>
        Array.from({ length: 64 }, (_, i) => v.getUint16(ex + EXT_MOTION_AT + 1 + r * 64 * 2 + i * 2, true))),
    },
    nudge: Array.from(rec.subarray(ex + EXT_NUDGE_AT, ex + EXT_NUDGE_AT + 64)),
    route: rec[ex + EXT_ROUTE_AT] & 7,
    sends: {
      delay: Array.from({ length: 3 }, (_, i) => v.getUint16(ex + EXT_SENDS_AT + i * 2, true)),
      reverb: Array.from({ length: 3 }, (_, i) => v.getUint16(ex + EXT_SENDS_AT + 6 + i * 2, true)),
    },
    lane_plocks: Array.from({ length: 6 }, (_, l) =>
      Array.from({ length: 64 }, (_, i) => v.getUint32(ex + EXT_LANEPL_AT + (l * 64 + i) * 4, true))),
    hold: Array.from({ length: 3 }, (_, t) =>
      Array.from(rec.subarray(ex + EXT_HOLD_AT + t * 64, ex + EXT_HOLD_AT + (t + 1) * 64))),
  };
}

const decodeRecord = (rec) => ({ ...decodeTrunk(rec), ...decodeExt(rec) });
const assertTrunk = (rec, p, msg) =>
  assert.deepEqual(pick(decodeRecord(rec), TRUNK_KEYS), pick(p, TRUNK_KEYS), msg);

// ---- the store, mirroring the C
const projAt = (slot, copy) => SLOTS_AT + (slot & 7) * (SLOT_SECT * SECTOR) + copy * PROJ_COPY_OFS;

// proj_head: any payload_len from sizeof(v7) to sizeof(v8) is a record of this format; the missing tail of
// an older build is zeroed by proj_read_copy instead of making the project read as "empty".
function projHead(flash, slot, copy) {
  const h = flash.read(projAt(slot, copy), PROJ_HDR_BYTES);
  const u = new DataView(h.buffer, h.byteOffset, h.byteLength);
  const magic = u.getUint32(0, true), gen = u.getUint32(4, true);
  const len = u.getUint32(8, true), crc = u.getUint32(12, true);
  if (magic !== PROJ_HDR_MAGIC || len < LEGACY_LEN || len > RECORD_LEN) return null;
  return { gen, len, crc };
}

// proj_read_copy: zero the whole record, read only payload_len bytes, CRC exactly those bytes, then clamp
// ext_len to SAVE_EXT *and* to the tail bytes the record really carried (payload_len - 1702).
function projReadCopy(flash, slot, copy) {
  const at = projAt(slot, copy);
  const h = projHead(flash, slot, copy);
  if (!h) return null;
  const payload = flash.read(at + PROJ_HDR_BYTES, h.len);
  if (crc32(payload) !== h.crc) return null;
  const rec = new Uint8Array(RECORD_LEN);       // an older record leaves its missing tail zeroed
  rec.set(payload, 0);
  const v = viewOf(rec);
  let extLen = v.getUint16(EXT_LEN_AT, true);
  if (extLen > SAVE_EXT) extLen = SAVE_EXT;
  const avail = h.len > LEGACY_LEN + 2 ? h.len - (LEGACY_LEN + 2) : 0;
  if (extLen > avail) extLen = avail;
  v.setUint16(EXT_LEN_AT, extLen, true);
  return rec;
}

function projWriteCopy(flash, slot, copy, rec, gen) {
  const at = projAt(slot, copy);
  if (PROJ_HDR_BYTES + rec.length > PROJ_COPY_OFS) return -1;
  const h = new Uint8Array(PROJ_HDR_BYTES);
  const u = new DataView(h.buffer);
  u.setUint32(0, PROJ_HDR_MAGIC, true); u.setUint32(4, gen, true);
  u.setUint32(8, rec.length, true);     u.setUint32(12, crc32(rec), true);
  if (flash.erase(at) !== 0) return -1;
  if (flash.program(at + PROJ_HDR_BYTES, rec) !== 0) return -1;
  const back = flash.read(at + PROJ_HDR_BYTES, rec.length);
  assert.deepEqual(back, rec, 'read-back must match what was written');
  return flash.program(at, h);                       // header LAST
}

function projReadSlot(flash, slot) {
  const a = projHead(flash, slot, 0), b = projHead(flash, slot, 1);
  if (!a && !b) return null;
  if (a && (!b || a.gen >= b.gen)) return projReadCopy(flash, slot, 0) || projReadCopy(flash, slot, 1);
  return projReadCopy(flash, slot, 1) || projReadCopy(flash, slot, 0);
}

function projSaveSlot(flash, slot, rec) {
  const a = projHead(flash, slot, 0), b = projHead(flash, slot, 1);
  let gen = 1, copy = 0;
  if (a && b) { gen = Math.max(a.gen, b.gen) + 1; copy = a.gen <= b.gen ? 0 : 1; }
  else if (a) { gen = a.gen + 1; copy = 1; }
  else if (b) { gen = b.gen + 1; copy = 0; }
  return projWriteCopy(flash, slot, copy, rec, gen);
}

// legacy v7 blob written by 1.2.0: [magic][len][crc][payload]; here the magic is a stand-in for area_*
function legacySave(flash, slot, payload) {
  const at = BLOBS_AT + slot * SECTOR;
  const h = new Uint8Array(12);
  const u = new DataView(h.buffer);
  u.setUint32(0, 0x59474E44, true); u.setUint32(4, payload.length, true); u.setUint32(8, crc32(payload), true);
  flash.erase(at); flash.program(at + 12, payload); return flash.program(at, h);
}
function legacyLoad(flash, slot, len) {
  const raw = flash.read(BLOBS_AT + slot * SECTOR, 12);
  const h = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
  if (h.getUint32(0, true) !== 0x59474E44 || h.getUint32(4, true) !== len) return null;
  const p = flash.read(BLOBS_AT + slot * SECTOR + 12, len);
  return crc32(p) === h.getUint32(8, true) ? p : null;
}

function projLoadSlot(flash, slot) {
  const rec = projReadSlot(flash, slot);
  if (rec) return { rec, migrated: false };
  const old = legacyLoad(flash, slot, LEGACY_LEN);
  if (old && old[0] === SAVE_VER_V7) {
    const migrated = new Uint8Array(RECORD_LEN);
    migrated.set(old, 0);                     // the trunk is byte-identical
    migrated[0] = SAVE_VER;                   // only the marker changes
    viewOf(migrated).setUint16(EXT_LEN_AT, 0, true);
    return { rec: migrated, migrated: true };
  }
  return null;
}

// safe_delete_user: zero both 16-byte headers AND write an all-zero v7 record through the legacy blob
// store, so a deleted slot cannot come back through a 1.2.0 blob.
function projDeleteSlot(flash, slot) {
  const z = new Uint8Array(PROJ_HDR_BYTES);
  assert.equal(flash.program(projAt(slot, 0), z), 0);
  assert.equal(flash.program(projAt(slot, 1), z), 0);
  legacySave(flash, slot, new Uint8Array(LEGACY_LEN));   // ver 0: the legacy loader rejects it
}

// ================= tests =================

// (g) size arithmetic: the constants the firmware static-asserts
assert.equal(LEGACY_LEN, 1700, 'the frozen v7 trunk is 1700 bytes');
assert.equal(SAVE_EXT, 2358, 'the v8 tail is 2358 bytes');
assert.equal(LEGACY_LEN + 2 + SAVE_EXT, 4060, '1700 + 2 + 2358 == 4060');
assert.equal(RECORD_LEN, 4060);
assert.equal(makeRecord(makeProject('SIZECHK0', 1)).length, 4060, 'the record builder emits 4060 bytes');
assert.equal(PROJ_HDR_BYTES + RECORD_LEN, 4076);
assert.ok(PROJ_HDR_BYTES + RECORD_LEN <= PROJ_COPY_OFS, '16 + 4060 <= 4096 (one copy)');
assert.equal(SLOT_SECT * SECTOR, 0x4000, 'a slot is 16 KiB: copy A + copy B at +4096');
assert.equal(EXT_LANEPL_AT + EXT_LANEPL_LEN, EXT_HOLD_AT, 'lane P-locks end at 2166');
assert.equal(EXT_HOLD_AT + EXT_HOLD_LEN, SAVE_EXT, 'the note LENGTH table ends at 2358');

let flash = makeFlash();

// 1. empty: nothing in either copy, nothing in the legacy blob
assert.equal(projLoadSlot(flash, 0), null, 'an empty slot must not load');

// 2. first save: copy A, generation 1, the whole pattern comes back
{
  const p = makeProject('BASS0001', 1);
  assert.equal(projSaveSlot(flash, 0, makeRecord(p)), 0);
  const r = projLoadSlot(flash, 0);
  assert.ok(r && !r.migrated);
  assert.equal(r.rec[0], SAVE_VER);
  assert.equal(nameOf(r.rec), 'BASS0001');
  assertTrunk(r.rec, p, 'first save must round-trip pattern/lengths/tempo/scene, not just the name');
  assert.equal(projHead(flash, 0, 0).gen, 1, 'first save goes to copy A with generation 1');
}

// 3. second save goes to the OTHER copy, generation grows, the previous copy is still whole
{
  const p1 = makeProject('BASS0001', 1), p2 = makeProject('BASS0002', 2);
  assert.equal(projSaveSlot(flash, 0, makeRecord(p2)), 0);
  assert.equal(projHead(flash, 0, 1).gen, 2, 'second save goes to copy B');
  const r = projLoadSlot(flash, 0);
  assert.equal(nameOf(r.rec), 'BASS0002');
  assertTrunk(r.rec, p2, 'the newest save round-trips its pattern');
  const prev = projReadCopy(flash, 0, 0);
  assert.ok(prev);
  assert.equal(nameOf(prev), 'BASS0001', 'the previous copy is still whole');
  assertTrunk(prev, p1, 'the previous copy keeps its own pattern');
}

// 4. a save cut between payload and header leaves the previous project valid (fresh slot)
{
  const p = makeProject('BASS0001', 3);
  assert.equal(projSaveSlot(flash, 6, makeRecord(p)), 0);              // copy A, gen 1
  flash.erase(projAt(6, 1));                                          // the copy the next save would use
  flash.program(projAt(6, 1) + PROJ_HDR_BYTES, makeRecord(makeProject('CUTOFF01', 4)));   // header never written
  const r = projLoadSlot(flash, 6);
  assert.ok(r);
  assertTrunk(r.rec, p, 'cut save must fall back to the last good copy with its pattern intact');
}

// 5. a corrupt newest payload falls back to the older copy (fresh slot)
{
  const p1 = makeProject('BASS0001', 5), p2 = makeProject('BASS0002', 6);
  assert.equal(projSaveSlot(flash, 7, makeRecord(p1)), 0);            // copy A, gen 1
  assert.equal(projSaveSlot(flash, 7, makeRecord(p2)), 0);            // copy B, gen 2
  // clear the low byte of the newest ext_len: the payload, and therefore the CRC, changes
  flash.program(projAt(7, 1) + PROJ_HDR_BYTES + EXT_LEN_AT, new Uint8Array([0x00]));
  const r = projLoadSlot(flash, 7);
  assert.ok(r);
  assertTrunk(r.rec, p1, 'bad CRC must fall back to the other copy, pattern included');
}

// 6. delete invalidates both headers and leaves nothing to load
{
  projDeleteSlot(flash, 0);
  assert.equal(projLoadSlot(flash, 0), null, 'delete must leave nothing to load');
  assert.equal(projHead(flash, 0, 0), null);
  assert.equal(projHead(flash, 0, 1), null);
}

// 7. legacy v7 migration, and the old blob is left untouched (a downgrade still finds it)
{
  const p = makeProject('OLDV7000', 8);
  const v7 = makeV7Record(p);
  assert.equal(v7.length, LEGACY_LEN);
  legacySave(flash, 3, v7);
  const r = projLoadSlot(flash, 3);
  assert.ok(r && r.migrated, 'a v7 blob must migrate');
  assert.equal(r.rec[0], SAVE_VER, 'the migrated record is marked v8');
  assert.equal(viewOf(r.rec).getUint16(EXT_LEN_AT, true), 0, 'ext_len is 0 on a migrated v7');
  assert.equal(nameOf(r.rec), 'OLDV7000');
  assertTrunk(r.rec, p, 'migration keeps the whole frozen trunk');
  assert.ok(r.rec.subarray(EXT_LEN_AT).every((b) => b === 0), 'a migrated v7 has a zeroed tail');
  assert.ok(legacyLoad(flash, 3, LEGACY_LEN), 'the v7 blob stays readable for a downgrade');
}

// 8(a). payload_len 1700 (the frozen trunk alone) loads and the missing tail is zeroed
{
  flash = makeFlash();
  const p = makeProject('SHORT170', 9);
  const rec = makeRecord(p).slice(0, LEGACY_LEN);
  assert.equal(rec.length, 1700);
  assert.equal(projWriteCopy(flash, 4, 0, rec, 1), 0);
  assert.notEqual(projHead(flash, 4, 0), null, 'proj_head accepts exactly 1700');
  const r = projReadSlot(flash, 4);
  assert.ok(r && r.length === RECORD_LEN);
  assert.equal(viewOf(r).getUint16(EXT_LEN_AT, true), 0, 'a 1700-byte record carries no ext_len');
  assert.ok(r.subarray(EXT_LEN_AT).every((b) => b === 0), 'the whole missing tail is zeroed');
  assertTrunk(r, p, 'a 1700-byte record still loads its pattern');
}

// 8(b). payload_len 2326 (trunk + ext_len + 624 tail bytes) loads and ext_len clamps to 624
{
  flash = makeFlash();
  const p = makeProject('MID2326', 10);
  const full = makeRecord(p);
  const rec = full.slice(0, LEGACY_LEN + 2 + 624);
  assert.equal(rec.length, 2326);
  assert.equal(projWriteCopy(flash, 5, 0, rec, 1), 0);
  const r = projReadSlot(flash, 5);
  assert.ok(r && r.length === RECORD_LEN);
  assert.equal(viewOf(r).getUint16(EXT_LEN_AT, true), 624,
    'ext_len clamps to payload_len - 1702, not to the 2358 it used to claim');
  assertTrunk(r, p, 'a shorter-tail record still loads its pattern');
  assert.deepEqual(r.subarray(EXT_AT, EXT_AT + 624), full.subarray(EXT_AT, EXT_AT + 624),
    'the 624 tail bytes it did carry are intact');
  assert.ok(r.subarray(EXT_AT + 624).every((b) => b === 0), 'tail bytes it did not carry stay zero');
}

// 8(c). 1699 and 4061 are rejected; the loader accepts 1700..4060 inclusive
{
  flash = makeFlash();
  assert.equal(projWriteCopy(flash, 6, 0, new Uint8Array(1699), 1), 0);
  assert.equal(projWriteCopy(flash, 6, 1, new Uint8Array(4061), 2), 0);
  assert.equal(projHead(flash, 6, 0), null, '1699 is below the frozen v7 trunk');
  assert.equal(projHead(flash, 6, 1), null, '4061 is past the v8 record');
  assert.equal(projReadSlot(flash, 6), null, 'neither wrong length may be read as a project');
}

// 8(d). mixed slot: copy A old (1700) and copy B new (4060); the newest generation wins, not the length
{
  flash = makeFlash();
  const pOld = makeProject('OLDSHORT', 11), pNew = makeProject('NEWFULL0', 12);
  const oldRec = makeRecord(pOld).slice(0, LEGACY_LEN);
  const newRec = makeRecord(pNew);
  assert.equal(projWriteCopy(flash, 7, 0, oldRec, 1), 0);   // A: old tail, gen 1
  assert.equal(projWriteCopy(flash, 7, 1, newRec, 2), 0);   // B: new tail, gen 2
  let r = projReadSlot(flash, 7);
  assert.ok(r);
  assertTrunk(r, pNew, 'copy B is the newest');
  assert.deepEqual(decodeRecord(r), pNew, 'the newest copy keeps its whole tail');
  assert.equal(viewOf(r).getUint16(EXT_LEN_AT, true), SAVE_EXT);
  // now make the OLD short copy the newest: generation, not payload length, must pick it
  assert.equal(projWriteCopy(flash, 7, 0, oldRec, 3), 0);
  r = projReadSlot(flash, 7);
  assert.ok(r);
  assertTrunk(r, pOld, 'generation number, not record length, picks the copy');
  assert.equal(viewOf(r).getUint16(EXT_LEN_AT, true), 0, 'the old copy has no tail');
}

// 8(e). delete a slot that held a legacy v7 blob: it must not come back
{
  flash = makeFlash();
  const p = makeProject('LEGACY07', 13);
  legacySave(flash, 2, makeV7Record(p));
  assert.ok(projLoadSlot(flash, 2).migrated);
  projDeleteSlot(flash, 2);
  assert.equal(projLoadSlot(flash, 2), null, 'a deleted 1.2.0 project must not resurrect through the blob');
  assert.equal(projHead(flash, 2, 0), null);
  assert.equal(projHead(flash, 2, 1), null);
  const dead = legacyLoad(flash, 2, LEGACY_LEN);
  assert.ok(dead, 'the tombstone blob keeps a valid legacy header');
  assert.equal(dead[0], 0, 'the tombstone is an all-zero v7 record (ver 0)');
  assert.ok(dead.every((b) => b === 0));
}

// 8(f). full round trip of every field: trunk pattern + lengths + tempo + scene, and the entire tail
{
  flash = makeFlash();
  const p = makeProject('FULLTRIP', 14);
  const rec = makeRecord(p);
  assert.equal(rec.length, RECORD_LEN);
  assert.equal(viewOf(rec).getUint16(EXT_LEN_AT, true), SAVE_EXT, 'ext_pack writes 2358');
  assert.equal(projSaveSlot(flash, 1, rec), 0);
  const r = projLoadSlot(flash, 1);
  assert.ok(r);
  const got = decodeRecord(r.rec);
  for (const k of ALL_KEYS) assert.deepEqual(got[k], p[k], `field "${k}" must round-trip`);
  assert.deepEqual(got, p, 'the whole project must round-trip byte-for-byte');
}

// 9. generation wraps an arbitrary number of saves without losing the newest
{
  flash = makeFlash();
  for (let i = 0; i < 40; i++) {
    const p = makeProject(`TAKE${String(i).padStart(2, '0')}`, i + 1);
    assert.equal(projSaveSlot(flash, 1, makeRecord(p)), 0);
  }
  const last = makeProject('TAKE39', 40);
  const r = projLoadSlot(flash, 1);
  assert.equal(nameOf(r.rec), 'TAKE39', 'the newest save always wins');
  assertTrunk(r.rec, last, 'the newest save keeps its pattern');
  const ga = projHead(flash, 1, 0).gen, gb = projHead(flash, 1, 1).gen;
  assert.equal(Math.max(ga, gb), 40, 'the newest generation is the last save');
  assert.equal(Math.abs(ga - gb), 1, 'each save lands on the copy that did not hold the newest project');
}

console.log('ALL PROJECT-STORE (v8 / A/B / migration) CHECKS PASSED');
