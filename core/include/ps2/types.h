#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ps2 {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s8  = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;

// 128-bit quadword used across Emotion Engine GPRs, DMAC, and GIF transfers.
struct alignas(16) u128 {
    u64 lo = 0;
    u64 hi = 0;

    constexpr u128() = default;
    constexpr u128(u64 low, u64 high = 0) : lo(low), hi(high) {}

    u32 word(int idx) const {
        switch (idx & 3) {
            case 0: return static_cast<u32>(lo & 0xFFFFFFFFULL);
            case 1: return static_cast<u32>(lo >> 32);
            case 2: return static_cast<u32>(hi & 0xFFFFFFFFULL);
            default: return static_cast<u32>(hi >> 32);
        }
    }

    void set_word(int idx, u32 value) {
        switch (idx & 3) {
            case 0: lo = (lo & 0xFFFFFFFF00000000ULL) | value; break;
            case 1: lo = (lo & 0x00000000FFFFFFFFULL) | (static_cast<u64>(value) << 32); break;
            case 2: hi = (hi & 0xFFFFFFFF00000000ULL) | value; break;
            default: hi = (hi & 0x00000000FFFFFFFFULL) | (static_cast<u64>(value) << 32); break;
        }
    }
};

// Emotion Engine 128-bit General Purpose Register.
union GPR {
    u128 q;
    u64  ud[2];
    s64  sd[2];
    u32  uw[4];
    s32  sw[4];
    u16  uh[8];
    s16  sh[8];
    u8   ub[16];
    s8   sb[16];

    GPR() { zero(); }
    void zero() { q = u128(0, 0); }
};

// PlayStation 2 memory sizes and key physical addresses.
constexpr std::size_t EE_RAM_SIZE        = 32 * 1024 * 1024; // 32 MB Main RAM
constexpr std::size_t EE_SCRATCHPAD_SIZE = 16 * 1024;        // 16 KB Scratchpad
constexpr std::size_t BIOS_ROM_SIZE      = 4 * 1024 * 1024;  // 4 MB BIOS ROM
constexpr std::size_t GS_VRAM_SIZE       = 4 * 1024 * 1024;  // 4 MB GS Video RAM

constexpr u32 EE_RESET_VECTOR    = 0xBFC00000u;
constexpr u32 EE_SCRATCHPAD_BASE = 0x70000000u;
constexpr u32 BIOS_PHYS_BASE     = 0x1FC00000u;

// Educational HLE Pad MMIO register (active-high DualShock 2 button bitmask).
constexpr u32 PAD_MMIO_ADDR      = 0x1000F500u;

// DualShock 2 virtual button bitmasks.
namespace PadButton {
    constexpr u32 UP       = 1u << 0;
    constexpr u32 DOWN     = 1u << 1;
    constexpr u32 LEFT     = 1u << 2;
    constexpr u32 RIGHT    = 1u << 3;
    constexpr u32 CROSS    = 1u << 4;
    constexpr u32 CIRCLE   = 1u << 5;
    constexpr u32 SQUARE   = 1u << 6;
    constexpr u32 TRIANGLE = 1u << 7;
    constexpr u32 START    = 1u << 8;
    constexpr u32 SELECT   = 1u << 9;
    constexpr u32 L1       = 1u << 10;
    constexpr u32 R1       = 1u << 11;
}

} // namespace ps2
