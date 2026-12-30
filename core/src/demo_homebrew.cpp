#include "ps2/demo_homebrew.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace ps2 {

namespace {

// Minimal MIPS R5900 + COP1 FPU + COP2 VU0 assembler used to emit a 100% genuine
// PlayStation 2 ELF32 3D homebrew binary (rotating Gouraud 3D cube with Z-buffer).
class MipsAsm {
public:
    static constexpr u32 CODE_BASE = 0x00100000u;
    static constexpr u32 DATA_BASE = 0x00102000u;

    enum Reg : u32 {
        ZERO = 0, AT = 1, V0 = 2, V1 = 3,
        A0 = 4, A1 = 5, A2 = 6, A3 = 7,
        T0 = 8, T1 = 9, T2 = 10, T3 = 11, T4 = 12, T5 = 13, T6 = 14, T7 = 15,
        S0 = 16, S1 = 17, S2 = 18, S3 = 19, S4 = 20, S5 = 21, S6 = 22, S7 = 23,
        T8 = 24, T9 = 25, K0 = 26, K1 = 27, GP = 28, SP = 29, FP = 30, RA = 31
    };

    // VU0 dest mask bits: X=8, Y=4, Z=2, W=1
    static constexpr u32 MASK_Z    = 0x2u;
    static constexpr u32 MASK_XY   = 0xCu;
    static constexpr u32 MASK_XYZ  = 0xEu;
    static constexpr u32 MASK_XYZW = 0xFu;

    u32 current_pc() const {
        return CODE_BASE + static_cast<u32>(code_.size() * 4);
    }

    void label(const std::string& name) { labels_[name] = current_pc(); }
    void emit(u32 instr) { code_.push_back(instr); }

    static constexpr u32 enc_r(u32 op, u32 rs, u32 rt, u32 rd, u32 sa, u32 fn) {
        return (op << 26) | (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn;
    }
    static constexpr u32 enc_i(u32 op, u32 rs, u32 rt, s32 imm) {
        return (op << 26) | (rs << 21) | (rt << 16) | (static_cast<u32>(imm) & 0xFFFFu);
    }

    // Core MIPS R5900 ALU / Memory / Branch
    void nop() { emit(0); }
    void addiu(u32 rt, u32 rs, s32 imm) { emit(enc_i(0x09, rs, rt, imm)); }
    void andi(u32 rt, u32 rs, u32 imm)  { emit(enc_i(0x0C, rs, rt, static_cast<s32>(imm))); }
    void ori(u32 rt, u32 rs, u32 imm)   { emit(enc_i(0x0D, rs, rt, static_cast<s32>(imm))); }
    void lui(u32 rt, u32 imm)           { emit(enc_i(0x0F, 0, rt, static_cast<s32>(imm))); }
    void slti(u32 rt, u32 rs, s32 imm)  { emit(enc_i(0x0A, rs, rt, imm)); }

    void addu(u32 rd, u32 rs, u32 rt)   { emit(enc_r(0x00, rs, rt, rd, 0, 0x21)); }
    void subu(u32 rd, u32 rs, u32 rt)   { emit(enc_r(0x00, rs, rt, rd, 0, 0x23)); }
    void or_(u32 rd, u32 rs, u32 rt)    { emit(enc_r(0x00, rs, rt, rd, 0, 0x25)); }
    void sll(u32 rd, u32 rt, u32 sa)    { emit(enc_r(0x00, 0, rt, rd, sa, 0x00)); }
    void srl(u32 rd, u32 rt, u32 sa)    { emit(enc_r(0x00, 0, rt, rd, sa, 0x02)); }
    void dsll32(u32 rd, u32 rt, u32 sa) { emit(enc_r(0x00, 0, rt, rd, sa, 0x3C)); }
    void jr(u32 rs)                     { emit(enc_r(0x00, rs, 0, 0, 0, 0x08)); }
    void syscall()                      { emit(enc_r(0x00, 0, 0, 0, 0, 0x0C)); }
    void pcpyld(u32 rd, u32 rs, u32 rt) { emit(enc_r(0x1C, rs, rt, rd, 0x0E, 0x09)); }

    void lw(u32 rt, s32 off, u32 rs)    { emit(enc_i(0x23, rs, rt, off)); }
    void sw(u32 rt, s32 off, u32 rs)    { emit(enc_i(0x2B, rs, rt, off)); }
    void sq(u32 rt, s32 off, u32 rs)    { emit(enc_i(0x1F, rs, rt, off)); }

    // COP1 Single-Precision FPU
    void lwc1(u32 ft, s32 off, u32 rs)      { emit(enc_i(0x31, rs, ft, off)); }
    void swc1(u32 ft, s32 off, u32 rs)      { emit(enc_i(0x39, rs, ft, off)); }
    void mul_s(u32 fd, u32 fs, u32 ft)      { emit(enc_r(0x11, 0x10, ft, fs, fd, 0x02)); }
    void neg_s(u32 fd, u32 fs)              { emit(enc_r(0x11, 0x10, 0, fs, fd, 0x07)); }

    // COP2 VU0 Macro-Mode SIMD
    void lqc2(u32 ft, s32 off, u32 rs)      { emit(enc_i(0x36, rs, ft, off)); }
    void sqc2(u32 ft, s32 off, u32 rs)      { emit(enc_i(0x3E, rs, ft, off)); }

    static constexpr u32 enc_vu_sp1(u32 dest, u32 ft, u32 fs, u32 fd, u32 fn) {
        return (0x12u << 26) | (1u << 25) | ((dest & 0xFu) << 21) | (ft << 16) | (fs << 11) | (fd << 6) | fn;
    }
    static constexpr u32 enc_vu_sp2(u32 dest, u32 ft, u32 fs, u32 sp2) {
        u32 fd = (sp2 >> 2) & 0x1Fu;
        u32 fn = 0x3Cu | (sp2 & 3u);
        return (0x12u << 26) | (1u << 25) | ((dest & 0xFu) << 21) | (ft << 16) | (fs << 11) | (fd << 6) | fn;
    }

    void vmulax(u32 dest, u32 fs, u32 ft)   { emit(enc_vu_sp2(dest, ft, fs, 0x18)); }
    void vmadday(u32 dest, u32 fs, u32 ft)  { emit(enc_vu_sp2(dest, ft, fs, 0x09)); }
    void vmaddaz(u32 dest, u32 fs, u32 ft)  { emit(enc_vu_sp2(dest, ft, fs, 0x0A)); }
    void vmaddw(u32 dest, u32 fd, u32 fs, u32 ft) { emit(enc_vu_sp1(dest, ft, fs, fd, 0x0B)); }
    void vdiv(u32 fs, u32 fsf, u32 ft, u32 ftf) {
        u32 field = ((ftf & 3u) << 2) | (fsf & 3u);
        emit(enc_vu_sp2(field, ft, fs, 0x38));
    }
    void vmulq(u32 dest, u32 fd, u32 fs)    { emit(enc_vu_sp1(dest, 0, fs, fd, 0x1C)); }
    void vaddq(u32 dest, u32 fd, u32 fs)    { emit(enc_vu_sp1(dest, 0, fs, fd, 0x20)); }
    void vmul(u32 dest, u32 fd, u32 fs, u32 ft) { emit(enc_vu_sp1(dest, ft, fs, fd, 0x2A)); }
    void vadd(u32 dest, u32 fd, u32 fs, u32 ft) { emit(enc_vu_sp1(dest, ft, fs, fd, 0x28)); }
    void vftoi0(u32 dest, u32 ft, u32 fs)   { emit(enc_vu_sp2(dest, ft, fs, 0x14)); }
    void vftoi4(u32 dest, u32 ft, u32 fs)   { emit(enc_vu_sp2(dest, ft, fs, 0x15)); }

    void li(u32 rt, u32 value) {
        if (value <= 0xFFFFu) {
            ori(rt, ZERO, value);
        } else {
            lui(rt, (value >> 16) & 0xFFFFu);
            if ((value & 0xFFFFu) != 0) ori(rt, rt, value & 0xFFFFu);
        }
    }

    void beq(u32 rs, u32 rt, const std::string& target) {
        fixups_.push_back({code_.size(), target, FixupType::Branch});
        emit(enc_i(0x04, rs, rt, 0));
    }
    void bne(u32 rs, u32 rt, const std::string& target) {
        fixups_.push_back({code_.size(), target, FixupType::Branch});
        emit(enc_i(0x05, rs, rt, 0));
    }
    void j(const std::string& target) {
        fixups_.push_back({code_.size(), target, FixupType::Jump});
        emit(0x02u << 26);
    }
    void jal(const std::string& target) {
        fixups_.push_back({code_.size(), target, FixupType::Jump});
        emit(0x03u << 26);
    }

    std::vector<u32> finish() {
        for (const auto& f : fixups_) {
            u32 target_pc = labels_.at(f.label);
            u32 instr_pc  = CODE_BASE + static_cast<u32>(f.index * 4);
            if (f.type == FixupType::Branch) {
                s32 delta = static_cast<s32>(target_pc - (instr_pc + 4)) >> 2;
                code_[f.index] = (code_[f.index] & 0xFFFF0000u) | (static_cast<u32>(delta) & 0xFFFFu);
            } else {
                u32 jfield = (target_pc >> 2) & 0x03FFFFFFu;
                code_[f.index] = (code_[f.index] & 0xFC000000u) | jfield;
            }
        }
        return code_;
    }

private:
    enum class FixupType { Branch, Jump };
    struct Fixup {
        std::size_t index;
        std::string label;
        FixupType type;
    };

    std::vector<u32> code_;
    std::map<std::string, u32> labels_;
    std::vector<Fixup> fixups_;
};

// Build .rodata section at DATA_BASE (0x00102000):
// +0x0000: 256-entry float sine table (1024 bytes)
// +0x0400: 8 cube vertices float[4] (128 bytes)
// +0x0480: 12 cube triangles {i0, i1, i2, face_rgba} (192 bytes)
// +0x0540: 8 per-vertex highlight tint RGBA colors (32 bytes)
// +0x0560: VU0 screen scale VF20 = (260, 260, 65536, 1) (16 bytes)
// +0x0570: VU0 screen center VF21 = (355, 205, 0, 0) (16 bytes)
// +0x0580: float camera Z normal = 4.2f, zoomed = 3.2f, 1.0f, 0.0f (16 bytes)
std::vector<u8> build_rodata_section() {
    std::vector<u8> data(0x0600, 0);
    auto put_f32 = [&](std::size_t off, float v) { std::memcpy(data.data() + off, &v, 4); };
    auto put_u32 = [&](std::size_t off, u32 v)   { std::memcpy(data.data() + off, &v, 4); };

    // 1) Sine table (256 entries = full 2*pi circle)
    constexpr double TWO_PI = 6.28318530717958647692;
    for (int i = 0; i < 256; ++i) {
        put_f32(static_cast<std::size_t>(i * 4), static_cast<float>(std::sin(TWO_PI * i / 256.0)));
    }

    // 2) 8 Cube Vertices (x, y, z, 1.0f) at +0x0400
    const float verts[8][4] = {
        {-1.0f, -1.0f, -1.0f, 1.0f}, // 0
        { 1.0f, -1.0f, -1.0f, 1.0f}, // 1
        { 1.0f,  1.0f, -1.0f, 1.0f}, // 2
        {-1.0f,  1.0f, -1.0f, 1.0f}, // 3
        {-1.0f, -1.0f,  1.0f, 1.0f}, // 4
        { 1.0f, -1.0f,  1.0f, 1.0f}, // 5
        { 1.0f,  1.0f,  1.0f, 1.0f}, // 6
        {-1.0f,  1.0f,  1.0f, 1.0f}, // 7
    };
    for (int i = 0; i < 8; ++i) {
        for (int c = 0; c < 4; ++c) {
            put_f32(0x0400u + static_cast<std::size_t>(i * 16 + c * 4), verts[i][c]);
        }
    }

    // 3) 12 Cube Triangles (6 faces * 2 tris) at +0x0480: {i0, i1, i2, face_color}
    // RGBAQ little-endian: 0xAABBGGRR (A=0x80)
    const u32 tris[12][4] = {
        // Front (-Z): PlayStation Electric Blue
        {0, 1, 2, 0x80FF7818u}, {0, 2, 3, 0x80FF7818u},
        // Back (+Z): Vibrant Magenta
        {5, 4, 7, 0x80D824F8u}, {5, 7, 6, 0x80D824F8u},
        // Right (+X): Neon Cyan
        {1, 5, 6, 0x80F8E018u}, {1, 6, 2, 0x80F8E018u},
        // Left (-X): Emerald Green
        {4, 0, 3, 0x8058E828u}, {4, 3, 7, 0x8058E828u},
        // Top (-Y): Golden Amber
        {4, 5, 1, 0x8020C8FFu}, {4, 1, 0, 0x8020C8FFu},
        // Bottom (+Y): Royal Violet
        {3, 2, 6, 0x80FF3888u}, {3, 6, 7, 0x80FF3888u},
    };
    for (int t = 0; t < 12; ++t) {
        for (int c = 0; c < 4; ++c) {
            put_u32(0x0480u + static_cast<std::size_t>(t * 16 + c * 4), tris[t][c]);
        }
    }

    // 4) Per-vertex Gouraud corner highlight colors at +0x0540
    const u32 vcols[8] = {
        0x80FFE890u, 0x8090F0FFu, 0x80FF70E0u, 0x8080FF98u,
        0x8070D8FFu, 0x80FFB860u, 0x80F888FFu, 0x8098FFF0u
    };
    for (int i = 0; i < 8; ++i) {
        put_u32(0x0540u + static_cast<std::size_t>(i * 4), vcols[i]);
    }

    // 5) VU0 projection constants at +0x0560
    put_f32(0x0560u + 0,  270.0f);   // X focal scale
    put_f32(0x0560u + 4,  270.0f);   // Y focal scale
    put_f32(0x0560u + 8,  65536.0f); // Z depth scale (PS2 Z-buffer GEQUAL)
    put_f32(0x0560u + 12, 1.0f);

    put_f32(0x0570u + 0,  360.0f);   // Screen center X
    put_f32(0x0570u + 4,  208.0f);   // Screen center Y
    put_f32(0x0570u + 8,  0.0f);
    put_f32(0x0570u + 12, 0.0f);

    put_f32(0x0580u + 0,  4.1f);     // Normal camera distance
    put_f32(0x0580u + 4,  3.1f);     // Zoomed camera distance (when holding CROSS)
    put_f32(0x0580u + 8,  1.0f);     // 1.0f
    put_f32(0x0580u + 12, 0.0f);     // 0.0f

    return data;
}

// Pack .text (0x00100000) and .rodata (0x00102000) into a valid 2-segment ELF32 MIPS PS2 binary.
std::vector<u8> pack_elf32_mips_2seg(const std::vector<u32>& code, const std::vector<u8>& rodata) {
    struct Elf32Header {
        u8  e_ident[16];
        u16 e_type;
        u16 e_machine;
        u32 e_version;
        u32 e_entry;
        u32 e_phoff;
        u32 e_shoff;
        u32 e_flags;
        u16 e_ehsize;
        u16 e_phentsize;
        u16 e_phnum;
        u16 e_shentsize;
        u16 e_shnum;
        u16 e_shstrndx;
    };

    struct Elf32ProgramHeader {
        u32 p_type;
        u32 p_offset;
        u32 p_vaddr;
        u32 p_paddr;
        u32 p_filesz;
        u32 p_memsz;
        u32 p_flags;
        u32 p_align;
    };

    constexpr u32 CODE_OFFSET = 0x100u;
    const u32 code_bytes = static_cast<u32>(code.size() * 4);
    const u32 data_offset = (CODE_OFFSET + code_bytes + 0xFFu) & ~0xFFu;
    const u32 data_bytes = static_cast<u32>(rodata.size());

    Elf32Header eh{};
    eh.e_ident[0] = 0x7F;
    eh.e_ident[1] = 'E';
    eh.e_ident[2] = 'L';
    eh.e_ident[3] = 'F';
    eh.e_ident[4] = 1;
    eh.e_ident[5] = 1;
    eh.e_ident[6] = 1;
    eh.e_type      = 2;
    eh.e_machine   = 8;
    eh.e_version   = 1;
    eh.e_entry     = MipsAsm::CODE_BASE;
    eh.e_phoff     = sizeof(Elf32Header);
    eh.e_flags     = 0x20924001u;
    eh.e_ehsize    = sizeof(Elf32Header);
    eh.e_phentsize = sizeof(Elf32ProgramHeader);
    eh.e_phnum     = 2;

    Elf32ProgramHeader ph[2]{};
    ph[0].p_type   = 1; // PT_LOAD (.text)
    ph[0].p_offset = CODE_OFFSET;
    ph[0].p_vaddr  = MipsAsm::CODE_BASE;
    ph[0].p_paddr  = MipsAsm::CODE_BASE;
    ph[0].p_filesz = code_bytes;
    ph[0].p_memsz  = code_bytes;
    ph[0].p_flags  = 5;
    ph[0].p_align  = 16;

    ph[1].p_type   = 1; // PT_LOAD (.rodata)
    ph[1].p_offset = data_offset;
    ph[1].p_vaddr  = MipsAsm::DATA_BASE;
    ph[1].p_paddr  = MipsAsm::DATA_BASE;
    ph[1].p_filesz = data_bytes;
    ph[1].p_memsz  = data_bytes;
    ph[1].p_flags  = 4;
    ph[1].p_align  = 16;

    std::vector<u8> out(data_offset + data_bytes, 0);
    std::memcpy(out.data(), &eh, sizeof(eh));
    std::memcpy(out.data() + sizeof(eh), ph, sizeof(ph));
    std::memcpy(out.data() + CODE_OFFSET, code.data(), code_bytes);
    std::memcpy(out.data() + data_offset, rodata.data(), data_bytes);
    return out;
}

} // namespace

std::vector<u8> build_demo_homebrew_elf() {
    MipsAsm a;
    using R = MipsAsm::Reg;

    // Scratchpad layout (16 KB @ 0x70000000):
    // 0x70000000: VIF1 DIRECT header (1 qword) + GIFtag (1 qword) + GIF A+D packet
    // 0x70003800: 4x4 rotation/translation matrix columns (4 qwords = 64 bytes)
    // 0x70003900: 8 projected screen vertices {x_fp, y_fp, z_int, _} (8 qwords = 128 bytes)
    constexpr u32 SPR_MAT_BASE  = EE_SCRATCHPAD_BASE + 0x3800u;
    constexpr u32 SPR_PROJ_BASE = EE_SCRATCHPAD_BASE + 0x3900u;

    // -------------------------------------------------------------------------
    // Entry point (_start @ 0x00100000)
    // -------------------------------------------------------------------------
    a.label("start");
    a.addiu(R::V1, R::ZERO, 0x02); // BIOS HLE SetGsCrt
    a.syscall();

    // Play atmospheric PlayStation 2-inspired polyphonic triad on SPU2 (0x1000F600)
    a.li(R::T6, 0x1000F600u);
    // Voice 0: 147 Hz (D3 bass sine, 1600 ms)
    a.addiu(R::T0, R::ZERO, 0);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 147);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x009000B0u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80006401u);          a.sw(R::T0, 0x0C, R::T6); // KEY_ON, 1600ms, SINE
    // Voice 1: 220 Hz (A3 fifth sine, 1800 ms)
    a.addiu(R::T0, R::ZERO, 1);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 220);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x00B00080u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80007081u);          a.sw(R::T0, 0x0C, R::T6);
    // Voice 2: 330 Hz (E4 shimmer triangle, 2000 ms)
    a.addiu(R::T0, R::ZERO, 2);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 330);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x00700090u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80007D02u);          a.sw(R::T0, 0x0C, R::T6); // TRI wave

    // Load VU0 projection constants into VF20 (scale) and VF21 (center) once!
    a.li(R::T0, MipsAsm::DATA_BASE);
    a.lqc2(20, 0x0560, R::T0); // VF20 = (270, 270, 65536, 1)
    a.lqc2(21, 0x0570, R::T0); // VF21 = (360, 208, 0, 0)

    // Persistent state registers:
    // $s0 = Scratchpad base (0x70000000)
    a.li(R::S0, EE_SCRATCHPAD_BASE);
    // $s1 = 3D cube yaw angle (0..255), $s2 = pitch angle (0..255)
    a.addiu(R::S1, R::ZERO, 24);
    a.addiu(R::S2, R::ZERO, 36);
    // $s3 = .rodata base (0x00102000)
    a.li(R::S3, MipsAsm::DATA_BASE);
    // $s4 = shade mode (0 = Gouraud gradient faces, 1 = flat crisp neon faces)
    a.addiu(R::S4, R::ZERO, 0);
    // $s5 = DualShock player craft X (140), $s6 = player craft Y (224)
    a.addiu(R::S5, R::ZERO, 140);
    a.addiu(R::S6, R::ZERO, 224);
    // $s7 = frame counter, $t8 = color theme (0..2)
    a.addiu(R::S7, R::ZERO, 0);
    a.addiu(R::T8, R::ZERO, 0);

    // -------------------------------------------------------------------------
    // Main 60 FPS 3D Loop
    // -------------------------------------------------------------------------
    a.label("frame_loop");

    // 1) Read DualShock 2 Pad MMIO (0x1000F500) into $a3
    a.li(R::T6, PAD_MMIO_ADDR);
    a.lw(R::A3, 0, R::T6);

    // 2) Build 4x4 3D Rotation + Translation Matrix in Scratchpad (0x70003800) using COP1 FPU!
    // Load sy = sin(yaw), cy = cos(yaw), sp = sin(pitch), cp = cos(pitch)
    a.andi(R::T0, R::S1, 0xFFu);
    a.sll(R::T0, R::T0, 2);
    a.addu(R::T0, R::S3, R::T0);
    a.lwc1(0, 0, R::T0);              // $f0 = sy

    a.addiu(R::T0, R::S1, 64);
    a.andi(R::T0, R::T0, 0xFFu);
    a.sll(R::T0, R::T0, 2);
    a.addu(R::T0, R::S3, R::T0);
    a.lwc1(1, 0, R::T0);              // $f1 = cy

    a.andi(R::T0, R::S2, 0xFFu);
    a.sll(R::T0, R::T0, 2);
    a.addu(R::T0, R::S3, R::T0);
    a.lwc1(2, 0, R::T0);              // $f2 = sp

    a.addiu(R::T0, R::S2, 64);
    a.andi(R::T0, R::T0, 0xFFu);
    a.sll(R::T0, R::T0, 2);
    a.addu(R::T0, R::S3, R::T0);
    a.lwc1(3, 0, R::T0);              // $f3 = cp

    // Derived matrix entries via COP1 FPU:
    a.mul_s(4, 2, 0);                 // $f4 = sp * sy
    a.mul_s(5, 3, 0);                 // $f5 = cp * sy
    a.neg_s(6, 2);                    // $f6 = -sp
    a.neg_s(7, 0);                    // $f7 = -sy
    a.mul_s(8, 2, 1);                 // $f8 = sp * cy
    a.mul_s(9, 3, 1);                 // $f9 = cp * cy
    a.lwc1(10, 0x058C, R::S3);        // $f10 = 0.0f
    a.lwc1(11, 0x0588, R::S3);        // $f11 = 1.0f

    // Camera Z distance: 4.1f normal, 3.1f when holding CROSS (zoom!)
    a.lwc1(12, 0x0580, R::S3);        // $f12 = 4.1f
    a.andi(R::T0, R::A3, PadButton::CROSS);
    a.beq(R::T0, R::ZERO, "store_mat");
    a.nop();
    a.lwc1(12, 0x0584, R::S3);        // $f12 = 3.1f (zoomed)

    a.label("store_mat");
    a.li(R::T1, SPR_MAT_BASE);
    // Column 0 (VF01): (cy, sp*sy, cp*sy, 0)
    a.swc1(1,  0, R::T1);
    a.swc1(4,  4, R::T1);
    a.swc1(5,  8, R::T1);
    a.swc1(10, 12, R::T1);
    // Column 1 (VF02): (0, cp, -sp, 0)
    a.swc1(10, 16, R::T1);
    a.swc1(3,  20, R::T1);
    a.swc1(6,  24, R::T1);
    a.swc1(10, 28, R::T1);
    // Column 2 (VF03): (-sy, sp*cy, cp*cy, 0)
    a.swc1(7,  32, R::T1);
    a.swc1(8,  36, R::T1);
    a.swc1(9,  40, R::T1);
    a.swc1(10, 44, R::T1);
    // Column 3 (VF04): (0, 0, Z_cam, 1)
    a.swc1(10, 48, R::T1);
    a.swc1(10, 52, R::T1);
    a.swc1(12, 56, R::T1);
    a.swc1(11, 60, R::T1);

    // Load 4x4 matrix into VU0 VF01..VF04 via real LQC2 instructions!
    a.lqc2(1, 0,  R::T1);
    a.lqc2(2, 16, R::T1);
    a.lqc2(3, 32, R::T1);
    a.lqc2(4, 48, R::T1);

    // 3) Transform & Perspective-Project all 8 cube vertices on VU0 (COP2 SIMD)!
    a.addiu(R::T2, R::S3, 0x0400);    // src vertex pointer
    a.li(R::T3, SPR_PROJ_BASE);       // dst projected vertex pointer
    a.addiu(R::T4, R::ZERO, 8);       // vertex counter

    a.label("vu0_xform_loop");
    a.lqc2(5, 0, R::T2);                              // VF05 = (x, y, z, 1)
    a.vmulax(MipsAsm::MASK_XYZW, 1, 5);               // ACC  = VF01 * VF05.x
    a.vmadday(MipsAsm::MASK_XYZW, 2, 5);              // ACC += VF02 * VF05.y
    a.vmaddaz(MipsAsm::MASK_XYZW, 3, 5);              // ACC += VF03 * VF05.z
    a.vmaddw(MipsAsm::MASK_XYZW, 6, 4, 5);            // VF06 = ACC + VF04 * VF05.w
    a.vdiv(0, 3, 6, 2);                               // Q = VF00.w (1.0) / VF06.z
    a.vmulq(MipsAsm::MASK_XY, 7, 6);                  // VF07.xy = VF06.xy * Q
    a.vaddq(MipsAsm::MASK_Z, 7, 0);                   // VF07.z  = 0.0 + Q = 1/z (higher = closer!)
    a.vmul(MipsAsm::MASK_XYZ, 7, 7, 20);              // VF07.xyz *= (270, 270, 65536)
    a.vadd(MipsAsm::MASK_XY, 7, 7, 21);               // VF07.xy  += (360, 208)
    a.vftoi4(MipsAsm::MASK_XY, 8, 7);                 // VF08.xy = 12.4 fixed-point screen coords
    a.vftoi0(MipsAsm::MASK_Z, 8, 7);                  // VF08.z  = 32-bit integer Z for GS Z-buffer
    a.sqc2(8, 0, R::T3);                              // Store projected vertex in Scratchpad!
    a.addiu(R::T2, R::T2, 16);
    a.addiu(R::T3, R::T3, 16);
    a.addiu(R::T4, R::T4, -1);
    a.bne(R::T4, R::ZERO, "vu0_xform_loop");
    a.nop();

    // 4) Start building GIF A+D Packet in Scratchpad
    // Reserve qword 0 (0x00) for VIF1 DIRECT header, qword 1 (0x10) for GIFtag!
    a.addiu(R::T9, R::S0, 32);

    // 4a) Enable Z-Buffer clear mode: TEST_1 (0x47) = ZTE=1, ZTST=1 (ALWAYS), ZBUF_1 (0x4E) = ZMSK=0
    a.li(R::A0, 0x00030000u);
    a.addiu(R::A1, R::ZERO, 0x47); // TEST_1
    a.jal("emit_ad");
    a.nop();

    a.addiu(R::A0, R::ZERO, 0);
    a.addiu(R::A1, R::ZERO, 0x4E); // ZBUF_1 (ZMSK=0)
    a.jal("emit_ad");
    a.nop();

    // 4b) Clear Color + Z-Buffer (Z=0) with Fullscreen SPRITE
    a.addiu(R::A0, R::ZERO, 0x06); // PRIM = SPRITE
    a.addiu(R::A1, R::ZERO, 0x00);
    a.jal("emit_ad");
    a.nop();

    a.li(R::A0, 0x8020100Au); // Deep PlayStation midnight navy
    a.addiu(R::T0, R::ZERO, 1);
    a.bne(R::T8, R::T0, "bg_chk2");
    a.nop();
    a.li(R::A0, 0x80240C1Eu); // Violet midnight
    a.label("bg_chk2");
    a.addiu(R::T0, R::ZERO, 2);
    a.bne(R::T8, R::T0, "bg_chk3");
    a.nop();
    a.li(R::A0, 0x8012220Cu); // Emerald dark
    a.label("bg_chk3");
    a.addiu(R::A1, R::ZERO, 0x01); // RGBAQ
    a.jal("emit_ad");
    a.nop();

    a.addiu(R::A0, R::ZERO, 0);
    a.addiu(R::A1, R::ZERO, 0);
    a.jal("emit_xyz2");
    a.nop();
    a.addiu(R::A0, R::ZERO, 640);
    a.addiu(R::A1, R::ZERO, 448);
    a.jal("emit_xyz2");
    a.nop();

    // 4c) Retro Horizontal Grid + Glowing Horizon Bar (at Z=0)
    a.addiu(R::A0, R::ZERO, 0x01); // LINE
    a.addiu(R::A1, R::ZERO, 0x00);
    a.jal("emit_ad");
    a.nop();

    a.li(R::A0, 0x805C3018u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();

    a.addiu(R::T4, R::ZERO, 0);
    a.label("grid_loop");
    a.andi(R::T5, R::S7, 0x0Fu);
    a.sll(R::T6, R::T4, 5);
    a.addu(R::T5, R::T5, R::T6);
    a.addiu(R::T5, R::T5, 252);

    a.addiu(R::A0, R::ZERO, 0);
    a.addu(R::A1, R::T5, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    a.addiu(R::A0, R::ZERO, 640);
    a.addu(R::A1, R::T5, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    a.addiu(R::T4, R::T4, 1);
    a.slti(R::T0, R::T4, 7);
    a.bne(R::T0, R::ZERO, "grid_loop");
    a.nop();

    a.addiu(R::A0, R::ZERO, 0x06); // SPRITE horizon bar
    a.addiu(R::A1, R::ZERO, 0x00);
    a.jal("emit_ad");
    a.nop();
    a.li(R::A0, 0x80FF9020u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::ZERO, 0);
    a.addiu(R::A1, R::ZERO, 248);
    a.jal("emit_xyz2");
    a.nop();
    a.addiu(R::A0, R::ZERO, 640);
    a.addiu(R::A1, R::ZERO, 251);
    a.jal("emit_xyz2");
    a.nop();

    // 4d) Enable Real PS2 Hardware 3D Z-Buffering: TEST_1 = ZTE=1, ZTST=2 (GEQUAL)
    a.li(R::A0, 0x00050000u);
    a.addiu(R::A1, R::ZERO, 0x47); // TEST_1
    a.jal("emit_ad");
    a.nop();

    // PRIM = 0x0B (Gouraud Triangle) or 0x03 (Flat Triangle when $s4 == 1)
    a.addiu(R::A0, R::ZERO, 0x0B);
    a.beq(R::S4, R::ZERO, "set_cube_prim");
    a.nop();
    a.addiu(R::A0, R::ZERO, 0x03);
    a.label("set_cube_prim");
    a.addiu(R::A1, R::ZERO, 0x00); // PRIM
    a.jal("emit_ad");
    a.nop();

    // 4e) Emit all 12 3D Cube Triangles from CUBE_TRIS (+0x0480) using VU0 projected vertices!
    a.addiu(R::T4, R::S3, 0x0480);    // tri_ptr
    a.addiu(R::T5, R::ZERO, 12);      // 12 triangles

    a.label("cube_tri_loop");
    a.lw(R::T6, 12, R::T4);           // $t6 = face_color

    // Vertex 0: face color
    a.addu(R::A0, R::T6, R::ZERO);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.lw(R::A0, 0, R::T4);            // i0
    a.jal("emit_proj_vert");
    a.nop();

    // Vertex 1: per-vertex highlight tint (for silky Gouraud gradient across each face!)
    a.lw(R::T7, 4, R::T4);            // i1
    a.sll(R::T0, R::T7, 2);
    a.addu(R::T0, R::S3, R::T0);
    a.lw(R::A0, 0x0540, R::T0);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addu(R::A0, R::T7, R::ZERO);
    a.jal("emit_proj_vert");
    a.nop();

    // Vertex 2: face color (also serves as flat-mode provoking color!)
    a.addu(R::A0, R::T6, R::ZERO);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.lw(R::A0, 8, R::T4);            // i2
    a.jal("emit_proj_vert");
    a.nop();

    a.addiu(R::T4, R::T4, 16);
    a.addiu(R::T5, R::T5, -1);
    a.bne(R::T5, R::ZERO, "cube_tri_loop");
    a.nop();

    // 4f) Draw Player-Controlled DualShock Craft on top (TEST_1 = ALWAYS)
    a.li(R::A0, 0x00030000u);
    a.addiu(R::A1, R::ZERO, 0x47);
    a.jal("emit_ad");
    a.nop();

    a.addiu(R::A0, R::ZERO, 0x0B); // Gouraud Triangle
    a.addiu(R::A1, R::ZERO, 0x00);
    a.jal("emit_ad");
    a.nop();

    // Upper wing
    a.li(R::A0, 0x80FFFFFFu);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, 32);
    a.addu(R::A1, R::S6, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    a.li(R::A0, 0x80FFCC00u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, -22);
    a.addiu(R::A1, R::S6, -22);
    a.jal("emit_xyz2");
    a.nop();

    a.li(R::A0, 0x80FF4040u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, -10);
    a.addu(R::A1, R::S6, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    // Lower wing
    a.li(R::A0, 0x80FFFFFFu);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, 32);
    a.addu(R::A1, R::S6, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    a.li(R::A0, 0x80FF4040u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, -10);
    a.addu(R::A1, R::S6, R::ZERO);
    a.jal("emit_xyz2");
    a.nop();

    a.li(R::A0, 0x80AAFF00u);
    a.addiu(R::A1, R::ZERO, 0x01);
    a.jal("emit_ad");
    a.nop();
    a.addiu(R::A0, R::S5, -22);
    a.addiu(R::A1, R::S6, 22);
    a.jal("emit_xyz2");
    a.nop();

    // 5) Patch VIF1 DIRECT header @ 0($s0) & GIFtag @ 16($s0), then kick DMAC Channel 1 (VIF1 -> GIF PATH2)!
    // total_qwc = ($t9 - $s0) >> 4, gif_qwc = total_qwc - 1, nloop = gif_qwc - 1
    a.subu(R::T2, R::T9, R::S0);
    a.srl(R::T2, R::T2, 4);           // $t2 = total QWC for DMAC Ch1
    a.addiu(R::T3, R::T2, -1);        // $t3 = gif_qwc (passed to VIF1 DIRECT)

    // Write VIF1 DIRECT header at Scratchpad[0..15]: {0, 0, 0, (0x50 << 24) | gif_qwc}
    a.sw(R::ZERO, 0, R::S0);
    a.sw(R::ZERO, 4, R::S0);
    a.sw(R::ZERO, 8, R::S0);
    a.lui(R::T0, 0x5000u);            // VIF_DIRECT opcode 0x50 in bits [31:24]
    a.or_(R::T0, R::T0, R::T3);
    a.sw(R::T0, 12, R::S0);

    // Write GIFtag at Scratchpad[16..31]: NLOOP = gif_qwc - 1, EOP = 1, NREG = 1, REGS = 0xE (A+D)
    a.addiu(R::T3, R::T3, -1);
    a.ori(R::T3, R::T3, 0x8000u);
    a.lui(R::T4, 0x1000u);
    a.dsll32(R::T4, R::T4, 0);
    a.or_(R::T3, R::T3, R::T4);
    a.addiu(R::T5, R::ZERO, 0x0E);
    a.pcpyld(R::T0, R::T5, R::T3);
    a.sq(R::T0, 16, R::S0);

    // Kick DMAC Channel 1 (VIF1 @ 0x10009000): MADR = 0x80000000 (Scratchpad), QWC = $t2, CHCR = 0x101
    a.li(R::T6, 0x10009000u);
    a.lui(R::T7, 0x8000u);
    a.sw(R::T7, 0x10, R::T6);         // D1_MADR
    a.sw(R::T2, 0x20, R::T6);         // D1_QWC
    a.ori(R::T7, R::ZERO, 0x0101u);
    a.sw(R::T7, 0x00, R::T6);         // D1_CHCR -> executes DMA Ch1 -> VIF1 DIRECT -> GIF -> GS!

    // 6) Process DualShock 2 Input (Ship movement + 3D cube spin/theme/shading controls)
    a.addiu(R::T4, R::ZERO, 5);
    a.andi(R::T0, R::A3, PadButton::CROSS);
    a.beq(R::T0, R::ZERO, "pad_up");
    a.nop();
    a.addiu(R::T4, R::ZERO, 10);

    a.label("pad_up");
    a.andi(R::T0, R::A3, PadButton::UP);
    a.beq(R::T0, R::ZERO, "pad_down");
    a.nop();
    a.subu(R::S6, R::S6, R::T4);
    a.addiu(R::S2, R::S2, -3);        // Tilt 3D cube pitch!

    a.label("pad_down");
    a.andi(R::T0, R::A3, PadButton::DOWN);
    a.beq(R::T0, R::ZERO, "pad_left");
    a.nop();
    a.addu(R::S6, R::S6, R::T4);
    a.addiu(R::S2, R::S2, 3);

    a.label("pad_left");
    a.andi(R::T0, R::A3, PadButton::LEFT);
    a.beq(R::T0, R::ZERO, "pad_right");
    a.nop();
    a.subu(R::S5, R::S5, R::T4);
    a.addiu(R::S1, R::S1, -4);        // Spin 3D cube yaw!

    a.label("pad_right");
    a.andi(R::T0, R::A3, PadButton::RIGHT);
    a.beq(R::T0, R::ZERO, "pad_faces");
    a.nop();
    a.addu(R::S5, R::S5, R::T4);
    a.addiu(R::S1, R::S1, 4);

    // Face buttons: Circle/Square/Triangle switch background theme, flat/Gouraud shading & trigger SPU2 chime
    a.label("pad_faces");
    a.li(R::T6, 0x1000F600u);
    a.andi(R::T0, R::A3, PadButton::CIRCLE);
    a.beq(R::T0, R::ZERO, "pad_sq");
    a.nop();
    a.addiu(R::T8, R::ZERO, 1);
    a.addiu(R::S4, R::ZERO, 1);       // Crisp flat-shaded cube faces
    a.addiu(R::T0, R::ZERO, 4);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 523);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x00780078u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80000961u);          a.sw(R::T0, 0x0C, R::T6); // 150ms C5 chime
    a.label("pad_sq");
    a.andi(R::T0, R::A3, PadButton::SQUARE);
    a.beq(R::T0, R::ZERO, "pad_tri");
    a.nop();
    a.addiu(R::T8, R::ZERO, 2);
    a.addiu(R::S4, R::ZERO, 0);       // Smooth Gouraud faces
    a.addiu(R::T0, R::ZERO, 4);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 659);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x00780078u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80000961u);          a.sw(R::T0, 0x0C, R::T6); // 150ms E5 chime
    a.label("pad_tri");
    a.andi(R::T0, R::A3, PadButton::TRIANGLE);
    a.beq(R::T0, R::ZERO, "clamp_ship");
    a.nop();
    a.addiu(R::T8, R::ZERO, 0);
    a.addiu(R::S4, R::ZERO, 0);
    a.addiu(R::T0, R::ZERO, 4);        a.sw(R::T0, 0x00, R::T6);
    a.addiu(R::T0, R::ZERO, 784);      a.sw(R::T0, 0x04, R::T6);
    a.li(R::T0, 0x00780078u);          a.sw(R::T0, 0x08, R::T6);
    a.li(R::T0, 0x80000961u);          a.sw(R::T0, 0x0C, R::T6); // 150ms G5 chime

    // Clamp player ship X in [36, 596], Y in [36, 412]
    a.label("clamp_ship");
    a.slti(R::T0, R::S5, 36);
    a.beq(R::T0, R::ZERO, "chk_px_max");
    a.nop();
    a.addiu(R::S5, R::ZERO, 36);
    a.label("chk_px_max");
    a.slti(R::T0, R::S5, 596);
    a.bne(R::T0, R::ZERO, "chk_py_min");
    a.nop();
    a.addiu(R::S5, R::ZERO, 596);

    a.label("chk_py_min");
    a.slti(R::T0, R::S6, 36);
    a.beq(R::T0, R::ZERO, "chk_py_max");
    a.nop();
    a.addiu(R::S6, R::ZERO, 36);
    a.label("chk_py_max");
    a.slti(R::T0, R::S6, 412);
    a.bne(R::T0, R::ZERO, "advance_rot");
    a.nop();
    a.addiu(R::S6, R::ZERO, 412);

    // Auto-spin 3D cube angles & VSync syscall
    a.label("advance_rot");
    a.addiu(R::S1, R::S1, 2);
    a.andi(R::S1, R::S1, 0xFFu);
    a.addiu(R::S2, R::S2, 1);
    a.andi(R::S2, R::S2, 0xFFu);
    a.addiu(R::S7, R::S7, 1);

    a.addiu(R::V1, R::ZERO, 0xFE);    // HLE WaitVSync
    a.syscall();
    a.j("frame_loop");
    a.nop();

    // -------------------------------------------------------------------------
    // Subroutine: emit_ad($a0 = 64-bit data, $a1 = 8-bit GS reg)
    // -------------------------------------------------------------------------
    a.label("emit_ad");
    a.pcpyld(R::T0, R::A1, R::A0);
    a.sq(R::T0, 0, R::T9);
    a.jr(R::RA);
    a.addiu(R::T9, R::T9, 16);

    // -------------------------------------------------------------------------
    // Subroutine: emit_xyz2($a0 = x_px, $a1 = y_px) -> Z = 0
    // -------------------------------------------------------------------------
    a.label("emit_xyz2");
    a.sll(R::T0, R::A0, 4);
    a.sll(R::T1, R::A1, 20);
    a.or_(R::T0, R::T0, R::T1);
    a.addiu(R::T1, R::ZERO, 0x05);
    a.pcpyld(R::T0, R::T1, R::T0);
    a.sq(R::T0, 0, R::T9);
    a.jr(R::RA);
    a.addiu(R::T9, R::T9, 16);

    // -------------------------------------------------------------------------
    // Subroutine: emit_proj_vert($a0 = vertex index 0..7)
    // Reads {x_fp, y_fp, z_int} from Scratchpad[SPR_PROJ_BASE + idx*16] and
    // emits 64-bit XYZ2 = (z_int << 32) | (y_fp << 16) | x_fp!
    // -------------------------------------------------------------------------
    a.label("emit_proj_vert");
    a.sll(R::T0, R::A0, 4);
    a.li(R::T1, SPR_PROJ_BASE);
    a.addu(R::T1, R::T1, R::T0);
    a.lw(R::T0, 0, R::T1);            // x_fp (12.4)
    a.andi(R::T0, R::T0, 0xFFFFu);
    a.lw(R::T2, 4, R::T1);            // y_fp (12.4)
    a.sll(R::T2, R::T2, 16);
    a.or_(R::T0, R::T0, R::T2);       // low 32 bits = (y_fp << 16) | x_fp
    a.lw(R::T2, 8, R::T1);            // z_int (32-bit Z-buffer depth)
    a.dsll32(R::T2, R::T2, 0);        // shift Z into bits [63:32]
    a.or_(R::T0, R::T0, R::T2);       // full 64-bit XYZ2!
    a.addiu(R::T1, R::ZERO, 0x05);    // GS reg 0x05 = XYZ2
    a.pcpyld(R::T0, R::T1, R::T0);
    a.sq(R::T0, 0, R::T9);
    a.jr(R::RA);
    a.addiu(R::T9, R::T9, 16);

    return pack_elf32_mips_2seg(a.finish(), build_rodata_section());
}

} // namespace ps2
