#include "ps2/iop.h"
#include <algorithm>
#include <cstring>

namespace ps2 {

IOP::IOP(SIF& sif, SPU2& spu2)
    : sif_(sif), spu2_(spu2), ram_(IOP_RAM_SIZE, 0) {
    reset();
}

void IOP::reset() {
    std::fill(ram_.begin(), ram_.end(), 0);
    gpr_.fill(0);
    gpr_[29] = 0x001FFF00u; // IOP stack pointer near top of 2 MB RAM
    pc_ = 0x00000000u;
    hi_ = lo_ = 0;
    branch_pending_ = false;
    branch_target_ = 0;
    halted_ = true;
    instructions_executed_ = 0;
}

void IOP::load_program(u32 addr, const u32* words, std::size_t count) {
    u32 phys = addr & 0x1FFFFFFFu;
    if (!words || phys + count * 4u > IOP_RAM_SIZE) return;
    std::memcpy(ram_.data() + phys, words, count * 4u);
    set_pc(addr);
    halted_ = false;
}

u32 IOP::read32(u32 vaddr) const {
    u32 addr = (vaddr & 0x1FFFFFFFu) & ~3u;
    if (addr + 3u < IOP_RAM_SIZE) {
        u32 v = 0;
        std::memcpy(&v, ram_.data() + addr, 4);
        return v;
    }
    if (addr >= 0x1D000000u && addr < 0x1D000100u) {
        return sif_.read_iop(addr - 0x1D000000u);
    }
    if (addr >= 0x1F900000u && addr < 0x1F900100u) {
        return spu2_.read_reg(addr - 0x1F900000u);
    }
    return 0;
}

void IOP::write32(u32 vaddr, u32 value) {
    u32 addr = (vaddr & 0x1FFFFFFFu) & ~3u;
    if (addr + 3u < IOP_RAM_SIZE) {
        std::memcpy(ram_.data() + addr, &value, 4);
        return;
    }
    if (addr >= 0x1D000000u && addr < 0x1D000100u) {
        sif_.write_iop(addr - 0x1D000000u, value);
        return;
    }
    if (addr >= 0x1F900000u && addr < 0x1F900100u) {
        spu2_.write_reg(addr - 0x1F900000u, value);
        return;
    }
}

void IOP::run_steps(u32 count) {
    for (u32 i = 0; i < count && !halted_; ++i) {
        step();
    }
}

u32 IOP::step() {
    if (halted_) return 1;

    const u32 pc_cur = pc_;
    const u32 instr  = read32(pc_cur);

    const bool was_branch = branch_pending_;
    const u32 target = branch_target_;
    branch_pending_ = false;
    u32 next_pc = was_branch ? target : (pc_cur + 4u);

    const u32 op   = (instr >> 26) & 0x3Fu;
    const u32 rs   = (instr >> 21) & 0x1Fu;
    const u32 rt   = (instr >> 16) & 0x1Fu;
    const u32 rd   = (instr >> 11) & 0x1Fu;
    const u32 sa   = (instr >> 6)  & 0x1Fu;
    const u32 fn   = instr & 0x3Fu;
    const u32 imm  = instr & 0xFFFFu;
    const s32 simm = static_cast<s32>(static_cast<s16>(imm));

    auto branch_to = [&]() {
        branch_pending_ = true;
        branch_target_ = static_cast<u32>(static_cast<s32>(pc_cur + 4u) + (simm << 2));
    };

    switch (op) {
        case 0x00: // SPECIAL
            switch (fn) {
                case 0x00: gpr_[rd] = gpr_[rt] << sa; break;
                case 0x02: gpr_[rd] = gpr_[rt] >> sa; break;
                case 0x03: gpr_[rd] = static_cast<u32>(static_cast<s32>(gpr_[rt]) >> sa); break;
                case 0x08: branch_pending_ = true; branch_target_ = gpr_[rs]; break;
                case 0x09: gpr_[rd] = pc_cur + 8u; branch_pending_ = true; branch_target_ = gpr_[rs]; break;
                case 0x0C: halted_ = true; break; // SYSCALL halt in minimal IOP monitor
                case 0x10: gpr_[rd] = hi_; break;
                case 0x12: gpr_[rd] = lo_; break;
                case 0x18: {
                    s64 res = static_cast<s64>(static_cast<s32>(gpr_[rs])) * static_cast<s64>(static_cast<s32>(gpr_[rt]));
                    lo_ = static_cast<u32>(res & 0xFFFFFFFFu);
                    hi_ = static_cast<u32>((static_cast<u64>(res) >> 32) & 0xFFFFFFFFu);
                    break;
                }
                case 0x20: case 0x21: gpr_[rd] = gpr_[rs] + gpr_[rt]; break;
                case 0x22: case 0x23: gpr_[rd] = gpr_[rs] - gpr_[rt]; break;
                case 0x24: gpr_[rd] = gpr_[rs] & gpr_[rt]; break;
                case 0x25: gpr_[rd] = gpr_[rs] | gpr_[rt]; break;
                case 0x26: gpr_[rd] = gpr_[rs] ^ gpr_[rt]; break;
                case 0x2A: gpr_[rd] = (static_cast<s32>(gpr_[rs]) < static_cast<s32>(gpr_[rt])) ? 1u : 0u; break;
                case 0x2B: gpr_[rd] = (gpr_[rs] < gpr_[rt]) ? 1u : 0u; break;
                default: break;
            }
            break;
        case 0x02: branch_pending_ = true; branch_target_ = ((pc_cur + 4u) & 0xF0000000u) | ((instr & 0x03FFFFFFu) << 2); break;
        case 0x03: gpr_[31] = pc_cur + 8u; branch_pending_ = true; branch_target_ = ((pc_cur + 4u) & 0xF0000000u) | ((instr & 0x03FFFFFFu) << 2); break;
        case 0x04: if (gpr_[rs] == gpr_[rt]) branch_to(); break;
        case 0x05: if (gpr_[rs] != gpr_[rt]) branch_to(); break;
        case 0x08: case 0x09: gpr_[rt] = static_cast<u32>(static_cast<s32>(gpr_[rs]) + simm); break;
        case 0x0A: gpr_[rt] = (static_cast<s32>(gpr_[rs]) < simm) ? 1u : 0u; break;
        case 0x0C: gpr_[rt] = gpr_[rs] & imm; break;
        case 0x0D: gpr_[rt] = gpr_[rs] | imm; break;
        case 0x0E: gpr_[rt] = gpr_[rs] ^ imm; break;
        case 0x0F: gpr_[rt] = imm << 16; break;
        case 0x23: gpr_[rt] = read32(static_cast<u32>(static_cast<s32>(gpr_[rs]) + simm)); break;
        case 0x2B: write32(static_cast<u32>(static_cast<s32>(gpr_[rs]) + simm), gpr_[rt]); break;
        default: break;
    }

    gpr_[0] = 0;
    pc_ = next_pc;
    ++instructions_executed_;
    return 1;
}

IOP::CpuState IOP::save_cpu_state() const {
    return CpuState{gpr_, pc_, hi_, lo_, branch_pending_, branch_target_, halted_, instructions_executed_};
}

void IOP::load_cpu_state(const CpuState& st) {
    gpr_ = st.gpr;
    pc_ = st.pc;
    hi_ = st.hi;
    lo_ = st.lo;
    branch_pending_ = st.branch_pending;
    branch_target_ = st.branch_target;
    halted_ = st.halted;
    instructions_executed_ = st.instructions_executed;
}

} // namespace ps2
