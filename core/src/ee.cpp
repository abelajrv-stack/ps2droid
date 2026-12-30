#include "ps2/ee.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace ps2 {

namespace {

inline s64 sign_ext16(u32 imm) {
    return static_cast<s64>(static_cast<s16>(imm & 0xFFFFu));
}

inline s64 sign_ext32(u32 val) {
    return static_cast<s64>(static_cast<s32>(val));
}

inline u32 float_to_bits(float f) {
    u32 u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

inline float bits_to_float(u32 u) {
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

} // namespace

EmotionEngine::EmotionEngine(Bus& bus, VectorUnit& vu0) : bus_(bus), vu0_(vu0) {
    reset(EE_RESET_VECTOR);
}

void EmotionEngine::reset(u32 start_pc) {
    for (auto& r : gpr_) r.zero();
    cop0_.fill(0);
    fpr_.fill(0.0f);
    fpu_acc_ = 0.0f;
    fcr31_   = 0;

    // COP0 PRId = 0x00002E20 (Emotion Engine R5900 rev 2.0)
    cop0_[15] = 0x00002E20u;
    // COP0 Status: BEV = 1, COP0/1/2 usable
    cop0_[12] = 0x70400000u;

    // Default stack pointer in upper EE RAM (top of 32 MB minus 64 KB)
    gpr_[29].ud[0] = 0x01FF0000ULL;

    pc_ = start_pc;
    hi_ = lo_ = hi1_ = lo1_ = 0;
    branch_pending_ = false;
    branch_target_ = 0;
    instructions_executed_ = 0;
    total_cycles_ = 0;
    vsync_requested_ = false;
    halted_ = false;
    for (auto& e : decode_cache_) e.raw = 0xFFFFFFFFu;
}

EmotionEngine::CpuState EmotionEngine::save_cpu_state() const {
    return CpuState{
        gpr_, cop0_, fpr_, fpu_acc_, fcr31_, pc_,
        hi_, lo_, hi1_, lo1_, branch_pending_, branch_target_,
        instructions_executed_, total_cycles_, halted_
    };
}

void EmotionEngine::load_cpu_state(const CpuState& st) {
    gpr_ = st.gpr;
    cop0_ = st.cop0;
    fpr_ = st.fpr;
    fpu_acc_ = st.fpu_acc;
    fcr31_ = st.fcr31;
    pc_ = st.pc;
    hi_ = st.hi;
    lo_ = st.lo;
    hi1_ = st.hi1;
    lo1_ = st.lo1;
    branch_pending_ = st.branch_pending;
    branch_target_ = st.branch_target;
    instructions_executed_ = st.instructions_executed;
    total_cycles_ = st.total_cycles;
    halted_ = st.halted;
    vsync_requested_ = false;
    for (auto& e : decode_cache_) e.raw = 0xFFFFFFFFu;
}

void EmotionEngine::log_msg(const std::string& msg) {
    if (log_cb_) log_cb_(msg);
}

u32 EmotionEngine::run_batch(u32 max_steps) {
    u32 executed = 0;
    while (executed < max_steps && !halted_) {
        step();
        ++executed;
        if (vsync_requested_) break;
    }
    return executed;
}

u32 EmotionEngine::step() {
    if (halted_) return 1;

    const u32 pc_cur = pc_;
    const u32 instr = bus_.fetch32_fast(pc_cur);

    const bool was_branch_pending = branch_pending_;
    const u32  delayed_target     = branch_target_;
    branch_pending_ = false;

    u32 next_pc = was_branch_pending ? delayed_target : (pc_cur + 4u);

    DecodedEntry& ce = decode_cache_[(pc_cur >> 2) & (DECODE_CACHE_SIZE - 1u)];
    if (ce.raw != instr) {
        ce.raw  = instr;
        ce.op   = static_cast<u8>((instr >> 26) & 0x3Fu);
        ce.rs   = static_cast<u8>((instr >> 21) & 0x1Fu);
        ce.rt   = static_cast<u8>((instr >> 16) & 0x1Fu);
        ce.imm  = static_cast<u16>(instr & 0xFFFFu);
        ce.simm = sign_ext16(ce.imm);
        ce.jidx = instr & 0x03FFFFFFu;
    }

    const u32 op   = ce.op;
    const u32 rs   = ce.rs;
    const u32 rt   = ce.rt;
    const u32 imm  = ce.imm;
    const s64 simm = ce.simm;
    const u32 jidx = ce.jidx;

    auto branch_to = [&](s64 offset) {
        branch_pending_ = true;
        branch_target_ = static_cast<u32>(static_cast<s64>(pc_cur + 4u) + (offset << 2));
    };

    switch (op) {
        case 0x00: // SPECIAL
            execute_special(instr, pc_cur, next_pc);
            break;

        case 0x01: // REGIMM
            execute_regimm(instr, pc_cur, next_pc);
            break;

        case 0x02: // J
            branch_pending_ = true;
            branch_target_ = ((pc_cur + 4u) & 0xF0000000u) | (jidx << 2);
            break;

        case 0x03: // JAL
            gpr_[31].sd[0] = sign_ext32(pc_cur + 8u);
            branch_pending_ = true;
            branch_target_ = ((pc_cur + 4u) & 0xF0000000u) | (jidx << 2);
            break;

        case 0x04: // BEQ
            if (gpr_[rs].ud[0] == gpr_[rt].ud[0]) branch_to(simm);
            break;

        case 0x05: // BNE
            if (gpr_[rs].ud[0] != gpr_[rt].ud[0]) branch_to(simm);
            break;

        case 0x06: // BLEZ
            if (gpr_[rs].sd[0] <= 0) branch_to(simm);
            break;

        case 0x07: // BGTZ
            if (gpr_[rs].sd[0] > 0) branch_to(simm);
            break;

        case 0x08: // ADDI
        case 0x09: // ADDIU
            gpr_[rt].sd[0] = sign_ext32(static_cast<u32>(gpr_[rs].sw[0] + static_cast<s32>(simm)));
            break;

        case 0x0A: // SLTI
            gpr_[rt].ud[0] = (gpr_[rs].sd[0] < simm) ? 1ULL : 0ULL;
            break;

        case 0x0B: // SLTIU
            gpr_[rt].ud[0] = (gpr_[rs].ud[0] < static_cast<u64>(simm)) ? 1ULL : 0ULL;
            break;

        case 0x0C: // ANDI
            gpr_[rt].ud[0] = gpr_[rs].ud[0] & static_cast<u64>(imm);
            break;

        case 0x0D: // ORI
            gpr_[rt].ud[0] = gpr_[rs].ud[0] | static_cast<u64>(imm);
            break;

        case 0x0E: // XORI
            gpr_[rt].ud[0] = gpr_[rs].ud[0] ^ static_cast<u64>(imm);
            break;

        case 0x0F: // LUI
            gpr_[rt].sd[0] = sign_ext32(imm << 16);
            break;

        case 0x10: // COP0
            execute_cop0(instr, pc_cur, next_pc);
            break;

        case 0x11: // COP1 (EE Single-Precision FPU)
            execute_cop1(instr, pc_cur, next_pc);
            break;

        case 0x12: // COP2 (VU0 Macro Mode & QMTC2/QMFC2)
            execute_cop2(instr);
            break;

        case 0x14: // BEQL
            if (gpr_[rs].ud[0] == gpr_[rt].ud[0]) {
                branch_to(simm);
            } else {
                next_pc = pc_cur + 8u; // Nullify delay slot
            }
            break;

        case 0x15: // BNEL
            if (gpr_[rs].ud[0] != gpr_[rt].ud[0]) {
                branch_to(simm);
            } else {
                next_pc = pc_cur + 8u;
            }
            break;

        case 0x16: // BLEZL
            if (gpr_[rs].sd[0] <= 0) {
                branch_to(simm);
            } else {
                next_pc = pc_cur + 8u;
            }
            break;

        case 0x17: // BGTZL
            if (gpr_[rs].sd[0] > 0) {
                branch_to(simm);
            } else {
                next_pc = pc_cur + 8u;
            }
            break;

        case 0x18: // DADDI
        case 0x19: // DADDIU
            gpr_[rt].sd[0] = gpr_[rs].sd[0] + simm;
            break;

        case 0x1A: { // LDL (load doubleword left, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u64 aligned = bus_.read64(addr & ~7u);
            u32 shift = (7u - (addr & 7u)) * 8u;
            u64 mask = ~0ULL << shift;
            gpr_[rt].ud[0] = (gpr_[rt].ud[0] & ~mask) | (aligned << shift);
            break;
        }

        case 0x1B: { // LDR (load doubleword right, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u64 aligned = bus_.read64(addr & ~7u);
            u32 shift = (addr & 7u) * 8u;
            u64 mask = ~0ULL >> shift;
            gpr_[rt].ud[0] = (gpr_[rt].ud[0] & ~mask) | (aligned >> shift);
            break;
        }

        case 0x1C: // R5900 MMI
            execute_mmi(instr);
            break;

        case 0x1E: { // LQ (128-bit load quadword)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm)) & ~15u;
            gpr_[rt].q = bus_.read128(addr);
            break;
        }

        case 0x1F: { // SQ (128-bit store quadword)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm)) & ~15u;
            bus_.write128(addr, gpr_[rt].q);
            break;
        }

        case 0x20: { // LB
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].sd[0] = static_cast<s64>(static_cast<s8>(bus_.read8(addr)));
            break;
        }

        case 0x21: { // LH
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].sd[0] = static_cast<s64>(static_cast<s16>(bus_.read16(addr)));
            break;
        }

        case 0x22: { // LWL (load word left, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 aligned = bus_.read32(addr & ~3u);
            u32 shift = (3u - (addr & 3u)) * 8u;
            u32 mask = 0xFFFFFFFFu << shift;
            u32 res = (gpr_[rt].uw[0] & ~mask) | (aligned << shift);
            gpr_[rt].sd[0] = sign_ext32(res);
            break;
        }

        case 0x23: { // LW
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].sd[0] = sign_ext32(bus_.read32(addr));
            break;
        }

        case 0x24: { // LBU
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].ud[0] = bus_.read8(addr);
            break;
        }

        case 0x25: { // LHU
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].ud[0] = bus_.read16(addr);
            break;
        }

        case 0x26: { // LWR (load word right, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 aligned = bus_.read32(addr & ~3u);
            u32 shift = (addr & 3u) * 8u;
            u32 mask = 0xFFFFFFFFu >> shift;
            u32 res = (gpr_[rt].uw[0] & ~mask) | (aligned >> shift);
            gpr_[rt].sd[0] = sign_ext32(res);
            break;
        }

        case 0x27: { // LWU
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].ud[0] = bus_.read32(addr);
            break;
        }

        case 0x28: { // SB
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write8(addr, gpr_[rt].ub[0]);
            break;
        }

        case 0x29: { // SH
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write16(addr, gpr_[rt].uh[0]);
            break;
        }

        case 0x2A: { // SWL (store word left, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 base_addr = addr & ~3u;
            u32 cur = bus_.read32(base_addr);
            u32 shift = (3u - (addr & 3u)) * 8u;
            u32 mask = 0xFFFFFFFFu >> shift;
            bus_.write32(base_addr, (cur & ~mask) | (gpr_[rt].uw[0] >> shift));
            break;
        }

        case 0x2B: { // SW
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write32(addr, gpr_[rt].uw[0]);
            break;
        }

        case 0x2C: { // SDL (store doubleword left, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 base_addr = addr & ~7u;
            u64 cur = bus_.read64(base_addr);
            u32 shift = (7u - (addr & 7u)) * 8u;
            u64 mask = ~0ULL >> shift;
            bus_.write64(base_addr, (cur & ~mask) | (gpr_[rt].ud[0] >> shift));
            break;
        }

        case 0x2D: { // SDR (store doubleword right, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 base_addr = addr & ~7u;
            u64 cur = bus_.read64(base_addr);
            u32 shift = (addr & 7u) * 8u;
            u64 mask = ~0ULL << shift;
            bus_.write64(base_addr, (cur & ~mask) | (gpr_[rt].ud[0] << shift));
            break;
        }

        case 0x2E: { // SWR (store word right, little-endian)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            u32 base_addr = addr & ~3u;
            u32 cur = bus_.read32(base_addr);
            u32 shift = (addr & 3u) * 8u;
            u32 mask = 0xFFFFFFFFu << shift;
            bus_.write32(base_addr, (cur & ~mask) | (gpr_[rt].uw[0] << shift));
            break;
        }

        case 0x2F: // CACHE (no-op in interpreter)
        case 0x33: // PREF (cache prefetch hint, no-op)
            break;

        case 0x31: { // LWC1 (load 32-bit float into COP1 FPR)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            fpr_[rt] = bits_to_float(bus_.read32(addr));
            break;
        }

        case 0x35: { // LDC1
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            fpr_[rt] = bits_to_float(bus_.read32(addr));
            break;
        }

        case 0x36: { // LQC2 (load 128-bit quadword into VU0 VF[rt])
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm)) & ~15u;
            vu0_.set_vf_u128(static_cast<int>(rt), bus_.read128(addr));
            break;
        }

        case 0x37: { // LD (64-bit load doubleword)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            gpr_[rt].ud[0] = bus_.read64(addr);
            break;
        }

        case 0x39: { // SWC1 (store 32-bit float from COP1 FPR)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write32(addr, float_to_bits(fpr_[rt]));
            break;
        }

        case 0x3D: { // SDC1
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write32(addr, float_to_bits(fpr_[rt]));
            break;
        }

        case 0x3E: { // SQC2 (store 128-bit VU0 VF[rt] to EE RAM/Scratchpad)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm)) & ~15u;
            bus_.write128(addr, vu0_.get_vf_u128(static_cast<int>(rt)));
            break;
        }

        case 0x3F: { // SD (64-bit store doubleword)
            u32 addr = static_cast<u32>(gpr_[rs].uw[0] + static_cast<s32>(simm));
            bus_.write64(addr, gpr_[rt].ud[0]);
            break;
        }

        default: {
            if ((instructions_executed_ & 0x3FFFu) == 0) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "EE opcode no implementado 0x%02X en PC=0x%08X", op, pc_cur);
                log_msg(buf);
            }
            break;
        }
    }

    // $zero is hardwired to 0 on MIPS/R5900
    gpr_[0].zero();

    pc_ = next_pc;
    ++instructions_executed_;
    total_cycles_ += 1;
    cop0_[9] += 1; // COP0 Count register
    bus_.tick_timers(1);

    return 1;
}

void EmotionEngine::execute_special(u32 instr, u32 pc_cur, u32& /*next_pc*/) {
    const u32 rs    = (instr >> 21) & 0x1Fu;
    const u32 rt    = (instr >> 16) & 0x1Fu;
    const u32 rd    = (instr >> 11) & 0x1Fu;
    const u32 sa    = (instr >> 6)  & 0x1Fu;
    const u32 funct = instr & 0x3Fu;

    switch (funct) {
        case 0x00: // SLL (NOP when instr == 0)
            if (instr != 0) {
                gpr_[rd].sd[0] = sign_ext32(gpr_[rt].uw[0] << sa);
            }
            break;
        case 0x02: // SRL
            gpr_[rd].sd[0] = sign_ext32(gpr_[rt].uw[0] >> sa);
            break;
        case 0x03: // SRA
            gpr_[rd].sd[0] = sign_ext32(static_cast<u32>(gpr_[rt].sw[0] >> sa));
            break;
        case 0x04: // SLLV
            gpr_[rd].sd[0] = sign_ext32(gpr_[rt].uw[0] << (gpr_[rs].uw[0] & 31u));
            break;
        case 0x06: // SRLV
            gpr_[rd].sd[0] = sign_ext32(gpr_[rt].uw[0] >> (gpr_[rs].uw[0] & 31u));
            break;
        case 0x07: // SRAV
            gpr_[rd].sd[0] = sign_ext32(static_cast<u32>(gpr_[rt].sw[0] >> (gpr_[rs].uw[0] & 31u)));
            break;
        case 0x08: // JR
            branch_pending_ = true;
            branch_target_ = gpr_[rs].uw[0];
            break;
        case 0x09: { // JALR
            u32 target = gpr_[rs].uw[0];
            gpr_[rd].sd[0] = sign_ext32(pc_cur + 8u);
            branch_pending_ = true;
            branch_target_ = target;
            break;
        }
        case 0x0A: // MOVZ
            if (gpr_[rt].ud[0] == 0) gpr_[rd].ud[0] = gpr_[rs].ud[0];
            break;
        case 0x0B: // MOVN
            if (gpr_[rt].ud[0] != 0) gpr_[rd].ud[0] = gpr_[rs].ud[0];
            break;
        case 0x0C: // SYSCALL
            handle_syscall();
            break;
        case 0x0D: // BREAK
            log_msg("EE BREAK encontrado: CPU en pausa.");
            halted_ = true;
            break;
        case 0x0F: // SYNC
            break;
        case 0x10: // MFHI
            gpr_[rd].ud[0] = hi_;
            break;
        case 0x11: // MTHI
            hi_ = gpr_[rs].ud[0];
            break;
        case 0x12: // MFLO
            gpr_[rd].ud[0] = lo_;
            break;
        case 0x13: // MTLO
            lo_ = gpr_[rs].ud[0];
            break;
        case 0x14: // DSLLV
            gpr_[rd].ud[0] = gpr_[rt].ud[0] << (gpr_[rs].uw[0] & 63u);
            break;
        case 0x16: // DSRLV
            gpr_[rd].ud[0] = gpr_[rt].ud[0] >> (gpr_[rs].uw[0] & 63u);
            break;
        case 0x17: // DSRAV
            gpr_[rd].sd[0] = gpr_[rt].sd[0] >> (gpr_[rs].uw[0] & 63u);
            break;
        case 0x18: { // MULT (R5900 also writes lo to rd!)
            s64 res = static_cast<s64>(gpr_[rs].sw[0]) * static_cast<s64>(gpr_[rt].sw[0]);
            lo_ = static_cast<u64>(sign_ext32(static_cast<u32>(res & 0xFFFFFFFFULL)));
            hi_ = static_cast<u64>(sign_ext32(static_cast<u32>((static_cast<u64>(res) >> 32) & 0xFFFFFFFFULL)));
            if (rd != 0) gpr_[rd].ud[0] = lo_;
            break;
        }
        case 0x19: { // MULTU
            u64 res = static_cast<u64>(gpr_[rs].uw[0]) * static_cast<u64>(gpr_[rt].uw[0]);
            lo_ = static_cast<u64>(sign_ext32(static_cast<u32>(res & 0xFFFFFFFFULL)));
            hi_ = static_cast<u64>(sign_ext32(static_cast<u32>((res >> 32) & 0xFFFFFFFFULL)));
            if (rd != 0) gpr_[rd].ud[0] = lo_;
            break;
        }
        case 0x1A: { // DIV
            s32 n = gpr_[rs].sw[0];
            s32 d = gpr_[rt].sw[0];
            if (d == 0) {
                lo_ = (n >= 0) ? ~0ULL : 1ULL;
                hi_ = static_cast<u64>(sign_ext32(static_cast<u32>(n)));
            } else if (n == static_cast<s32>(0x80000000u) && d == -1) {
                lo_ = static_cast<u64>(sign_ext32(0x80000000u));
                hi_ = 0;
            } else {
                lo_ = static_cast<u64>(sign_ext32(static_cast<u32>(n / d)));
                hi_ = static_cast<u64>(sign_ext32(static_cast<u32>(n % d)));
            }
            break;
        }
        case 0x1B: { // DIVU
            u32 n = gpr_[rs].uw[0];
            u32 d = gpr_[rt].uw[0];
            if (d == 0) {
                lo_ = ~0ULL;
                hi_ = static_cast<u64>(sign_ext32(n));
            } else {
                lo_ = static_cast<u64>(sign_ext32(n / d));
                hi_ = static_cast<u64>(sign_ext32(n % d));
            }
            break;
        }
        case 0x20: // ADD
        case 0x21: // ADDU
            gpr_[rd].sd[0] = sign_ext32(gpr_[rs].uw[0] + gpr_[rt].uw[0]);
            break;
        case 0x22: // SUB
        case 0x23: // SUBU
            gpr_[rd].sd[0] = sign_ext32(gpr_[rs].uw[0] - gpr_[rt].uw[0]);
            break;
        case 0x24: // AND
            gpr_[rd].ud[0] = gpr_[rs].ud[0] & gpr_[rt].ud[0];
            break;
        case 0x25: // OR
            gpr_[rd].ud[0] = gpr_[rs].ud[0] | gpr_[rt].ud[0];
            break;
        case 0x26: // XOR
            gpr_[rd].ud[0] = gpr_[rs].ud[0] ^ gpr_[rt].ud[0];
            break;
        case 0x27: // NOR
            gpr_[rd].ud[0] = ~(gpr_[rs].ud[0] | gpr_[rt].ud[0]);
            break;
        case 0x2A: // SLT
            gpr_[rd].ud[0] = (gpr_[rs].sd[0] < gpr_[rt].sd[0]) ? 1ULL : 0ULL;
            break;
        case 0x2B: // SLTU
            gpr_[rd].ud[0] = (gpr_[rs].ud[0] < gpr_[rt].ud[0]) ? 1ULL : 0ULL;
            break;
        case 0x2C: // DADD
        case 0x2D: // DADDU
            gpr_[rd].ud[0] = gpr_[rs].ud[0] + gpr_[rt].ud[0];
            break;
        case 0x2E: // DSUB
        case 0x2F: // DSUBU
            gpr_[rd].ud[0] = gpr_[rs].ud[0] - gpr_[rt].ud[0];
            break;
        case 0x38: // DSLL
            gpr_[rd].ud[0] = gpr_[rt].ud[0] << sa;
            break;
        case 0x3A: // DSRL
            gpr_[rd].ud[0] = gpr_[rt].ud[0] >> sa;
            break;
        case 0x3B: // DSRA
            gpr_[rd].sd[0] = gpr_[rt].sd[0] >> sa;
            break;
        case 0x3C: // DSLL32
            gpr_[rd].ud[0] = gpr_[rt].ud[0] << (sa + 32u);
            break;
        case 0x3E: // DSRL32
            gpr_[rd].ud[0] = gpr_[rt].ud[0] >> (sa + 32u);
            break;
        case 0x3F: // DSRA32
            gpr_[rd].sd[0] = gpr_[rt].sd[0] >> (sa + 32u);
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_regimm(u32 instr, u32 pc_cur, u32& next_pc) {
    const u32 rs   = (instr >> 21) & 0x1Fu;
    const u32 rt   = (instr >> 16) & 0x1Fu;
    const s64 simm = sign_ext16(instr & 0xFFFFu);

    auto branch_to = [&]() {
        branch_pending_ = true;
        branch_target_ = static_cast<u32>(static_cast<s64>(pc_cur + 4u) + (simm << 2));
    };

    switch (rt) {
        case 0x00: // BLTZ
            if (gpr_[rs].sd[0] < 0) branch_to();
            break;
        case 0x01: // BGEZ
            if (gpr_[rs].sd[0] >= 0) branch_to();
            break;
        case 0x02: // BLTZL
            if (gpr_[rs].sd[0] < 0) branch_to(); else next_pc = pc_cur + 8u;
            break;
        case 0x03: // BGEZL
            if (gpr_[rs].sd[0] >= 0) branch_to(); else next_pc = pc_cur + 8u;
            break;
        case 0x10: // BLTZAL
            gpr_[31].sd[0] = sign_ext32(pc_cur + 8u);
            if (gpr_[rs].sd[0] < 0) branch_to();
            break;
        case 0x11: // BGEZAL
            gpr_[31].sd[0] = sign_ext32(pc_cur + 8u);
            if (gpr_[rs].sd[0] >= 0) branch_to();
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_cop0(u32 instr, u32 /*pc_cur*/, u32& next_pc) {
    const u32 rs = (instr >> 21) & 0x1Fu;
    const u32 rt = (instr >> 16) & 0x1Fu;
    const u32 rd = (instr >> 11) & 0x1Fu;

    switch (rs) {
        case 0x00: // MFC0
            gpr_[rt].sd[0] = sign_ext32(cop0_[rd]);
            break;
        case 0x04: // MTC0
            cop0_[rd] = gpr_[rt].uw[0];
            break;
        case 0x10: { // CO
            u32 funct = instr & 0x3Fu;
            if (funct == 0x18) { // ERET
                next_pc = cop0_[14]; // EPC
                cop0_[12] &= ~2u;    // Clear EXL
            } else if (funct == 0x38) { // EI
                cop0_[12] |= (1u << 16);
            } else if (funct == 0x39) { // DI
                cop0_[12] &= ~(1u << 16);
            }
            break;
        }
        default:
            break;
    }
}

void EmotionEngine::execute_cop1(u32 instr, u32 pc_cur, u32& next_pc) {
    const u32 fmt = (instr >> 21) & 0x1Fu;
    const u32 ft  = (instr >> 16) & 0x1Fu;
    const u32 fs  = (instr >> 11) & 0x1Fu;
    const u32 fd  = (instr >> 6)  & 0x1Fu;
    const u32 fn  = instr & 0x3Fu;

    switch (fmt) {
        case 0x00: // MFC1 (rt = bits of fs)
            gpr_[ft].sd[0] = sign_ext32(float_to_bits(fpr_[fs]));
            break;
        case 0x02: // CFC1
            gpr_[ft].sd[0] = sign_ext32((fs == 31) ? fcr31_ : 0x00002E00u);
            break;
        case 0x04: // MTC1 (fs = bits of rt)
            fpr_[fs] = bits_to_float(gpr_[ft].uw[0]);
            break;
        case 0x06: // CTC1
            if (fs == 31) fcr31_ = gpr_[ft].uw[0];
            break;
        case 0x08: { // BC1 (FPU branch on condition flag bit 23 of FCR31)
            bool cond = (fcr31_ & (1u << 23)) != 0;
            s64 simm = sign_ext16(instr & 0xFFFFu);
            auto take = [&]() {
                branch_pending_ = true;
                branch_target_ = static_cast<u32>(static_cast<s64>(pc_cur + 4u) + (simm << 2));
            };
            switch (ft) {
                case 0x00: if (!cond) take(); break;                        // BC1F
                case 0x01: if (cond)  take(); break;                        // BC1T
                case 0x02: if (!cond) take(); else next_pc = pc_cur + 8u; break; // BC1FL
                case 0x03: if (cond)  take(); else next_pc = pc_cur + 8u; break; // BC1TL
                default: break;
            }
            break;
        }
        case 0x10: // Single-precision (S)
            switch (fn) {
                case 0x00: fpr_[fd] = fpr_[fs] + fpr_[ft]; break;                    // ADD.S
                case 0x01: fpr_[fd] = fpr_[fs] - fpr_[ft]; break;                    // SUB.S
                case 0x02: fpr_[fd] = fpr_[fs] * fpr_[ft]; break;                    // MUL.S
                case 0x03: fpr_[fd] = (fpr_[ft] != 0.0f) ? (fpr_[fs] / fpr_[ft]) : 0.0f; break; // DIV.S
                case 0x04: fpr_[fd] = std::sqrt(std::fabs(fpr_[ft])); break;         // SQRT.S
                case 0x05: fpr_[fd] = std::fabs(fpr_[fs]); break;                    // ABS.S
                case 0x06: fpr_[fd] = fpr_[fs]; break;                               // MOV.S
                case 0x07: fpr_[fd] = -fpr_[fs]; break;                              // NEG.S
                case 0x16: {                                                         // RSQRT.S
                    float d = std::sqrt(std::fabs(fpr_[ft]));
                    fpr_[fd] = (d != 0.0f) ? (fpr_[fs] / d) : 0.0f;
                    break;
                }
                case 0x18: fpu_acc_ = fpr_[fs] + fpr_[ft]; break;                    // ADDA.S
                case 0x19: fpu_acc_ = fpr_[fs] - fpr_[ft]; break;                    // SUBA.S
                case 0x1A: fpu_acc_ = fpr_[fs] * fpr_[ft]; break;                    // MULA.S
                case 0x1C: fpr_[fd] = fpu_acc_ + (fpr_[fs] * fpr_[ft]); break;       // MADD.S
                case 0x1D: fpr_[fd] = fpu_acc_ - (fpr_[fs] * fpr_[ft]); break;       // MSUB.S
                case 0x1E: fpu_acc_ = fpu_acc_ + (fpr_[fs] * fpr_[ft]); break;       // MADDA.S
                case 0x1F: fpu_acc_ = fpu_acc_ - (fpr_[fs] * fpr_[ft]); break;       // MSUBA.S
                case 0x24: {                                                         // CVT.W.S
                    s32 iv = static_cast<s32>(fpr_[fs]);
                    fpr_[fd] = bits_to_float(static_cast<u32>(iv));
                    break;
                }
                case 0x28: fpr_[fd] = std::max(fpr_[fs], fpr_[ft]); break;           // MAX.S
                case 0x29: fpr_[fd] = std::min(fpr_[fs], fpr_[ft]); break;           // MIN.S
                case 0x30: fcr31_ &= ~(1u << 23); break;                             // C.F.S
                case 0x32:                                                           // C.EQ.S
                    if (fpr_[fs] == fpr_[ft]) fcr31_ |= (1u << 23); else fcr31_ &= ~(1u << 23);
                    break;
                case 0x34:                                                           // C.LT.S
                    if (fpr_[fs] < fpr_[ft])  fcr31_ |= (1u << 23); else fcr31_ &= ~(1u << 23);
                    break;
                case 0x36:                                                           // C.LE.S
                    if (fpr_[fs] <= fpr_[ft]) fcr31_ |= (1u << 23); else fcr31_ &= ~(1u << 23);
                    break;
                default:
                    break;
            }
            break;
        case 0x14: // Word (W) -> Single conversion
            if (fn == 0x20) { // CVT.S.W
                s32 iv = static_cast<s32>(float_to_bits(fpr_[fs]));
                fpr_[fd] = static_cast<float>(iv);
            }
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_cop2(u32 instr) {
    if ((instr >> 25) & 1u) {
        vu0_.execute_macro(instr);
        return;
    }

    const u32 rs = (instr >> 21) & 0x1Fu;
    const u32 rt = (instr >> 16) & 0x1Fu;
    const u32 rd = (instr >> 11) & 0x1Fu;

    switch (rs) {
        case 0x01: // QMFC2 rt, fs (128-bit VF -> GPR)
            gpr_[rt].q = vu0_.get_vf_u128(static_cast<int>(rd));
            break;
        case 0x02: // CFC2 rt, fs (VU0 control/integer -> GPR)
            if (rd < 16) {
                gpr_[rt].sd[0] = sign_ext32(vu0_.vi(static_cast<int>(rd)));
            } else if (rd == 18) {
                gpr_[rt].sd[0] = sign_ext32(vu0_.clip_flags());
            } else if (rd == 22) {
                gpr_[rt].sd[0] = sign_ext32(float_to_bits(vu0_.q_reg()));
            }
            break;
        case 0x05: // QMTC2 rt, fs (128-bit GPR -> VF)
            vu0_.set_vf_u128(static_cast<int>(rd), gpr_[rt].q);
            break;
        case 0x06: // CTC2 rt, fs (GPR -> VU0 VI)
            if (rd < 16) {
                vu0_.set_vi(static_cast<int>(rd), gpr_[rt].uh[0]);
            }
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_mmi(u32 instr) {
    const u32 rs    = (instr >> 21) & 0x1Fu;
    const u32 rt    = (instr >> 16) & 0x1Fu;
    const u32 rd    = (instr >> 11) & 0x1Fu;
    const u32 sa    = (instr >> 6)  & 0x1Fu;
    const u32 funct = instr & 0x3Fu;

    switch (funct) {
        case 0x00: { // MADD
            s64 acc = (static_cast<s64>(static_cast<u32>(hi_)) << 32) | static_cast<u32>(lo_);
            acc += static_cast<s64>(gpr_[rs].sw[0]) * static_cast<s64>(gpr_[rt].sw[0]);
            lo_ = static_cast<u64>(sign_ext32(static_cast<u32>(acc & 0xFFFFFFFFULL)));
            hi_ = static_cast<u64>(sign_ext32(static_cast<u32>((static_cast<u64>(acc) >> 32) & 0xFFFFFFFFULL)));
            if (rd != 0) gpr_[rd].ud[0] = lo_;
            break;
        }
        case 0x08: // MMI0
            execute_mmi0(instr);
            break;
        case 0x09: // MMI2
            execute_mmi2(instr);
            break;
        case 0x10: // MFHI1
            gpr_[rd].ud[0] = hi1_;
            break;
        case 0x11: // MTHI1
            hi1_ = gpr_[rs].ud[0];
            break;
        case 0x12: // MFLO1
            gpr_[rd].ud[0] = lo1_;
            break;
        case 0x13: // MTLO1
            lo1_ = gpr_[rs].ud[0];
            break;
        case 0x18: { // MULT1
            s64 res = static_cast<s64>(gpr_[rs].sw[0]) * static_cast<s64>(gpr_[rt].sw[0]);
            lo1_ = static_cast<u64>(sign_ext32(static_cast<u32>(res & 0xFFFFFFFFULL)));
            hi1_ = static_cast<u64>(sign_ext32(static_cast<u32>((static_cast<u64>(res) >> 32) & 0xFFFFFFFFULL)));
            if (rd != 0) gpr_[rd].ud[0] = lo1_;
            break;
        }
        case 0x29: // MMI3
            switch (sa) {
                case 0x0E: // PCPYUD (copy upper 64 bits of rs & rt into rd)
                    gpr_[rd].ud[0] = gpr_[rs].ud[1];
                    gpr_[rd].ud[1] = gpr_[rt].ud[1];
                    break;
                case 0x12: // POR (128-bit OR)
                    gpr_[rd].ud[0] = gpr_[rs].ud[0] | gpr_[rt].ud[0];
                    gpr_[rd].ud[1] = gpr_[rs].ud[1] | gpr_[rt].ud[1];
                    break;
                case 0x13: // PNOR (128-bit NOR)
                    gpr_[rd].ud[0] = ~(gpr_[rs].ud[0] | gpr_[rt].ud[0]);
                    gpr_[rd].ud[1] = ~(gpr_[rs].ud[1] | gpr_[rt].ud[1]);
                    break;
                default:
                    break;
            }
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_mmi0(u32 instr) {
    const u32 rs = (instr >> 21) & 0x1Fu;
    const u32 rt = (instr >> 16) & 0x1Fu;
    const u32 rd = (instr >> 11) & 0x1Fu;
    const u32 sa = (instr >> 6)  & 0x1Fu;

    switch (sa) {
        case 0x00: // PADDW (4x32-bit parallel add)
            for (int i = 0; i < 4; ++i) gpr_[rd].sw[i] = gpr_[rs].sw[i] + gpr_[rt].sw[i];
            break;
        case 0x01: // PSUBW (4x32-bit parallel sub)
            for (int i = 0; i < 4; ++i) gpr_[rd].sw[i] = gpr_[rs].sw[i] - gpr_[rt].sw[i];
            break;
        case 0x02: // PCGTW (4x32-bit parallel compare >)
            for (int i = 0; i < 4; ++i) gpr_[rd].uw[i] = (gpr_[rs].sw[i] > gpr_[rt].sw[i]) ? 0xFFFFFFFFu : 0u;
            break;
        case 0x03: // PMAXW
            for (int i = 0; i < 4; ++i) gpr_[rd].sw[i] = (gpr_[rs].sw[i] > gpr_[rt].sw[i]) ? gpr_[rs].sw[i] : gpr_[rt].sw[i];
            break;
        default:
            break;
    }
}

void EmotionEngine::execute_mmi2(u32 instr) {
    const u32 rs = (instr >> 21) & 0x1Fu;
    const u32 rt = (instr >> 16) & 0x1Fu;
    const u32 rd = (instr >> 11) & 0x1Fu;
    const u32 sa = (instr >> 6)  & 0x1Fu;

    switch (sa) {
        case 0x0E: { // PCPYLD (rd.lo = rt.lo, rd.hi = rs.lo)
            u64 lo_val = gpr_[rt].ud[0];
            u64 hi_val = gpr_[rs].ud[0];
            gpr_[rd].ud[0] = lo_val;
            gpr_[rd].ud[1] = hi_val;
            break;
        }
        case 0x12: // PAND (128-bit AND)
            gpr_[rd].ud[0] = gpr_[rs].ud[0] & gpr_[rt].ud[0];
            gpr_[rd].ud[1] = gpr_[rs].ud[1] & gpr_[rt].ud[1];
            break;
        case 0x13: // PXOR (128-bit XOR)
            gpr_[rd].ud[0] = gpr_[rs].ud[0] ^ gpr_[rt].ud[0];
            gpr_[rd].ud[1] = gpr_[rs].ud[1] ^ gpr_[rt].ud[1];
            break;
        default:
            break;
    }
}

void EmotionEngine::handle_syscall() {
    s32 num = gpr_[3].sw[0]; // $v1
    if (num < 0) num = -num;

    switch (num) {
        case 0x01: // ResetEE
            gpr_[2].ud[0] = 0;
            break;

        case 0x02: // SetGsCrt(interlace, mode, field)
            log_msg("BIOS HLE: SetGsCrt() -> 640x448 NTSC");
            gpr_[2].ud[0] = 0;
            break;

        case 0x04: { // Exit(code)
            char buf[64];
            std::snprintf(buf, sizeof(buf), "BIOS HLE: Exit(%d)", gpr_[4].sw[0]);
            log_msg(buf);
            halted_ = true;
            break;
        }

        case 0x10: // AddIntcHandler
        case 0x12: // AddDmacHandler
            gpr_[2].ud[0] = 1;
            break;

        case 0x14: // EnableIntc
        case 0x16: // EnableDmac
        case 0x29: // ChangeThreadPriority
        case 0x2C: // RotateThreadReadyQueue
        case 0x64: // FlushCache
        case 0x70: // GsGetIMR
        case 0x71: // GsPutIMR
        case 0x74: // SetVSyncFlag
            gpr_[2].ud[0] = 0;
            break;

        case 0x20: // CreateThread
        case 0x22: // StartThread
        case 0x2F: // GetThreadId
        case 0x40: // CreateSema
        case 0x42: // SignalSema
        case 0x44: // WaitSema
            gpr_[2].ud[0] = 1;
            break;

        case 0x30: // GetMemorySize -> 32 MB
            gpr_[2].ud[0] = EE_RAM_SIZE;
            break;

        case 0x3C: { // SetupThread(gp, stack, stack_size, args, root_func) -> returns initial $sp in $v0
            u32 stack      = gpr_[5].uw[0]; // $a1
            u32 stack_size = gpr_[6].uw[0]; // $a2
            u32 top = (stack == 0xFFFFFFFFu || stack == 0u)
                ? (0x01FF0000u)
                : (stack + stack_size);
            gpr_[2].ud[0] = sign_ext32(top & ~15u);
            break;
        }

        case 0x3D: { // SetupHeap(heap_start, heap_size) -> returns heap end
            u32 heap_start = gpr_[4].uw[0];
            u32 heap_size  = gpr_[5].uw[0];
            gpr_[2].ud[0] = sign_ext32(heap_start + heap_size);
            break;
        }

        case 0x6B: // SifStopDma
        case 0x77: // SifSetDma
            gpr_[2].ud[0] = 1;
            break;

        case 0x78: // SifGetReg ($a0 = reg) -> return SIF ready flags (0x60000) so SifInitRpc doesn't hang
            gpr_[2].ud[0] = 0x00060000u;
            break;

        case 0x79: // SifSetReg
            gpr_[2].ud[0] = 0;
            break;

        case 0xFE: // Educational HLE VSync Wait (clean 60 FPS frame boundary)
            vsync_requested_ = true;
            gpr_[2].ud[0] = 0;
            break;

        case 0xFF: { // Educational HLE Debug Print ($a0 = null-terminated string ptr)
            u32 ptr = gpr_[4].uw[0];
            std::string out;
            for (int i = 0; i < 128; ++i) {
                u8 c = bus_.read8(ptr + static_cast<u32>(i));
                if (c == 0) break;
                out.push_back(static_cast<char>(c));
            }
            log_msg("EE STDOUT: " + out);
            break;
        }

        default: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "BIOS HLE: syscall 0x%02X (stub -> 0)", num);
            log_msg(buf);
            gpr_[2].ud[0] = 0;
            break;
        }
    }
}

} // namespace ps2
