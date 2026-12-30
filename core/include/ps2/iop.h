#pragma once

#include "ps2/sif.h"
#include "ps2/spu2.h"
#include "ps2/types.h"
#include <array>
#include <cstddef>
#include <vector>

namespace ps2 {

// PlayStation 2 I/O Processor (IOP — MIPS R3000A @ 36.864 MHz, 2 MB RAM).
// Handles I/O, SIF mailbox communication with Emotion Engine, and SPU2 register routing.
class IOP {
public:
    static constexpr std::size_t IOP_RAM_SIZE = 2 * 1024 * 1024; // 2 MB

    IOP(SIF& sif, SPU2& spu2);

    void reset();
    void load_program(u32 addr, const u32* words, std::size_t count);

    u32 step();
    void run_steps(u32 count);

    u32 read32(u32 vaddr) const;
    void write32(u32 vaddr, u32 value);

    u32 pc() const { return pc_; }
    void set_pc(u32 addr) {
        pc_ = addr;
        branch_pending_ = false;
        branch_target_ = 0;
    }

    u32 gpr(int idx) const { return gpr_[idx & 31]; }
    u64 instructions_executed() const { return instructions_executed_; }
    bool is_halted() const { return halted_; }
    void set_halted(bool h) { halted_ = h; }

    u8* ram_data() { return ram_.data(); }
    const u8* ram_data() const { return ram_.data(); }

    struct CpuState {
        std::array<u32, 32> gpr{};
        u32 pc = 0;
        u32 hi = 0;
        u32 lo = 0;
        bool branch_pending = false;
        u32 branch_target = 0;
        bool halted = false;
        u64 instructions_executed = 0;
    };
    CpuState save_cpu_state() const;
    void load_cpu_state(const CpuState& st);

private:
    SIF& sif_;
    SPU2& spu2_;

    std::vector<u8> ram_;
    std::array<u32, 32> gpr_{};
    u32 pc_ = 0;
    u32 hi_ = 0;
    u32 lo_ = 0;
    bool branch_pending_ = false;
    u32  branch_target_ = 0;
    bool halted_ = true; // Idle until a program/BIOS starts IOP
    u64  instructions_executed_ = 0;
};

} // namespace ps2
