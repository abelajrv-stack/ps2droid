#include "ps2/bus.h"
#include "ps2/dmac.h"
#include "ps2/gif.h"
#include "ps2/gs.h"
#include "ps2/sif.h"
#include "ps2/spu2.h"
#include "ps2/vif.h"
#include <algorithm>
#include <cstring>

namespace ps2 {

Bus::Bus(GraphicsSynthesizer& gs, GraphicsInterface& gif)
    : gs_(gs),
      gif_(gif),
      ram_(EE_RAM_SIZE, 0),
      ram_ptr_(ram_.data()),
      scratchpad_(EE_SCRATCHPAD_SIZE, 0),
      bios_(BIOS_ROM_SIZE, 0) {
    reset();
}

void Bus::reset() {
    std::fill(ram_.begin(), ram_.end(), 0);
    std::fill(scratchpad_.begin(), scratchpad_.end(), 0);
    timer_count_.fill(0);
    timer_mode_.fill(0);
    timer_comp_.fill(0);
    intc_stat_ = 0;
    intc_mask_ = 0;
    pad_buttons_ = 0;
}

bool Bus::load_bios(const u8* data, std::size_t size) {
    if (!data || size < 64 * 1024 || size > BIOS_ROM_SIZE) return false;
    // Reject compressed archives (.zip, .7z, .rar) so compressed data isn't treated as MIPS ROM
    if (size >= 4 && data[0] == 'P' && data[1] == 'K' && (data[2] == 3 || data[2] == 5)) return false;
    if (size >= 4 && data[0] == '7' && data[1] == 'z' && data[2] == 0xBC && data[3] == 0xAF) return false;
    if (size >= 4 && data[0] == 'R' && data[1] == 'a' && data[2] == 'r' && data[3] == '!') return false;

    std::fill(bios_.begin(), bios_.end(), 0);
    std::memcpy(bios_.data(), data, size);
    bios_loaded_ = true;
    return true;
}

void Bus::tick_timers(u32 cycles) {
    for (int i = 0; i < 4; ++i) {
        if (timer_mode_[i] & (1u << 7)) { // CUE (Count Enable)
            timer_count_[i] = (timer_count_[i] + cycles) & 0xFFFFu;
        }
    }
}

u8 Bus::read8(u32 vaddr) const {
    u32 addr = translate_address(vaddr);
    if (addr < EE_RAM_SIZE) {
        return ram_[addr];
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        return scratchpad_[addr - EE_SCRATCHPAD_BASE];
    }
    if (addr >= BIOS_PHYS_BASE && addr < BIOS_PHYS_BASE + BIOS_ROM_SIZE) {
        return bios_[addr - BIOS_PHYS_BASE];
    }
    return static_cast<u8>(read32(vaddr & ~3u) >> ((addr & 3u) * 8u));
}

u16 Bus::read16(u32 vaddr) const {
    u32 addr = translate_address(vaddr) & ~1u;
    if (addr + 1 < EE_RAM_SIZE) {
        u16 v = 0;
        std::memcpy(&v, ram_.data() + addr, sizeof(v));
        return v;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 1 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        u16 v = 0;
        std::memcpy(&v, scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), sizeof(v));
        return v;
    }
    if (addr >= BIOS_PHYS_BASE && addr + 1 < BIOS_PHYS_BASE + BIOS_ROM_SIZE) {
        u16 v = 0;
        std::memcpy(&v, bios_.data() + (addr - BIOS_PHYS_BASE), sizeof(v));
        return v;
    }
    return static_cast<u16>(read32(vaddr & ~3u) >> ((addr & 2u) * 8u));
}

u32 Bus::read32(u32 vaddr) const {
    u32 addr = translate_address(vaddr) & ~3u;
    if (addr + 3 < EE_RAM_SIZE) {
        u32 v = 0;
        std::memcpy(&v, ram_.data() + addr, sizeof(v));
        return v;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 3 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        u32 v = 0;
        std::memcpy(&v, scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), sizeof(v));
        return v;
    }
    if (addr >= BIOS_PHYS_BASE && addr + 3 < BIOS_PHYS_BASE + BIOS_ROM_SIZE) {
        u32 v = 0;
        std::memcpy(&v, bios_.data() + (addr - BIOS_PHYS_BASE), sizeof(v));
        return v;
    }

    // Educational DualShock 2 pad register
    if (addr == PAD_MMIO_ADDR) {
        return pad_buttons_;
    }

    // EE Hardware I/O (0x10000000 - 0x1000FFFF)
    if (addr >= 0x10000000u && addr < 0x10010000u) {
        // Timers T0..T3
        if (addr < 0x10002000u) {
            u32 idx = (addr >> 11) & 3u;
            switch (addr & 0xFFu) {
                case 0x00: return timer_count_[idx];
                case 0x10: return timer_mode_[idx];
                case 0x20: return timer_comp_[idx];
                default: return 0;
            }
        }
        // GIF registers
        if (addr >= 0x10003000u && addr < 0x10003100u) {
            return gif_.read_reg(addr - 0x10003000u);
        }
        // VIF1 registers
        if (addr >= 0x10003C00u && addr < 0x10003D00u && vif1_) {
            return vif1_->read_reg(addr - 0x10003C00u);
        }
        // DMAC
        if (addr >= 0x10008000u && addr < 0x1000F000u && dmac_) {
            return dmac_->read_reg(addr);
        }
        // INTC
        if (addr == 0x1000F000u) return intc_stat_;
        if (addr == 0x1000F010u) return intc_mask_;
        // SIF (EE <-> IOP mailbox)
        if (addr >= 0x1000F200u && addr < 0x1000F300u && sif_) {
            return sif_->read_ee(addr - 0x1000F200u);
        }
        // SPU2 educational EE synth MMIO bridge
        if (addr >= 0x1000F600u && addr < 0x1000F700u && spu2_) {
            return spu2_->read_reg(addr - 0x1000F600u);
        }
        return 0;
    }

    // GS Privileged Registers (0x12000000 - 0x12001FFF)
    if (addr >= 0x12000000u && addr < 0x12002000u) {
        u64 val = gs_.read_priv(addr - 0x12000000u);
        return (addr & 4u) ? static_cast<u32>(val >> 32) : static_cast<u32>(val & 0xFFFFFFFFu);
    }

    return 0;
}

u64 Bus::read64(u32 vaddr) const {
    u32 addr = translate_address(vaddr) & ~7u;
    if (addr + 7 < EE_RAM_SIZE) {
        u64 v = 0;
        std::memcpy(&v, ram_.data() + addr, sizeof(v));
        return v;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 7 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        u64 v = 0;
        std::memcpy(&v, scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), sizeof(v));
        return v;
    }
    if (addr >= BIOS_PHYS_BASE && addr + 7 < BIOS_PHYS_BASE + BIOS_ROM_SIZE) {
        u64 v = 0;
        std::memcpy(&v, bios_.data() + (addr - BIOS_PHYS_BASE), sizeof(v));
        return v;
    }
    if (addr >= 0x12000000u && addr < 0x12002000u) {
        return gs_.read_priv(addr - 0x12000000u);
    }
    u64 lo = read32(vaddr);
    u64 hi = read32(vaddr + 4);
    return lo | (hi << 32);
}

u128 Bus::read128(u32 vaddr) const {
    u32 addr = translate_address(vaddr) & ~15u;
    if (addr + 15 < EE_RAM_SIZE) {
        u128 v;
        std::memcpy(&v.lo, ram_.data() + addr, 8);
        std::memcpy(&v.hi, ram_.data() + addr + 8, 8);
        return v;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 15 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        u32 off = addr - EE_SCRATCHPAD_BASE;
        u128 v;
        std::memcpy(&v.lo, scratchpad_.data() + off, 8);
        std::memcpy(&v.hi, scratchpad_.data() + off + 8, 8);
        return v;
    }
    return u128(read64(vaddr), read64(vaddr + 8));
}

void Bus::write8(u32 vaddr, u8 value) {
    u32 addr = translate_address(vaddr);
    if (addr < EE_RAM_SIZE) {
        ram_[addr] = value;
        return;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        scratchpad_[addr - EE_SCRATCHPAD_BASE] = value;
    }
}

void Bus::write16(u32 vaddr, u16 value) {
    u32 addr = translate_address(vaddr) & ~1u;
    if (addr + 1 < EE_RAM_SIZE) {
        std::memcpy(ram_.data() + addr, &value, sizeof(value));
        return;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 1 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        std::memcpy(scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), &value, sizeof(value));
    }
}

void Bus::write32(u32 vaddr, u32 value) {
    u32 addr = translate_address(vaddr) & ~3u;
    if (addr + 3 < EE_RAM_SIZE) {
        std::memcpy(ram_.data() + addr, &value, sizeof(value));
        return;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 3 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        std::memcpy(scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), &value, sizeof(value));
        return;
    }

    // EE Hardware I/O
    if (addr >= 0x10000000u && addr < 0x10010000u) {
        if (addr < 0x10002000u) {
            u32 idx = (addr >> 11) & 3u;
            switch (addr & 0xFFu) {
                case 0x00: timer_count_[idx] = value & 0xFFFFu; break;
                case 0x10: timer_mode_[idx]  = value; break;
                case 0x20: timer_comp_[idx]  = value & 0xFFFFu; break;
                default: break;
            }
            return;
        }
        if (addr >= 0x10003000u && addr < 0x10003100u) {
            gif_.write_reg(addr - 0x10003000u, value);
            return;
        }
        if (addr >= 0x10003C00u && addr < 0x10003D00u && vif1_) {
            vif1_->write_reg(addr - 0x10003C00u, value);
            return;
        }
        if (addr >= 0x10008000u && addr < 0x1000F000u && dmac_) {
            dmac_->write_reg(addr, value);
            return;
        }
        if (addr == 0x1000F000u) {
            intc_stat_ &= ~value; // Write-1-to-clear
            return;
        }
        if (addr == 0x1000F010u) {
            intc_mask_ ^= value; // Write-1-to-toggle
            return;
        }
        if (addr >= 0x1000F200u && addr < 0x1000F300u && sif_) {
            sif_->write_ee(addr - 0x1000F200u, value);
            return;
        }
        if (addr >= 0x1000F600u && addr < 0x1000F700u && spu2_) {
            spu2_->write_reg(addr - 0x1000F600u, value);
            return;
        }
        return;
    }

    // GS Privileged Registers
    if (addr >= 0x12000000u && addr < 0x12002000u) {
        u32 reg_off = (addr - 0x12000000u) & ~7u;
        u64 cur = gs_.read_priv(reg_off);
        if (addr & 4u) {
            cur = (cur & 0xFFFFFFFFULL) | (static_cast<u64>(value) << 32);
        } else {
            cur = (cur & 0xFFFFFFFF00000000ULL) | value;
        }
        gs_.write_priv(reg_off, cur);
    }
}

void Bus::write64(u32 vaddr, u64 value) {
    u32 addr = translate_address(vaddr) & ~7u;
    if (addr + 7 < EE_RAM_SIZE) {
        std::memcpy(ram_.data() + addr, &value, sizeof(value));
        return;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 7 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        std::memcpy(scratchpad_.data() + (addr - EE_SCRATCHPAD_BASE), &value, sizeof(value));
        return;
    }
    if (addr >= 0x12000000u && addr < 0x12002000u) {
        gs_.write_priv(addr - 0x12000000u, value);
        return;
    }
    write32(vaddr, static_cast<u32>(value & 0xFFFFFFFFu));
    write32(vaddr + 4, static_cast<u32>(value >> 32));
}

void Bus::write128(u32 vaddr, const u128& value) {
    u32 addr = translate_address(vaddr) & ~15u;
    if (addr + 15 < EE_RAM_SIZE) {
        std::memcpy(ram_.data() + addr, &value.lo, 8);
        std::memcpy(ram_.data() + addr + 8, &value.hi, 8);
        return;
    }
    if (addr >= EE_SCRATCHPAD_BASE && addr + 15 < EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_SIZE) {
        u32 off = addr - EE_SCRATCHPAD_BASE;
        std::memcpy(scratchpad_.data() + off, &value.lo, 8);
        std::memcpy(scratchpad_.data() + off + 8, &value.hi, 8);
        return;
    }
    // Direct write to VIF1 FIFO (0x10005000)
    if (addr >= 0x10005000u && addr < 0x10006000u && vif1_) {
        vif1_->write_qword(value);
        return;
    }
    // Direct write to GIF FIFO (0x10006000)
    if (addr >= 0x10006000u && addr < 0x10007000u) {
        gif_.write_qword(value);
        return;
    }
    write64(vaddr, value.lo);
    write64(vaddr + 8, value.hi);
}

} // namespace ps2
