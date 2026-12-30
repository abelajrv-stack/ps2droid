#pragma once

#include "ps2/types.h"
#include <array>
#include <cstddef>
#include <vector>

namespace ps2 {

class GraphicsSynthesizer;
class GraphicsInterface;
class DMAController;
class VectorInterface;
class SIF;
class SPU2;

// PlayStation 2 Emotion Engine Memory Bus with fast inline RAM paths.
class Bus {
public:
    Bus(GraphicsSynthesizer& gs, GraphicsInterface& gif);

    void attach_dmac(DMAController* dmac) { dmac_ = dmac; }
    void attach_vif1(VectorInterface* vif1) { vif1_ = vif1; }
    void attach_sif(SIF* sif) { sif_ = sif; }
    void attach_spu2(SPU2* spu2) { spu2_ = spu2; }

    void reset();
    bool load_bios(const u8* data, std::size_t size);
    bool has_bios() const { return bios_loaded_; }

    // Virtual-to-physical address translation (MIPS KSEG0/KSEG1 + KUSEG)
    static inline u32 translate_address(u32 vaddr) {
        if ((vaddr & 0xFFFFC000u) == EE_SCRATCHPAD_BASE) {
            return vaddr;
        }
        if (vaddr >= 0x80000000u && vaddr < 0xC0000000u) {
            return vaddr & 0x1FFFFFFFu;
        }
        return vaddr;
    }

    // Inline fast-path for EE instruction fetch & hot RAM reads (crucial on Cortex-A55/A75)
    inline u32 fetch32_fast(u32 vaddr) const {
        u32 p = (vaddr >= 0x80000000u && vaddr < 0xC0000000u) ? (vaddr & 0x1FFFFFFFu) : vaddr;
        if (p + 3u < EE_RAM_SIZE) {
            u32 v;
            std::memcpy(&v, ram_ptr_ + (p & ~3u), sizeof(v));
            return v;
        }
        return read32(vaddr);
    }

    u8   read8(u32 vaddr) const;
    u16  read16(u32 vaddr) const;
    u32  read32(u32 vaddr) const;
    u64  read64(u32 vaddr) const;
    u128 read128(u32 vaddr) const;

    void write8(u32 vaddr, u8 value);
    void write16(u32 vaddr, u16 value);
    void write32(u32 vaddr, u32 value);
    void write64(u32 vaddr, u64 value);
    void write128(u32 vaddr, const u128& value);

    // Direct RAM/Scratchpad access for ELF loading & DMA
    u8* ram_data() { return ram_.data(); }
    const u8* ram_data() const { return ram_.data(); }
    u8* scratchpad_data() { return scratchpad_.data(); }
    const u8* scratchpad_data() const { return scratchpad_.data(); }

    // Virtual DualShock 2 pad state (exposed at PAD_MMIO_ADDR)
    void set_pad_buttons(u32 mask) { pad_buttons_ = mask; }
    u32  pad_buttons() const { return pad_buttons_; }

    void tick_timers(u32 cycles);
    void raise_intc(u32 bit) { intc_stat_ |= (1u << bit); }

private:
    GraphicsSynthesizer& gs_;
    GraphicsInterface& gif_;
    DMAController* dmac_ = nullptr;
    VectorInterface* vif1_ = nullptr;
    SIF* sif_ = nullptr;
    SPU2* spu2_ = nullptr;

    std::vector<u8> ram_;
    const u8* ram_ptr_ = nullptr;
    std::vector<u8> scratchpad_;
    std::vector<u8> bios_;
    bool bios_loaded_ = false;

    std::array<u32, 4> timer_count_{};
    std::array<u32, 4> timer_mode_{};
    std::array<u32, 4> timer_comp_{};

    u32 intc_stat_ = 0;
    u32 intc_mask_ = 0;
    u32 pad_buttons_ = 0;
};

} // namespace ps2
