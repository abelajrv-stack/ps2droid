#pragma once

#include "ps2/types.h"
#include <cstring>
#include <deque>

namespace ps2 {

// Subsystem Interface (SIF): shared EE <-> IOP communication registers & SIF0/SIF1 FIFOs.
// EE side:  0x1000F200..0x1000F250
// IOP side: 0x1D000000..0x1D000050
class SIF {
public:
    void reset() {
        mscom_  = 0;
        smcom_  = 0;
        msflag_ = 0;
        smflag_ = 0x00020000u; // IOP SIF initialized ready bit (allows homebrew SIF init loops to pass)
        ctrl_   = 0xF0000002u;
        bd6_    = 0;
        sif0_fifo_.clear();
        sif1_fifo_.clear();
    }

    u32 read_ee(u32 offset) const {
        switch (offset & 0xF0u) {
            case 0x00: return mscom_;
            case 0x10: return smcom_;
            case 0x20: return msflag_;
            case 0x30: return smflag_;
            case 0x40: return ctrl_;
            case 0x60: return bd6_;
            default: return 0;
        }
    }

    void write_ee(u32 offset, u32 value) {
        switch (offset & 0xF0u) {
            case 0x00: mscom_ = value; break;
            case 0x20: msflag_ |= value; break;       // EE sets bits in MSFLAG
            case 0x30: smflag_ &= ~value; break;      // EE clears bits in SMFLAG
            case 0x40: ctrl_ = (ctrl_ & ~0x100u) | (value & 0x100u); break;
            case 0x60: bd6_ = value; break;
            default: break;
        }
    }

    u32 read_iop(u32 offset) const {
        return read_ee(offset);
    }

    void write_iop(u32 offset, u32 value) {
        switch (offset & 0xF0u) {
            case 0x10: smcom_ = value; break;
            case 0x20: msflag_ &= ~value; break;      // IOP clears bits in MSFLAG
            case 0x30: smflag_ |= value; break;       // IOP sets bits in SMFLAG
            case 0x40: ctrl_ = (ctrl_ & ~0xFFu) | (value & 0xFFu); break;
            case 0x60: bd6_ = value; break;
            default: break;
        }
    }

    // SIF0 (IOP -> EE DMAC ch5) & SIF1 (EE DMAC ch6 -> IOP) quadword FIFOs
    void push_sif0_qword(const u128& q) { sif0_fifo_.push_back(q); }
    bool has_sif0() const { return !sif0_fifo_.empty(); }
    std::size_t sif0_size() const { return sif0_fifo_.size(); }
    u128 pop_sif0_qword() {
        if (sif0_fifo_.empty()) return u128(0, 0);
        u128 q = sif0_fifo_.front();
        sif0_fifo_.pop_front();
        return q;
    }

    void push_sif1_qword(const u128& q) { sif1_fifo_.push_back(q); }
    bool has_sif1() const { return !sif1_fifo_.empty(); }
    std::size_t sif1_size() const { return sif1_fifo_.size(); }
    u128 pop_sif1_qword() {
        if (sif1_fifo_.empty()) return u128(0, 0);
        u128 q = sif1_fifo_.front();
        sif1_fifo_.pop_front();
        return q;
    }

    struct State {
        u32 mscom, smcom, msflag, smflag, ctrl, bd6;
    };
    State save_state() const { return {mscom_, smcom_, msflag_, smflag_, ctrl_, bd6_}; }
    void load_state(const State& s) {
        mscom_ = s.mscom; smcom_ = s.smcom; msflag_ = s.msflag;
        smflag_ = s.smflag; ctrl_ = s.ctrl; bd6_ = s.bd6;
    }

private:
    u32 mscom_  = 0;
    u32 smcom_  = 0;
    u32 msflag_ = 0;
    u32 smflag_ = 0x00020000u;
    u32 ctrl_   = 0xF0000002u;
    u32 bd6_    = 0;

    std::deque<u128> sif0_fifo_;
    std::deque<u128> sif1_fifo_;
};

} // namespace ps2
