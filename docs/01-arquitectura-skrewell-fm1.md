# Especificación Técnica y Presupuesto: Skrewell-FM1

> Arquitectura limpia en C inspirada en **Skrewell / TG-8H** (manual de NI Reaktor, análisis público y referencia abierta `forsitan-modulare/Scrupea`), diseñada específicamente para las restricciones del chip **JieLi AC791N (`pi32v2`)** sobre la plataforma **`dinghy`**.

---

## 1. Cómo funciona realmente Skrewell (Resumen arquitectónico)

Skrewell no es un sinte sustractivo ni un FM convencional: es un **banco acoplado de osciladores y peines resonantes con realimentación no lineal**.

### A. Estructura por voz y doble *Lever* (estéreo L/R)
- Cada voz tiene **dos canales idénticos llamados *levers*** (uno alimenta la suma **L** y el otro la **R**).
- Ambos *levers* de una misma voz comparten exactamente los mismos parámetros (frecuencia, amplitud, corte, retardo, feedback), pero **se modulan cruzadamente entre sí y desde el resto del banco**:
  - Cada *lever* lee su modulador FM y AM del *lever* compañero del canal seleccionado (interpolando entre dos voces vecinas según la barra `fm` y `am`).
  - Por eso **L y R suenan vivos, distintos y estéreo natural** aunque no haya panoramización clásica.

### B. Flujo de señal de un *Lever*
```text
 [yPrev de otros levers] ──(selector FM/AM)──► ratio FM: F * fm^m   y   AM: A * (1 + am * M)
                                                        │
                                                        ▼
                                            Oscilador (Pulso / Parabólico)
                                                        │
                                                        ▼
                        ┌──────────────────────►  ( + ) ◄── [Pre: Filtro SVF] (en modo PRE)
                        │                           │
                        │                           ▼
                        │             [Loop: SVF HP -> SVF LP] (en modo LOOP)
                        │                           │
                        │                           ▼
         x feedback ────┤               Línea de retardo afinada (comb / eco)
                        │                           │
                        │                           ▼
                        └─────── Normalizador (Peak -> Clamp[nrm..300] -> Smooth -> Divide)
                                                    │
                                                    └──► Salida y[i] (al mix L/R y matriz yPrev)
```

Puntos clave verificados en la arquitectura:
1. **El retardo va antes del normalizador**, y la salida del normalizador es tanto lo que se escucha como lo que realimenta el bucle (el oscilador nunca se oye en seco, siempre atraviesa el peine/retardo).
2. **El FM es una razón geométrica (`F * fm^m`)**, no FM lineal aditiva: con `fm` en `1..16`, `m ∈ [-1, 1]`, si `fm = 1` no hay modulación; si `fm = 16`, barre ±4 octavas.
3. **El AM llega a modulación en anillo (`A * (1 + am * M)`)**: con `am > 1` (hasta `5`) invierte la fase y genera textura metálica/áspera.
4. **Saturación no lineal en los integradores del filtro (SVF):** un filtro lineal en un bucle con feedback solo oscila ordenadamente o satura; limitar suavemente (`tanh` / soft-clip) los integradores internos del SVF es **donde nace el caos**.
5. **El normalizador:** detector de pico de ataque instantáneo + recorte inferior en **`nrm`** + suavizado + división (`x / env`). Mantiene el bucle acotado a `±1` (así `fbk = 100%` es seguro) sin aplastar los pasajes silenciosos que estén por debajo de `nrm`.

### C. Cuatro topologías (modos)
| Modo | Oscilador | Filtro | Carácter |
|---|---|---|---|
| **LOOP** | Pulso band-limited | SVF HP -> SVF LP **dentro del bucle** | El más agresivo, cambiante y caótico; cada vuelta se filtra y satura de nuevo |
| **PRE** | Pulso band-limited | 1 SVF multimodo (LP↔BP↔HP) **antes del sumador** | Más tonal, tipo peine/eco coloreado |
| **BARE** | Onda parabólica | Sin filtro | El más cálido y redondo; peines puros |
| **FOLD** | Pulso band-limited | Wavefolder (`skr_fold_q14`) + SVF HP -> SVF LP **dentro del bucle** | Armónicos tipo *West-Coast*, timbres metálicos, formantes líquidos y texturas cibernéticas |

### D. Los 4 Macros y el control `Flow`
- **Macros `Pitch`, `Cutoff`, `Delay` (`0..1`, identidad en el centro `0.5`):** aplican una curva *shaper* sobre las barras (`v^4` a la izquierda, `v` en el centro, `v^(1/4)` a la derecha). No transponen linealmente: **comprimen o expanden la dispersión del banco** manteniendo el orden de las barras.
- **Macro `Flow` (el control maestro del caos):** interpola simultáneamente **5 pares de parámetros globales**:
  1. `fm`: `1.0 → 16.0` (o rango musical `2.1 → 12.2`) — profundidad de FM.
  2. `am`: `0.0 → 5.0` (o `2.0 → 4.05`) — profundidad de AM / ring mod.
  3. `res`: `0.95 → 0.30` (o `0.73 → 0.42`) — **la resonancia baja al subir Flow** (al abrir el Q, la ganancia pasa a ser de banda ancha y dispara la bifurcación caótica).
  4. `smt`: `20.0 → 1.0` — multiplicador de inercia/suavizado (izquierda = drones lentos y glides largos; derecha = respuesta nerviosa e instantánea).
  5. `nrm`: `1.0 → 0.01` (o `1.0 → 0.50`) — suelo del normalizador (cuánto levanta las colas silenciosas).

---

## 2. Presupuesto real del hardware M-VAVE FM-1 (`dinghy`)

Datos exactos extraídos de `references/dinghy/firmware/app.ld`, `docs/API.md` y `docs/RULES.md`:

| Recurso | Límite real | Reglas y notas del chip |
|---|---|---|
| **CPU** | JieLi AC791N (`pi32v2`, 32-bit RISC) | **Sin FPU ni `libgcc`.** Todo el DSP en enteros/punto fijo. Prohibida división/módulo de 64 bits (`int64_t` multiplicación sí). Proteger siempre divisores frente a `0`. |
| **Frecuencia audio** | `44,100 Hz`, bloques de `256` frames (`5.8 ms`) | Buffer `int32_t *out` intercalado `L R`, Q15 (`±32767`). |
| **Presupuesto ISR** | `< 2.9 ms` recomendados (< 50% de `5.8 ms`) | Dejar margen para USB y escaneo del panel a 10 kHz (`TIMER5`). Medir siempre en hardware con `fm1_ticks()`. |
| **XIP Flash (código + `const`)** | `0x8DFBC` (~568 KB) | Tablas `const` (`exp2`, `tanh`, `tan`, senos) **no consumen RAM**. |
| **RAM (`.data` + `.bss`)** | `96 KB` (`0x01C08000`) | Estado de voces, acumuladores, estado de UI y variables compartidas con ISR (`volatile`). |
| **POOL (`.pool`)** | `336 KB` (`0x01C20000`) | Buffers grandes: líneas de retardo del motor, FX de retardo/reverb y canvas LCD (`CV_MAX` = 240×64×2 = ~30 KB, o 240×120×2 = ~56 KB). |
| **Stack** | `24 KB` | Prohibido declarar arrays grandes en stack; usar `static`. |
| **Flash de datos** | `settings` (4 KB) + 8× `blob` (4 KB) + 8× `slot` (16 KB) | Usar `STORE_MAGIC` propio (p. ej. `0x57524B53u` `"SKRW"`). Guardar solo cuando esté en silencio (`quiet()`). |
| **Pantalla** | TFT `240 × 240` RGB565 por DMA | Dibujar solo lo que cambia. Usar `LCD_IDLE` para leer MIDI/panel mientras dura el DMA. |

---

## 3. Diseño adaptado: Motor **Skrewell-FM1** en C (punto fijo)

### Decisión de tamaño del banco: **4 voces estéreo = 8 *levers*** (parametrizable)
El Skrewell original usa 8 voces (16 *levers*). En el FM-1 sin FPU, correr 16 bucles con 32 filtros SVF saturantes + 16 divisiones de normalizador + 16 `exp2` por muestra @ 44.1 kHz saturaría fácilmente el margen de `2.9 ms` antes siquiera de añadir efectos.

Con **4 voces estéreo (`4 × 2 = 8` *levers*)**:
- **Conserva al 100% la topología genuina:** doble *lever* L/R, acoplamiento cruzado entre todas las voces, los 4 modos (`LOOP`, `PRE`, `BARE`, `FOLD`), anchura estéreo Mid/Side (`stereo_width`), congelación de bucles (`comb_freeze`), FM geométrica, AM/ring-mod, normalizador con suelo `nrm`, filtros SVF saturantes y el macro `Flow`.
- **Presupuesto de `.pool` (de `344,064 B` / `336 KiB` totales, total usado `326.75 KiB` = `334,592 B` — `9,472 B` libres):**
  - 8 líneas de retardo Skrewell × `8,192` muestras (`int16_t` = ~185.7 ms máx. @ 44.1 kHz): **`128 KiB`**
  - Buffer Live Performance FX (Stutter 1/4–1/32, Freeze, Reverse, Tape-Stop) `2 × 16,384` (`int16_t` ≈ 371 ms estéreo): **`64 KiB`**
  - Stereo Ping-Pong Delay `2 × 16,384` (`int16_t` ≈ 371 ms/canal con interpolación fraccional + slew tipo cinta + sync BPM): **`64 KiB`**
  - Stereo Integer Reverb (4 combs primos + 2 allpass por canal, `10,240 × int16_t`): **`20 KiB`**
  - Stereo Chorus / Flanger interpolado (`2 × 512 × int16_t` + feedback): **`2 KiB`**
  - Canvas LCD DMA de tira única (`240 × 104 × 2` bytes): **`48.75 KiB` (`49,920 B`)**
  - **Total `.pool`:** `326.75 KiB` (`334,592 B`) de `336 KiB` (`344,064 B`) disponibles (**`0 B` adicionales en `.pool` para Drum Kit y Companion Synths**).
- **Presupuesto de Imagen Flash y RAM verificados en compilación (`pi32v2`):**
  - **Flash (`image`):** `128,308 B / 581,564 B` (~77.9% libre); `.ram_text`: `916` instrucciones, 0 llamadas externas; paquete `build/skrewell-fm1.fwsc`: `612,280 B` (`FM-1_960`).
  - **RAM (`.data` + `.bss`):** `40,512 B / 98,304 B` (~58.8% libre), incluyendo motor de 4 pistas, 6 kits de batería con 5 FX en directo, sintetizadores PolyBLEP (`Bass` + `Lead`) con 5 FX en directo, secuencia de 64 pasos, 8 escenas en RAM y buzones *lock-free* (`req_drum`, `req_bass`, `req_lead`, `pend_preset`, `trig_env_req`).
- **Presupuesto de CPU + Guardia Anti-Glitch de 2 etapas:**
  - Suavizado, curvas *shaper*, coeficientes `tan(pi*fc/fs)` y tiempos del normalizador calculados **1 vez cada bloque de 32 muestras** (solo ~1,378 veces/seg en lugar de 44,100).
  - **Antialiasing entero y filtros refinados:** sierra PolyBLEP en enteros (`syn_poly_saw_q15`), filtro Chamberlin 2 polos resonante en Bass y Lead (amortiguación inversa `b_damp_q15` / `l_damp_q15` + Live FX `OPEN/ACID/OCT+1/DRIVE/ECHO`), filtro pasa-banda real (~1.3 kHz LP→HP) sin división `%` en Clap + Live Drum FX (`FILL/RATCHET/GRIT/NO-KICK/SLAM`), *sidechain ducking* disparado por Kick, y *Master Bus Glue* de rodilla parabólica C1 sin offset DC.
  - **Envolventes con *early-exit* en silencio:** las 6 voces de batería y los 2 sintetizadores acompañantes saltan el cálculo por muestra si su envolvente está a cero.
  - **Guardia de ISR con histéresis y auto-recuperación (`fm1_ticks()`):** bloques consecutivos > `4,800 µs` omiten temporalmente la Reverb (cooldown 64 bloques) y > `5,200 µs` omiten temporalmente el Lead (cooldown 64 bloques), evitando bloqueos permanentes tras un pico aislado de pantalla o MIDI.
  - **Bloqueo DC (DC blocker)** por canal L y R en Q15/Q24 a la salida + *Master Bus Glue* antes de entregar a `app_audio()`.

---

## 4. Mapeo al hardware del M-VAVE FM-1 (Controles + Pantalla 240×240)

### Controles físicos (`dinghy` API — 14 botones + 7 encoders + 27 teclas Blancas/Negras · **33 sub-páginas contextuales**: `{4, 3, 6, 3, 5, 4, 5, 3}`)
Cada botón de sección (`HOME`, `EDIT`, `FX`, `LFO`, `ENV`, `ARP`, `SEQ`, `GLO`) tiene múltiples sub-páginas que se ciclan pulsando de nuevo el mismo botón o girando `ENC_SELECT` (`HOME`, `EDIT` y `FX` actúan al soltar si no hubo combo con teclas para no robar la página activa):

| Control físico | Sub-páginas y función en **Skrewell-FM1 Masterpiece** |
|---|---|
| **`ENC_KNOB1..4`** | Edita en directo los **4 parámetros** de la sub-página activa (en pantalla completa: `Pitch`, `Cutoff`, `Delay`, `Flow` con HUD auto-ocultable) |
| **`ENC_ALGORITHM`** | Cambia la topología (**LOOP** / **PRE** / **BARE** / **FOLD**) |
| **`ENC_SELECT`** | Cicla sub-páginas, **5 modos en Visualizador Pantalla Completa**, barra en `EDIT`, **Pad/Lane (`BD..PC`) con audición** en `ARP 2..4`, paso en `SEQ 1..4` o Track objetivo en `SEQ 5/5` |
| **`ENC_PRESETS`** | Cambia entre **24 presets de fábrica** (`1: STAGNUM` .. `24: OMEGA`) vía `pend_preset` *lock-free* |
| **`BTN_HOME`** *(4 sub-págs)* | `1: PERFORM` (`SEL` = **Visualizador Pantalla Completa**) · `2: 4-TRACK MIXER` (**escenario `4-TRACK MIXER`**, `W1-4`=Mute, `B1-4`=Solo, `W5`=All On, `W6`=Fill, `W7`=Comb Freeze, `W8`=Fullscreen) · `3: MASTER & PKEY` (`Sidechain`, `Master Glue`, `Width`, `PKEY`) · `4: MORPH & DRIFT` · **Atajo global `HOME + W1-4`:** Quick-Mute desde cualquier pantalla · **`HOME + W7`:** Fullscreen · **Mantener >350 ms:** Ayuda de **3 páginas** |
| **`BTN_EDIT`** *(3 sub-págs)* | `1: BARS 8x4` · `2: VOICE MUTES` (`EDIT + K1-4` sin robar página) · `3: TOPO/TRNS/MAST/DRFT` |
| **`BTN_FX`** *(6 sub-págs)* | `1: DRIVE/FOLD/CRUSH/TILT` · `2: DELAY` · `3: REVERB` · `4: CHORUS/SHIM` · `5: GATE/PAN/ROUTING` (`D>FX`, `S>FX`) · `6: SYNC, FLANGE & GLUE` · **`FX + K1..12`:** Live FX directos sin cambiar de página |
| **`BTN_LFO`** *(3 sub-págs)* | `1: LFO 1` · `2: LFO 2` · `3: GROOVE MOD` (`Prob%`, `Swing`, `PatLen`, `BankFollow`) |
| **`BTN_ENV`** *(5 sub-págs)* | `1: SKRW MODE/ADSR` · `2: SUS/->FL/TRIG/SURG` · `3: BASS SYNTH` y `4: LEAD CHORD` (escenarios `TR3 BASS`/`TR4 LEAD`, **Blancas `W1-16` = 16 grados consecutivos de la escala**, **Negras `B1-5` = Onda**, **`B6` = Accent/Chord Lock**, **Negras `B7-11` = Live Synth FX `OPEN/ACID/OCT+1/DRIVE/ECHO`**) · `5: SYNTH MIX & DECAY` (`B.LV`, `L.LV`, `B.DEC`, `L.REL`) |
| **`BTN_ARP`** *(4 sub-págs)* | `1: CHAOS ARP & SCALE` · `2..4: DRUM KIT / MIX / TONE` (**escenario `DRUM PADS`**, **Negras `B1-6` = elegir sonido `BD..PC`**, **Negras `B7-11` = Live Drum FX `FILL32/RATCHET/GRIT/NOKICK/SLAM`**, **Blancas `W1-6` = Hit, `W7-12` = Accent, `W13` = Mute, `W14` = Solo/Unmute, `W15` = Next Kit, `W16` = Gen Beat**) |
| **`BTN_SEQ`** *(5 sub-págs)* | `1..4: PIANO ROLLS SKRW/DRUM/BASS/LEAD` (**Blancas `W1-16` = activar/audicionar pasos del banco `A..D`**; en **`SEQ 2/5` Piano Roll 6×16**, **`B1-6` = elegir pista `BD..PC`** y **`B7-11` = Live Drum FX**; en `SKRW/BASS/LEAD`, **`B1-4` = Pitch `-1/+1/-12/+12`**, **`B5-6` = Accent/Slide/Chord/Stutter/Wave**, **`B7-11` = Live Synth FX**) · `5: SEQ TOOLS` (**`W1`=Gen, `W2`=Copy Bank `A..D`, `W3`=Clear, `W4`=Live Overdub, `B1-5`=TRK**) |
| **`BTN_GLO`** *(3 sub-págs)* | `1: TEMPO & MIDI CLOCK` (`BPM`, `MIDI Ch`, **`Sync INT/AUTO/EXT`** vía `kit_clock.h`, `PatLen`, `REC`=Tap Tempo) · `2: UI & INTRO` (5 Visualizadores + 5 Temas + `PKEY` + `BankFollow`, `REC`=Intro) · `3: FLASH & SCENES` (Slot `0..7`, `SKR_SAVE_VER=4`) |
| **`BTN_PLAY`** | **PLAY / STOP** inmediato desde el **Paso 0** (`skr_mod_start_seq`), o sincronizado al reloj MIDI externo cuando `SYNC=AUTO/EXT` |
| **`BTN_REC`** | Según vista: **Live Overdub** (Drum/Bass/Lead/Tools), **Gen Track** (Seq 1..4), **Tap Tempo** (Glo 1), **Replay Intro** (Glo 2), **Morph/Random** |
| **`BTN_SEL`** | En **`HOME 1/4`**: **Activa / Sale del Visualizador a Pantalla Completa** · Audición en `ARP 2..4` / `ENV 3..4` / `SEQ 2/5` · Cicla `TRK` en `SEQ 5/5` · Chord Latch en `ARP1` · Load Flash en `GLO3` · **`SEL + K1..8`:** Cargar RAM Scene |
| **`BTN_SAVE`** | **Toque:** Guarda estado completo (`SKR_SAVE_VER=4`) en Flash · **`SAVE + K1..8`:** Guardar RAM Scene |
| **MIDI CC In** | `CC 74`=Cutoff, `71/16`=Flow, `73/17`=Pitch, `72/18`=Delay, `19`=BassCut, `20`=LeadCut, `21`=DrumLvl, `22`=Sidechain, `23`=MasterGlue, `24`=CombFreeze, `91`=RevMix, `93`=ChorusMix, `94`=DelayMix |
| **`BTN_OCT_DOWN` / `BTN_OCT_UP`** | En `SEQ`: Banco **A / B / C / D** (desactiva auto-`BankFollow` para no saltar atrás) · En otras vistas: octava (`F3..G5`) · **`OCT-` al encender:** **USB RESCUE** (`FM-1_000`) |

### Pantalla TFT `240 × 240` (**Intro Hexágono Carmesí `T-BROTHERS × GoM` + UI Boutique + Visualizador Pantalla Completa 0 B extra `.pool`**)
1. **Intro animada minimalista (~5.2 s en pantalla completa `240×240`, replayable desde `GLO 2/3` o `★ INTRO GoM` en web, salto seguro tras 0.8 s):**
   - **Fase 1 (0–1.4 s):** Génesis de hexágono rojo carmesí con rotación suave + entrada centrada de **`T-BROTHERS / PRESENTS`**.
   - **Fase 2 (1.4–2.6 s):** El hexágono abre su abertura, **`T-BROTHERS`** sube a la corona superior y un obturador horizontal descubre **`GoM`** (con núcleo hexagonal carmesí) + **`S K R E W E L L`**.
   - **Fase 3 y 4 (2.6–5.2 s):** Composición limpia de reposo (~1.85 s legibles) con trazado luminoso recorriendo los lados del hexágono, subtítulo **`FM-1 WORKSTATION`**, barra de carga carmesí y fundido suave a negro.
2. **Modo Pantalla Completa (`SEL` en `HOME 1/4` o `HOME + W7`):** 3 tiras DMA de `240×80` sin memoria `.pool` adicional; cabecera delgada (`GoM`, preset, topología, modo de visualizador y LEDs `S/D/B/L`), canvas reactivo completo `240×222` (`XY`, `VEC`, `SCP`, `SPC` 12 bandas, `RDR` con pulso de bombo) y barra HUD inferior auto-ocultable (1.6 s) con los 4 macros al girar perillas.
3. **Vista estándar (`32 + 104 + 104` sin huecos):** Cabecera `240×32`, escenario contextual (`XY`/`VEC`/`SCP`/`SPEC`/`RADAR`, **`4-TRACK MIXER`**, **`DRUM PADS`**, **`TR3 BASS`/`TR4 LEAD`**, barras `8×4`, **Piano Roll `DRUM 6×16`**, **Piano Roll melódico** con ligaduras Slide/Acordes y **`SEQ TOOLS`**) y *dock* inferior de 4 tarjetas biseladas con barras LED escaladas al rango real.

---

## 5. Hoja de ruta de desarrollo (Fases 2 a 5)

- **Fase 2 — Prototipo DSP en C portátil + Banco de pruebas en PC/Navegador:**
  - Implementar `src/skrewell_dsp.h/.c` en C limpio (sin dependencias de hardware, en punto fijo idéntico al que irá al chip) + un simulador interactivo en navegador (WebAudio / WebAssembly o Python/Node) para que puedas mover `Flow`, cambiar topologías (`LOOP`/`PRE`/`BARE`), mover los 4 macros y **escuchar cómo suena antes de tocar el aparato**.
- **Fase 3 — Entorno `pi32v2` en Windows + Compilación mínima de `dinghy`:**
  - Configurar JieLi Windows Toolchain 2.5.3 (o Docker si hiciese falta), compilar un primer `.fwsc` mínimo y verificarlo en **`fm1-emu`** antes de hacer una prueba segura en tu FM-1 (previa verificación de tu backup de 1 MiB en M-Flasher).
- **Fase 4 — Integración en `dinghy` + UI 240×240 + Controles + Presets:**
  - Conectar el motor a `app_audio()`, mapear encoders/teclas/MIDI/LEDs, guardar presets en `blob_*` y medir el tiempo real de ISR con `fm1_ticks()`.
- **Fase 5 — Efectos adicionales (de uno en uno, midiendo CPU tras cada uno):**
  1. Saturador / Wavefolder estéreo de salida.
  2. Stereo Ping-Pong Delay (usando `.pool`).
  3. Chorus / Phaser ligero.
  4. Reverb tipo *Freeverb/Dattorro* compacta en enteros (si queda presupuesto de `< 2.9 ms` y `.pool`).

