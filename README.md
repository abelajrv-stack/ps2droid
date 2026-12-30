# PS2Droid v1.0 · Emulador Educativo Completo de PlayStation 2 para Android

Emulador de **PlayStation 2** escrito desde cero en **C++20 + ARM64 NEON** (núcleo portable) + **Android NDK / JNI / OpenGL ES 3.0 / AAudio / Kotlin / Jetpack Compose**.

## Subsistemas implementados (Fases 1 a 5)

| Subsistema | Archivo | Descripción |
|---|---|---|
| **Bus de Memoria EE** | `core/src/bus.cpp` | 32 MB Main RAM (`KSEG0`/`KSEG1`), *fast-path* `fetch32_fast`, 16 KB Scratchpad, 4 MB BIOS ROM, Timers, INTC, VIF1/GIF/DMAC/GS/SIF/SPU2 y DualShock 2. |
| **Emotion Engine (MIPS R5900 + COP1 + COP2)** | `core/src/ee.cpp`, `core/src/ee_disasm.cpp` | Intérprete MIPS III con **caché de decodificación directa (4096 entradas)**, FPU **COP1 IEEE-754**, puente **COP2 VU0**, **MMI 128-bit** (`PCPYLD`, `PADDW`, `LQ`/`SQ`) y desensamblador en vivo. |
| **Unidades Vectoriales VU0 / VU1 (NEON)** | `core/src/vu.cpp` | 32 registros vectoriales `VF00..VF31` (mapeados 1:1 a `float32x4_t` de ARM64 NEON), `ACC`, `Q`, `VCLIP`, `VMULA`/`VMADD`/`VADD`/`VDIV`/`VFTOI4`, memoria VU1 y `XGKICK`. |
| **VIF1 + DMAC Canal 1 y Canal 2** | `core/src/vif.cpp`, `core/src/dmac.cpp` | Transferencias Normal y Chain en Canal 1 (`VIF1 DIRECT`/`UNPACK`/`MSCAL`) y Canal 2 (`GIF`), incluyendo origen directo en Scratchpad. |
| **Graphics Synthesizer 3D (Z-Buffer + NEON)** | `core/src/gs.cpp`, `core/src/gif.cpp` | Z-Buffer de 32 bits (`TEST_1`/`ZBUF_1`), rasterizador incremental Gouraud vectorizado en **ARM64 NEON** (4 píxeles por iteración con prueba Z) + pool persistente de **1 a 4 hilos** por bandas. |
| **Audio SPU2 (48 voces) + AAudio nativo** | `core/src/spu2.cpp`, `app/src/main/cpp/audio_aaudio.cpp` | Sintetizador de 48 voces @ 48 kHz estéreo, envolventes ADSR, decodificador **PS-ADPCM** hardware y salida nativa Android **AAudio** de baja latencia. |
| **Coprocesador IOP (MIPS R3000A) + SIF** | `core/src/iop.cpp`, `core/include/ps2/sif.h` | 2 MB IOP RAM, intérprete MIPS R3000A en paso sincronizado con EE y registros compartidos `SIF` (`MSCOM`/`SMCOM`/`MSFLAG`/`SMFLAG`). |
| **Lector ISO 9660 + Cargador ELF32 + Save States** | `core/src/iso_reader.cpp`, `core/src/elf_loader.cpp`, `core/src/ps2_system.cpp` | Montaje streaming de discos **`.iso`** (sin cargar GB completos en RAM, leyendo `SYSTEM.CNF`/`BOOT2`), carga de **`.elf`** / BIOS `.bin`, y **Save States** instantáneos comprimidos con RLE-zero (~14 KB para 34 MB de RAM). |
| **Optimización SoC ARM64 + OpenGL ES 3.0 + UI Adaptable** | `app/src/main/cpp/cpu_affinity.cpp`, `app/src/main/java/com/ps2droid/emu/` | Afinación automática a núcleos *big* (`sched_setaffinity`), presentación GPU GLES 3.0 (Bilineal / Nítido / CRT PS2 448i), perfiles para **Helio G81+, Dimensity 7000+, Exynos 1300+, Snapdragon 6+** y modo consola portátil en horizontal. |

## Matriz de soporte y optimización por SoC (`arm64-v8a`, `-O3 -march=armv8-a`)

| Familia de SoC | CPU / GPU | Hilos GS | NEON + Big-Core | Filtro GPU sugerido |
|---|---|---:|---|---|
| **MediaTek Helio G81 / G85 / G88 / G91** | 2× A75 + Mali-G52 MC2 | 1T | Activo | Bilineal GPU |
| **MediaTek Helio G96 / G99 / G100 / G200** | 2× A76 + Mali-G57 MC2 | 2T | Activo | Bilineal GPU |
| **MediaTek Dimensity 7020 / 7025** | 2× A78 + IMG BXM-8-256 | 2T | Activo | Bilineal GPU |
| **MediaTek Dimensity 7050 / 7200 / 7300+ / 8xxx / 9xxx** | A78/A715 + Mali-G68/G610/G615 | 4T | Activo | CRT PS2 448i |
| **Samsung Exynos 1330 / 1380** | A78 + Mali-G68 MP2/MP5 | 2T | Activo | Bilineal GPU |
| **Samsung Exynos 1480 / 1580 / 2200 / 2400+** | A78/A720 + Xclipse RDNA | 4T | Activo | CRT PS2 448i |
| **Qualcomm Snapdragon 660 / 680 / 685 / 695** | Kryo + Adreno 610/619 | 2T | Activo | Bilineal GPU |
| **Qualcomm Snapdragon 6 Gen 1/3/4 · Serie 7 & 8** | Kryo A78/A720 + Adreno 710+ | 4T | Activo | CRT PS2 448i |

## Instalación del APK
El APK final firmado y verificado se genera en:
- `PS2Droid-v1.0.apk` (copia directa de `app/build/outputs/apk/debug/app-debug.apk`, incluye `arm64-v8a` NEON + `x86_64`).
