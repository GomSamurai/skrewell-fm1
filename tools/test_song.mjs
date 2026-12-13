// SPDX-License-Identifier: GPL-3.0-only
// Golden test for the song chain: the same state machine as firmware/src/skrewell_fm1.c
// (song_start / song_advance) plus the real v8 reserved-tail layout (song_store_ext / song_load_ext /
// ext_pack). The chain switches exactly on the pattern cycle boundary; these are the cases that are easy
// to get wrong.
import assert from 'node:assert/strict';

const PAT = 16;
const LEGACY_LEN = 1700;    // sizeof(skr_save_v7_t), static-asserted in the firmware
const SAVE_EXT = 2358;      // sizeof the v8 reserved tail; ext_pack sets ext_len to exactly this
const EXT_LEN_AT = LEGACY_LEN;
const RECORD_LEN = LEGACY_LEN + 2 + SAVE_EXT;   // 4060

// ---- the real tail offsets (skrewell_fm1.c EXT_*_AT) ----
const EXT_CHAIN_AT = 0;
const EXT_MOTION_AT = 40, EXT_MOTION_LEN = 1 + 4 * 64 * 2;   // 1 flag byte + 4 macros x 64 steps x u16 = 513
const EXT_NUDGE_AT = EXT_MOTION_AT + EXT_MOTION_LEN;         // 553: drum microtiming, 1 byte per step
const EXT_NUDGE_LEN = 64;
const EXT_ROUTE_AT = EXT_NUDGE_AT + EXT_NUDGE_LEN;           // 617: per-track rack routing (1 byte)
const EXT_SENDS_AT = EXT_ROUTE_AT + 1;                       // 618: 3 x u16 delay + 3 x u16 reverb
// ext_pack copies 6 bytes from each of send_del_lvl[3] and send_rev_lvl[3] => 3 delay + 3 reverb u16 = 12 B.
// (6 + 6 u16 would be 24 B and would overlap the P-locks; `EXT_LANEPL_AT = EXT_SENDS_AT + 12u` in the
// firmware is authoritative, and LENGTH can only start at 2166 with the 12 B block.)
const EXT_SENDS_LEN = 3 * 2 + 3 * 2;                         // 12
const EXT_LANEPL_AT = EXT_SENDS_AT + EXT_SENDS_LEN;          // 630: 6 lanes x 64 steps x 4 B
const EXT_LANEPL_LEN = 6 * 64 * 4;                           // 1536
const EXT_HOLD_AT = EXT_LANEPL_AT + EXT_LANEPL_LEN;          // 2166: note LENGTH, 3 tracks x 64 steps x 1 B
const EXT_HOLD_LEN = 3 * 64;                                 // 192

function makeSong(links) {          // links: [[bank, reps], ...]
  const chain = Array.from({ length: 16 }, (_, i) => ({
    bank: links[i] ? links[i][0] : 0,
    reps: links[i] ? links[i][1] : 1,
  }));
  return { chain, len: links.length, sel: 0, on: 0, pos: 0, rep: 1, lastCyc: 0, bank: 0 };
}

function songStart(s, step, playing) {
  s.on = 1; s.pos = 0;
  s.rep = s.chain[0].reps || 1;
  s.lastCyc = Math.floor(step / PAT);
  // mid-bar start must never switch the bank now: it is deferred to the next bar line (audit A-4)
  if (playing) { s.pend = 1; } else { s.pend = 0; s.bank = s.chain[0].bank & 3; }
}

// returns 1 when a new link started (the firmware redraws then)
function songAdvance(s, step, playing) {
  if (!s.on || !playing) return 0;
  const cyc = Math.floor(step / PAT);
  if (cyc === s.lastCyc) return 0;
  s.lastCyc = cyc;
  if (s.pend) { s.pend = 0; s.bank = s.chain[0].bank & 3; return 1; }
  if (s.len <= 1) return 0;
  if (s.rep > 1) { s.rep--; return 0; }
  s.pos = (s.pos + 1) % s.len;
  s.rep = s.chain[s.pos].reps || 1;
  s.bank = s.chain[s.pos].bank & 3;
  return 1;
}

// song_store_ext() only fills the chain region; ext_pack() then sets ext_len to the WHOLE tail (2358).
function songStoreExt(s) {
  const ext = new Uint8Array(SAVE_EXT);
  const n = Math.min(s.len, 16);
  ext[EXT_CHAIN_AT] = n;
  for (let i = 0; i < n; i++) {
    ext[EXT_CHAIN_AT + 1 + i * 2] = s.chain[i].bank & 3;
    ext[EXT_CHAIN_AT + 2 + i * 2] = s.chain[i].reps || 1;
  }
  return { ext, chain_used: 1 + n * 2, ext_len: SAVE_EXT };
}

function songLoadExt(ext, ext_len) {
  const s = makeSong([[0, 1]]);
  if (ext_len < 1) return s;                      // v7 migration: default one-link chain
  let n = ext[0]; if (n < 1) n = 1; if (n > 16) n = 16;
  if (ext_len < 1 + n * 2) return s;              // truncated tail: keep the default
  for (let i = 0; i < n; i++) {
    s.chain[i].bank = ext[1 + i * 2] & 3;
    s.chain[i].reps = ext[2 + i * 2] & 7 || 1;
  }
  s.len = n;
  return s;
}

// ---- 1. a one-link chain never advances, whatever the cycle
{
  const s = makeSong([[2, 1]]);
  songStart(s, 0);
  for (let c = 1; c <= 8; c++) assert.equal(songAdvance(s, c * PAT, true), 0);
  assert.equal(s.bank, 2);
}

// ---- 2. A x1, B x2, C x1 -> the bank per cycle is A B B C A
{
  const s = makeSong([[0, 1], [1, 2], [2, 1]]);
  songStart(s, 0);
  const banks = [s.bank];
  for (let c = 1; c <= 8; c++) { songAdvance(s, c * PAT, true); banks.push(s.bank); }
  assert.deepEqual(banks, [0, 1, 1, 2, 0, 1, 1, 2, 0], `chain order, got ${banks}`);
}

// ---- 3. no switch inside a cycle, and no switch while the sequencer is stopped
{
  const s = makeSong([[0, 1], [1, 1], [2, 1]]);
  songStart(s, 0);
  for (let st = 1; st < PAT; st++) assert.equal(songAdvance(s, st, true), 0, 'must not switch mid-bar');
  assert.equal(s.bank, 0);
  songAdvance(s, PAT, false);                      // stopped: the cycle counter must not move
  assert.equal(s.bank, 0);
  assert.equal(songAdvance(s, PAT, true), 1);
  assert.equal(s.bank, 1);
}

// ---- 4. starting mid-cycle waits for the next bar line before switching bank (A-4), then plays the
//         first link's repeats
{
  const s = makeSong([[1, 3], [3, 1]]);
  songStart(s, PAT * 5 + 7, true);                 // half way through cycle 5, while playing
  assert.equal(s.bank, 0, 'a mid-bar start must not switch the bank immediately');
  assert.equal(songAdvance(s, PAT * 5 + 8, true), 0, 'same cycle: nothing to do');
  assert.equal(s.bank, 0);
  assert.equal(songAdvance(s, PAT * 6, true), 1, 'the deferred start lands on the bar line');
  assert.equal(s.bank, 1);
  assert.equal(s.rep, 3);
  assert.equal(songAdvance(s, PAT * 7, true), 0, 'link repeats, no switch yet');
  assert.equal(s.rep, 2);
  assert.equal(songAdvance(s, PAT * 8, true), 0);
  assert.equal(s.rep, 1);
  assert.equal(songAdvance(s, PAT * 9, true), 1);
  assert.equal(s.bank, 3);
}

// ---- 5. the tail round-trips; ext_pack's ext_len is the whole 2358-byte tail, and a v7 record (no tail)
//         yields a one-link chain
{
  const s = makeSong([[0, 1], [1, 2], [3, 4]]);
  const { ext, chain_used, ext_len } = songStoreExt(s);
  assert.equal(chain_used, 1 + 3 * 2);
  assert.equal(ext_len, 2358, 'ext_pack sets ext_len to EXT_HOLD_AT + EXT_HOLD_LEN');
  const back = songLoadExt(ext, ext_len);
  assert.equal(back.len, 3);
  assert.deepEqual([back.chain[0].bank, back.chain[0].reps], [0, 1]);
  assert.deepEqual([back.chain[1].bank, back.chain[1].reps], [1, 2]);
  assert.deepEqual([back.chain[2].bank, back.chain[2].reps], [3, 4]);
  const v7 = songLoadExt(new Uint8Array(SAVE_EXT), 0);
  assert.equal(v7.len, 1, 'a project from before song mode gets a one-link chain');
  assert.equal(v7.chain[0].reps, 1);
}

// ---- 6. a truncated or hostile tail is refused, never half-applied
{
  const s = makeSong([[2, 2], [1, 1]]);
  const { ext } = songStoreExt(s);
  assert.equal(songLoadExt(ext, 2).len, 1, 'ext_len shorter than the links it claims: keep default');
  const bad = new Uint8Array(SAVE_EXT); bad[0] = 16;   // claims 16 links, ext_len says 4
  assert.equal(songLoadExt(bad, 4).len, 1);
  const zeroReps = new Uint8Array(SAVE_EXT); zeroReps[0] = 1; zeroReps[1] = 3; zeroReps[2] = 0;
  assert.equal(songLoadExt(zeroReps, 3).chain[0].reps, 1, 'reps 0 is never allowed');
}

// ---- 7. the real v8 tail layout: chain 0, motion 40, nudge 553, route 617, sends 618, lane P-locks
//         630..2165, note LENGTH 2166..2357, total 2358; 1700 + 2 + 2358 == 4060 <= 4096
{
  assert.equal(EXT_CHAIN_AT, 0);
  assert.equal(EXT_MOTION_AT, 40);
  assert.equal(EXT_NUDGE_AT, 553);
  assert.equal(EXT_ROUTE_AT, 617);
  assert.equal(EXT_SENDS_AT, 618);
  assert.equal(EXT_LANEPL_AT, 630);
  assert.equal(EXT_LANEPL_AT + EXT_LANEPL_LEN - 1, 2165, 'the lane P-lock table covers bytes 630..2165');
  assert.equal(EXT_LANEPL_AT + EXT_LANEPL_LEN, 2166, 'the lane P-lock table ends where LENGTH begins');
  assert.equal(EXT_HOLD_AT, 2166);
  assert.equal(EXT_HOLD_LEN, 192);
  assert.equal(EXT_HOLD_AT + EXT_HOLD_LEN - 1, 2357, 'the LENGTH table covers bytes 2166..2357');
  assert.equal(EXT_HOLD_AT + EXT_HOLD_LEN, 2358);
  assert.equal(SAVE_EXT, 2358);
  assert.equal(RECORD_LEN, 4060);
  assert.equal(LEGACY_LEN + 2 + SAVE_EXT, 4060);
  assert.ok(RECORD_LEN <= 4096, 'trunk + ext_len + tail must fit one 4 KiB sector');

  const packRoute = (fx, route) => { fx[EXT_ROUTE_AT] = route & 7; return EXT_ROUTE_AT + 1; };
  const loadRoute = (fx, len) => (len >= EXT_ROUTE_AT + 1 ? fx[EXT_ROUTE_AT] & 7 : 7);
  const ext = new Uint8Array(SAVE_EXT);
  const len = packRoute(ext, 5);                 // SKRW + SYNTH in the rack, drums direct
  assert.equal(len, 618);
  assert.equal(loadRoute(ext, len), 5);
  assert.equal(loadRoute(ext, 617), 7, 'a record from before routing keeps every track in the rack');
  assert.equal(loadRoute(new Uint8Array(SAVE_EXT), 0), 7);

  // sends: three u16 delay levels then three u16 reverb levels right after the route byte (12 B total)
  assert.equal(EXT_SENDS_AT + EXT_SENDS_LEN, EXT_LANEPL_AT);
  const sends = [700, 1023, 0];
  const view = new DataView(ext.buffer);
  for (let i = 0; i < 3; i++) view.setUint16(EXT_SENDS_AT + i * 2, sends[i], true);
  for (let i = 0; i < 3; i++) view.setUint16(EXT_SENDS_AT + 6 + i * 2, 1023 - sends[i], true);
  assert.equal(view.getUint16(EXT_SENDS_AT, true), 700);
  assert.equal(view.getUint16(EXT_SENDS_AT + 6, true), 323);
  assert.equal(EXT_SENDS_AT + 12 - 1, 629, 'sends end at 629, leaving the lane table at 630');

  // the note-length table is one byte per step: 0 = AUTO, 1..64
  ext[EXT_HOLD_AT] = 0;
  ext[EXT_HOLD_AT + 1] = 64;
  ext[EXT_HOLD_AT + 191] = 1;
  assert.equal(ext[EXT_HOLD_AT], 0);
  assert.equal(ext[EXT_HOLD_AT + 1], 64);
  assert.equal(EXT_HOLD_AT + EXT_HOLD_LEN, SAVE_EXT);
}

console.log('ALL SONG-CHAIN (v8 tail) CHECKS PASSED');
