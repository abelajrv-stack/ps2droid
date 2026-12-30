#include "ps2/gif.h"

namespace ps2 {

GraphicsInterface::GraphicsInterface(GraphicsSynthesizer& gs) : gs_(gs) {
    reset();
}

void GraphicsInterface::reset() {
    ctrl_ = 0;
    mode_ = 0;
    nloop_ = 0;
    eop_ = false;
    pre_ = false;
    prim_ = 0;
    flg_ = Mode::PACKED;
    nreg_ = 0;
    regs_ = 0;
    loop_remaining_ = 0;
    reg_index_ = 0;
    packets_processed_ = 0;
    qwords_processed_ = 0;
}

u32 GraphicsInterface::read_reg(u32 offset) const {
    switch (offset & 0xFFu) {
        case 0x20: // GIF_STAT (idle / FIFO empty)
            return 0;
        default:
            return 0;
    }
}

void GraphicsInterface::write_reg(u32 offset, u32 value) {
    switch (offset & 0xFFu) {
        case 0x00: // GIF_CTRL
            ctrl_ = value;
            if (value & 1u) {
                reset();
            }
            break;
        case 0x10: // GIF_MODE
            mode_ = value;
            break;
        default:
            break;
    }
}

void GraphicsInterface::write_qword(const u128& q) {
    ++qwords_processed_;
    if (loop_remaining_ == 0) {
        parse_giftag(q);
        return;
    }

    switch (flg_) {
        case Mode::PACKED:
            process_packed(q);
            break;
        case Mode::REGLIST:
            process_reglist(q);
            break;
        case Mode::IMAGE:
        case Mode::DISABLE:
            process_image(q);
            break;
    }
}

void GraphicsInterface::parse_giftag(const u128& q) {
    nloop_ = static_cast<u32>(q.lo & 0x7FFFu);
    eop_   = ((q.lo >> 15) & 1u) != 0;
    pre_   = ((q.lo >> 46) & 1u) != 0;
    prim_  = static_cast<u16>((q.lo >> 47) & 0x7FFu);
    flg_   = static_cast<Mode>((q.lo >> 58) & 0x3u);
    nreg_  = static_cast<u8>((q.lo >> 60) & 0xFu);
    if (nreg_ == 0) nreg_ = 16;
    regs_  = q.hi;

    loop_remaining_ = nloop_;
    reg_index_ = 0;
    ++packets_processed_;

    if (pre_ && flg_ != Mode::IMAGE) {
        gs_.write_internal(0x00, prim_);
    }
}

void GraphicsInterface::process_packed(const u128& q) {
    u8 reg_desc = static_cast<u8>((regs_ >> (reg_index_ * 4)) & 0xFu);

    switch (reg_desc) {
        case 0x0: // PRIM
            gs_.write_internal(0x00, q.lo & 0x7FFu);
            break;
        case 0x1: { // RGBAQ (packed 32-bit components in R=word0, G=word1, B=word2, A=word3)
            u64 r = q.word(0) & 0xFFu;
            u64 g = q.word(1) & 0xFFu;
            u64 b = q.word(2) & 0xFFu;
            u64 a = q.word(3) & 0xFFu;
            gs_.write_internal(0x01, r | (g << 8) | (b << 16) | (a << 24));
            break;
        }
        case 0x4:   // XYZF2
        case 0x5: { // XYZ2 (packed X=lo[15:0], Y=lo[47:32], Z=hi[31:0], ADC=hi[47])
            u64 x = q.lo & 0xFFFFu;
            u64 y = (q.lo >> 32) & 0xFFFFu;
            u64 z = q.hi & 0xFFFFFFFFu;
            bool adc = ((q.hi >> 47) & 1u) != 0;
            gs_.write_internal(adc ? 0x0D : 0x05, x | (y << 16) | (z << 32));
            break;
        }
        case 0xE: { // A+D (Address in hi[7:0], Data in lo)
            u8 addr = static_cast<u8>(q.hi & 0xFFu);
            gs_.write_internal(addr, q.lo);
            break;
        }
        case 0xF: // NOP
            break;
        default:
            gs_.write_internal(reg_desc, q.lo);
            break;
    }

    ++reg_index_;
    if (reg_index_ >= nreg_) {
        reg_index_ = 0;
        if (loop_remaining_ > 0) --loop_remaining_;
    }
}

void GraphicsInterface::process_reglist(const u128& q) {
    u64 words[2] = { q.lo, q.hi };
    for (int i = 0; i < 2 && loop_remaining_ > 0; ++i) {
        u8 reg_desc = static_cast<u8>((regs_ >> (reg_index_ * 4)) & 0xFu);
        if (reg_desc != 0xF) {
            gs_.write_internal(reg_desc, words[i]);
        }
        ++reg_index_;
        if (reg_index_ >= nreg_) {
            reg_index_ = 0;
            --loop_remaining_;
        }
    }
}

void GraphicsInterface::process_image(const u128& q) {
    gs_.write_hwreg(q.lo);
    gs_.write_hwreg(q.hi);
    if (loop_remaining_ > 0) --loop_remaining_;
}

} // namespace ps2
