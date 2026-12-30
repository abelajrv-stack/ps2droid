#include "ps2/vif.h"

namespace ps2 {

VectorInterface::VectorInterface(VectorUnit& vu1, GraphicsInterface& gif)
    : vu1_(vu1), gif_(gif) {
    reset();
}

void VectorInterface::reset() {
    state_ = State::Idle;
    remaining_words_ = 0;
    unpack_addr_ = 0;
    mpg_byte_offset_ = 0;
    word_accum_idx_ = 0;
    word_accum_.fill(0);
    cycle_reg_ = 0x0101u;
    base_reg_ = 0;
    offset_reg_ = 0;
    itop_reg_ = 0;
    commands_processed_ = 0;
    direct_qwords_ = 0;
}

u32 VectorInterface::read_reg(u32 offset) const {
    switch (offset & 0xFFu) {
        case 0x00: return 0; // VIF1_STAT (idle)
        case 0x40: return cycle_reg_;
        case 0x60: return base_reg_;
        case 0x70: return offset_reg_;
        case 0x90: return itop_reg_;
        default: return 0;
    }
}

void VectorInterface::write_reg(u32 offset, u32 value) {
    if ((offset & 0xFFu) == 0x10 && (value & 1u)) { // VIF1_FBRST reset
        reset();
    }
}

void VectorInterface::write_qword(const u128& q) {
    for (int i = 0; i < 4; ++i) {
        write_word(q.word(i));
    }
}

void VectorInterface::write_word(u32 word) {
    if (state_ == State::Idle) {
        handle_vifcode(word);
        return;
    }

    if (state_ == State::MicroProgram) {
        vu1_.write_code_word(mpg_byte_offset_, word);
        mpg_byte_offset_ = (mpg_byte_offset_ + 4u) % static_cast<u32>(vu1_.code_mem_size());
        if (remaining_words_ > 0) --remaining_words_;
        if (remaining_words_ == 0) {
            state_ = State::Idle;
        }
        return;
    }

    word_accum_[word_accum_idx_++] = word;
    if (remaining_words_ > 0) --remaining_words_;

    if (word_accum_idx_ == 4) {
        u128 qw(
            static_cast<u64>(word_accum_[0]) | (static_cast<u64>(word_accum_[1]) << 32),
            static_cast<u64>(word_accum_[2]) | (static_cast<u64>(word_accum_[3]) << 32)
        );
        word_accum_idx_ = 0;

        if (state_ == State::DirectData) {
            gif_.write_qword(qw);
            ++direct_qwords_;
        } else if (state_ == State::UnpackV4_32) {
            vu1_.write_data_qword(unpack_addr_++, qw);
        }
    }

    if (remaining_words_ == 0) {
        state_ = State::Idle;
        word_accum_idx_ = 0;
    }
}

void VectorInterface::handle_vifcode(u32 code) {
    const u8  cmd = static_cast<u8>((code >> 24) & 0x7Fu);
    const u8  num = static_cast<u8>((code >> 16) & 0xFFu);
    const u16 imm = static_cast<u16>(code & 0xFFFFu);
    ++commands_processed_;

    if (cmd >= 0x60u) {
        // UNPACK (currently handles V4-32 = 0x6C)
        u32 count = (num == 0) ? 256u : static_cast<u32>(num);
        unpack_addr_ = imm & 0x3FFu;
        word_accum_idx_ = 0;
        remaining_words_ = count * 4u;
        state_ = State::UnpackV4_32;
        return;
    }

    switch (cmd) {
        case 0x00: // NOP
        case 0x10: // FLUSHE
        case 0x11: // FLUSH
        case 0x13: // FLUSHA
            break;
        case 0x01: // STCYCL
            cycle_reg_ = imm;
            break;
        case 0x02: // OFFSET
            offset_reg_ = imm & 0x3FFu;
            break;
        case 0x03: // BASE
            base_reg_ = imm & 0x3FFu;
            vu1_.set_micro_itop(static_cast<u16>(itop_reg_), static_cast<u16>(base_reg_));
            break;
        case 0x04: // ITOP
            itop_reg_ = imm & 0x3FFu;
            vu1_.set_micro_itop(static_cast<u16>(itop_reg_), static_cast<u16>(base_reg_));
            break;
        case 0x14: // MSCAL
            vu1_.set_micro_itop(static_cast<u16>(itop_reg_), static_cast<u16>(base_reg_));
            if (vu1_.has_microprogram_at(imm)) {
                vu1_.execute_micro(imm);
            } else {
                vu1_.xgkick(base_reg_);
            }
            break;
        case 0x17: // MSCNT
            vu1_.set_micro_itop(static_cast<u16>(itop_reg_), static_cast<u16>(base_reg_));
            if (vu1_.has_microprogram_at(vu1_.micro_pc())) {
                vu1_.resume_micro();
            } else {
                vu1_.xgkick(base_reg_);
            }
            break;
        case 0x4A: { // MPG (Upload 64-bit VU1 microinstructions to code memory)
            u32 count = (num == 0) ? 256u : static_cast<u32>(num);
            mpg_byte_offset_ = (static_cast<u32>(imm) * 8u) % static_cast<u32>(vu1_.code_mem_size());
            remaining_words_ = count * 2u;
            word_accum_idx_ = 0;
            state_ = State::MicroProgram;
            break;
        }
        case 0x50: // DIRECT (PATH2 -> GIF)
        case 0x51: { // DIRECTHL
            u32 qwc = (imm == 0) ? 65536u : static_cast<u32>(imm);
            word_accum_idx_ = 0;
            remaining_words_ = qwc * 4u;
            state_ = State::DirectData;
            break;
        }
        default:
            break;
    }
}

} // namespace ps2
