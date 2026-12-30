#include "ps2/vu.h"
#include "ps2/gif.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#define PS2_VU_NEON 1
#else
#define PS2_VU_NEON 0
#endif

namespace ps2 {

namespace {

inline float bc_lane(const VectorFloat& v, u8 bc) {
    return v.f[bc & 3];
}

inline VectorFloat vec_add(const VectorFloat& a, const VectorFloat& b) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t va = vld1q_f32(a.f);
    float32x4_t vb = vld1q_f32(b.f);
    vst1q_f32(out.f, vaddq_f32(va, vb));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] + b.f[i];
#endif
    return out;
}

inline VectorFloat vec_sub(const VectorFloat& a, const VectorFloat& b) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t va = vld1q_f32(a.f);
    float32x4_t vb = vld1q_f32(b.f);
    vst1q_f32(out.f, vsubq_f32(va, vb));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] - b.f[i];
#endif
    return out;
}

inline VectorFloat vec_mul(const VectorFloat& a, const VectorFloat& b) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t va = vld1q_f32(a.f);
    float32x4_t vb = vld1q_f32(b.f);
    vst1q_f32(out.f, vmulq_f32(va, vb));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] * b.f[i];
#endif
    return out;
}

inline VectorFloat vec_mul_scalar(const VectorFloat& a, float s) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t va = vld1q_f32(a.f);
    vst1q_f32(out.f, vmulq_n_f32(va, s));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] * s;
#endif
    return out;
}

inline VectorFloat vec_madd_scalar(const VectorFloat& acc, const VectorFloat& a, float s) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t vacc = vld1q_f32(acc.f);
    float32x4_t va   = vld1q_f32(a.f);
    vst1q_f32(out.f, vmlaq_n_f32(vacc, va, s));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = acc.f[i] + a.f[i] * s;
#endif
    return out;
}

inline VectorFloat vec_madd(const VectorFloat& acc, const VectorFloat& a, const VectorFloat& b) {
    VectorFloat out;
#if PS2_VU_NEON
    float32x4_t vacc = vld1q_f32(acc.f);
    float32x4_t va   = vld1q_f32(a.f);
    float32x4_t vb   = vld1q_f32(b.f);
    vst1q_f32(out.f, vmlaq_f32(vacc, va, vb));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = acc.f[i] + a.f[i] * b.f[i];
#endif
    return out;
}

inline VectorFloat vec_add_scalar(const VectorFloat& a, float s) {
    VectorFloat out;
#if PS2_VU_NEON
    vst1q_f32(out.f, vaddq_f32(vld1q_f32(a.f), vdupq_n_f32(s)));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] + s;
#endif
    return out;
}

inline VectorFloat vec_sub_scalar(const VectorFloat& a, float s) {
    VectorFloat out;
#if PS2_VU_NEON
    vst1q_f32(out.f, vsubq_f32(vld1q_f32(a.f), vdupq_n_f32(s)));
#else
    for (int i = 0; i < 4; ++i) out.f[i] = a.f[i] - s;
#endif
    return out;
}

} // namespace

VectorUnit::VectorUnit(int id, std::size_t code_mem_bytes, std::size_t data_mem_bytes, GraphicsInterface* gif)
    : id_(id), gif_(gif), code_mem_(code_mem_bytes, 0), data_mem_(data_mem_bytes, 0) {
    reset();
}

void VectorUnit::reset() {
    for (auto& v : vf_) v = VectorFloat{};
    vi_.fill(0);
    acc_ = VectorFloat{};
    q_ = 1.0f;
    i_ = 0.0f;
    clip_flags_ = 0;
    mac_flags_ = 0;
    micro_pc_ = 0;
    itop_ = 0;
    base_qw_ = 0;
    std::fill(code_mem_.begin(), code_mem_.end(), 0);
    std::fill(data_mem_.begin(), data_mem_.end(), 0);
    macro_ops_executed_ = 0;
    micro_ops_executed_ = 0;
    xgkicks_executed_ = 0;
    enforce_vf0();
}

void VectorUnit::enforce_vf0() {
    // On PlayStation 2 VU0/VU1, VF00 is permanently hardwired to (0.0, 0.0, 0.0, 1.0).
    vf_[0].f[0] = 0.0f;
    vf_[0].f[1] = 0.0f;
    vf_[0].f[2] = 0.0f;
    vf_[0].f[3] = 1.0f;
    vi_[0] = 0;
}

void VectorUnit::set_vf(int idx, const VectorFloat& v) {
    if ((idx & 31) != 0) vf_[idx & 31] = v;
    enforce_vf0();
}

void VectorUnit::set_vf_u128(int idx, const u128& q) {
    if ((idx & 31) != 0) vf_[idx & 31] = VectorFloat::from_u128(q);
    enforce_vf0();
}

void VectorUnit::apply_dest_mask(int fd, u8 dest_mask, const VectorFloat& res) {
    if ((fd & 31) == 0) return;
    // PS2 VU dest mask bits: bit 3=X, bit 2=Y, bit 1=Z, bit 0=W
    if (dest_mask & 0x8u) vf_[fd].f[0] = res.f[0];
    if (dest_mask & 0x4u) vf_[fd].f[1] = res.f[1];
    if (dest_mask & 0x2u) vf_[fd].f[2] = res.f[2];
    if (dest_mask & 0x1u) vf_[fd].f[3] = res.f[3];
    enforce_vf0();
}

void VectorUnit::apply_acc_mask(u8 dest_mask, const VectorFloat& res) {
    if (dest_mask & 0x8u) acc_.f[0] = res.f[0];
    if (dest_mask & 0x4u) acc_.f[1] = res.f[1];
    if (dest_mask & 0x2u) acc_.f[2] = res.f[2];
    if (dest_mask & 0x1u) acc_.f[3] = res.f[3];
}

void VectorUnit::write_code_word(u32 byte_offset, u32 word) {
    if (code_mem_.empty()) return;
    std::size_t off = static_cast<std::size_t>(byte_offset & ~3u) % code_mem_.size();
    std::memcpy(code_mem_.data() + off, &word, sizeof(word));
}

u64 VectorUnit::read_code_dword(u32 pc_idx) const {
    if (code_mem_.empty()) return 0;
    u32 max_pc = static_cast<u32>(code_mem_.size() / 8u);
    std::size_t off = static_cast<std::size_t>(pc_idx % max_pc) * 8u;
    u64 v = 0;
    std::memcpy(&v, code_mem_.data() + off, sizeof(v));
    return v;
}

bool VectorUnit::has_microprogram_at(u32 pc_idx) const {
    return read_code_dword(pc_idx) != 0 || read_code_dword(pc_idx + 1u) != 0;
}

void VectorUnit::write_data_qword(u32 qw_addr, const u128& q) {
    std::size_t off = (static_cast<std::size_t>(qw_addr) * 16u) % data_mem_.size();
    std::memcpy(data_mem_.data() + off, &q.lo, 8);
    std::memcpy(data_mem_.data() + off + 8, &q.hi, 8);
}

u128 VectorUnit::read_data_qword(u32 qw_addr) const {
    std::size_t off = (static_cast<std::size_t>(qw_addr) * 16u) % data_mem_.size();
    u128 q;
    std::memcpy(&q.lo, data_mem_.data() + off, 8);
    std::memcpy(&q.hi, data_mem_.data() + off + 8, 8);
    return q;
}

void VectorUnit::xgkick(u32 qw_addr) {
    if (!gif_) return;
    u32 max_qw = static_cast<u32>(data_mem_.size() / 16u);
    u32 cursor = qw_addr % max_qw;

    // Stream GIFtags until EOP=1 (capped at data_mem size for safety)
    for (u32 safety = 0; safety < max_qw; ) {
        u128 tag = read_data_qword(cursor);
        gif_->write_qword(tag);
        cursor = (cursor + 1u) % max_qw;
        ++safety;

        u32 nloop = static_cast<u32>(tag.lo & 0x7FFFu);
        bool eop  = ((tag.lo >> 15) & 1u) != 0;
        u8 flg    = static_cast<u8>((tag.lo >> 58) & 3u);
        u8 nreg   = static_cast<u8>((tag.lo >> 60) & 0xFu);
        if (nreg == 0) nreg = 16;

        u32 data_qws = 0;
        if (flg == 0) data_qws = nloop * nreg;          // PACKED
        else if (flg == 1) data_qws = (nloop * nreg + 1u) / 2u; // REGLIST
        else data_qws = nloop;                          // IMAGE

        for (u32 i = 0; i < data_qws && safety < max_qw; ++i, ++safety) {
            gif_->write_qword(read_data_qword(cursor));
            cursor = (cursor + 1u) % max_qw;
        }
        if (eop) break;
    }
    ++xgkicks_executed_;
}

void VectorUnit::execute_macro(u32 instr) {
    ++macro_ops_executed_;
    execute_upper(instr);
}

void VectorUnit::execute_upper(u32 instr) {
    // Standard PS2 COP2 / VU Upper 32-bit encoding:
    // bits [24:21] = dest mask (xyzw: bit24=x, bit23=y, bit22=z, bit21=w)
    // bits [20:16] = ft, [15:11] = fs, [10:6] = fd, [5:0] = funct
    const u8  dest = static_cast<u8>((instr >> 21) & 0xFu);
    const int ft   = static_cast<int>((instr >> 16) & 0x1Fu);
    const int fs   = static_cast<int>((instr >> 11) & 0x1Fu);
    const int fd   = static_cast<int>((instr >> 6)  & 0x1Fu);
    const u32 fn   = instr & 0x3Fu;

    if (fn < 0x3Cu) {
        switch (fn) {
            case 0x00: case 0x01: case 0x02: case 0x03: // VADDx/y/z/w
                apply_dest_mask(fd, dest, vec_add_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x04: case 0x05: case 0x06: case 0x07: // VSUBx/y/z/w
                apply_dest_mask(fd, dest, vec_sub_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x08: case 0x09: case 0x0A: case 0x0B: // VMADDx/y/z/w
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x0C: case 0x0D: case 0x0E: case 0x0F: // VMSUBx/y/z/w
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], -bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x10: case 0x11: case 0x12: case 0x13: { // VMAXx/y/z/w
                float s = bc_lane(vf_[ft], static_cast<u8>(fn & 3));
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmax(vf_[fs].f[k], s);
                apply_dest_mask(fd, dest, r);
                return;
            }
            case 0x14: case 0x15: case 0x16: case 0x17: { // VMINIx/y/z/w
                float s = bc_lane(vf_[ft], static_cast<u8>(fn & 3));
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmin(vf_[fs].f[k], s);
                apply_dest_mask(fd, dest, r);
                return;
            }
            case 0x18: case 0x19: case 0x1A: case 0x1B: // VMULx/y/z/w
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x1C: // VMULq
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], q_));
                return;
            case 0x1D: { // VMAXi
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmax(vf_[fs].f[k], i_);
                apply_dest_mask(fd, dest, r);
                return;
            }
            case 0x1E: // VMULi
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], i_));
                return;
            case 0x1F: { // VMINIi
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmin(vf_[fs].f[k], i_);
                apply_dest_mask(fd, dest, r);
                return;
            }
            case 0x20: // VADDq
                apply_dest_mask(fd, dest, vec_add_scalar(vf_[fs], q_));
                return;
            case 0x21: // VMADDq
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], q_));
                return;
            case 0x22: // VADDi
                apply_dest_mask(fd, dest, vec_add_scalar(vf_[fs], i_));
                return;
            case 0x23: // VMADDi
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], i_));
                return;
            case 0x24: // VSUBq
                apply_dest_mask(fd, dest, vec_sub_scalar(vf_[fs], q_));
                return;
            case 0x25: // VMSUBq
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], -q_));
                return;
            case 0x26: // VSUBi
                apply_dest_mask(fd, dest, vec_sub_scalar(vf_[fs], i_));
                return;
            case 0x27: // VMSUBi
                apply_dest_mask(fd, dest, vec_madd_scalar(acc_, vf_[fs], -i_));
                return;
            case 0x28: // VADD
                apply_dest_mask(fd, dest, vec_add(vf_[fs], vf_[ft]));
                return;
            case 0x29: // VMADD
                apply_dest_mask(fd, dest, vec_madd(acc_, vf_[fs], vf_[ft]));
                return;
            case 0x2A: // VMUL
                apply_dest_mask(fd, dest, vec_mul(vf_[fs], vf_[ft]));
                return;
            case 0x2B: { // VMAX
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmax(vf_[fs].f[k], vf_[ft].f[k]);
                apply_dest_mask(fd, dest, r);
                return;
            }
            case 0x2C: // VSUB
                apply_dest_mask(fd, dest, vec_sub(vf_[fs], vf_[ft]));
                return;
            case 0x2D: { // VMSUB
                VectorFloat neg_ft = vec_mul_scalar(vf_[ft], -1.0f);
                apply_dest_mask(fd, dest, vec_madd(acc_, vf_[fs], neg_ft));
                return;
            }
            case 0x2E: { // VOPMSUB
                VectorFloat r;
                r.f[0] = acc_.f[0] - vf_[fs].f[1] * vf_[ft].f[2];
                r.f[1] = acc_.f[1] - vf_[fs].f[2] * vf_[ft].f[0];
                r.f[2] = acc_.f[2] - vf_[fs].f[0] * vf_[ft].f[1];
                r.f[3] = vf_[fd].f[3];
                apply_dest_mask(fd, 0xEu, r);
                return;
            }
            case 0x2F: { // VMINI
                VectorFloat r;
                for (int k = 0; k < 4; ++k) r.f[k] = std::fmin(vf_[fs].f[k], vf_[ft].f[k]);
                apply_dest_mask(fd, dest, r);
                return;
            }
            default:
                return;
        }
    }

    const u32 sp2 = (fn & 3u) | (static_cast<u32>(fd) << 2);
    switch (sp2) {
        case 0x00: case 0x01: case 0x02: case 0x03: // VADDAx/y/z/w
            apply_acc_mask(dest, vec_add_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x04: case 0x05: case 0x06: case 0x07: // VSUBAx/y/z/w
            apply_acc_mask(dest, vec_sub_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x08: case 0x09: case 0x0A: case 0x0B: // VMADDAx/y/z/w
            apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: // VMSUBAx/y/z/w
            apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], -bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x10: // VITOF0
        case 0x11: // VITOF4
        case 0x12: // VITOF12
        case 0x13: { // VITOF15
            constexpr float scales[4] = {1.0f, 1.0f / 16.0f, 1.0f / 4096.0f, 1.0f / 32768.0f};
            float sc = scales[sp2 & 3u];
            VectorFloat r;
            for (int k = 0; k < 4; ++k) {
                s32 iv = 0;
                std::memcpy(&iv, &vf_[fs].f[k], 4);
                r.f[k] = static_cast<float>(iv) * sc;
            }
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x14: // VFTOI0
        case 0x15: // VFTOI4
        case 0x16: // VFTOI12
        case 0x17: { // VFTOI15
            constexpr float scales[4] = {1.0f, 16.0f, 4096.0f, 32768.0f};
            float sc = scales[sp2 & 3u];
            VectorFloat r;
            for (int k = 0; k < 4; ++k) {
                s32 iv = static_cast<s32>(vf_[fs].f[k] * sc);
                std::memcpy(&r.f[k], &iv, 4);
            }
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x18: case 0x19: case 0x1A: case 0x1B: // VMULAx/y/z/w
            apply_acc_mask(dest, vec_mul_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x1C: // VMULAq
            apply_acc_mask(dest, vec_mul_scalar(vf_[fs], q_));
            break;
        case 0x1D: { // VABS
            VectorFloat r;
            for (int k = 0; k < 4; ++k) r.f[k] = std::fabs(vf_[fs].f[k]);
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x1E: // VMULAi
            apply_acc_mask(dest, vec_mul_scalar(vf_[fs], i_));
            break;
        case 0x1F: { // VCLIPw.xyz
            float w = std::fabs(vf_[ft].f[3]);
            u32 flags = 0;
            if (vf_[fs].f[0] >  w) flags |= 0x01u;
            if (vf_[fs].f[0] < -w) flags |= 0x02u;
            if (vf_[fs].f[1] >  w) flags |= 0x04u;
            if (vf_[fs].f[1] < -w) flags |= 0x08u;
            if (vf_[fs].f[2] >  w) flags |= 0x10u;
            if (vf_[fs].f[2] < -w) flags |= 0x20u;
            clip_flags_ = ((clip_flags_ << 6) | flags) & 0xFFFFFFu;
            break;
        }
        case 0x20: apply_acc_mask(dest, vec_add_scalar(vf_[fs], q_)); break; // VADDAq
        case 0x21: apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], q_)); break; // VMADDAq
        case 0x22: apply_acc_mask(dest, vec_add_scalar(vf_[fs], i_)); break; // VADDAi
        case 0x23: apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], i_)); break; // VMADDAi
        case 0x24: apply_acc_mask(dest, vec_sub_scalar(vf_[fs], q_)); break; // VSUBAq
        case 0x25: apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], -q_)); break; // VMSUBAq
        case 0x26: apply_acc_mask(dest, vec_sub_scalar(vf_[fs], i_)); break; // VSUBAi
        case 0x27: apply_acc_mask(dest, vec_madd_scalar(acc_, vf_[fs], -i_)); break; // VMSUBAi
        case 0x28: // VADDA
            apply_acc_mask(dest, vec_add(vf_[fs], vf_[ft]));
            break;
        case 0x29: // VMADDA
            apply_acc_mask(dest, vec_madd(acc_, vf_[fs], vf_[ft]));
            break;
        case 0x2A: // VMULA
            apply_acc_mask(dest, vec_mul(vf_[fs], vf_[ft]));
            break;
        case 0x2C: // VSUBA
            apply_acc_mask(dest, vec_sub(vf_[fs], vf_[ft]));
            break;
        case 0x2D: // VMSUBA
            apply_acc_mask(dest, vec_madd(acc_, vf_[fs], vec_mul_scalar(vf_[ft], -1.0f)));
            break;
        case 0x2E: { // VOPMULA
            VectorFloat r;
            r.f[0] = vf_[fs].f[1] * vf_[ft].f[2];
            r.f[1] = vf_[fs].f[2] * vf_[ft].f[0];
            r.f[2] = vf_[fs].f[0] * vf_[ft].f[1];
            r.f[3] = acc_.f[3];
            apply_acc_mask(0xEu, r);
            break;
        }
        case 0x30: // VMOVE
            apply_dest_mask(ft, dest, vf_[fs]);
            break;
        case 0x31: { // VMR32
            VectorFloat r;
            r.f[0] = vf_[fs].f[1];
            r.f[1] = vf_[fs].f[2];
            r.f[2] = vf_[fs].f[3];
            r.f[3] = vf_[fs].f[0];
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x38: { // VDIV
            u8 fsf = static_cast<u8>((instr >> 21) & 3u);
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            float denom = vf_[ft].f[ftf];
            q_ = (std::fabs(denom) > 1e-7f) ? (vf_[fs].f[fsf] / denom) : 0.0f;
            break;
        }
        case 0x39: { // VSQRT
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            q_ = std::sqrt(std::fabs(vf_[ft].f[ftf]));
            break;
        }
        case 0x3A: { // VRSQRT
            u8 fsf = static_cast<u8>((instr >> 21) & 3u);
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            float d = std::sqrt(std::fabs(vf_[ft].f[ftf]));
            q_ = (d > 1e-7f) ? (vf_[fs].f[fsf] / d) : 0.0f;
            break;
        }
        case 0x3B: // VWAITQ
        case 0x2F: // VNOP
            break;
        default:
            break;
    }
}

void VectorUnit::execute_lower(u32 instr, u32 cur_pc, bool& branch_pending, u32& branch_target) {
    if (instr == 0x8000033Cu) return; // canonical VU NOP (WAITQ / MOVE vf0)

    const u32 op   = (instr >> 25) & 0x7Fu;
    const u8  dest = static_cast<u8>((instr >> 21) & 0xFu);
    const u8  fsf  = dest & 3u;
    const u8  ftf  = (dest >> 2) & 3u;
    const int it   = static_cast<int>((instr >> 16) & 0x1Fu);
    const int is   = static_cast<int>((instr >> 11) & 0x1Fu);
    const int id   = static_cast<int>((instr >> 6)  & 0x1Fu);
    const u32 imm11 = instr & 0x7FFu;
    const s32 imm11_sext = static_cast<s32>(imm11 << 21) >> 21;
    const u16 imm15 = static_cast<u16>((instr & 0x7FFu) | ((instr & 0x01E00000u) >> 10));
    const u32 imm24 = instr & 0x00FFFFFFu;
    const u32 max_qw = static_cast<u32>(data_mem_.size() / 16u);
    const u32 max_pc = static_cast<u32>(code_mem_.size() / 8u);

    auto lane_from_dest = [](u8 d) -> int {
        if (d & 0x8u) return 0;
        if (d & 0x4u) return 1;
        if (d & 0x2u) return 2;
        return 3;
    };

    switch (op) {
        case 0x00: { // LQ ft, imm11(is)
            u32 qw = static_cast<u32>(static_cast<s32>(vi(is)) + imm11_sext) % max_qw;
            apply_dest_mask(it, dest, VectorFloat::from_u128(read_data_qword(qw)));
            return;
        }
        case 0x01: { // SQ fs, imm11(it)
            u32 qw = static_cast<u32>(static_cast<s32>(vi(it)) + imm11_sext) % max_qw;
            VectorFloat cur = VectorFloat::from_u128(read_data_qword(qw));
            if (dest & 0x8u) cur.f[0] = vf_[is].f[0];
            if (dest & 0x4u) cur.f[1] = vf_[is].f[1];
            if (dest & 0x2u) cur.f[2] = vf_[is].f[2];
            if (dest & 0x1u) cur.f[3] = vf_[is].f[3];
            write_data_qword(qw, cur.to_u128());
            return;
        }
        case 0x04: { // ILW it, imm11(is).lane
            u32 qw = static_cast<u32>(static_cast<s32>(vi(is)) + imm11_sext) % max_qw;
            u128 q = read_data_qword(qw);
            set_vi(it, static_cast<u16>(q.word(lane_from_dest(dest)) & 0xFFFFu));
            return;
        }
        case 0x05: { // ISW it, imm11(is).dest
            u32 qw = static_cast<u32>(static_cast<s32>(vi(is)) + imm11_sext) % max_qw;
            u128 q = read_data_qword(qw);
            u32 wval = static_cast<u32>(vi(it));
            u32 w0 = (dest & 0x8u) ? wval : q.word(0);
            u32 w1 = (dest & 0x4u) ? wval : q.word(1);
            u32 w2 = (dest & 0x2u) ? wval : q.word(2);
            u32 w3 = (dest & 0x1u) ? wval : q.word(3);
            write_data_qword(qw, u128(
                static_cast<u64>(w0) | (static_cast<u64>(w1) << 32),
                static_cast<u64>(w2) | (static_cast<u64>(w3) << 32)));
            return;
        }
        case 0x08: // IADDIU it, is, imm15
            set_vi(it, static_cast<u16>(vi(is) + imm15));
            return;
        case 0x09: // ISUBIU it, is, imm15
            set_vi(it, static_cast<u16>(vi(is) - imm15));
            return;
        case 0x10: // FCEQ
            set_vi(1, ((clip_flags_ & imm24) == imm24) ? 1 : 0);
            return;
        case 0x11: // FCSET
            clip_flags_ = imm24 & 0xFFFFFFu;
            return;
        case 0x12: // FCAND
            set_vi(1, ((clip_flags_ & imm24) != 0) ? 1 : 0);
            return;
        case 0x13: // FCOR
            set_vi(1, (((clip_flags_ | ~imm24) & 0xFFFFFFu) == 0xFFFFFFu) ? 1 : 0);
            return;
        case 0x1C: // FCGET
            set_vi(it, static_cast<u16>(clip_flags_ & 0xFFFu));
            return;
        case 0x20: // B offset
            branch_pending = true;
            branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            return;
        case 0x21: // BAL it, offset
            set_vi(it, static_cast<u16>((cur_pc + 2u) & 0xFFFFu));
            branch_pending = true;
            branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            return;
        case 0x24: // JR is
            branch_pending = true;
            branch_target = static_cast<u32>(vi(is)) % max_pc;
            return;
        case 0x25: // JALR it, is
            set_vi(it, static_cast<u16>((cur_pc + 2u) & 0xFFFFu));
            branch_pending = true;
            branch_target = static_cast<u32>(vi(is)) % max_pc;
            return;
        case 0x28: // IBEQ it, is, offset
            if (vi(it) == vi(is)) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x29: // IBNE it, is, offset
            if (vi(it) != vi(is)) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x2C: // IBLTZ
            if (static_cast<s16>(vi(is)) < 0) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x2D: // IBGTZ
            if (static_cast<s16>(vi(is)) > 0) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x2E: // IBLEZ
            if (static_cast<s16>(vi(is)) <= 0) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x2F: // IBGEZ
            if (static_cast<s16>(vi(is)) >= 0) {
                branch_pending = true;
                branch_target = static_cast<u32>(static_cast<s32>(cur_pc) + 1 + imm11_sext) % max_pc;
            }
            return;
        case 0x40: { // LOWEROP
            const u32 fn = instr & 0x3Fu;
            switch (fn) {
                case 0x30: set_vi(id, static_cast<u16>(vi(is) + vi(it))); return; // IADD
                case 0x31: set_vi(id, static_cast<u16>(vi(is) - vi(it))); return; // ISUB
                case 0x32: { // IADDI it, is, imm5
                    s16 imm5 = static_cast<s16>(static_cast<s32>(id << 27) >> 27);
                    set_vi(it, static_cast<u16>(static_cast<s16>(vi(is)) + imm5));
                    return;
                }
                case 0x34: set_vi(id, vi(is) & vi(it)); return; // IAND
                case 0x35: set_vi(id, vi(is) | vi(it)); return; // IOR
                case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
                    const u32 sub = static_cast<u32>(id); // bits [10:6]
                    const u32 op2 = fn & 3u;
                    if (sub == 0x0Cu && op2 == 0) { // MOVE
                        apply_dest_mask(it, dest, vf_[is]);
                    } else if (sub == 0x0Cu && op2 == 1) { // MR32
                        VectorFloat r;
                        r.f[0] = vf_[is].f[1]; r.f[1] = vf_[is].f[2];
                        r.f[2] = vf_[is].f[3]; r.f[3] = vf_[is].f[0];
                        apply_dest_mask(it, dest, r);
                    } else if (sub == 0x0Du && op2 == 0) { // LQI
                        u16 addr = vi(is);
                        apply_dest_mask(it, dest, VectorFloat::from_u128(read_data_qword(addr % max_qw)));
                        set_vi(is, static_cast<u16>(addr + 1u));
                    } else if (sub == 0x0Du && op2 == 1) { // SQI
                        u16 addr = vi(it);
                        u32 qw = addr % max_qw;
                        VectorFloat cur = VectorFloat::from_u128(read_data_qword(qw));
                        if (dest & 0x8u) cur.f[0] = vf_[is].f[0];
                        if (dest & 0x4u) cur.f[1] = vf_[is].f[1];
                        if (dest & 0x2u) cur.f[2] = vf_[is].f[2];
                        if (dest & 0x1u) cur.f[3] = vf_[is].f[3];
                        write_data_qword(qw, cur.to_u128());
                        set_vi(it, static_cast<u16>(addr + 1u));
                    } else if (sub == 0x0Du && op2 == 2) { // LQD
                        u16 addr = static_cast<u16>(vi(is) - 1u);
                        set_vi(is, addr);
                        apply_dest_mask(it, dest, VectorFloat::from_u128(read_data_qword(addr % max_qw)));
                    } else if (sub == 0x0Du && op2 == 3) { // SQD
                        u16 addr = static_cast<u16>(vi(it) - 1u);
                        set_vi(it, addr);
                        u32 qw = addr % max_qw;
                        VectorFloat cur = VectorFloat::from_u128(read_data_qword(qw));
                        if (dest & 0x8u) cur.f[0] = vf_[is].f[0];
                        if (dest & 0x4u) cur.f[1] = vf_[is].f[1];
                        if (dest & 0x2u) cur.f[2] = vf_[is].f[2];
                        if (dest & 0x1u) cur.f[3] = vf_[is].f[3];
                        write_data_qword(qw, cur.to_u128());
                    } else if (sub == 0x0Eu && op2 == 0) { // DIV
                        float denom = vf_[it].f[ftf];
                        q_ = (std::fabs(denom) > 1e-7f) ? (vf_[is].f[fsf] / denom) : 0.0f;
                    } else if (sub == 0x0Eu && op2 == 1) { // SQRT
                        q_ = std::sqrt(std::fabs(vf_[it].f[ftf]));
                    } else if (sub == 0x0Eu && op2 == 2) { // RSQRT
                        float d = std::sqrt(std::fabs(vf_[it].f[ftf]));
                        q_ = (d > 1e-7f) ? (vf_[is].f[fsf] / d) : 0.0f;
                    } else if (sub == 0x0Fu && op2 == 0) { // MTIR
                        u32 bits = 0;
                        std::memcpy(&bits, &vf_[is].f[fsf], 4);
                        set_vi(it, static_cast<u16>(bits & 0xFFFFu));
                    } else if (sub == 0x0Fu && op2 == 1) { // MFIR
                        s32 sval = static_cast<s32>(static_cast<s16>(vi(is)));
                        VectorFloat r;
                        for (int k = 0; k < 4; ++k) std::memcpy(&r.f[k], &sval, 4);
                        apply_dest_mask(it, dest, r);
                    } else if (sub == 0x0Fu && op2 == 2) { // ILWR
                        u32 qw = vi(is) % max_qw;
                        set_vi(it, static_cast<u16>(read_data_qword(qw).word(lane_from_dest(dest)) & 0xFFFFu));
                    } else if (sub == 0x0Fu && op2 == 3) { // ISWR
                        u32 qw = vi(is) % max_qw;
                        u128 q = read_data_qword(qw);
                        u32 wval = static_cast<u32>(vi(it));
                        u32 w0 = (dest & 0x8u) ? wval : q.word(0);
                        u32 w1 = (dest & 0x4u) ? wval : q.word(1);
                        u32 w2 = (dest & 0x2u) ? wval : q.word(2);
                        u32 w3 = (dest & 0x1u) ? wval : q.word(3);
                        write_data_qword(qw, u128(
                            static_cast<u64>(w0) | (static_cast<u64>(w1) << 32),
                            static_cast<u64>(w2) | (static_cast<u64>(w3) << 32)));
                    } else if (sub == 0x1Au && op2 == 0) { // XTOP
                        set_vi(it, base_qw_);
                    } else if (sub == 0x1Au && op2 == 1) { // XITOP
                        set_vi(it, itop_);
                    } else if (sub == 0x1Bu && op2 == 0) { // XGKICK
                        xgkick(vi(is) % max_qw);
                    }
                    return;
                }
                default:
                    return;
            }
        }
        default:
            return;
    }
}

void VectorUnit::execute_micro(u32 start_pc_idx, u32 max_steps) {
    if (code_mem_.empty()) return;
    u32 max_pc = static_cast<u32>(code_mem_.size() / 8u);
    micro_pc_ = start_pc_idx % max_pc;
    resume_micro(max_steps);
}

void VectorUnit::resume_micro(u32 max_steps) {
    if (code_mem_.empty()) return;
    u32 max_pc = static_cast<u32>(code_mem_.size() / 8u);

    bool stop_after_next = false;
    bool delayed_branch = false;
    u32 delayed_target = 0;

    for (u32 step = 0; step < max_steps; ++step) {
        u64 pair = read_code_dword(micro_pc_);
        u32 lower = static_cast<u32>(pair & 0xFFFFFFFFu);
        u32 upper = static_cast<u32>(pair >> 32);

        bool has_i = (upper & 0x80000000u) != 0;
        bool has_e = (upper & 0x40000000u) != 0;

        bool cur_branch = delayed_branch;
        u32 cur_target = delayed_target;
        delayed_branch = false;

        execute_upper(upper);

        if (has_i) {
            std::memcpy(&i_, &lower, sizeof(i_));
        } else {
            execute_lower(lower, micro_pc_, delayed_branch, delayed_target);
        }

        ++micro_ops_executed_;

        if (cur_branch) {
            micro_pc_ = cur_target % max_pc;
        } else {
            micro_pc_ = (micro_pc_ + 1u) % max_pc;
        }

        if (stop_after_next) {
            break;
        }
        if (has_e) {
            // PS2 VU executes 1 instruction in the E-bit delay slot before halting.
            stop_after_next = true;
        }
    }
}

} // namespace ps2
