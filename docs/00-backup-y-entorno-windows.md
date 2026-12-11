# Guía de Backup, Verificación de V15 y Entorno en Windows

> Documento verificado a partir de `references/mvave-fm1`, `references/fm1_open` y `references/dinghy`.

---

## 1. Regla de oro antes de tocar nada

La memoria flash interna del **M-VAVE FM-1** es de **1 MiB** (`1,048,576` bytes = `0x100000`, chip Puya P25Q80H `0x856014` o UC25HQ80 `0xB36014`).

- **`0x00000 – 0x03FFF` (primeros 16 KiB):** zona de arranque (Boot head / SPL `uboot.boot` + `isd_config` con la clave del chip `0x980F`). **NUNCA** debe escribirse ni borrarse. Nunca uses `erasechip`.
- **`0x04000 – 0x92FFF`:** zona de aplicación (`0x8F000` bytes). Aquí vive el firmware oficial V15 y aquí es donde los instaladores escriben nuestro firmware.
- **`0x93000 – 0xFEFFF`:** ajustes, presets de fábrica, datos BT y almacenamiento de usuario.

---

## 2. Cómo comprobar tu backup actual de M-Flasher (y tu versión V15)

Dijiste que ya tienes **M-Flasher** y crees que exportaste un backup, pero no estás seguro. Vamos a verificarlo en 2 minutos:

### A. Verifica el archivo de backup que ya tienes en tu PC
1. Busca el archivo `.bin` que exportaste con M-Flasher.
2. Comprueba su tamaño exacto en propiedades (o en PowerShell con `(Get-Item .\tu_backup.bin).Length`):
   - **Debe medir exactamente `1,048,576` bytes (1 MiB / 1024 KB).**
   - Si mide mucho menos (por ejemplo unos pocos KB o ~4 KB de un banco `.syx`), **NO es un backup completo de la flash**, sino solo presets/bancos DX7.
3. Si no tienes un `.bin` de `1,048,576` bytes, **haz una copia nueva con M-Flasher ("Back up the whole flash")** antes de flashear ningún firmware personalizado:
   - Usa un **cable USB de datos directo al PC** (sin hubs ni docks).
   - Cancela cualquier aviso de Windows que pida *"Formatear disco"* si aparece la unidad `WL82 UBOOT1.00`.
   - Guarda el dump de 1 MiB en un sitio seguro (fuera del repositorio público, ya que contiene tus proyectos/ajustes/datos BT).

### B. Comprueba si tu FM-1 está en el firmware oficial V15
Tienes tres formas sencillas (todas de solo lectura, no modifican nada):
1. **Desde M-Flasher** o desde la web oficial de M-VAVE / workbench (`https://open.m-vave.com/fm1-workbench`) en Chrome o Edge (con permiso Web MIDI + SysEx).
2. **En Python en Windows** (usando el instalador de `dinghy` en modo consulta `--info`):
   - El FM-1 responde al handshake SysEx `F0 00 32 45 00 00 00 40 7F F7` con su cadena de identidad:
   - **`FM-1_015`** = firmware oficial de fábrica **V15**.
3. **Respaldo oficial V15 ya disponible aquí:** en `references/fm1_open/sdk/firmware/FM-1_015.fwsc` viene incluida la imagen `.fwsc` oficial de recuperación a V15 (SHA-256 `db1642b2b6fa5c2cccb11ffd13878068bb28601678d3644049f99dc40e7edb8a`), compatible con los instaladores web y con M-Flasher.

---

## 3. Cómo volver a V15 si algo falla (Recuperación)

1. **Rescate por botón (si el firmware llega a arrancar o entra en boot-guard):**
   - Apaga el FM-1, mantén pulsado **`OCT-`** y enciéndelo. Entra en modo USB Rescue (`<APP_NAME> USB RESCUE`, sin audio, solo actualizador).
   - Además, el `bootguard` de `dinghy` entra automáticamente en USB Rescue si un firmware falla al arrancar **2 veces seguidas**.
2. **Modo Mask-ROM (`WL82 UBOOT1.00`, USB `4C4A:8057`):**
   - Puedes entrar desde software con el SysEx `F0 22 24 35 7D F7` (o dejando un firmware colgado ~2 min para que salte el watchdog / 3 ciclos rápidos de encendido).
   - Desde **M-Flasher** en Windows (o `MvaveFM1Unbricker` en Linux) puedes restaurar la región de firmware (`0x4000 – 0x92FFF`) usando el `.fwsc` oficial V15 o tu dump de 1 MiB, **sin tocar nunca por debajo de `0x4000`**.
3. **Nunca flashees un firmware custom encima de otro firmware custom distinto** sin pasar antes por V15 oficial (o `TransitFM1`), y si un firmware deja corruptos los ajustes en flash, al volver a V15 ejecuta **System > Reset Patches**.

---

## 4. Compilación en Windows x64: realidad técnica y opciones

Al inspeccionar los repositorios reales (`references/fm1_open` y `references/dinghy`), esta es la situación exacta en **Windows x64** sin usar Ubuntu:

| Herramienta en tu PC ahora mismo | Estado |
|---|---|
| `git` (`C:\Program Files\Git\cmd\git.exe`) | Instalado |
| `python` (`C:\Python313\python.exe`) | Instalado |
| `node` (`C:\Program Files\nodejs\node.exe`) | Instalado |
| `gcc` / `clang` / `make` (para compilar pruebas en PC) | No instalado |
| `docker` / `podman` | No instalado |
| Compilador JieLi `pi32v2` | No instalado |

### ¿Qué diferencia hay entre `fm1_open` y `dinghy` en Windows?

1. **`m-vave/fm1_open` (SDK oficial de M-VAVE):**
   - Se compila **100% nativo en Windows x64** con PowerShell (`sdk/Build.ps1`) y el **Toolchain Windows 2.5.3 de JieLi** (`https://jl-update.oss-cn-shenzhen.aliyuncs.com/2.5.3.exe`), que incluye `clang.exe` (PI32v2 clang 4.0.1), `pi32v2-ld.exe`, `llvm-objcopy.exe`, `llvm-nm.exe` y `LLVMgold.dll` en `C:\JL\pi32\bin`.
2. **`zvenson/dinghy` (base recomendada para nuestro sinte):**
   - Su script `tools/build.py` está escrito en **Python puro** (lo cual funciona en Windows), pero **por defecto busca el toolchain Linux de JieLi** (`pi32v2/bin/clang`, `pi32v2/bin/ld`, `common/bin/objcopy`, `common/bin/objdump`) o delega en **Docker** (`linux/amd64`) cuando detecta Windows/macOS.
   - También necesita 3 archivos del SDK `AC79NN_SDK_V1.2.1_2023-12-13` (`uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`). Nota: `cfg_tool.bin` ya coincide bit a bit en `references/fm1_open/sdk/tools/pack/cfg_tool.bin` (SHA-256 `27657995...`), mientras que `uboot.boot` y `eq_cfg_hw.bin` se descargan del SDK AC79.

### Nuestras 2 vías en Windows (sin instalar Ubuntu)

- **Vía 1 — Windows 100% nativo (adaptando `build.py` al Toolchain JieLi Windows 2.5.3):**
  - Instalar **JieLi Windows Toolchain 2.5.3** (`2.5.3.exe` -> `C:\JL\pi32`).
  - Comprobar qué utilidades trae `C:\JL\pi32\bin` (sabemos por `fm1_open/sdk/manifest.json` que trae `clang.exe`, `pi32v2-ld.exe`, `llvm-objcopy.exe`, `llvm-nm.exe`, `LLVMgold.dll`) y adaptar las llamadas de `tools/build.py` para invocar los `.exe` nativos en Windows y verificar que el ELF/binario resultante pasa las comprobaciones de `dinghy`.
  - Para probar el modo host (`tests/host.c` -> WAV + PNG) en Windows nativo o escuchar el motor DSP al instante: podemos compilar el prototipo DSP con un compilador C ligero de Windows (p. ej. `w64devkit` / `llvm-mingw` / `zig cc`) **o** directamente en navegador con **WebAudio / WebAssembly** (y ya tienes `node.exe` y `python.exe`).
- **Vía 2 — Respaldo automático con Docker Desktop en Windows (cero adaptaciones de linker):**
  - Si alguna comprobación de `dinghy` requiriera exactamente `common/bin/objdump` o el `ld` Linux de JieLi, `dinghy` ya trae soporte nativo para ejecutarse en contenedor desde Windows (`JIELI_DOCKER=1`) usando Docker Desktop sin que tengas que instalar ni gestionar Ubuntu.

**Plan práctico:** En la **Fase 2** escribiremos el motor DSP en C portátil (`float`/punto fijo verificable en PC y navegador en vivo, **sin depender aún del compilador `pi32v2`**) para que lo escuches y ajustes antes de compilar el `.fwsc`. En la **Fase 3** instalaremos el toolchain Windows 2.5.3 (o Docker si hiciese falta) para empaquetar el primer `.fwsc` y probarlo primero en el emulador `fm1-emu`.

