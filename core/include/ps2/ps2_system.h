#pragma once

#include "ps2/bus.h"
#include "ps2/dmac.h"
#include "ps2/ee.h"
#include "ps2/elf_loader.h"
#include "ps2/gif.h"
#include "ps2/gs.h"
#include "ps2/iop.h"
#include "ps2/iso_reader.h"
#include "ps2/sif.h"
#include "ps2/spu2.h"
#include "ps2/types.h"
#include "ps2/vif.h"
#include "ps2/vu.h"
#include <array>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace ps2 {

struct PerfConfig {
    int  gs_worker_threads = 1;
    bool simd_enabled      = true;
    u32  ee_cycle_budget   = 80000;
    int  frame_skip        = 0;
    std::string soc_profile_name = "Auto";
};

struct DebugSnapshot {
    u32 pc = 0;
    u32 current_instr = 0;
    std::string disasm;
    std::array<u64, 32> gpr_lo{};
    u64 instructions_executed = 0;
    u64 vu0_ops = 0;
    u64 vu1_ops = 0;
    u64 iop_ops = 0;
    u64 vif1_cmds = 0;
    u64 dma_transfers = 0;
    u64 gif_packets = 0;
    u64 gs_primitives = 0;
    int spu2_voices = 0;
    u64 frame_count = 0;
    u32 last_frame_us = 0;
    bool paused = false;
    bool halted = false;
    bool neon_available = false;
    bool simd_active = false;
    int  gs_threads = 1;
    std::string soc_profile;
    std::string loaded_title;
    std::vector<std::string> recent_logs;
};

// Top-level PlayStation 2 system orchestrator:
// EE (R5900 + COP1 + COP2/VU0) + VU1 + VIF1 + DMAC + GIF + GS (Z-Buffer NEON) + IOP (R3000A) + SIF + SPU2.
class PS2System {
public:
    PS2System();

    void reset();
    bool load_bios(const u8* data, std::size_t size, const std::string& label = "BIOS");
    ElfLoadResult load_elf(const u8* data, std::size_t size, const std::string& label = "Homebrew ELF");
    ElfLoadResult load_iso_fd(int fd, const std::string& label = "PS2 ISO");
    ElfLoadResult load_iso_file(const std::string& path, const std::string& label = "PS2 ISO");
    ElfLoadResult load_iso_memory(const u8* data, std::size_t size, const std::string& label = "PS2 ISO");
    bool load_builtin_demo();
    bool has_bios() const { return bus_.has_bios(); }

    // Instant RLE-zero compressed Save States
    std::vector<u8> save_state() const;
    bool load_state(const u8* data, std::size_t size);

    void apply_perf_config(const PerfConfig& cfg);
    const PerfConfig& perf_config() const { return perf_cfg_; }

    u32 step_instruction();
    void run_frame(u32 max_steps = 0);

    void set_pad_buttons(u32 mask);
    void set_paused(bool paused) { paused_ = paused; }
    bool is_paused() const { return paused_; }
    void set_audio_muted(bool muted) { spu2_.set_muted(muted); }
    bool is_audio_muted() const { return spu2_.is_muted(); }

    const u32* framebuffer() const { return gs_.framebuffer(); }
    int fb_width() const { return gs_.width(); }
    int fb_height() const { return gs_.height(); }
    DebugSnapshot get_debug_snapshot() const;

    Bus& bus() { return bus_; }
    EmotionEngine& ee() { return ee_; }
    VectorUnit& vu0() { return vu0_; }
    VectorUnit& vu1() { return vu1_; }
    VectorInterface& vif1() { return vif1_; }
    DMAController& dmac() { return dmac_; }
    GraphicsInterface& gif() { return gif_; }
    GraphicsSynthesizer& gs() { return gs_; }
    SIF& sif() { return sif_; }
    SPU2& spu2() { return spu2_; }
    IOP& iop() { return iop_; }

private:
    void push_log(const std::string& msg);
    void boot_iop_heartbeat();

    GraphicsSynthesizer gs_;
    GraphicsInterface gif_;
    VectorUnit vu0_;
    VectorUnit vu1_;
    VectorInterface vif1_;
    SIF sif_;
    SPU2 spu2_;
    IOP iop_;
    Bus bus_;
    DMAController dmac_;
    EmotionEngine ee_;

    PerfConfig perf_cfg_{};
    bool paused_ = false;
    u64  frame_count_ = 0;
    u32  last_frame_us_ = 0;
    u64  total_gs_primitives_ = 0;
    bool no_video_warned_ = false;
    std::string loaded_title_ = "Sin programa cargado";
    std::string bios_label_;

    mutable std::mutex log_mutex_;
    std::deque<std::string> logs_;
};

} // namespace ps2
