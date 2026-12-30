#pragma once

#include "ps2/gs.h"
#include "ps2/types.h"

namespace ps2 {

// Graphics Interface (GIF): parses 128-bit GIFtags and feeds GS internal registers.
class GraphicsInterface {
public:
    explicit GraphicsInterface(GraphicsSynthesizer& gs);

    void reset();

    // Feed a 128-bit qword into GIF FIFO (from DMAC Channel 2 or direct GIF_FIFO write)
    void write_qword(const u128& q);

    u32 read_reg(u32 offset) const;
    void write_reg(u32 offset, u32 value);

    u64 packets_processed() const { return packets_processed_; }
    u64 qwords_processed() const { return qwords_processed_; }

private:
    enum class Mode : u8 {
        PACKED  = 0,
        REGLIST = 1,
        IMAGE   = 2,
        DISABLE = 3
    };

    void parse_giftag(const u128& q);
    void process_packed(const u128& q);
    void process_reglist(const u128& q);
    void process_image(const u128& q);

    GraphicsSynthesizer& gs_;

    u32 ctrl_ = 0;
    u32 mode_ = 0;

    // Active GIFtag state
    u32  nloop_     = 0;
    bool eop_       = false;
    bool pre_       = false;
    u16  prim_      = 0;
    Mode flg_       = Mode::PACKED;
    u8   nreg_      = 0;
    u64  regs_      = 0;

    u32  loop_remaining_ = 0;
    u8   reg_index_      = 0;

    u64  packets_processed_ = 0;
    u64  qwords_processed_  = 0;
};

} // namespace ps2
