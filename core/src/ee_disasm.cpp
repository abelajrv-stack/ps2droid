#include "ps2/ee.h"
#include <cstdio>

namespace ps2 {

const char* EmotionEngine::reg_name(int idx) {
    static constexpr const char* NAMES[32] = {
        "$zero", "$at", "$v0", "$v1", "$a0", "$a1", "$a2", "$a3",
        "$t0",   "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7",
        "$s0",   "$s1", "$s2", "$s3", "$s4", "$s5", "$s6", "$s7",
        "$t8",   "$t9", "$k0", "$k1", "$gp", "$sp", "$fp", "$ra"
    };
    return NAMES[idx & 31];
}

std::string EmotionEngine::disassemble(u32 instr, u32 pc) {
    if (instr == 0) return "nop";

    const u32 op   = (instr >> 26) & 0x3Fu;
    const u32 rs   = (instr >> 21) & 0x1Fu;
    const u32 rt   = (instr >> 16) & 0x1Fu;
    const u32 rd   = (instr >> 11) & 0x1Fu;
    const u32 sa   = (instr >> 6)  & 0x1Fu;
    const u32 fn   = instr & 0x3Fu;
    const u32 imm  = instr & 0xFFFFu;
    const s16 simm = static_cast<s16>(imm);
    const u32 target = ((pc + 4u) & 0xF0000000u) | ((instr & 0x03FFFFFFu) << 2);
    const u32 btarget = static_cast<u32>(static_cast<s64>(pc + 4u) + (static_cast<s64>(simm) << 2));

    char buf[96];

    switch (op) {
        case 0x00:
            switch (fn) {
                case 0x00: std::snprintf(buf, sizeof(buf), "sll %s, %s, %u", reg_name(rd), reg_name(rt), sa); return buf;
                case 0x02: std::snprintf(buf, sizeof(buf), "srl %s, %s, %u", reg_name(rd), reg_name(rt), sa); return buf;
                case 0x03: std::snprintf(buf, sizeof(buf), "sra %s, %s, %u", reg_name(rd), reg_name(rt), sa); return buf;
                case 0x08: std::snprintf(buf, sizeof(buf), "jr %s", reg_name(rs)); return buf;
                case 0x09: std::snprintf(buf, sizeof(buf), "jalr %s, %s", reg_name(rd), reg_name(rs)); return buf;
                case 0x0C: return "syscall";
                case 0x0D: return "break";
                case 0x10: std::snprintf(buf, sizeof(buf), "mfhi %s", reg_name(rd)); return buf;
                case 0x12: std::snprintf(buf, sizeof(buf), "mflo %s", reg_name(rd)); return buf;
                case 0x18: std::snprintf(buf, sizeof(buf), "mult %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x1A: std::snprintf(buf, sizeof(buf), "div %s, %s", reg_name(rs), reg_name(rt)); return buf;
                case 0x20: std::snprintf(buf, sizeof(buf), "add %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x21: std::snprintf(buf, sizeof(buf), "addu %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x22: std::snprintf(buf, sizeof(buf), "sub %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x23: std::snprintf(buf, sizeof(buf), "subu %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x24: std::snprintf(buf, sizeof(buf), "and %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x25: std::snprintf(buf, sizeof(buf), "or %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x26: std::snprintf(buf, sizeof(buf), "xor %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x2A: std::snprintf(buf, sizeof(buf), "slt %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x2D: std::snprintf(buf, sizeof(buf), "daddu %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt)); return buf;
                case 0x38: std::snprintf(buf, sizeof(buf), "dsll %s, %s, %u", reg_name(rd), reg_name(rt), sa); return buf;
                case 0x3C: std::snprintf(buf, sizeof(buf), "dsll32 %s, %s, %u", reg_name(rd), reg_name(rt), sa); return buf;
                default:   std::snprintf(buf, sizeof(buf), "special 0x%02X", fn); return buf;
            }
        case 0x02: std::snprintf(buf, sizeof(buf), "j 0x%08X", target); return buf;
        case 0x03: std::snprintf(buf, sizeof(buf), "jal 0x%08X", target); return buf;
        case 0x04: std::snprintf(buf, sizeof(buf), "beq %s, %s, 0x%08X", reg_name(rs), reg_name(rt), btarget); return buf;
        case 0x05: std::snprintf(buf, sizeof(buf), "bne %s, %s, 0x%08X", reg_name(rs), reg_name(rt), btarget); return buf;
        case 0x08: std::snprintf(buf, sizeof(buf), "addi %s, %s, %d", reg_name(rt), reg_name(rs), simm); return buf;
        case 0x09: std::snprintf(buf, sizeof(buf), "addiu %s, %s, %d", reg_name(rt), reg_name(rs), simm); return buf;
        case 0x0A: std::snprintf(buf, sizeof(buf), "slti %s, %s, %d", reg_name(rt), reg_name(rs), simm); return buf;
        case 0x0C: std::snprintf(buf, sizeof(buf), "andi %s, %s, 0x%04X", reg_name(rt), reg_name(rs), imm); return buf;
        case 0x0D: std::snprintf(buf, sizeof(buf), "ori %s, %s, 0x%04X", reg_name(rt), reg_name(rs), imm); return buf;
        case 0x0E: std::snprintf(buf, sizeof(buf), "xori %s, %s, 0x%04X", reg_name(rt), reg_name(rs), imm); return buf;
        case 0x0F: std::snprintf(buf, sizeof(buf), "lui %s, 0x%04X", reg_name(rt), imm); return buf;
        case 0x10:
            if (rs == 0x00) { std::snprintf(buf, sizeof(buf), "mfc0 %s, $%u", reg_name(rt), rd); return buf; }
            if (rs == 0x04) { std::snprintf(buf, sizeof(buf), "mtc0 %s, $%u", reg_name(rt), rd); return buf; }
            return "cop0";
        case 0x11:
            if (rs == 0x00) { std::snprintf(buf, sizeof(buf), "mfc1 %s, $f%u", reg_name(rt), rd); return buf; }
            if (rs == 0x04) { std::snprintf(buf, sizeof(buf), "mtc1 %s, $f%u", reg_name(rt), rd); return buf; }
            if (rs == 0x10) {
                switch (fn) {
                    case 0x00: std::snprintf(buf, sizeof(buf), "add.s $f%u, $f%u, $f%u", sa, rd, rt); return buf;
                    case 0x01: std::snprintf(buf, sizeof(buf), "sub.s $f%u, $f%u, $f%u", sa, rd, rt); return buf;
                    case 0x02: std::snprintf(buf, sizeof(buf), "mul.s $f%u, $f%u, $f%u", sa, rd, rt); return buf;
                    case 0x03: std::snprintf(buf, sizeof(buf), "div.s $f%u, $f%u, $f%u", sa, rd, rt); return buf;
                    case 0x1C: std::snprintf(buf, sizeof(buf), "madd.s $f%u, $f%u, $f%u", sa, rd, rt); return buf;
                    case 0x24: std::snprintf(buf, sizeof(buf), "cvt.w.s $f%u, $f%u", sa, rd); return buf;
                    default:   std::snprintf(buf, sizeof(buf), "cop1.s fn=0x%02X", fn); return buf;
                }
            }
            if (rs == 0x14 && fn == 0x20) {
                std::snprintf(buf, sizeof(buf), "cvt.s.w $f%u, $f%u", sa, rd);
                return buf;
            }
            return "cop1";
        case 0x12:
            if ((instr >> 25) & 1u) {
                if (fn == 0x28) { std::snprintf(buf, sizeof(buf), "vadd vf%u, vf%u, vf%u", sa, rd, rt); return buf; }
                if (fn == 0x2A) { std::snprintf(buf, sizeof(buf), "vmul vf%u, vf%u, vf%u", sa, rd, rt); return buf; }
                if (fn == 0x1C) { std::snprintf(buf, sizeof(buf), "vmulq vf%u, vf%u, Q", sa, rd); return buf; }
                if (fn >= 0x08 && fn <= 0x0B) {
                    static constexpr char AX[4] = {'x', 'y', 'z', 'w'};
                    std::snprintf(buf, sizeof(buf), "vmadd%c vf%u, vf%u, vf%u", AX[fn & 3], sa, rd, rt);
                    return buf;
                }
                if (fn >= 0x3Cu) {
                    u32 sp2 = (fn & 3u) | (sa << 2);
                    if (sp2 >= 0x18 && sp2 <= 0x1B) {
                        static constexpr char AX[4] = {'x', 'y', 'z', 'w'};
                        std::snprintf(buf, sizeof(buf), "vmula%c ACC, vf%u, vf%u", AX[sp2 & 3], rd, rt);
                        return buf;
                    }
                    if (sp2 >= 0x08 && sp2 <= 0x0B) {
                        static constexpr char AX[4] = {'x', 'y', 'z', 'w'};
                        std::snprintf(buf, sizeof(buf), "vmadda%c ACC, vf%u, vf%u", AX[sp2 & 3], rd, rt);
                        return buf;
                    }
                    if (sp2 == 0x38) { std::snprintf(buf, sizeof(buf), "vdiv Q, vf%u, vf%u", rd, rt); return buf; }
                    if (sp2 == 0x15) { std::snprintf(buf, sizeof(buf), "vftoi4 vf%u, vf%u", rt, rd); return buf; }
                }
                std::snprintf(buf, sizeof(buf), "vu0.macro fn=0x%02X", fn);
                return buf;
            }
            if (rs == 0x01) { std::snprintf(buf, sizeof(buf), "qmfc2 %s, vf%u", reg_name(rt), rd); return buf; }
            if (rs == 0x05) { std::snprintf(buf, sizeof(buf), "qmtc2 %s, vf%u", reg_name(rt), rd); return buf; }
            return "cop2";
        case 0x19: std::snprintf(buf, sizeof(buf), "daddiu %s, %s, %d", reg_name(rt), reg_name(rs), simm); return buf;
        case 0x1C:
            if (fn == 0x09 && sa == 0x0E) {
                std::snprintf(buf, sizeof(buf), "pcpyld %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt));
                return buf;
            }
            if (fn == 0x08 && sa == 0x00) {
                std::snprintf(buf, sizeof(buf), "paddw %s, %s, %s", reg_name(rd), reg_name(rs), reg_name(rt));
                return buf;
            }
            std::snprintf(buf, sizeof(buf), "mmi fn=0x%02X sa=0x%02X", fn, sa);
            return buf;
        case 0x1E: std::snprintf(buf, sizeof(buf), "lq %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        case 0x1F: std::snprintf(buf, sizeof(buf), "sq %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        case 0x23: std::snprintf(buf, sizeof(buf), "lw %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        case 0x2B: std::snprintf(buf, sizeof(buf), "sw %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        case 0x31: std::snprintf(buf, sizeof(buf), "lwc1 $f%u, %d(%s)", rt, simm, reg_name(rs)); return buf;
        case 0x36: std::snprintf(buf, sizeof(buf), "lqc2 vf%u, %d(%s)", rt, simm, reg_name(rs)); return buf;
        case 0x37: std::snprintf(buf, sizeof(buf), "ld %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        case 0x39: std::snprintf(buf, sizeof(buf), "swc1 $f%u, %d(%s)", rt, simm, reg_name(rs)); return buf;
        case 0x3E: std::snprintf(buf, sizeof(buf), "sqc2 vf%u, %d(%s)", rt, simm, reg_name(rs)); return buf;
        case 0x3F: std::snprintf(buf, sizeof(buf), "sd %s, %d(%s)", reg_name(rt), simm, reg_name(rs)); return buf;
        default:
            std::snprintf(buf, sizeof(buf), ".word 0x%08X", instr);
            return buf;
    }
}

} // namespace ps2
