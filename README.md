# SKREWELL-FM1 (GoM × T-Brothers Edition)

![Skrewell-FM1 Banner](docs/media/banner.png)

**Skrewell-FM1** is an open-source (`GPL-3.0-only`) **4-track, 64-step polymetric chaotic groovebox** for the **M-VAVE FM-1** (`FM-1_757120`, v1.2.0), built on the [Dinghy](https://github.com/zvenson/dinghy) / [Felucca](https://github.com/hugelton/Felucca) platform.

Inspired by the chaotic coupled-comb architecture of Native Instruments' *Skrewell / TG-8H* — written from scratch in fixed-point C with **zero samples, zero ROMs, and zero third-party sound assets** — Skrewell-FM1 pairs a 4-voice / 8-lever chaotic synthesizer with an algorithmic 6-voice Drum Kit, Acid/Sub/Reese Bass, 3-Osc Chord/Bell/Pluck Lead, a 5-stage stereo FX rack, momentary live-performance black/white keys, and a **fullscreen 240×240 reactive visualizer**.

- **Try in Browser (WebAudio Simulator):** [gomsamurai.github.io/skrewell-fm1/web/](https://gomsamurai.github.io/skrewell-fm1/web/)
- **Quick Reference Cheat Sheet:** [gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html](https://gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html)
- **Download `.fwsc` Firmware:** [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases)
- **Documentación en Español:** [Arquitectura DSP](docs/01-arquitectura-skrewell-fm1.md) · [Backup y Entorno Windows](docs/00-backup-y-entorno-windows.md) · [Guía de Publicación](docs/PUBLICACION_GUIA.md)

---

## Screen Gallery (`240×240` Hardware TFT)

| Boot Intro (`T-BROTHERS × GoM`) | XY Attractor + 4-Voice Meters | 6×16 Drum Piano Roll (`SEQ 2/6`) | 4-Track Mixer (`HOME 2/4`) | Fullscreen 240×240 Visualizer |
| :---: | :---: | :---: | :---: | :---: |
| ![Intro](docs/media/screen-intro.png) | ![Home XY](docs/card.png) | ![Drum Roll](docs/media/screen-drums.png) | ![Mixer](docs/media/screen-mixer.png) | ![Fullscreen Viz](docs/media/screen-fullviz.png) |

---

## Key Features

- **Skrewell Chaotic Engine (4 Stereo Voices = 8 Levers):**
  - Cross-coupled L/R delay loops with geometric FM (`F * fm^m`), AM/ring-mod, saturating SVF filters, and peak-clamped feedback normalizers.
  - **4 Topologies (`ALGORITHM`):** `LOOP`, `PRE`, `BARE`, `FOLD` (West-Coast wavefolder inside the loop).
  - **4 Live Macros:** `PTCH`, `CUT`, `DEL`, and master chaos **`FLOW`** (interpolates 5 coupled global parameter pairs simultaneously), plus **Comb Freeze** and **Patch Morph / Randomize**.
  - **24 Factory Presets:** `STAGNUM` through `OMEGA`.
- **3 Companion Algorithmic Engines (Zero Extra `.pool` RAM, Q24 ADSR & Cytomic ZDF SVF):**
  - **Track 2 — Pro 12-Kit 6-Voice Electronic Drum Engine (`ARP 2–5`):** `BD`, `SD`, `CH`, `OH` (bipolar metallic matrix + SVF + choke), `CP` (multi-slap handclap + resonant bandpass), `PC` (tom / rim / FM clang / zap / noise hit) with zero-DC beater click kick and dual-shell SVF snare across **12 genuinely distinct electronic kits** (`MINIML`, `DRKTCH`, `909CLB`, `808SUB`, `DNBBRK`, `INDUS`, `DUBTCH`, `IDMGLC`, `AMBNT`, `ACIDHR`, `ELCTRO`, `LOFIDB`), per-voice **`Tune`, `Decay`, `Tone`, `Level`**, coherent sound randomizers (`W15/W16`), sidechain ducking, and 5 momentary Live Drum FX (`FILL32`, `RATCHET`, `GRIT`, `NOKICK`, `SLAM!`).
  - **Track 3 — Studio ADSR Bass (`ENV 3–4`):** **16 Bass Presets** + 6 wave engines (`ACID`, `303SQ`, `SUB808`, `REESE`, `FMBAS`, `GRITBS`) with linear-interpolated 32-bit FM, wide resonant Cytomic ZDF filter, legato 303 Slide, and `SEL` sound randomizer.
  - **Track 4 — Studio 3-Voice Poly Synth (`ENV 5–6`):** **16 Lead Presets** + 8 wave engines (`SUPRSW` 3-osc stereo detuned saw, `DRKPAD`, `DUBCHD`, `EPKEYS`, `FMBELL`, `PLUCK`, `ORGAN`, `METSTB`), `SEL` sound randomizer, and optional Arpeggiator driving.
- **64-Step Polymetric Sequencer, Hold-Key P-Locks & Instant Clear (`SEQ 1–6`):**
  - **Blank Piano Rolls on Boot:** all 4 tracks start clean so you can compose from scratch immediately; load curated **8 Electronic Styles** (`MINIMAL..ACID`) anytime in `SEQ 6/6`, or wipe any track/all 4 tracks in one press (`HOME + B10`/`B11`, or `SEQ 6/6 W10`/`W11`).
  - **Elektron-Style Hold-Key Step P-Locks (`SEQ 1..4`):** hold any step key (`>=220ms`) to edit per-step **Note, Gate (`AUTO..TIE`), Velocity, Ratchet (`1x..4x`), Pitch (`-12..+12`), Flow/Stutter, and Step Probability (`10–100%`)**.
  - Independent step lengths (`1..64`) per drum voice (`BD..PC`) and per track (`SKRW`, `DRUM`, `BASS`, `LEAD`), Banks **A / B / C / D**, **9-Slot Euclidean Generator (`SEQ 5/6`)**, and configurable-density (`10..100%`) randomizers.
- **5-Stage Stereo FX Rack (`FX 1–6`) & Live Performance (`FX + K1..12`):**
  - Drive / Wavefolder / Bitcrush, Resonant DJ Tilt Filter, BPM-Synced Ping-Pong Delay, Stereo Chorus/Flanger, Shimmer Reverb, Rhythmic Gate, AutoPan, Sidechain, and Master Glue.
  - Momentary Stutter (`1/4`..`1/32`, `REV`, `TAPE`, `HOLD`), `FLOW SURGE`, `LP DIVE`, `HP DROP`, `CRUSH`, and `ECHO THROW` (with optional 1-hand `PKEY` lock).
- **240×240 Split-HUD + Fullscreen Visualizer & 5 UI Themes:**
  - 5 AGC visualizers (`XY`, `VECTOR`, `SCOPE`, `SPEC`, `RADAR`) + **Fullscreen 240×240 Mode** (`SEL` on `HOME 1/4` or `HOME + W7`) with live `PTCH/CUT/DEL/FLOW` knobs.
  - 5 themes (`CRIMSON`, `CYBER`, `AMBER`, `ICE`, `MONO`), Hold-`HOME` 3-page Help overlay, and `T-BROTHERS × GoM` crimson hexagon intro.
- **Storage, USB Audio & MIDI:**
  - **Full `SAVE` Project Manager (8 Flash Slots + 8-Char Naming)** (`SAVE` -> `NEW`, `SAVE`, `LOAD`, `RENAME`, `DELETE`) plus **8 Instant RAM Scenes** (`SAVE + K1..8` / `SEL + K1..8`).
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
| **Section buttons (`HOME..GLO`) + `SELECT`** | Cycle **36 sub-pages** across all sections (re-press button or turn `SELECT`, including `HOME 1..4`) |
| **`SEQ 2/6` & `ARP 2-5` (Drums)** | `B1–B6` select/audition `BD..PC`; `B7–B11` Live Drum FX; `W1–W16` toggle steps, play pads, or `W15/W16` Randomize Voice/Kit |
| **`SEQ 5/6` & `SEQ 6/6` (Euclid / Styles)** | `SEQ 5/6` edits 9-slot Euclidean (`BD..PC, SKRW, BASS, LEAD`); `SEQ 6/6` loads 8 styles (`W1–W8`) & density randomizers |
| **`SEQ 1/3/4` & `ENV 3-6` (Synths)** | `W1–W16` edit steps or play Gate-Held Bass (`ENV 3–4`) / 3-Voice Poly Lead (`ENV 5–6`); `B1–B6` wave/patch; `B7–B11` Live Synth FX (`OPEN`, `ACID!`, `OCT+1`, `DRIVE`, `ECHO!`) |
| **`FX + Keys 1..12`** | Momentary Live Stutter, Flow Surge, DJ Drops, Crush & Echo Throw |
| **`HOME + B10` / `HOME + B11`** | Instant **Clear SKRW** (`B10`) or **Clear ALL 4 Tracks** (`B11`) from anywhere |
| **`SAVE`** | Open **Project Manager** (`NEW`, `SAVE`, `LOAD`, 8-char `RENAME`, `DELETE` across 8 Flash Slots) |
| **`SAVE + K1..8` / `SEL + K1..8`** | Capture/recall 8 instant RAM Scenes without audio dropouts |

See [docs/cheatsheet.html](docs/cheatsheet.html) for the complete reference table.

---

## Installation & Safety

> [!CAUTION]
> **Read before flashing!** Make a **Full Flash Backup** first using M-Flasher (`BACKUP FULL FLASH`) before installing any custom firmware. Always keep your device powered on while flashing.

1. Download **`skrewell-fm1.fwsc`** from [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases) (or install directly in Chrome/Edge via [The Firmware Hub](https://thefirmwarehub.com/)).
2. Flash using **M-Flasher** (`FLASH FIRMWARE` only — **NEVER** use `FLASH BOOTLOADER`) or Web MIDI OTA.
3. **Storage & Compatibility Notice:** Skrewell-FM1 uses its own **`SKRW` v7 (`0x57524B53`)** save format in flash and **does not read stock V15 or other firmwares' projects or samples**.
4. **USB Rescue Mode:** If anything ever fails to boot, hold **`OCT-`** while powering on the FM-1. It boots into USB Rescue (`FM-1_000`) so you can re-flash stock V15 or any `.fwsc` immediately.

---

## Sound Sources & Copyright

**100% Algorithmic Synthesis (`sounds: none`):** Every sound in Skrewell-FM1 — including the Skrewell chaotic voice bank, all 6 drum kit voices, Acid Bass, 3-Osc Lead, and all effects — is synthesized in real time by fixed-point C DSP code. This repository and firmware package contain **zero audio samples, zero soundbanks, zero ROMs, and zero Native Instruments files or graphics**.

---

## Building from Source (Windows x64)

Requirements: Python 3, Node.js (for DSP test suite), JieLi Windows Toolchain 2.5.3 (`clang.exe`, `pi32v2-ld.exe`), and verified JieLi `AC79NN_SDK` boot blobs (not included in the repo; see [docs/00-backup-y-entorno-windows.md](docs/00-backup-y-entorno-windows.md)).

```powershell
# 1. Verify freestanding fixed-point C rules (zero float/double, zero 64-bit div/mod, .pool budget)
python tools\check_c_rules.py

# 2. Compile firmware + update loader + anti-brick checks -> build/skrewell-fm1.fwsc (FM-1_757120)
python tools\build_fw.py --release 1.2.0

# 3. Run all 11 JavaScript DSP & Groovebox regression suites
node tools\test_dsp.mjs
```

---

## Credits & License

- **Skrewell-FM1 (`GPL-3.0-only`):** Copyright (C) 2026 **GoM (T-Brothers)**. Inspired by Reaktor *Skrewell / TG-8H* and the open-hardware reverse-engineering analysis from `forsitan-modulare/Scrupea`.
- **Platform & Hardware Layer:** Built on [**Dinghy**](https://github.com/zvenson/dinghy) by zvenson, [**Felucca**](https://github.com/hugelton/Felucca) by Leo Kuroshita (`@kurogedelic` / Hügelton Instruments), and [**SLOOP**](https://github.com/isod89/sloop-fm1) (`isod89`). See [LICENSING.md](LICENSING.md) and [LICENSE](LICENSE) for full copyright and `GPL-3.0-only` terms.
