# SKREWELL-FM1 (GoM × T-Brothers Edition)

![Skrewell-FM1 Banner](docs/media/banner.png)

**Skrewell-FM1** is an open-source (`GPL-3.0-only`) **4-track, 64-step polymetric chaotic groovebox** for the **M-VAVE FM-1** (`FM-1_757185`, v1.8.5), built on the [Dinghy](https://github.com/zvenson/dinghy) / [Felucca](https://github.com/hugelton/Felucca) platform.

Inspired by the chaotic coupled-comb architecture of Native Instruments' *Skrewell / TG-8H* — written from scratch in fixed-point C with **zero samples, zero ROMs, and zero third-party sound assets** — Skrewell-FM1 pairs a 3-voice (6-lever) chaotic synthesizer with an algorithmic 6-voice Drum Kit, Acid/Sub/Reese Bass, 3-Osc Chord/Bell/Pluck Lead, a 5-stage stereo FX rack, momentary live-performance black/white keys, and a **fullscreen 240×240 reactive visualizer**.

- **Try in Browser (WebAudio Simulator):** [gomsamurai.github.io/skrewell-fm1/web/](https://gomsamurai.github.io/skrewell-fm1/web/)
- **Quick Reference Cheat Sheet:** [gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html](https://gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html)
- **Download `.fwsc` Firmware:** [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases)

---

## Screen Gallery (`240×240` Hardware TFT)

| Boot Intro (`T-BROTHERS × GoM`) | SHP / XY + 3-Voice Meters | 6×16 Drum Piano Roll (`SEQ 2/6`) | 4-Track Mixer (`HOME 2/4`) | Fullscreen 240×240 Visualizer |
| :---: | :---: | :---: | :---: | :---: |
| ![Intro](docs/media/screen-intro.png) | ![Home XY](docs/card.png) | ![Drum Roll](docs/media/screen-drums.png) | ![Mixer](docs/media/screen-mixer.png) | ![Fullscreen Viz](docs/media/screen-fullviz.png) |

---

## Key Features

- **Skrewell Chaotic Engine (3 Live Stereo Voices = 6 Levers):**
  - Cross-coupled L/R delay loops with geometric FM (`F * fm^m`), AM/ring-mod, saturating SVF filters, and peak-clamped feedback normalizers.
  - **5 Topologies (`ALGORITHM`):** `LOOP`, `PRE`, `BARE`, `FOLD` (West-Coast wavefolder inside the loop) and **`SHP`** — the visual engine.
  - **4 Live Macros:** `PTCH`, `CUT`, `DEL`, and master chaos **`FLOW`** (interpolates 5 coupled global parameter pairs simultaneously), plus **Comb Freeze** and **Patch Morph / Randomize**.
  - **32 Factory Presets:** `STAGNUM` through `OMEGA`, plus **8 shape presets** (`CIRCLE`, `HEXAGON`, `RHOMBUS`, `STAR`, `TRIANG`, `LISSAJ`, `LISS32`, `GEOMET`) where each voice traces a closed figure in the L/R plane. They are a **starting point, not a fixed picture**: `PTCH` moves the phasor, `CUT` opens the figure (from a circle to a deep star), `DEL` counts its lobes (3..12) or sets the Lissajous ratio, `FLOW` speeds it up, and the `TYP` bar in the bar editor switches polar/Lissajous.
- **3 Companion Algorithmic Engines (Zero Extra `.pool` RAM, Q24 ADSR & Cytomic ZDF SVF):**
  - **Track 2 — Pro 12-Kit 6-Voice Electronic Drum Engine (`ARP 2–5`):** `BD`, `SD`, `CH`, `OH` (bipolar metallic matrix + SVF + choke), `CP` (multi-slap handclap + resonant bandpass), `PC` (tom / rim / FM clang / zap / noise hit) with zero-DC beater click kick and dual-shell SVF snare across **12 genuinely distinct electronic kits** (`MINIML`, `DRKTCH`, `909CLB`, `808SUB`, `DNBBRK`, `INDUS`, `DUBTCH`, `IDMGLC`, `AMBNT`, `ACIDHR`, `ELCTRO`, `LOFIDB`), per-voice **`Tune`, `Decay`, `Tone`, `Level`**, coherent sound randomizers (`W15/W16`), sidechain ducking, and 5 momentary Live Drum FX (`FILL32`, `RATCHET`, `GRIT`, `NOKICK`, `SLAM!`).
  - **Track 3 — Studio ADSR Bass (`ENV 3–4`):** **16 Bass Presets** + 6 wave engines (`ACID`, `303SQ`, `SUB808`, `REESE`, `FMBAS`, `GRITBS`) with linear-interpolated 32-bit FM, wide resonant Cytomic ZDF filter, legato 303 Slide, and `SEL` sound randomizer.
  - **Track 4 — Studio 3-Voice Poly Synth (`ENV 5–6`):** **16 Lead Presets** + 8 wave engines (`SUPRSW` 3-osc stereo detuned saw, `DRKPAD`, `DUBCHD`, `EPKEYS`, `FMBELL`, `PLUCK`, `ORGAN`, `METSTB`), `SEL` sound randomizer, and optional Arpeggiator driving.
- **64-Step Polymetric Sequencer, Hold-Key P-Locks & Instant Clear (`SEQ 1–6`):**
  - **Blank Piano Rolls on Boot:** all 4 tracks start clean so you can compose from scratch immediately; load curated **8 Electronic Styles** (`MINIMAL..ACID`) anytime in `SEQ 6/6`, or wipe any track/all 4 tracks in one press (`HOME + B10`/`B11`, or `SEQ 6/6 W10`/`W11`).
  - **Elektron-Style Hold-Key Step P-Locks (`SEQ 1..4`, two pages / eight cards):** hold any step key (`>=220ms`); the editor is **identical in all four tracks**. Page 1 is `NOTE / LENGTH / VEL / PROB`, page 2 is `GATE / ACC / ACT / MODE`; `SELECT` switches page and the status line shows `T1 ...` / `T2 ...`. A card the track does not have stays fixed as `--`/`N/A` (VEL and GATE on melodic tracks, LENGTH and GATE on drums, ACC on the lead); `MODE` is stutter (Skrewell), ratchet (drums), slide (bass) or chord (lead). `LENGTH` is the **note length in steps** (`1..64`; `0`/`AUTO` = the usual gate fraction) and the piano roll draws the note longer.
- **Trig conditions (`PROB` field, `SEQ` P-lock editor):** besides a probability, a step can be set to **`1:2`**, **`1:4`**, **`1:8`** (plays on the first loop of every 2/4/8), **`PRE`** (only if the previous step played), **`NEI`** (only if it did not — the gap step) or **`FILL`** (only while the momentary fill is held). One step carries a probability **or** a condition, not both.
  - Independent step lengths (`1..64`) per drum voice (`BD..PC`) and per track (`SKRW`, `DRUM`, `BASS`, `LEAD`), Banks **A / B / C / D**, **9-Slot Euclidean Generator (`SEQ 5/6`)**, and configurable-density (`10..100%`) randomizers.
- **Song mode (`GLO 4/7`):** chain up to **16 links** (pattern bank + repeats) that switch **exactly at the bar line**, stored inside the project. `B1`/`B2` shorten/lengthen, `W1..W16` pick a link, `K4` starts/stops the chain.
- **Macro motion recording (`HOME 1/4`, tap `REC`):** while the pattern runs, the four macros (`PTCH`, `CUT`, `DEL`, `FLOW`) are written into the current step, so a gesture becomes part of the loop and plays back on every pass. A tap arms/disarms; a **long REC hold (1 s)** wipes what was recorded. Stored inside the project.
- **Combinable live FX (`FX` + keys):** the first seven keys pick the momentary **core** (stutter 1/4..1/32, freeze, reverse, tape stop) by priority, and the free black keys **B6..B11** add a **colour on top**: 8-bit crush, chop, ring, low-pass, high-pass and pump/duck. Holds combine — `STUT32 + B6` is a crushed stutter — and one key each from `K8..K12` still fires the DJ macros (LP/HP drop, crush, echo throw).
- **Live CHORD/HOLD LATCH (`ARP 1/5`):** `SEL` toggles `CHORD/HOLD LATCH ON` / `CHORD/HOLD LATCH OFF`. While it is on, bass and lead notes keep sounding after you release the key, so you can tweak knobs and apply FX; toggling it off or `PLAY + REC` panic releases everything.
- **Per-track rack routing (`GLO 6/7`) and sends (`GLO 7/7`):** each of the three engine groups (Skrewell, drums, synths) is either `FX` (mixed through the 7-stage rack, so it gets reverb, delay and drive) or `DIR` (mixed after the rack: its own sound and level, no rack effect), and each group has its **own delay and reverb send level**. Reverb on the Skrewell and delay only on the bass is one setting away. Both are saved inside the project.
- **Drum microtiming:** hold a drum step (`SEQ 2/6`) and turn `ALGORITHM` to push that step late in **1/24 of a step** (0-23); the status line shows `DLY<n>` and it is saved with the project. The sequencer fires on 256-sample blocks, so the hit lands on the nearest block — **late only, never early** (lazy snares, flams, pushed hats). Melodic tracks keep the global swing.
- **Generators stay in their lane:** randomizers, the Euclidean generator and the pattern generators only write inside the current track/lane length, so **banks B/C/D keep what you wrote** when you generate on a 16-step pattern.
- **5-Stage Stereo FX Rack (`FX 1–6`) & Live Performance (`FX + K1..12`):**
  - Drive / Wavefolder / Bitcrush, Resonant DJ Tilt Filter, BPM-Synced Ping-Pong Delay, Stereo Chorus/Flanger, Shimmer Reverb, Rhythmic Gate, AutoPan, Sidechain, and Master Glue.
  - Momentary Stutter (`1/4`..`1/32`, `FREEZ`, `REV`, `TAPE`), `FLOW SURGE`, `LP DIVE`, `HP DROP`, `CRUSH`, and `ECHO THROW` (with optional 1-hand `PKEY` lock).
- **240×240 Split-HUD + Fullscreen Visualizer & 5 UI Themes:**
  - 5 AGC visualizers (`XY`, `VECTOR`, `SCOPE`, `SPEC`, `RADAR`) + **Fullscreen 240×240 Mode** (`SEL` on `HOME 1/4` or `HOME + W7`) with live `PTCH/CUT/DEL/FLOW` knobs.
  - 5 themes (`CRIMSON`, `CYBER`, `AMBER`, `ICE`, `MONO`), Hold-`HOME` 3-page Help overlay, and `T-BROTHERS × GoM` crimson hexagon intro.
- **Storage, USB Audio & MIDI:**
  - **Full `SAVE` Project Manager (8 Flash Slots + 8-Char Naming):** `SAVE` opens the project menu; pick the slot, then edit the **8-character name** (`W1` inserts a space, `W2` cycles the name templates, `OCT+/-` moves the cursor, `KNOB1`/`SELECT` changes the character) and confirm with `PLAY` (also `W16`, or by releasing `SAVE`/`SEL`). The banner says `SAVED <name>` or `SAVE FAILED <name>`. Deleting a slot also invalidates the legacy 1.2.0 blob, so a deleted project cannot come back. Plus **8 Instant RAM Scenes** (`SAVE + K1..8` / `SEL + K1..8`).
  - USB Audio + USB-MIDI + TRS MIDI IN + MIDI Clock Sync (`INT / AUTO / EXT`).
  - Supports both Puya `P25Q80` (`0x856014`) and newer `UC25HQ80` (`0xB36014`) flash chips.

---

## Essential Controls

| Shortcut | Function |
| :--- | :--- |
| **Hold `HOME`** | 3-page interactive Help overlay (`SELECT` turns pages) |
| **`HOME + W1..W4`** | Quick-Mute tracks 1–4 (`SKRW`, `DRUM`, `BASS`, `LEAD`) from **any screen** |
| **`HOME + W5` / `W6`** | Unmute all tracks / Toggle Comb Freeze |
| **`HOME + W7` / `HOME + SEL`** *(or `SEL` on `HOME 1/4`)* | `SEL` cycles the 5 visualizers on `HOME 1/4`; `HOME + SEL` / `HOME + W7` toggles **Fullscreen 240×240 Visualizer** |
| **Section buttons (`HOME..GLO`) + `SELECT`** | Cycle **40 sub-pages** across all sections (re-press button or turn `SELECT`, including `HOME 1..4`) |
| **Hold a step (`SEQ 1..4`)** | Open the **Step P-Lock editor**: two pages / eight cards, identical in all four tracks. Page 1 `NOTE / LENGTH / VEL / PROB`, page 2 `GATE / ACC / ACT / MODE`; `SELECT` switches page. `LENGTH` is the note length in steps (`1..64`, `0`/`AUTO`) and the piano roll draws it longer |
| **`GLO 4/7` SONG** | **Pattern chain**: up to 16 links (bank + repeats), switched exactly at the bar line by `K4`; `B1`/`B2` shorten/lengthen, `W1..W16` pick a link. Saved inside the project |
| **`GLO 5/7` MIDI** | `MODE` = `PAGE` (a note's destination follows the screen, v1.2.0 behaviour) or `CHAN` (per-channel: `BASE+0` SKRW, `+1` drums 36-41 = BD..PC, `+2` bass, `+3` lead). `BASE` moves all four, `M.CH` is the single-channel filter used in `PAGE` mode. **Pitch bend** (±2 semitones) and the sustain pedal are applied to bass and lead on both modes |
| **`SEQ 2/6` & `ARP 2-5` (Drums)** | `B1–B6` select/audition `BD..PC`; `B7–B11` Live Drum FX; `W1–W16` toggle steps, play pads, or `W15/W16` Randomize Voice/Kit |
| **`SEQ 5/6` & `SEQ 6/6` (Euclid / Styles)** | `SEQ 5/6` edits 9-slot Euclidean (`BD..PC, SKRW, BASS, LEAD`); `SEQ 6/6` loads 8 styles (`W1–W8`) & density randomizers |
| **`SEQ 1/3/4` & `ENV 3-6` (Synths)** | `W1–W16` edit steps or play Gate-Held Bass (`ENV 3–4`) / 3-Voice Poly Lead (`ENV 5–6`); `B1–B6` wave/patch; `B7–B11` Live Synth FX (`OPEN`, `ACID!`, `OCT+1`, `DRIVE`, `ECHO!`) |
| **`FX + Keys 1..12`** | Momentary Live Stutter, Flow Surge, DJ Drops, Crush & Echo Throw |
| **`HOME + B10` / `HOME + B11`** | Instant **Clear SKRW** (`B10`) or **Clear ALL 4 Tracks** (`B11`) from anywhere |
| **`HOME + OCT+`** | **Undo** the last destructive tool (clear / style load / randomize) |
| **`PLAY + REC`** | **Panic**: all notes off, sequencer stopped (no MIDI cable needed) |
| **`ARP 1/5` + `SEL`** | Toggle **CHORD/HOLD LATCH**: while on, bass/lead notes keep sounding after you release the key so you can tweak knobs and FX; toggle off (or `PLAY + REC` panic) to release everything |
| **`SAVE`** | Open the **Project Manager** (`NEW`, `SAVE`, `LOAD`, `RENAME`, `DELETE` across 8 Flash Slots). Pick a slot, then edit the **8-character name** (`W1` space, `W2` templates, `OCT+/-` cursor, `KNOB1`/`SELECT` character) and confirm with `PLAY` (also `W16`, or releasing `SAVE`/`SEL`); the banner says `SAVED <name>` or `SAVE FAILED <name>`. `LOAD` and `NEW` ask for a **second press** before they throw the current session away |
| **`SAVE + K1..8` / `SEL + K1..8`** | Capture/recall 8 instant RAM Scenes without audio dropouts |

See [docs/cheatsheet.html](docs/cheatsheet.html) for the complete reference table.

---

## Installation & Safety

> [!CAUTION]
> **Read before flashing!** Make a **Full Flash Backup** first using M-Flasher (`BACKUP FULL FLASH`) before installing any custom firmware. Always keep your device powered on while flashing.

1. Download **`skrewell-fm1.fwsc`** from [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases) (or install directly in Chrome/Edge via [The Firmware Hub](https://thefirmwarehub.com/)).
2. Flash using **M-Flasher** (`FLASH FIRMWARE` only — **NEVER** use `FLASH BOOTLOADER`) or Web MIDI OTA.
3. **Storage & Compatibility Notice:** Skrewell-FM1 uses its own **project format v8** in flash and **does not read stock V15 or other firmwares' projects or samples**. Each slot keeps **two alternating copies** (generation counter + CRC + read-back after writing), one 4 KiB sector per copy: a **16-byte header** with magic `0x38524B53` (`SKR8`) followed by the **4,062-byte record** = frozen v7 trunk **1,700 B** + `uint16 ext_len` + **2,360-byte tail** (chain 0, macro motion 40, drum nudge 553, FX route 617, sends 618, per-lane drum P-locks 630..2,165, note LENGTH 2,166..2,357, motion config 2,358..2,359, lead chord type 2,360). **16 + 4,062 = 4,078 B**, so each copy still fits one sector. Projects saved with v1.2.0 (format v7) are migrated automatically on load and keep working; the old copy stays in flash in case you downgrade. Older records with shorter tails (96/624/2,166/2,326 B) also load now, with the missing tail zeroed instead of being reported as empty. The **store layer** (settings and legacy blobs) uses `STORE_MAGIC` `0x57524B53` (`SKRW`); that is not the project header magic — do not conflate them.
4. **USB Rescue Mode:** If anything ever fails to boot, hold **`OCT-`** while powering on the FM-1. It boots into USB Rescue (`FM-1_000`) so you can re-flash stock V15 or any `.fwsc` immediately.

---

## Sound Sources & Copyright

**100% Algorithmic Synthesis (`sounds: none`):** Every sound in Skrewell-FM1 — including the Skrewell chaotic voice bank, all 6 drum kit voices, Acid Bass, 3-Osc Lead, and all effects — is synthesized in real time by fixed-point C DSP code. This repository and firmware package contain **zero audio samples, zero soundbanks, zero ROMs, and zero Native Instruments files or graphics**.

---

## Building from Source (Windows x64)

Requirements: Python 3, Node.js (for the 12 golden suites), JieLi Windows Toolchain 2.5.3 (`clang.exe`, `pi32v2-ld.exe`), and verified JieLi `AC79NN_SDK` boot blobs (not included in the repo).

```powershell
# 1. Verify freestanding fixed-point C rules (zero float/double, zero 64-bit div/mod, .pool budget)
python tools\check_c_rules.py

# 2. Compile firmware + update loader + anti-brick checks -> build/skrewell-fm1.fwsc (FM-1_757185)
python tools\build_fw.py --release 1.8.5

# 3. Run every golden suite (12: DSP, flash store, song chain, trigs, banks, bend, bus, motion,
#    nudge, shape math, live FX, per-lane P-locks)
node tools\test_dsp.mjs
node tools\test_store.mjs
node tools\test_song.mjs
node tools\test_trig.mjs
node tools\test_banks.mjs
node tools\test_bend.mjs
node tools\test_bus.mjs
node tools\test_motion.mjs
node tools\test_nudge.mjs
node tools\test_shape_math.mjs
node tools\test_livefx.mjs
node tools\test_laneplock.mjs

# 4. Re-read the built package (identity, CRCs, loader) before publishing
python tools\check_pkg.py build\skrewell-fm1.fwsc --product FM-1_757185
```

### Motion and morph (live)

`HOME` → `5/5` is the motion/morph page:

| Control | What it does |
|---|---|
| `K1` | `MOTION ON/OFF` (keeps what was recorded) |
| `K2` | Lanes the motion drives: `ALL / PITCH / CUT / DLY / FLOW` |
| `K3` | Morph speed |
| `K4` | Morph mode: `OFF / SMOOTH / STEP / RND` (`STEP` moves only on the sequencer step, `RND` jumps to a fresh target every step) |
| `REC` | Records the gesture (tap to arm, hold to wipe). Recording always captures all four lanes; the lane mask only decides what plays back |

The four macro bars under the header are the live graph of the lanes, and the settings travel with the project.

### Factory demos

Six complete songs, one per genre, written to their real conventions. They live in firmware code, so they
**never touch your eight project slots**:

| Demo | BPM | The pattern, as it is played |
|---|---|---|
| `DARKTECH` | 132 | Four-on-the-floor, offbeat hats, clap on 2 and 4, rolling acid bass with slides and accents, chord stab on the 3 |
| `DUBTECH` | 125 | Kick 4/4, probabilistic offbeat hats, deep sub and a dub chord swimming in delay |
| `DNB` | 174 | Kick on 1 and the 3.5, snare on 2 and 4, 16th hats, sub with slides: the classic break |
| `DUBSTEP` | 140 | Half-time: kick on 1, snare on the 3, sparse hats, long sub notes with slides |
| `IDM` | 110 | Euclidean broken drums, stuttered 16ths and short bleeps |
| `MINIMAL` | 124 | Hollow kick, rim, offbeat hats, very long sub, one distant stab |

**How to load one:** `SAVE` -> `W6:DEMOS` -> `K1` selects -> `W6` (or `W16`) loads **and starts playback**.
`HOME` exits. Loading a demo replaces the current pattern, so save your work first.

The chaotic Skrewell engine is gated and muted inside the demos (drums, bass and lead only), the lead sits
low as an accent, and there is no drive, fold or crush in any of them.
Three checks, in order; if any of them disagrees, the image on the unit is not the one you just built:

1. On the unit, open **`GLO 1/7`**: the title shows `v1.8.5`. Any other version means another image.
2. The package you flash is **`build/skrewell-fm1.fwsc`**; `tools/check_pkg.py` prints its identity
   (`FM-1_757185`) and `Get-FileHash build\skrewell-fm1.fwsc -Algorithm SHA256` gives the bytes you can
   compare with the build log.
3. **Web MIDI OTA caches the file**: reload the page before sending, or the browser will happily re-send the
   previous `.fwsc`. With M-Flasher, check that the path is not an older copy in Downloads.

---

## Credits & License

- **Skrewell-FM1 (`GPL-3.0-only`):** Copyright (C) 2026 **GoM (T-Brothers)**. Inspired by Reaktor *Skrewell / TG-8H* and the open-hardware reverse-engineering analysis from `forsitan-modulare/Scrupea`.
- **Platform & Hardware Layer:** Built on [**Dinghy**](https://github.com/zvenson/dinghy) by zvenson, [**Felucca**](https://github.com/hugelton/Felucca) by Leo Kuroshita (`@kurogedelic` / Hügelton Instruments), and [**SLOOP**](https://github.com/isod89/sloop-fm1) (`isod89`). See [LICENSING.md](LICENSING.md) and [LICENSE](LICENSE) for full copyright and `GPL-3.0-only` terms.
