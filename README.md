# PS2Droid v2.0 · Emulador Dual-Core de PlayStation 2 para Android

Emulador de **PlayStation 2** de doble motor en una sola aplicación Android (`minSdk 26`, `targetSdk 35`, `arm64-v8a` + `x86_64`), con soporte tanto para **juegos comerciales reales** (`.iso`, `.cso`, `.chd`, `.isz`, `.zip`) como para **aprendizaje e inspección de hardware PS2**:

1. **Modo Juego Real (`Play!` Core, licencia BSD · `playcore/`, `libPlay.so`):**
   - Integración de [`jpd002/Play-`](https://github.com/jpd002/Play-) con **BIOS HLE integrada** (no necesitas BIOS externa para arrancar juegos comerciales), JIT ARM64/x86_64, RPC IOP/CDVD completos, **OpenGL ES 3.0** + **Vulkan**, resolución interna escalable (**1x / 2x / 3x**), Widescreen 16:9, Save/Load States y audio **OpenSL ES**.
2. **Modo Educativo (`PS2Droid Edu Core`, C++20 desde cero · `core/`, `libps2droid.so`):**
   - Emotion Engine **MIPS R5900** (MMI 128-bit, COP1 FPU, COP2 VU0, syscalls HLE), **VU1 microcódigo VLIW 64-bit** (`MPG` `0x4A` + `MSCAL`/`MSCNT` + bucles `IBNE` + `XGKICK`), **VIF1 + DMAC** (Ch1 `VIF1`, Ch2 `GIF`, Ch5 `SIF0`, Ch6 `SIF1`), rasterizador 3D **GS NEON + Z-Buffer** multihilo (`1T..4T` determinista), **IOP R3000A**, **SPU2 48 voces** por **AAudio**, **Demo 3D interactiva** y desensamblador/stepper por ciclo.

## Subsistemas implementados

| Subsistema | Archivo | Descripción |
|---|---|---|
| **Módulo `:playcore` (Juegos reales)** | `playcore/`, `third_party/Play/` | Wrapper Kotlin/JNI [`PlayEngineController`](playcore/src/main/java/com/virtualapplications/play/PlayEngineController.kt), streaming directo `content://` sin copiar ISOs gigantes, `GameConfig.xml` integrado, OpenGL ES 3.0 / Vulkan. |
| **Bus de Memoria EE** | `core/src/bus.cpp` | 32 MB Main RAM (`KSEG0`/`KSEG1`), *fast-path* `fetch32_fast`, 16 KB Scratchpad, 4 MB BIOS ROM, Timers, INTC, VIF1/GIF/DMAC/GS/SIF/SPU2 y DualShock 2. |
| **Emotion Engine (MIPS R5900 + COP1 + COP2)** | `core/src/ee.cpp`, `core/src/ee_disasm.cpp` | Intérprete MIPS III con **caché de decodificación directa (4096 entradas)**, FPU **COP1 IEEE-754**, puente **COP2 VU0**, **MMI 128-bit**, syscalls PS2SDK y desensamblador en vivo. |
| **Unidades Vectoriales VU0 / VU1 (NEON + VLIW)** | `core/src/vu.cpp` | `VF00..VF31` en `float32x4_t`, modo macro COP2 y **intérprete microcódigo VU1 64-bit** (Upper float + Lower ALU/ramas con *delay slot*/`LQ`/`SQ`/`LQI`/`SQI`/`XTOP`/`XITOP`/`XGKICK`). |
| **VIF1 + DMAC Ch1/Ch2/Ch5/Ch6** | `core/src/vif.cpp`, `core/src/dmac.cpp` | `MPG` (`0x4A`), `UNPACK V4-32`, `DIRECT`, `MSCAL`/`MSCNT` y canales DMA `VIF1`, `GIF`, `SIF0` (IOP→EE) y `SIF1` (EE→IOP) Normal & Chain. |
| **Graphics Synthesizer 3D (Z-Buffer + NEON)** | `core/src/gs.cpp`, `core/src/gif.cpp` | Z-Buffer de 32 bits (`TEST_1`/`ZBUF_1`), rasterizador incremental Gouraud vectorizado en **ARM64 NEON** (4 px/iteración) + pool de **1 a 4 hilos** bit-exacto. |
| **Audio SPU2 + AAudio / OpenSL ES** | `core/src/spu2.cpp`, `app/src/main/cpp/audio_aaudio.cpp` | Sintetizador de 48 voces @ 48 kHz estéreo, PS-ADPCM y salida de baja latencia en ambos motores. |
| **UI Dual-Core + DualShock 2 + Icono 3D** | `app/src/main/java/com/ps2droid/emu/` | Selector instantáneo `Play! · ISOs` / `Edu · C++20`, controles `L1/L2/R1/R2/D-Pad/△□○✕`, mando Bluetooth/USB (sticks analógicos), perfilado por SoC y firma Release APK v1/v2/v3. |

## Matriz de soporte y optimización por SoC (`arm64-v8a`, `-O3 -march=armv8-a`)

| Familia de SoC | CPU / GPU | Hilos GS (Edu) | Escala Play! | Backend recomendado |
|---|---|---:|---|---|
| **MediaTek Helio G81 / G85 / G88 / G91** | 2× A75 + Mali-G52 MC2 | 1T | 1x Nativa | OpenGL ES 3.0 |
| **MediaTek Helio G96 / G99 / G100 / G200** | 2× A76 + Mali-G57 MC2 | 2T | 1x Nativa | OpenGL ES 3.0 + Bilineal |
| **MediaTek Dimensity 7020 / 7025** | 2× A78 + IMG BXM-8-256 | 2T | 1x Nativa | OpenGL ES 3.0 estable |
| **MediaTek Dimensity 7050 / 7200 / 7300+ / 8xxx / 9xxx** | A78/A715 + Mali-G68/G610/G615 | 4T | 2x HD | GLES 3.0 / Vulkan |
| **Samsung Exynos 1330 / 1380** | A78 + Mali-G68 MP2/MP5 | 2T | 1x Nativa | OpenGL ES 3.0 |
| **Samsung Exynos 1480 / 1580 / 2200 / 2400+** | A78/A720 + Xclipse RDNA | 4T | 2x HD | GLES 3.0 / Vulkan RDNA |
| **Qualcomm Snapdragon 660 / 680 / 685 / 695** | Kryo + Adreno 610/619 | 2T | 1x Nativa | OpenGL ES 3.0 |
| **Qualcomm Snapdragon 6 Gen 1/3/4 · Serie 7 & 8** | Kryo A78/A720 + Adreno 710+ | 4T | 2x HD | GLES 3.0 / Vulkan |

## Compilación y Verificación

```bash
# Tests unitarios C++20 del núcleo educativo (EE, VU0, VU1 VLIW, Z-Buffer, SPU2, IOP, SIF0/SIF1, ISO9660)
cmake -S core -B core/build-host -GNinja -DPS2CORE_BUILD_TESTS=ON
cmake --build core/build-host
ctest --test-dir core/build-host --output-on-failure

# APK Release Dual-Core firmado (libPlay.so + libps2droid.so)
gradle assembleRelease --no-daemon
```
