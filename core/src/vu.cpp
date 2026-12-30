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
    std::fill(code_mem_.begin(), code_mem_.end(), 0);
    std::fill(data_mem_.begin(), data_mem_.end(), 0);
    macro_ops_executed_ = 0;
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
    // Standard PS2 COP2 (0x12) VU0 Macro-Mode encoding:
    // bits [24:21] = dest mask (xyzw: bit24=x, bit23=y, bit22=z, bit21=w)
    // bits [20:16] = ft, [15:11] = fs, [10:6] = fd, [5:0] = funct
    const u8  dest = static_cast<u8>((instr >> 21) & 0xFu);
    const int ft   = static_cast<int>((instr >> 16) & 0x1Fu);
    const int fs   = static_cast<int>((instr >> 11) & 0x1Fu);
    const int fd   = static_cast<int>((instr >> 6)  & 0x1Fu);
    const u32 fn   = instr & 0x3Fu;

    ++macro_ops_executed_;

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
            case 0x18: case 0x19: case 0x1A: case 0x1B: // VMULx/y/z/w
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(fn & 3))));
                return;
            case 0x1C: // VMULq (fd = fs * Q)
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], q_));
                return;
            case 0x1E: // VMULi (fd = fs * I)
                apply_dest_mask(fd, dest, vec_mul_scalar(vf_[fs], i_));
                return;
            case 0x20: // VADDq
                apply_dest_mask(fd, dest, vec_add_scalar(vf_[fs], q_));
                return;
            case 0x28: // VADD (fd = fs + ft)
                apply_dest_mask(fd, dest, vec_add(vf_[fs], vf_[ft]));
                return;
            case 0x29: // VMADD (fd = ACC + fs * ft)
                apply_dest_mask(fd, dest, vec_madd(acc_, vf_[fs], vf_[ft]));
                return;
            case 0x2A: // VMUL (fd = fs * ft)
                apply_dest_mask(fd, dest, vec_mul(vf_[fs], vf_[ft]));
                return;
            case 0x2C: // VSUB (fd = fs - ft)
                apply_dest_mask(fd, dest, vec_sub(vf_[fs], vf_[ft]));
                return;
            case 0x2E: { // VOPMSUB (outer product / cross product helper: fd = ACC - fs.yzx * ft.zxy)
                VectorFloat r;
                r.f[0] = acc_.f[0] - vf_[fs].f[1] * vf_[ft].f[2];
                r.f[1] = acc_.f[1] - vf_[fs].f[2] * vf_[ft].f[0];
                r.f[2] = acc_.f[2] - vf_[fs].f[0] * vf_[ft].f[1];
                r.f[3] = vf_[fd].f[3];
                apply_dest_mask(fd, 0xEu, r);
                return;
            }
            default:
                return;
        }
    }

    // Special2 table (fn = 0x3C..0x3F): sub-opcode in ((instr >> 6) & 0x1F) | ((fn & 3) << 5)
    // Wait: real PS2 VU Special2 opcode = ((fn & 3) | ((fd & 0x1F) << 2))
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
        case 0x10: { // VITOF0 (int32 -> float)
            VectorFloat r;
            for (int k = 0; k < 4; ++k) {
                s32 iv = 0;
                std::memcpy(&iv, &vf_[fs].f[k], 4);
                r.f[k] = static_cast<float>(iv);
            }
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x14: { // VFTOI0 (float -> int32)
            VectorFloat r;
            for (int k = 0; k < 4; ++k) {
                s32 iv = static_cast<s32>(vf_[fs].f[k]);
                std::memcpy(&r.f[k], &iv, 4);
            }
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x15: { // VFTOI4 (float * 16.0 -> 12.4 fixed-point int32 for GS XYZ2!)
            VectorFloat r;
            for (int k = 0; k < 4; ++k) {
                s32 iv = static_cast<s32>(vf_[fs].f[k] * 16.0f);
                std::memcpy(&r.f[k], &iv, 4);
            }
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x18: case 0x19: case 0x1A: case 0x1B: // VMULAx/y/z/w
            apply_acc_mask(dest, vec_mul_scalar(vf_[fs], bc_lane(vf_[ft], static_cast<u8>(sp2 & 3))));
            break;
        case 0x1D: { // VABS (ft = |fs|)
            VectorFloat r;
            for (int k = 0; k < 4; ++k) r.f[k] = std::fabs(vf_[fs].f[k]);
            apply_dest_mask(ft, dest, r);
            break;
        }
        case 0x1F: { // VCLIPw.xyz (3D frustum clipping against ±ft.w)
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
        case 0x28: // VADDA
            apply_acc_mask(dest, vec_add(vf_[fs], vf_[ft]));
            break;
        case 0x2A: // VMULA
            apply_acc_mask(dest, vec_mul(vf_[fs], vf_[ft]));
            break;
        case 0x2E: { // VOPMULA (ACC.xyz = fs.yzx * ft.zxy)
            VectorFloat r;
            r.f[0] = vf_[fs].f[1] * vf_[ft].f[2];
            r.f[1] = vf_[fs].f[2] * vf_[ft].f[0];
            r.f[2] = vf_[fs].f[0] * vf_[ft].f[1];
            r.f[3] = acc_.f[3];
            apply_acc_mask(0xEu, r);
            break;
        }
        case 0x30: // VMOVE (ft = fs)
            apply_dest_mask(ft, dest, vf_[fs]);
            break;
        case 0x38: { // VDIV (Q = fs[fsf] / ft[ftf])
            u8 fsf = static_cast<u8>((instr >> 21) & 3u);
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            float denom = vf_[ft].f[ftf];
            q_ = (std::fabs(denom) > 1e-7f) ? (vf_[fs].f[fsf] / denom) : 0.0f;
            break;
        }
        case 0x39: { // VSQRT (Q = sqrt(|ft[ftf]|))
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            q_ = std::sqrt(std::fabs(vf_[ft].f[ftf]));
            break;
        }
        case 0x3A: { // VRSQRT (Q = fs[fsf] / sqrt(|ft[ftf]|))
            u8 fsf = static_cast<u8>((instr >> 21) & 3u);
            u8 ftf = static_cast<u8>((instr >> 23) & 3u);
            float d = std::sqrt(std::fabs(vf_[ft].f[ftf]));
            q_ = (d > 1e-7f) ? (vf_[fs].f[fsf] / d) : 0.0f;
            break;
        }
        case 0x3B: // VWAITQ (no-op in instant-latency interpreter)
        case 0x2F: // VNOP
            break;
        default:
            break;
    }
}

} // namespace ps2
