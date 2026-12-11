# Guía paso a paso para publicar Skrewell-FM1 en GitHub y The Firmware Hub

## ¿Necesitas una página web aparte?
**No.** No hace falta pagar dominio ni crear una web externa.
1. **GitHub** aloja el código fuente, las imágenes, el archivo `fmhub.json` y el binario `.fwsc` (en *Releases*).
2. **GitHub Pages (gratis)** puede servir directamente la carpeta `web/` (tu simulador en el navegador) y `docs/cheatsheet.html` desde tu mismo repositorio (`https://gomsamurai.github.io/skrewell-fm1/...`).
3. **The Firmware Hub** lee automáticamente tu repositorio de GitHub (`fmhub.json`, `LICENSE`, releases) cada 3 horas y muestra tu tarjeta + instalador web en 1 clic.

---

## Paso 0 (OBLIGATORIO antes de enviar el formulario): Probar `FM-1_757100` en el FM-1 real
Durante la comprobación en The Firmware Hub vimos que la identidad anterior (`FM-1_960`) ya estaba ocupada por otro firmware (`SID-1`).
- Hemos cambiado la identidad oficial de **Skrewell-FM1 v1.0.0** a **`FM-1_757100`** (totalmente libre en el registro de The Firmware Hub) y recompilado `build/skrewell-fm1.fwsc`.
- **Antes de enviar el formulario en The Firmware Hub:**
  1. Flashea el nuevo `build/skrewell-fm1.fwsc` en tu FM-1 real (desde V15 o desde otro firmware usando M-Flasher → **FLASH FIRMWARE**).
  2. Comprueba que arranca, suena, guarda/carga y que puedes salir de él flasheando V15 u otro firmware de vuelta (el Hub exige haber probado la versión exacta publicada en hardware real).

---

## Paso 1: Subir el repositorio a GitHub (`main`)
Desde `c:\VSCODE\skrewell-fm1` ejecuta:
```powershell
git push -u origin main
```
*(Si ya está subido por mí o te pide login, inicia sesión con tu cuenta `GomSamurai` en la ventana de GitHub Credential Manager).*

---

## Paso 2: Crear el Release `v1.0.0` en GitHub con el `.fwsc`
1. Ve a **https://github.com/GomSamurai/skrewell-fm1/releases/new**
2. **Tag version:** `v1.0.0` (Create new tag `v1.0.0` on publish)
3. **Release title:** `Skrewell-FM1 v1.0.0 (GoM × T-Brothers)`
4. **Descripción sugerida (copia y pega):**
   ```markdown
   ## Skrewell-FM1 v1.0.0 — GoM × T-Brothers Edition

   4-track, 64-step chaotic groovebox for the **M-VAVE FM-1** (`FM-1_757100`), inspired by Reaktor *Skrewell / TG-8H*. 100% algorithmic fixed-point DSP (zero samples).

   ### Highlights
   - **4-Voice / 8-Lever Chaotic Synth** (`LOOP`, `PRE`, `BARE`, `FOLD` topologies) + master `FLOW` macro & 24 factory presets
   - **6-Voice Algorithmic Drum Kit** + **Acid/Sub/Reese Bass** + **3-Osc Chord/Bell/Pluck Lead**
   - **64-Step Piano Rolls (`A–D`)**, live overdub, Euclidean/Chaos pattern generator, momentary **Live Drum & Synth FX** on black keys `B7–B11`
   - **5-Stage FX Rack** (Drive/Fold/Crush, DJ Tilt, Synced Ping-Pong Delay, Chorus/Flanger, Shimmer Reverb, Gate, AutoPan, Sidechain, Glue) + `FX + K1..12` live stutter/drops
   - **Fullscreen 240×240 Reactive Visualizer** (`SEL` on `HOME 1/4` or `HOME + W7`), 5 visualizers, 5 UI themes, Hold-`HOME` help, `T-BROTHERS × GoM` boot intro
   - Dual flash-chip support (`P25Q80` + `UC25HQ80`) & Felucca/Dinghy update loader

   > **Safety:** Always make a Full Flash Backup in M-Flasher before flashing. Use **FLASH FIRMWARE** only (never Flash Bootloader). Hold `OCT-` on power-on for USB Rescue (`FM-1_000`).
   ```
5. **Attach binaries:** arrastra y suelta el archivo `c:\VSCODE\skrewell-fm1\build\skrewell-fm1.fwsc`.
6. Pulsa **Publish release**.

---

## Paso 3: Activar GitHub Pages (Gratis para el simulador web y la chuleta)
1. En tu repo ve a **Settings → Pages**.
2. En **Build and deployment → Source**: `Deploy from a branch`.
3. En **Branch**: selecciona **`main`** y carpeta **`/ (root)`**, y pulsa **Save**.
4. En ~1-2 minutos funcionarán automáticamente estas dos URLs ya configuradas en `fmhub.json`:
   - Simulador (`play`): `https://gomsamurai.github.io/skrewell-fm1/web/`
   - Cheat Sheet (`cheat`): `https://gomsamurai.github.io/skrewell-fm1/docs/cheatsheet.html`

---

## Paso 4: Validar `fmhub.json` en la herramienta oficial del Hub
Antes de enviar, entra en **https://thefirmwarehub.com/kb/#fmhub**, pega `https://github.com/GomSamurai/skrewell-fm1` y verifica que todo sale en verde (tarjeta, texto, imagen `docs/card.png` 240×240, enlaces `play` y `cheat`).

---

## Paso 5: Enviar el formulario en `https://thefirmwarehub.com/submit/`
Rellena el formulario con estos datos exactos:

- **For which device?:** `M-VAVE FM-1`
- **Its source:** `Open source – the source on GitHub`
- **Repository:** `https://github.com/GomSamurai/skrewell-fm1`
- **Name of the firmware:** `Skrewell-FM1`
- **Your name, as it should appear:** `GoM (T-Brothers)`
- **Your address (email):** *(tu correo real — ahí llegará el enlace de confirmación y el código de verificación)*
- **Checkbox:** `[x] I installed this release on a real FM-1, and leaving it again works`
- **How you tested it (copiar/pegar):**
  `Installed build/skrewell-fm1.fwsc (FM-1_757100) via M-Flasher from V15 / custom firmware, verified audio, 4-track 64-step sequencer, live FX, fullscreen visualizer, flash save/load, USB MIDI identity FM-1_757100, and clean rollback back to V15 / another firmware via update loader & OCT- rescue.`
- **Checkbox sounds:** *(Si aparece marcado, el repo tiene 0 archivos de audio y `sounds` omitido en `fmhub.json` porque todo es síntesis algorítmica 100% propia).*
- **Anything Sven should know (copiar/pegar):**
  `Built on Dinghy / Felucca (GPL-3.0-only) with unique identity FM-1_757100 and dual flash chip support (0x856014 + 0xB36014). 100% original algorithmic fixed-point C DSP inspired by Reaktor Skrewell — zero samples, zero ROMs, zero Native Instruments assets. Includes browser WebAudio simulator and cheat sheet on GitHub Pages.`

---

## Paso 6: Verificación por correo (`verify`)
1. Abre el **enlace de confirmación** del correo que te enviará The Firmware Hub (la revisión no arranca hasta abrirlo).
2. En ese correo / página de estado te darán un código tipo `hub-1a2b3c4d`.
3. Abre `fmhub.json`, añade la línea `"verify": "hub-xxxxxxxx"` (respetando la coma anterior), haz commit y push:
   ```powershell
   git add fmhub.json
   git commit -m "Add Firmware Hub verification code"
   git push
   ```
4. Pulsa **"Check again"** en la página de estado. Cuando pase la revisión automática y el visto bueno de Sven, ¡tu firmware aparecerá publicado en **The Firmware Hub** y tu nombre en el **Wall of Creators**!
