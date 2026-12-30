#pragma once

#include "ps2/bus.h"
#include "ps2/types.h"
#include <cstddef>
#include <string>

namespace ps2 {

struct ElfLoadResult {
    bool ok = false;
    u32  entry_point = 0;
    std::size_t bytes_loaded = 0;
    int  segments_loaded = 0;
    std::string error;
};

// Loads a standard 32-bit little-endian MIPS ELF (PS2 homebrew / SLUS executable) into EE RAM.
class ElfLoader {
public:
    static ElfLoadResult load(const u8* data, std::size_t size, Bus& bus);
};

} // namespace ps2
