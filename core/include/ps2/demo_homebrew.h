#pragma once

#include "ps2/types.h"
#include <vector>

namespace ps2 {

// Generates a genuine, self-contained PlayStation 2 ELF32 MIPS R5900 homebrew binary.
// When loaded into EE RAM and executed by our EmotionEngine interpreter, it builds
// real PS2 GIF packets in EE Scratchpad/RAM, kicks DMAC Channel 2 (GIF) transfers,
// animates a Gouraud-shaded rainbow triangle + retro horizon grid, and moves an
// interactive player craft using DualShock 2 pad buttons.
std::vector<u8> build_demo_homebrew_elf();

} // namespace ps2
