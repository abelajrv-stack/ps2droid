#pragma once

#include "ps2/types.h"
#include <array>
#include <cstddef>
#include <mutex>
#include <vector>

namespace ps2 {

// PlayStation 2 SPU2 Sound Processor (2 cores x 24 voices = 48 voices @ 48 kHz stereo).
// Supports PS-ADPCM (4-bit BRR/VAG) decoding, polyphonic synth/tone voices, ADSR envelopes,
// stereo panning, and 2 MB SPU2 Sound RAM.
class SPU2 {
public:
    static constexpr int SAMPLE_RATE  = 48000;
    static constexpr int NUM_VOICES   = 48;
    static constexpr std::size_t SOUND_RAM_SIZE = 2 * 1024 * 1024; // 2 MB

    enum class WaveType : u8 {
        ADPCM = 0,
        SINE  = 1,
        TRI   = 2,
        PULSE = 3
    };

    struct Voice {
        bool active = false;
        WaveType wave = WaveType::SINE;
        float freq_hz = 220.0f;
        float phase = 0.0f;
        float vol_l = 0.5f;
        float vol_r = 0.5f;

        // ADSR envelope state
        float env = 0.0f;
        float attack_rate = 0.004f;
        float decay_rate = 0.00025f;
        float sustain_level = 0.45f;
        float release_rate = 0.0003f;
        u8    env_stage = 0; // 0=Off, 1=Attack, 2=Decay, 3=Sustain, 4=Release
        u32   hold_samples = 0;

        // PS-ADPCM hardware state
        u32 adpcm_addr = 0;
        u32 adpcm_loop = 0;
        s32 adpcm_s1 = 0;
        s32 adpcm_s2 = 0;
        std::array<s16, 28> adpcm_block{};
        int adpcm_idx = 28;
        float adpcm_pos = 0.0f;
        float adpcm_step = 1.0f;
    };

    SPU2();

    void reset();
    void set_muted(bool muted) { muted_ = muted; }
    bool is_muted() const { return muted_; }

    // Trigger a hardware synth voice (used by EE SPU2 MMIO / educational homebrew audio)
    void trigger_tone(int voice_idx, WaveType wave, float freq_hz, float vol_l, float vol_r, u32 duration_ms);
    void release_voice(int voice_idx);

    // Trigger a PS-ADPCM voice from 2 MB SPU2 Sound RAM
    void trigger_adpcm(int voice_idx, u32 ram_byte_addr, float pitch_ratio, float vol_l, float vol_r);

    // EE/IOP MMIO bridge (0x1000F600..0x1000F6FF):
    // +0x00: VOICE_IDX (0..47)
    // +0x04: FREQ_HZ (fixed 16.0 Hz)
    // +0x08: VOL_LR  (bits 0..15 = L 0..255, bits 16..31 = R 0..255)
    // +0x0C: CTRL    (bits 0..3 = wave, bits 4..19 = duration_ms, bit 31 = KEY_ON, bit 30 = KEY_OFF)
    // +0x10: MASTER_VOL (0..256)
    u32  read_reg(u32 offset) const;
    void write_reg(u32 offset, u32 value);

    // Mix `num_frames` stereo 16-bit interleaved PCM samples (output size = num_frames * 2).
    void render_stereo(s16* out_interleaved, int num_frames);

    // Decode a single 16-byte PlayStation ADPCM block into 28 PCM samples.
    static void decode_adpcm_block(const u8 block[16], s16 out[28], s32& s1, s32& s2, u8& flags);

    u8* sound_ram() { return sound_ram_.data(); }
    const u8* sound_ram() const { return sound_ram_.data(); }

    int active_voice_count() const;

    // Save-state helpers
    const std::array<Voice, NUM_VOICES>& voices() const { return voices_; }
    void restore_voices(const std::array<Voice, NUM_VOICES>& v);

private:
    mutable std::mutex mutex_;
    std::array<Voice, NUM_VOICES> voices_{};
    std::vector<u8> sound_ram_;

    // MMIO latch registers
    u32 reg_voice_ = 0;
    u32 reg_freq_  = 440;
    u32 reg_vol_   = 0x00800080u;
    u32 master_vol_ = 220; // 0..256
    bool muted_ = false;
};

} // namespace ps2
