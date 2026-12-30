#pragma once

#include "ps2/types.h"
#include <array>
#include <vector>

namespace ps2 {

class GraphicsInterface;

// 128-bit 4-lane IEEE-754 float vector register (VF00..VF31).
// Maps 1:1 to ARM64 NEON float32x4_t!
struct alignas(16) VectorFloat {
    float f[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    float& x() { return f[0]; }
    float& y() { return f[1]; }
    float& z() { return f[2]; }
    float& w() { return f[3]; }
    float x() const { return f[0]; }
    float y() const { return f[1]; }
    float z() const { return f[2]; }
    float w() const { return f[3]; }

    u128 to_u128() const {
        u128 out;
        std::memcpy(&out.lo, &f[0], 8);
        std::memcpy(&out.hi, &f[2], 8);
        return out;
    }

    static VectorFloat from_u128(const u128& q) {
        VectorFloat v;
        std::memcpy(&v.f[0], &q.lo, 8);
        std::memcpy(&v.f[2], &q.hi, 8);
        return v;
    }
};

// PlayStation 2 Vector Unit (VU0: 4 KB code/data + COP2 macro mode; VU1: 16 KB code/data + XGKICK).
class VectorUnit {
public:
    VectorUnit(int id, std::size_t code_mem_bytes, std::size_t data_mem_bytes, GraphicsInterface* gif = nullptr);

    void reset();

    // Execute a COP2 / VU0 macro-mode instruction (32-bit encoded opcode 0x12).
    void execute_macro(u32 instr);

    // Register accessors
    VectorFloat vf(int idx) const { return vf_[idx & 31]; }
    void set_vf(int idx, const VectorFloat& v);
    void set_vf_u128(int idx, const u128& q);
    u128 get_vf_u128(int idx) const { return vf_[idx & 31].to_u128(); }

    u16  vi(int idx) const { return vi_[idx & 15]; }
    void set_vi(int idx, u16 val) { if ((idx & 15) != 0) vi_[idx & 15] = val; }

    VectorFloat acc() const { return acc_; }
    float q_reg() const { return q_; }
    float i_reg() const { return i_; }
    u32 clip_flags() const { return clip_flags_; }

    // VU data memory access (used by VIF1 UNPACK & XGKICK)
    std::size_t data_mem_size() const { return data_mem_.size(); }
    void write_data_qword(u32 qw_addr, const u128& q);
    u128 read_data_qword(u32 qw_addr) const;

    // VU1 XGKICK: streams GIF packets starting at data memory qword address to GIF (PATH1)
    void xgkick(u32 qw_addr);

    u64 macro_ops_executed() const { return macro_ops_executed_; }
    u64 xgkicks_executed() const { return xgkicks_executed_; }

    struct VuState {
        std::array<VectorFloat, 32> vf{};
        std::array<u16, 16> vi{};
        VectorFloat acc{};
        float q = 1.0f;
        float i = 0.0f;
        u32 clip_flags = 0;
        u64 macro_ops = 0;
    };
    VuState save_state() const {
        return VuState{vf_, vi_, acc_, q_, i_, clip_flags_, macro_ops_executed_};
    }
    void load_state(const VuState& s) {
        vf_ = s.vf; vi_ = s.vi; acc_ = s.acc; q_ = s.q; i_ = s.i;
        clip_flags_ = s.clip_flags; macro_ops_executed_ = s.macro_ops;
        enforce_vf0();
    }

private:
    void enforce_vf0();
    void apply_dest_mask(int fd, u8 dest_mask, const VectorFloat& res);
    void apply_acc_mask(u8 dest_mask, const VectorFloat& res);

    int id_ = 0;
    GraphicsInterface* gif_ = nullptr;

    std::array<VectorFloat, 32> vf_{};
    std::array<u16, 16> vi_{};
    VectorFloat acc_{};
    float q_ = 1.0f;
    float i_ = 0.0f;
    u32 clip_flags_ = 0;
    u32 mac_flags_ = 0;

    std::vector<u8> code_mem_;
    std::vector<u8> data_mem_;

    u64 macro_ops_executed_ = 0;
    u64 xgkicks_executed_ = 0;
};

} // namespace ps2
