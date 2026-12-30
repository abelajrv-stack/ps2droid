#include "ps2/dmac.h"
#include "ps2/bus.h"

namespace ps2 {

DMAController::DMAController(Bus& bus, GraphicsInterface& gif, VectorInterface& vif1, SIF& sif)
    : bus_(bus), gif_(gif), vif1_(vif1), sif_(sif) {
    reset();
}

void DMAController::reset() {
    vif1_ch_ = Channel{};
    gif_ch_  = Channel{};
    sif0_ch_ = Channel{};
    sif1_ch_ = Channel{};
    d_ctrl_ = 0;
    d_stat_ = 0;
    d_pcr_  = 0;
    d_sqwc_ = 0;
    d_rbsr_ = 0;
    d_rbor_ = 0;
    transfers_completed_ = 0;
}

u32 DMAController::read_reg(u32 addr) const {
    const Channel* ch = nullptr;
    if ((addr & 0xFFFFFF00u) == 0x10009000u) ch = &vif1_ch_;
    else if ((addr & 0xFFFFFF00u) == 0x1000A000u) ch = &gif_ch_;
    else if ((addr & 0xFFFFFF00u) == 0x1000C000u) ch = &sif0_ch_;
    else if ((addr & 0xFFFFFF00u) == 0x1000C400u) ch = &sif1_ch_;

    if (ch) {
        switch (addr & 0xFFu) {
            case 0x00: return ch->chcr;
            case 0x10: return ch->madr;
            case 0x20: return ch->qwc;
            case 0x30: return ch->tadr;
            case 0x40: return ch->asr0;
            case 0x50: return ch->asr1;
            case 0x80: return ch->sadr;
            default: return 0;
        }
    }

    switch (addr & 0xFFFFu) {
        case 0xE000: return d_ctrl_;
        case 0xE010: return d_stat_;
        case 0xE020: return d_pcr_;
        case 0xE030: return d_sqwc_;
        case 0xE040: return d_rbsr_;
        case 0xE050: return d_rbor_;
        default: return 0;
    }
}

void DMAController::write_reg(u32 addr, u32 value) {
    Channel* ch = nullptr;
    Target target = Target::Gif;
    u32 stat_bit = 2;

    if ((addr & 0xFFFFFF00u) == 0x10009000u) {
        ch = &vif1_ch_;
        target = Target::Vif1;
        stat_bit = 1;
    } else if ((addr & 0xFFFFFF00u) == 0x1000A000u) {
        ch = &gif_ch_;
        target = Target::Gif;
        stat_bit = 2;
    } else if ((addr & 0xFFFFFF00u) == 0x1000C000u) {
        ch = &sif0_ch_;
        target = Target::Sif0;
        stat_bit = 5;
    } else if ((addr & 0xFFFFFF00u) == 0x1000C400u) {
        ch = &sif1_ch_;
        target = Target::Sif1;
        stat_bit = 6;
    }

    if (ch) {
        switch (addr & 0xFFu) {
            case 0x00:
                ch->chcr = value;
                if (value & (1u << 8)) {
                    run_channel(*ch, target, stat_bit);
                }
                break;
            case 0x10: ch->madr = value; break;
            case 0x20: ch->qwc  = value & 0xFFFFu; break;
            case 0x30: ch->tadr = value; break;
            case 0x40: ch->asr0 = value; break;
            case 0x50: ch->asr1 = value; break;
            case 0x80: ch->sadr = value; break;
            default: break;
        }
        return;
    }

    switch (addr & 0xFFFFu) {
        case 0xE000: d_ctrl_ = value; break;
        case 0xE010:
            d_stat_ &= ~(value & 0xFFFFu);
            d_stat_ ^= (value & 0xFFFF0000u);
            break;
        case 0xE020: d_pcr_  = value; break;
        case 0xE030: d_sqwc_ = value; break;
        case 0xE040: d_rbsr_ = value; break;
        case 0xE050: d_rbor_ = value; break;
        default: break;
    }
}

void DMAController::transfer_normal(u32 addr, u32 qwc, Target target) {
    bool is_spr = (addr & 0x80000000u) != 0;
    u32 phys = is_spr ? (EE_SCRATCHPAD_BASE | (addr & 0x3FF0u)) : (addr & 0x01FFFFF0u);

    for (u32 i = 0; i < qwc; ++i) {
        if (target == Target::Sif0) {
            bus_.write128(phys, sif_.pop_sif0_qword());
        } else {
            u128 q = bus_.read128(phys);
            if (target == Target::Vif1) {
                vif1_.write_qword(q);
            } else if (target == Target::Gif) {
                gif_.write_qword(q);
            } else {
                sif_.push_sif1_qword(q);
            }
        }
        phys += 16;
    }
}

void DMAController::run_channel(Channel& ch, Target target, u32 stat_bit) {
    u32 mode = (ch.chcr >> 2) & 0x3u;
    bool tte = ((ch.chcr >> 6) & 1u) != 0;

    if (target == Target::Sif0 && mode == 1) {
        // SIF0 Chain Receive (IOP -> EE): read IOP SIFtag header quadword from FIFO when available
        constexpr int MAX_CHAIN_TAGS = 4096;
        bool end = false;
        for (int iter = 0; !end && sif_.has_sif0() && iter < MAX_CHAIN_TAGS; ++iter) {
            u128 tag = sif_.pop_sif0_qword();
            u32 qwc = static_cast<u32>(tag.lo & 0xFFFFu);
            u32 id  = static_cast<u32>((tag.lo >> 28) & 0x7u);
            u32 dst = static_cast<u32>((tag.lo >> 32) & 0xFFFFFFF0u);
            if (dst == 0) dst = ch.madr;
            transfer_normal(dst, qwc, Target::Sif0);
            ch.madr = dst + qwc * 16u;
            if (id == 0 || id == 7) end = true;
        }
        ch.qwc = 0;
    } else if (mode == 0) {
        u32 count = ch.qwc;
        if (target == Target::Sif0 && count == 0 && sif_.has_sif0()) {
            count = static_cast<u32>(sif_.sif0_size());
        }
        transfer_normal(ch.madr, count, target);
        ch.madr += count * 16;
        ch.qwc = 0;
    } else if (mode == 1) {
        constexpr int MAX_CHAIN_TAGS = 4096;
        bool end = false;
        for (int iter = 0; !end && iter < MAX_CHAIN_TAGS; ++iter) {
            u32 tag_addr = (ch.tadr & 0x80000000u)
                ? (EE_SCRATCHPAD_BASE | (ch.tadr & 0x3FF0u))
                : (ch.tadr & 0x01FFFFF0u);
            u128 tag = bus_.read128(tag_addr);

            u32 qwc  = static_cast<u32>(tag.lo & 0xFFFFu);
            u32 id   = static_cast<u32>((tag.lo >> 28) & 0x7u);
            bool irq = ((tag.lo >> 31) & 1u) != 0;
            u32 next_addr = static_cast<u32>((tag.lo >> 32) & 0xFFFFFFF0u);

            if (tte) {
                if (target == Target::Vif1) {
                    vif1_.write_word(tag.word(2));
                    vif1_.write_word(tag.word(3));
                } else if (target == Target::Gif) {
                    gif_.write_qword(u128(tag.hi, 0));
                } else if (target == Target::Sif1) {
                    sif_.push_sif1_qword(u128(tag.hi, 0));
                }
            }

            switch (id) {
                case 0: // REFE
                    transfer_normal(next_addr, qwc, target);
                    ch.tadr += 16;
                    end = true;
                    break;
                case 1: // CNT
                    transfer_normal(ch.tadr + 16, qwc, target);
                    ch.tadr += (qwc + 1) * 16;
                    break;
                case 2: // NEXT
                    transfer_normal(ch.tadr + 16, qwc, target);
                    ch.tadr = next_addr;
                    break;
                case 3: // REF
                case 4: // REFS
                    transfer_normal(next_addr, qwc, target);
                    ch.tadr += 16;
                    break;
                case 7: // END
                    transfer_normal(ch.tadr + 16, qwc, target);
                    ch.tadr += (qwc + 1) * 16;
                    end = true;
                    break;
                default:
                    end = true;
                    break;
            }

            if (irq && (ch.chcr & (1u << 7))) {
                end = true;
            }
        }
        ch.qwc = 0;
    }

    ch.chcr &= ~(1u << 8);
    d_stat_ |= (1u << stat_bit);
    ++transfers_completed_;
}

} // namespace ps2
