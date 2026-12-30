#include "ps2/spu2.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ps2 {

namespace {

constexpr float TWO_PI = 6.28318530717958647692f;

// Standard PlayStation SPU / SPU2 ADPCM filter coefficients (fixed-point /64)
constexpr s32 ADPCM_POS[5] = { 0, 60, 115, 98, 122 };
constexpr s32 ADPCM_NEG[5] = { 0,  0, -52, -55, -60 };

} // namespace

SPU2::SPU2() : sound_ram_(SOUND_RAM_SIZE, 0) {
    reset();
}

void SPU2::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : voices_) v = Voice{};
    std::fill(sound_ram_.begin(), sound_ram_.end(), 0);
    reg_voice_ = 0;
    reg_freq_ = 440;
    reg_vol_ = 0x00800080u;
    master_vol_ = 220;
}

void SPU2::decode_adpcm_block(const u8 block[16], s16 out[28], s32& s1, s32& s2, u8& flags) {
    u8 shift  = block[0] & 0x0Fu;
    u8 filter = (block[0] >> 4) & 0x0Fu;
    if (shift > 12) shift = 9;
    if (filter > 4) filter = 4;
    flags = block[1];

    s32 f0 = ADPCM_POS[filter];
    s32 f1 = ADPCM_NEG[filter];

    for (int i = 0; i < 28; ++i) {
        u8 byte = block[2 + (i >> 1)];
        s32 nib = (i & 1) ? static_cast<s32>(byte >> 4) : static_cast<s32>(byte & 0x0Fu);
        if (nib >= 8) nib -= 16; // sign-extend 4-bit nibble

        s32 sample = (nib << 12) >> shift;
        sample += (s1 * f0 + s2 * f1 + 32) >> 6;
        sample = std::clamp(sample, -32768, 32767);

        out[i] = static_cast<s16>(sample);
        s2 = s1;
        s1 = sample;
    }
}

void SPU2::trigger_tone(int voice_idx, WaveType wave, float freq_hz, float vol_l, float vol_r, u32 duration_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (voice_idx < 0 || voice_idx >= NUM_VOICES) return;
    Voice& v = voices_[static_cast<std::size_t>(voice_idx)];
    v.active = true;
    v.wave = wave;
    v.freq_hz = std::clamp(freq_hz, 20.0f, 16000.0f);
    v.vol_l = std::clamp(vol_l, 0.0f, 1.0f);
    v.vol_r = std::clamp(vol_r, 0.0f, 1.0f);
    v.env = 0.0f;
    v.env_stage = 1; // Attack
    v.attack_rate = 0.005f;
    v.decay_rate = 0.0002f;
    v.sustain_level = 0.55f;
    v.release_rate = 0.00025f;
    v.hold_samples = (duration_ms > 0) ? (duration_ms * SAMPLE_RATE / 1000u) : (SAMPLE_RATE * 2u);
}

void SPU2::release_voice(int voice_idx) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (voice_idx < 0 || voice_idx >= NUM_VOICES) return;
    Voice& v = voices_[static_cast<std::size_t>(voice_idx)];
    if (v.active) v.env_stage = 4; // Release
}

void SPU2::trigger_adpcm(int voice_idx, u32 ram_byte_addr, float pitch_ratio, float vol_l, float vol_r) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (voice_idx < 0 || voice_idx >= NUM_VOICES) return;
    Voice& v = voices_[static_cast<std::size_t>(voice_idx)];
    v.active = true;
    v.wave = WaveType::ADPCM;
    v.vol_l = std::clamp(vol_l, 0.0f, 1.0f);
    v.vol_r = std::clamp(vol_r, 0.0f, 1.0f);
    v.env = 1.0f;
    v.env_stage = 3; // Sustain
    v.hold_samples = 0xFFFFFFFFu;
    v.adpcm_addr = ram_byte_addr & (static_cast<u32>(SOUND_RAM_SIZE) - 16u);
    v.adpcm_loop = v.adpcm_addr;
    v.adpcm_s1 = 0;
    v.adpcm_s2 = 0;
    v.adpcm_idx = 28;
    v.adpcm_pos = 0.0f;
    v.adpcm_step = std::clamp(pitch_ratio, 0.05f, 4.0f);
}

u32 SPU2::read_reg(u32 offset) const {
    std::lock_guard<std::mutex> lock(mutex_);
    switch (offset & 0xFFu) {
        case 0x00: return reg_voice_;
        case 0x04: return reg_freq_;
        case 0x08: return reg_vol_;
        case 0x10: return master_vol_;
        case 0x14: {
            u32 active = 0;
            for (const auto& v : voices_) if (v.active) ++active;
            return active;
        }
        default: return 0;
    }
}

void SPU2::write_reg(u32 offset, u32 value) {
    switch (offset & 0xFFu) {
        case 0x00: {
            std::lock_guard<std::mutex> lock(mutex_);
            reg_voice_ = value % static_cast<u32>(NUM_VOICES);
            break;
        }
        case 0x04: {
            std::lock_guard<std::mutex> lock(mutex_);
            reg_freq_ = value;
            break;
        }
        case 0x08: {
            std::lock_guard<std::mutex> lock(mutex_);
            reg_vol_ = value;
            break;
        }
        case 0x0C: {
            u32 v_idx, freq, vol;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                v_idx = reg_voice_;
                freq  = reg_freq_;
                vol   = reg_vol_;
            }
            if (value & (1u << 31)) { // KEY_ON
                WaveType wt = static_cast<WaveType>(value & 0x3u);
                if (wt == WaveType::ADPCM) wt = WaveType::SINE;
                u32 dur_ms = (value >> 4) & 0xFFFFu;
                float vl = static_cast<float>(vol & 0xFFu) / 255.0f;
                float vr = static_cast<float>((vol >> 16) & 0xFFu) / 255.0f;
                trigger_tone(static_cast<int>(v_idx), wt, static_cast<float>(freq), vl, vr, dur_ms);
            } else if (value & (1u << 30)) { // KEY_OFF
                release_voice(static_cast<int>(v_idx));
            }
            break;
        }
        case 0x10: {
            std::lock_guard<std::mutex> lock(mutex_);
            master_vol_ = std::min(value, 256u);
            break;
        }
        default:
            break;
    }
}

void SPU2::render_stereo(s16* out_interleaved, int num_frames) {
    if (!out_interleaved || num_frames <= 0) return;

    if (muted_) {
        std::memset(out_interleaved, 0, static_cast<std::size_t>(num_frames * 2) * sizeof(s16));
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const float master_gain = static_cast<float>(master_vol_) / 256.0f;

    for (int f = 0; f < num_frames; ++f) {
        float mix_l = 0.0f;
        float mix_r = 0.0f;

        for (auto& v : voices_) {
            if (!v.active) continue;

            // Advance ADSR envelope
            if (v.hold_samples > 0 && v.hold_samples != 0xFFFFFFFFu) {
                --v.hold_samples;
                if (v.hold_samples == 0 && v.env_stage < 4) {
                    v.env_stage = 4; // Release
                }
            }
            switch (v.env_stage) {
                case 1: // Attack
                    v.env += v.attack_rate;
                    if (v.env >= 1.0f) { v.env = 1.0f; v.env_stage = 2; }
                    break;
                case 2: // Decay
                    v.env -= v.decay_rate;
                    if (v.env <= v.sustain_level) { v.env = v.sustain_level; v.env_stage = 3; }
                    break;
                case 3: // Sustain
                    break;
                case 4: // Release
                    v.env -= v.release_rate;
                    if (v.env <= 0.0f) { v.env = 0.0f; v.env_stage = 0; v.active = false; }
                    break;
                default:
                    v.active = false;
                    break;
            }
            if (!v.active) continue;

            float sample = 0.0f;
            if (v.wave == WaveType::ADPCM) {
                if (v.adpcm_idx >= 28) {
                    u8 flags = 0;
                    decode_adpcm_block(
                        sound_ram_.data() + v.adpcm_addr,
                        v.adpcm_block.data(),
                        v.adpcm_s1, v.adpcm_s2, flags
                    );
                    if (flags & 0x04u) v.adpcm_loop = v.adpcm_addr; // Loop start
                    v.adpcm_addr = (v.adpcm_addr + 16u) & (static_cast<u32>(SOUND_RAM_SIZE) - 16u);
                    if (flags & 0x01u) { // Loop end
                        if (flags & 0x02u) {
                            v.adpcm_addr = v.adpcm_loop;
                        } else {
                            v.active = false;
                            continue;
                        }
                    }
                    v.adpcm_idx = 0;
                }
                sample = static_cast<float>(v.adpcm_block[static_cast<std::size_t>(v.adpcm_idx)]) / 32768.0f;
                v.adpcm_pos += v.adpcm_step;
                while (v.adpcm_pos >= 1.0f) {
                    v.adpcm_pos -= 1.0f;
                    ++v.adpcm_idx;
                }
            } else {
                v.phase += v.freq_hz / static_cast<float>(SAMPLE_RATE);
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                if (v.wave == WaveType::SINE) {
                    sample = std::sin(v.phase * TWO_PI);
                } else if (v.wave == WaveType::TRI) {
                    sample = (v.phase < 0.5f) ? (4.0f * v.phase - 1.0f) : (3.0f - 4.0f * v.phase);
                } else {
                    sample = (v.phase < 0.35f) ? 0.65f : -0.65f; // Soft pulse
                }
            }

            float s = sample * v.env * 0.28f;
            mix_l += s * v.vol_l;
            mix_r += s * v.vol_r;
        }

        // Soft limiter & 16-bit PCM output
        float out_l = std::tanh(mix_l * master_gain);
        float out_r = std::tanh(mix_r * master_gain);
        out_interleaved[f * 2 + 0] = static_cast<s16>(std::clamp(out_l * 32767.0f, -32768.0f, 32767.0f));
        out_interleaved[f * 2 + 1] = static_cast<s16>(std::clamp(out_r * 32767.0f, -32768.0f, 32767.0f));
    }
}

int SPU2::active_voice_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    int c = 0;
    for (const auto& v : voices_) if (v.active) ++c;
    return c;
}

void SPU2::restore_voices(const std::array<Voice, NUM_VOICES>& v) {
    std::lock_guard<std::mutex> lock(mutex_);
    voices_ = v;
}

} // namespace ps2
