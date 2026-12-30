#pragma once

#include "ps2/spu2.h"
#include <aaudio/AAudio.h>
#include <atomic>

namespace ps2 {

// Ultra-low-latency native Android AAudio output stream (48 kHz stereo PCM16)
// directly fed by SPU2::render_stereo on real-time audio callback thread.
class AAudioOutput {
public:
    AAudioOutput() = default;
    ~AAudioOutput() { stop(); }

    bool start(SPU2* spu2);
    void stop();
    bool is_running() const { return running_.load(); }

private:
    static aaudio_data_callback_result_t data_callback(
        AAudioStream* stream, void* user_data, void* audio_data, int32_t num_frames);

    AAudioStream* stream_ = nullptr;
    SPU2* spu2_ = nullptr;
    std::atomic<bool> running_{false};
};

} // namespace ps2
