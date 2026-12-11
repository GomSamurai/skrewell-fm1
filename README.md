# SKREWELL-FM1 (GoM × T-Brothers Edition)

![Skrewell-FM1 Banner](docs/media/banner.png)

**Skrewell-FM1** is an open-source (`GPL-3.0-only`) **4-track, 64-step chaotic groovebox** for the **M-VAVE FM-1** (`FM-1_757100`), built on the [Dinghy](https://github.com/zvenson/dinghy) / [Felucca](https://github.com/hugelton/Felucca) platform.

Inspired by the chaotic coupled-comb architecture of Native Instruments' *Skrewell / TG-8H* — written from scratch in fixed-point C with **zero samples, zero ROMs, and zero third-party sound assets** — Skrewell-FM1 pairs a 4-voice / 8-lever chaotic synthesizer with an algorithmic 6-voice Drum Kit, Acid/Sub/Reese Bass, 3-Osc Chord/Bell/Pluck Lead, a 5-stage stereo FX rack, momentary live-performance black/white keys, and a **fullscreen 240×240 reactive visualizer**.

- **Try in Browser (WebAudio Simulator):** [gomsamurai.github.io/skrewell-fm1/web/](https://gomsamurai.github.io/skrewell-fm1/web/)
- **Quick Reference Cheat Sheet:** [gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html](https://gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html)
- **Download `.fwsc` Firmware:** [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases)
- **Documentación en Español:** [Arquitectura DSP](docs/01-arquitectura-skrewell-fm1.md) · [Backup y Entorno Windows](docs/00-backup-y-entorno-windows.md) · [Guía de Publicación](docs/PUBLICACION_GUIA.md)

---

## Screen Gallery (`240×240` Hardware TFT)

| Boot Intro (`T-BROTHERS × GoM`) | XY Attractor + 4-Voice Meters | 6×16 Drum Piano Roll (`SEQ 2/5`) | 4-Track Mixer (`HOME 2/4`) | Fullscreen 240×240 Visualizer |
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
  - **Track 2 — 6-Voice Drum Machine (`ARP 2–4`):** `BD`, `SD`, `CH`, `OH` (6-osc TR-808 metallic matrix + choke), `CP` (4-slap handclap + resonant bandpass), `PC` (analog tom / 808 cowbell / FM clang) across 6 kits (`909CLB`, `808SUB`, `TECHNO`, `INDUS`, `BREAK`, `ACIDUB`), sidechain ducking, and 5 momentary Live Drum FX (`FILL32`, `RATCHET`, `GRIT`, `NOKICK`, `SLAM!`).
  - **Track 3 — Gate-Held ADSR Bass (`ENV 3–4`):** `ACID`, `303SQ` (PWM), `SUB808`, `REESE`, `FMBAS` with Cytomic resonant ZDF filter, filter envelope depth, full ADSR, and legato 303 Slide.
  - **Track 4 — 3-Voice Polyphonic Synth (`ENV 5–6`):** `SUPRSW`, `PAD`, `EPKEYS` (FM Rhodes), `BELL`, `PLUCK`, `ORGAN` with 3 independent polyphonic voices, stereo Cytomic ZDF filter, Chord Lock (`SEL`), and optional Arpeggiator driving.
- **64-Step 4-Track Sequencer & Piano Rolls (`SEQ 1–5`):**
  - Banks **A / B / C / D** (`OCT- / OCT+` in `SEQ`, or auto-follow), 6×16 Drum Piano Roll, Euclidean/Chaos pattern generator (`REC`), live overdub, copy bank across `A..D`, probability & swing.
- **5-Stage Stereo FX Rack (`FX 1–6`) & Live Performance (`FX + K1..12`):**
  - Drive / Wavefolder / Bitcrush, Resonant DJ Tilt Filter, BPM-Synced Ping-Pong Delay, Stereo Chorus/Flanger, Shimmer Reverb, Rhythmic Gate, AutoPan, Sidechain, and Master Glue.
  - Momentary Stutter (`1/4`..`1/32`, `REV`, `TAPE`, `HOLD`), `FLOW SURGE`, `LP DIVE`, `HP DROP`, `CRUSH`, and `ECHO THROW` (with optional 1-hand `PKEY` lock).
- **240×240 Split-HUD + Fullscreen Visualizer & 5 UI Themes:**
  - 5 AGC visualizers (`XY`, `VECTOR`, `SCOPE`, `SPEC`, `RADAR`) + **Fullscreen 240×240 Mode** (`SEL` on `HOME 1/4` or `HOME + W7`) with live `PTCH/CUT/DEL/FLOW` knobs.
  - 5 themes (`CRIMSON`, `CYBER`, `AMBER`, `ICE`, `MONO`), Hold-`HOME` 3-page Help overlay, and `T-BROTHERS × GoM` crimson hexagon intro.
- **Storage, USB Audio & MIDI:**
  - **8 Instant RAM Scenes** (`SAVE + K1..8` / `SEL + K1..8`) and **8 Flash Slots** (`SAVE` / `GLO 3/3`).
  - USB Audio + USB-MIDI + TRS MIDI IN + MIDI Clock Sync (`INT / AUTO / EXT`).
  - Supports both Puya `P25Q80` (`0x856014`) and newer `UC25HQ80` (`0xB36014`) flash chips.

---

## Essential Controls

| Shortcut | Function |
| :--- | :--- |
| **Hold `HOME`** | 3-page interactive Help overlay (`SELECT` turns pages) |
| **`HOME + W1..W4`** | Quick-Mute tracks 1–4 (`SKRW`, `DRUM`, `BASS`, `LEAD`) from **any screen** |
| **`HOME + W5` / `W6`** | Unmute all tracks / Toggle Comb Freeze |
| **`HOME + W7`** *(or `SEL` on `HOME 1/4`)* | **Fullscreen 240×240 Visualizer** (exits cleanly with `HOME` or `SEL`) |
| **Section buttons (`HOME..GLO`)** | Cycle **34 sub-pages** (re-press button or turn `SELECT`) |
| **`SEQ 2/5` & `ARP 2-4` (Drums)** | `B1–B6` select/audition `BD..PC`; `B7–B11` trigger Live Drum FX; `W1–W16` toggle steps or play pads |
| **`SEQ 1/3/4` & `ENV 3-6` (Synths)** | `W1–W16` edit steps or play Gate-Held Bass (`ENV 3–4`) / 3-Voice Poly Lead (`ENV 5–6`); `B1–B6` wave/patch; `B7–B11` Live Synth FX (`OPEN`, `ACID!`, `OCT+1`, `DRIVE`, `ECHO!`) |
| **`FX + Keys 1..12`** | Momentary Live Stutter, Flow Surge, DJ Drops, Crush & Echo Throw |
| **`SAVE` / `SAVE + K1..8`** | Tap `SAVE` to write Flash Slot · Hold `SAVE`/`SEL` + `K1..8` for RAM Scenes |

See [docs/cheatsheet.html](docs/cheatsheet.html) for the complete reference table.

---

## Installation & Safety

> [!CAUTION]
> **Read before flashing!** Make a **Full Flash Backup** first using M-Flasher (`BACKUP FULL FLASH`) before installing any custom firmware. Always keep your device powered on while flashing.

1. Download **`skrewell-fm1.fwsc`** from [GitHub Releases](https://github.com/GomSamurai/skrewell-fm1/releases) (or install directly in Chrome/Edge via [The Firmware Hub](https://thefirmwarehub.com/)).
2. Flash using **M-Flasher** (`FLASH FIRMWARE` only — **NEVER** use `FLASH BOOTLOADER`) or Web MIDI OTA.
3. **Storage & Compatibility Notice:** Skrewell-FM1 uses its own **`SKRW` (`0x57524B53`)** save format in flash and **does not read stock V15 or other firmwares' projects or samples**.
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

# 2. Compile firmware + update loader + anti-brick checks -> build/skrewell-fm1.fwsc (FM-1_757100)
python tools\build_fw.py --release 1.0.0

# 3. Run all 8 JavaScript DSP & Groovebox regression suites
node tools\test_dsp.mjs
```

---

## Credits & License

- **Skrewell-FM1 (`GPL-3.0-only`):** Copyright (C) 2026 **GoM (T-Brothers)**. Inspired by Reaktor *Skrewell / TG-8H* and the open-hardware reverse-engineering analysis from `forsitan-modulare/Scrupea`.
- **Platform & Hardware Layer:** Built on [**Dinghy**](https://github.com/zvenson/dinghy) by zvenson, [**Felucca**](https://github.com/hugelton/Felucca) by Leo Kuroshita (`@kurogedelic` / Hügelton Instruments), and [**SLOOP**](https://github.com/isod89/sloop-fm1) (`isod89`). See [LICENSING.md](LICENSING.md) and [LICENSE](LICENSE) for full copyright and `GPL-3.0-only` terms.
