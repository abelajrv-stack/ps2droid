#include "ps2/ps2_system.h"
#include "ps2/demo_homebrew.h"
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace ps2 {

namespace {

constexpr u32 STATE_MAGIC   = 0x53325350u; // "PS2S"
constexpr u32 STATE_VERSION = 1u;

// Fast RLE-zero compression for 32 MB EE RAM + 2 MB IOP RAM (turns 34 MB mostly-zero RAM into ~50-200 KB in <4ms!)
void rle_encode(const u8* src, std::size_t len, std::vector<u8>& out) {
    u32 orig_len = static_cast<u32>(len);
    std::size_t hdr_pos = out.size();
    out.resize(hdr_pos + 8);
    std::memcpy(out.data() + hdr_pos, &orig_len, 4);
    std::size_t data_start = out.size();

    std::size_t i = 0;
    while (i < len) {
        if (src[i] == 0) {
            std::size_t run = 0;
            while (i + run < len && src[i + run] == 0 && run < 0x7FFF) ++run;
            out.push_back(static_cast<u8>(0x80u | ((run >> 8) & 0x7Fu)));
            out.push_back(static_cast<u8>(run & 0xFFu));
            i += run;
        } else {
            std::size_t lit_start = i;
            std::size_t run = 0;
            while (i + run < len && run < 127) {
                if (i + run + 2 < len && src[i + run] == 0 && src[i + run + 1] == 0 && src[i + run + 2] == 0) {
                    break;
                }
                ++run;
            }
            out.push_back(static_cast<u8>(run)); // bit 7 = 0 -> literal run (1..127)
            out.insert(out.end(), src + lit_start, src + lit_start + run);
            i += run;
        }
    }

    u32 comp_len = static_cast<u32>(out.size() - data_start);
    std::memcpy(out.data() + hdr_pos + 4, &comp_len, 4);
}

bool rle_decode(const u8* buf, std::size_t buf_size, std::size_t& pos, u8* dst, std::size_t expected_len) {
    if (pos + 8 > buf_size) return false;
    u32 orig_len = 0, comp_len = 0;
    std::memcpy(&orig_len, buf + pos, 4);
    std::memcpy(&comp_len, buf + pos + 4, 4);
    pos += 8;
    if (orig_len != expected_len || pos + comp_len > buf_size) return false;

    std::size_t end = pos + comp_len;
    std::size_t out_i = 0;
    while (pos < end && out_i < expected_len) {
        u8 tag = buf[pos++];
        if (tag & 0x80u) {
            if (pos >= end) return false;
            std::size_t run = ((static_cast<std::size_t>(tag & 0x7Fu) << 8) | buf[pos++]);
            if (out_i + run > expected_len) return false;
            std::memset(dst + out_i, 0, run);
            out_i += run;
        } else {
            std::size_t run = tag;
            if (pos + run > end || out_i + run > expected_len) return false;
            std::memcpy(dst + out_i, buf + pos, run);
            pos += run;
            out_i += run;
        }
    }
    return out_i == expected_len && pos == end;
}

template <typename T>
void append_pod(std::vector<u8>& out, const T& val) {
    std::size_t off = out.size();
    out.resize(off + sizeof(T));
    std::memcpy(out.data() + off, &val, sizeof(T));
}

template <typename T>
bool read_pod(const u8* buf, std::size_t size, std::size_t& pos, T& out) {
    if (pos + sizeof(T) > size) return false;
    std::memcpy(&out, buf + pos, sizeof(T));
    pos += sizeof(T);
    return true;
}

} // namespace

PS2System::PS2System()
    : gs_(),
      gif_(gs_),
      vu0_(0, 4 * 1024, 4 * 1024, nullptr),
      vu1_(1, 16 * 1024, 16 * 1024, &gif_),
      vif1_(vu1_, gif_),
      sif_(),
      spu2_(),
      iop_(sif_, spu2_),
      bus_(gs_, gif_),
      dmac_(bus_, gif_, vif1_, sif_),
      ee_(bus_, vu0_) {
    bus_.attach_dmac(&dmac_);
    bus_.attach_vif1(&vif1_);
    bus_.attach_sif(&sif_);
    bus_.attach_spu2(&spu2_);
    ee_.set_log_callback([this](const std::string& msg) { push_log(msg); });
    reset();
}

void PS2System::push_log(const std::string& msg) {
    std::lock_guard<std::mutex> lock(log_mutex_);
    logs_.push_back(msg);
    while (logs_.size() > 24) {
        logs_.pop_front();
    }
}

void PS2System::boot_iop_heartbeat() {
    // Tiny real MIPS R3000A program running on IOP: increments heartbeat counter in SIF SMCOM (0x1D000010)
    const u32 iop_prog[] = {
        0x3C081D00u, // lui   $t0, 0x1D00
        0x24090000u, // addiu $t1, $zero, 0
        0x25290001u, // loop: addiu $t1, $t1, 1
        0xAD090010u, // sw    $t1, 0x10($t0)   -> SIF SMCOM
        0x08000002u, // j     loop
        0x00000000u, // nop
    };
    iop_.load_program(0x00000000u, iop_prog, 6);
}

void PS2System::apply_perf_config(const PerfConfig& cfg) {
    perf_cfg_ = cfg;
    gs_.set_worker_threads(cfg.gs_worker_threads);
    gs_.set_simd_enabled(cfg.simd_enabled);

    char buf[128];
    std::snprintf(
        buf, sizeof(buf),
        "Perfil SoC aplicado: %s (GS=%d hilos, NEON=%s)",
        cfg.soc_profile_name.c_str(),
        gs_.worker_threads(),
        (gs_.simd_enabled() && GraphicsSynthesizer::has_neon_support()) ? "ON" : "SCALAR"
    );
    push_log(buf);
}

void PS2System::reset() {
    gs_.reset();
    gif_.reset();
    vu0_.reset();
    vu1_.reset();
    vif1_.reset();
    sif_.reset();
    spu2_.reset();
    iop_.reset();
    dmac_.reset();
    bus_.reset();
    ee_.reset(EE_RESET_VECTOR);
    frame_count_ = 0;
    last_frame_us_ = 0;
    total_gs_primitives_ = 0;
    no_video_warned_ = false;
    paused_ = false;
    push_log("Sistema PS2 reiniciado (EE+COP1+VU0/1+VIF1+GS+IOP+SIF+SPU2)");
}

bool PS2System::load_bios(const u8* data, std::size_t size, const std::string& label) {
    if (!bus_.load_bios(data, size)) {
        push_log("Error BIOS: archivo comprimido (.zip/.7z/.rar) o tamaño inválido (debe ser .bin de 512KB–4MB).");
        return false;
    }

    // Look for standard Sony ROMVER tag (e.g. "0200AC20040614") inside the ROM
    std::string romver;
    if (size >= 16) {
        for (std::size_t i = 0; i + 14 < std::min<std::size_t>(size, 512 * 1024); ++i) {
            if ((data[i] == '0' || data[i] == '1' || data[i] == '2') &&
                std::isdigit(data[i + 1]) && std::isdigit(data[i + 2]) && std::isdigit(data[i + 3]) &&
                (data[i + 4] == 'A' || data[i + 4] == 'E' || data[i + 4] == 'J' || data[i + 4] == 'C' || data[i + 4] == 'H') &&
                data[i + 6] == '2' && data[i + 7] == '0') {
                romver.assign(reinterpret_cast<const char*>(data + i), 14);
                break;
            }
        }
    }

    bios_label_ = romver.empty() ? label : (label + " [ROM " + romver.substr(0, 6) + "]");
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "BIOS verificada y guardada (%zu KB%s). Lista para ejecutar .ISO / .ELF.",
                  size / 1024,
                  romver.empty() ? "" : (", ROMVER " + romver).c_str());
    push_log(buf);
    return true;
}

ElfLoadResult PS2System::load_elf(const u8* data, std::size_t size, const std::string& label) {
    reset();
    ElfLoadResult res = ElfLoader::load(data, size, bus_);
    if (!res.ok) {
        push_log("Error ELF: " + res.error);
        return res;
    }
    ee_.reset(res.entry_point);
    boot_iop_heartbeat();
    loaded_title_ = label;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "ELF cargado: %s (entry=0x%08X, %zu bytes)",
                  label.c_str(), res.entry_point, res.bytes_loaded);
    push_log(buf);
    return res;
}

ElfLoadResult PS2System::load_iso_fd(int fd, const std::string& label) {
    IsoExtractResult iso = IsoReader::extract_boot_elf_from_fd(fd);
    if (!iso.ok) {
        ElfLoadResult err;
        err.error = iso.error;
        push_log("Error ISO: " + iso.error);
        return err;
    }
    std::string title = label;
    if (!iso.volume_id.empty()) title += " [" + iso.volume_id + "]";
    push_log("ISO 9660 montado: " + iso.boot_path);
    return load_elf(iso.elf_bytes.data(), iso.elf_bytes.size(), title);
}

ElfLoadResult PS2System::load_iso_file(const std::string& path, const std::string& label) {
    IsoExtractResult iso = IsoReader::extract_boot_elf_from_file(path);
    if (!iso.ok) {
        ElfLoadResult err;
        err.error = iso.error;
        push_log("Error ISO: " + iso.error);
        return err;
    }
    std::string title = label;
    if (!iso.volume_id.empty()) title += " [" + iso.volume_id + "]";
    push_log("ISO 9660 montado: " + iso.boot_path);
    return load_elf(iso.elf_bytes.data(), iso.elf_bytes.size(), title);
}

ElfLoadResult PS2System::load_iso_memory(const u8* data, std::size_t size, const std::string& label) {
    IsoExtractResult iso = IsoReader::extract_boot_elf_from_memory(data, size);
    if (!iso.ok) {
        ElfLoadResult err;
        err.error = iso.error;
        push_log("Error ISO: " + iso.error);
        return err;
    }
    std::string title = label;
    if (!iso.volume_id.empty()) title += " [" + iso.volume_id + "]";
    push_log("ISO 9660 montado: " + iso.boot_path);
    return load_elf(iso.elf_bytes.data(), iso.elf_bytes.size(), title);
}

bool PS2System::load_builtin_demo() {
    std::vector<u8> elf = build_demo_homebrew_elf();
    ElfLoadResult res = load_elf(elf.data(), elf.size(), "Demo 3D Cubo VU0 + Audio SPU2");
    return res.ok;
}

std::vector<u8> PS2System::save_state() const {
    std::vector<u8> out;
    out.reserve(256 * 1024);

    append_pod(out, STATE_MAGIC);
    append_pod(out, STATE_VERSION);
    append_pod(out, frame_count_);

    u32 title_len = static_cast<u32>(loaded_title_.size());
    append_pod(out, title_len);
    out.insert(out.end(), loaded_title_.begin(), loaded_title_.end());

    append_pod(out, ee_.save_cpu_state());
    append_pod(out, vu0_.save_state());
    append_pod(out, iop_.save_cpu_state());
    append_pod(out, sif_.save_state());
    append_pod(out, spu2_.voices());

    rle_encode(bus_.ram_data(), EE_RAM_SIZE, out);
    rle_encode(bus_.scratchpad_data(), EE_SCRATCHPAD_SIZE, out);
    rle_encode(iop_.ram_data(), IOP::IOP_RAM_SIZE, out);
    return out;
}

bool PS2System::load_state(const u8* data, std::size_t size) {
    if (!data || size < 16) return false;
    std::size_t pos = 0;

    u32 magic = 0, ver = 0;
    if (!read_pod(data, size, pos, magic) || magic != STATE_MAGIC) return false;
    if (!read_pod(data, size, pos, ver)   || ver != STATE_VERSION) return false;

    u64 fc = 0;
    if (!read_pod(data, size, pos, fc)) return false;

    u32 title_len = 0;
    if (!read_pod(data, size, pos, title_len) || title_len > 256 || pos + title_len > size) return false;
    std::string title(reinterpret_cast<const char*>(data + pos), title_len);
    pos += title_len;

    EmotionEngine::CpuState ee_st{};
    VectorUnit::VuState vu0_st{};
    IOP::CpuState iop_st{};
    SIF::State sif_st{};
    std::array<SPU2::Voice, SPU2::NUM_VOICES> spu_voices{};

    if (!read_pod(data, size, pos, ee_st)) return false;
    if (!read_pod(data, size, pos, vu0_st)) return false;
    if (!read_pod(data, size, pos, iop_st)) return false;
    if (!read_pod(data, size, pos, sif_st)) return false;
    if (!read_pod(data, size, pos, spu_voices)) return false;

    if (!rle_decode(data, size, pos, bus_.ram_data(), EE_RAM_SIZE)) return false;
    if (!rle_decode(data, size, pos, bus_.scratchpad_data(), EE_SCRATCHPAD_SIZE)) return false;
    if (!rle_decode(data, size, pos, iop_.ram_data(), IOP::IOP_RAM_SIZE)) return false;

    ee_.load_cpu_state(ee_st);
    vu0_.load_state(vu0_st);
    iop_.load_cpu_state(iop_st);
    sif_.load_state(sif_st);
    spu2_.restore_voices(spu_voices);
    frame_count_ = fc;
    loaded_title_ = std::move(title);

    push_log("Save State restaurado (Frame " + std::to_string(frame_count_) + ")");
    return true;
}

u32 PS2System::step_instruction() {
    iop_.run_steps(1);
    return ee_.step();
}

void PS2System::run_frame(u32 max_steps) {
    if (paused_ || ee_.is_halted()) return;

    auto t0 = std::chrono::steady_clock::now();
    u32 budget = (max_steps > 0) ? max_steps : perf_cfg_.ee_cycle_budget;

    gs_.reset_frame_stats();
    ee_.run_batch(budget);
    ee_.consume_vsync_request();

    // Run IOP R3000A slice in lockstep with EE (~1/8 EE clock ratio)
    iop_.run_steps(256);

    gs_.on_vsync();
    bus_.raise_intc(2);
    ++frame_count_;
    total_gs_primitives_ += gs_.primitives_drawn();
    if (!no_video_warned_ && frame_count_ == 60 && total_gs_primitives_ == 0) {
        no_video_warned_ = true;
        push_log("Aviso: el ejecutable lleva 60 frames sin dibujar primitivas GS (juegos comerciales requieren RPC IOP/CDVD y microcódigo VU1 completo).");
    }

    auto dt = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0
    );
    last_frame_us_ = static_cast<u32>(dt.count());
}

void PS2System::set_pad_buttons(u32 mask) {
    bus_.set_pad_buttons(mask);
}

DebugSnapshot PS2System::get_debug_snapshot() const {
    DebugSnapshot snap;
    snap.pc = ee_.pc();
    snap.current_instr = bus_.fetch32_fast(snap.pc);
    snap.disasm = EmotionEngine::disassemble(snap.current_instr, snap.pc);
    for (int i = 0; i < 32; ++i) {
        snap.gpr_lo[i] = ee_.gpr(i).ud[0];
    }
    snap.instructions_executed = ee_.instructions_executed();
    snap.vu0_ops = vu0_.macro_ops_executed();
    snap.vu1_ops = vu1_.micro_ops_executed();
    snap.iop_ops = iop_.instructions_executed();
    snap.vif1_cmds = vif1_.commands_processed();
    snap.dma_transfers = dmac_.transfers_completed();
    snap.gif_packets = gif_.packets_processed();
    snap.gs_primitives = gs_.primitives_drawn();
    snap.spu2_voices = spu2_.active_voice_count();
    snap.frame_count = frame_count_;
    snap.last_frame_us = last_frame_us_;
    snap.paused = paused_;
    snap.halted = ee_.is_halted();
    snap.neon_available = GraphicsSynthesizer::has_neon_support();
    snap.simd_active = snap.neon_available && gs_.simd_enabled();
    snap.gs_threads = gs_.worker_threads();
    snap.soc_profile = perf_cfg_.soc_profile_name;
    snap.loaded_title = loaded_title_;
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        snap.recent_logs.assign(logs_.begin(), logs_.end());
    }
    return snap;
}

} // namespace ps2
