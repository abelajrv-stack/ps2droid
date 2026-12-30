#pragma once

#include "ps2/gif.h"
#include "ps2/types.h"
#include "ps2/vif.h"

namespace ps2 {

class Bus;

// EE DMA Controller (DMAC).
// Supports Channel 1 (VIF1 @ 0x10009000) and Channel 2 (GIF @ 0x1000A000)
// in Normal and Chain modes (REFE, CNT, NEXT, REF, REFS, END).
class DMAController {
public:
    DMAController(Bus& bus, GraphicsInterface& gif, VectorInterface& vif1);

    void reset();

    u32 read_reg(u32 addr) const;
    void write_reg(u32 addr, u32 value);

    u64 transfers_completed() const { return transfers_completed_; }

private:
    struct Channel {
        u32 chcr = 0;
        u32 madr = 0;
        u32 qwc  = 0;
        u32 tadr = 0;
        u32 asr0 = 0;
        u32 asr1 = 0;
        u32 sadr = 0;
    };

    void run_channel(Channel& ch, bool to_vif1, u32 stat_bit);
    void transfer_normal(u32 addr, u32 qwc, bool to_vif1);

    Bus& bus_;
    GraphicsInterface& gif_;
    VectorInterface& vif1_;

    Channel vif1_ch_{};
    Channel gif_ch_{};

    u32 d_ctrl_ = 0;
    u32 d_stat_ = 0;
    u32 d_pcr_  = 0;
    u32 d_sqwc_ = 0;
    u32 d_rbsr_ = 0;
    u32 d_rbor_ = 0;

    u64 transfers_completed_ = 0;
};

} // namespace ps2
