#pragma once

#include "ps2/bus.h"
#include "ps2/types.h"
#include "ps2/vu.h"
#include <array>
#include <functional>
#include <string>

namespace ps2 {

// Emotion Engine (MIPS R5900) interpreter.
// Implements MIPS III core instructions, COP1 FPU (IEEE-754 + ACC), COP2 VU0 macro mode,
// R5900 128-bit MMI SIMD subset, accurate branch delay slots, COP0, and HLE BIOS syscalls.
class EmotionEngine {
public:
    using LogCallback = std::function<void(const std::string&)>;

    EmotionEngine(Bus& bus, VectorUnit& vu0);

    void reset(u32 start_pc = EE_RESET_VECTOR);

    // Execute a single instruction (returns cycles consumed).
    u32 step();

    // Fast batched execution loop (stops early on VSync syscall or halt).
    u32 run_batch(u32 max_steps);

    // Register accessors
    u32 pc() const { return pc_; }
    void set_pc(u32 addr) {
        pc_ = addr;
        branch_pending_ = false;
        branch_target_ = 0;
    }

    GPR& gpr(int idx) { return gpr_[idx & 31]; }
    const GPR& gpr(int idx) const { return gpr_[idx & 31]; }

    float fpr(int idx) const { return fpr_[idx & 31]; }
    void  set_fpr(int idx, float v) { fpr_[idx & 31] = v; }
    float fpu_acc() const { return fpu_acc_; }
    u32   fcr31() const { return fcr31_; }

    u64 hi() const { return hi_; }
    u64 lo() const { return lo_; }
    u64 hi1() const { return hi1_; }
    u64 lo1() const { return lo1_; }
    u32 cop0(int idx) const { return cop0_[idx & 31]; }

    u64 instructions_executed() const { return instructions_executed_; }
    u64 total_cycles() const { return total_cycles_; }

    bool consume_vsync_request() {
        bool v = vsync_requested_;
        vsync_requested_ = false;
        return v;
    }

    bool is_halted() const { return halted_; }
    void set_halted(bool h) { halted_ = h; }

    void set_log_callback(LogCallback cb) { log_cb_ = std::move(cb); }

    static std::string disassemble(u32 instr, u32 pc);
    static const char* reg_name(int idx);

    struct CpuState {
        std::array<GPR, 32> gpr{};
        std::array<u32, 32> cop0{};
        std::array<float, 32> fpr{};
        float fpu_acc = 0.0f;
        u32 fcr31 = 0;
        u32 pc = EE_RESET_VECTOR;
        u64 hi = 0, lo = 0, hi1 = 0, lo1 = 0;
        bool branch_pending = false;
        u32 branch_target = 0;
        u64 instructions_executed = 0;
        u64 total_cycles = 0;
        bool halted = false;
    };
    CpuState save_cpu_state() const;
    void load_cpu_state(const CpuState& st);

private:
    struct DecodedEntry {
        u32 raw = 0xFFFFFFFFu;
        u8  op = 0, rs = 0, rt = 0;
        u16 imm = 0;
        s64 simm = 0;
        u32 jidx = 0;
    };
    static constexpr std::size_t DECODE_CACHE_SIZE = 4096;

    void execute_special(u32 instr, u32 pc_cur, u32& next_pc);
    void execute_regimm(u32 instr, u32 pc_cur, u32& next_pc);
    void execute_cop0(u32 instr, u32 pc_cur, u32& next_pc);
    void execute_cop1(u32 instr, u32 pc_cur, u32& next_pc);
    void execute_cop2(u32 instr);
    void execute_mmi(u32 instr);
    void execute_mmi0(u32 instr);
    void execute_mmi2(u32 instr);
    void handle_syscall();
    void log_msg(const std::string& msg);

    Bus& bus_;
    VectorUnit& vu0_;

    std::array<GPR, 32> gpr_{};
    std::array<u32, 32> cop0_{};
    std::array<float, 32> fpr_{};
    float fpu_acc_ = 0.0f;
    u32   fcr31_   = 0;

    u32 pc_ = EE_RESET_VECTOR;
    u64 hi_ = 0;
    u64 lo_ = 0;
    u64 hi1_ = 0;
    u64 lo1_ = 0;

    bool branch_pending_ = false;
    u32  branch_target_  = 0;

    u64  instructions_executed_ = 0;
    u64  total_cycles_          = 0;
    bool vsync_requested_       = false;
    bool halted_                = false;

    std::array<DecodedEntry, DECODE_CACHE_SIZE> decode_cache_{};
    LogCallback log_cb_;
};

} // namespace ps2
