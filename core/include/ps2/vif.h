#pragma once

#include "ps2/gif.h"
#include "ps2/types.h"
#include "ps2/vu.h"
#include <array>

namespace ps2 {

// Vector Interface 1 (VIF1): decodes VIFcode streams from DMAC Channel 1 (0x10009000)
// or VIF1_FIFO (0x10005000), supporting DIRECT (GIF PATH2), UNPACK (V4-32 to VU1 data mem),
// and MSCAL/XGKICK triggers.
class VectorInterface {
public:
    VectorInterface(VectorUnit& vu1, GraphicsInterface& gif);

    void reset();
    void write_qword(const u128& q);
    void write_word(u32 word);

    u32 read_reg(u32 offset) const;
    void write_reg(u32 offset, u32 value);

    u64 commands_processed() const { return commands_processed_; }
    u64 direct_qwords() const { return direct_qwords_; }

private:
    enum class State {
        Idle,
        DirectData,
        UnpackV4_32,
        MicroProgram
    };

    void handle_vifcode(u32 code);

    VectorUnit& vu1_;
    GraphicsInterface& gif_;

    State state_ = State::Idle;
    u32 remaining_words_ = 0;
    u32 unpack_addr_ = 0;
    u32 mpg_byte_offset_ = 0;
    u32 word_accum_idx_ = 0;
    std::array<u32, 4> word_accum_{};

    u32 cycle_reg_ = 0x0101u;
    u32 base_reg_  = 0;
    u32 offset_reg_ = 0;
    u32 itop_reg_  = 0;

    u64 commands_processed_ = 0;
    u64 direct_qwords_ = 0;
};

} // namespace ps2
