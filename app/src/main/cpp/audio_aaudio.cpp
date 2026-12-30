#include "audio_aaudio.h"
#include <android/log.h>
#include <cstring>

#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, "PS2DroidAudio", __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PS2DroidAudio", __VA_ARGS__)

namespace ps2 {

aaudio_data_callback_result_t AAudioOutput::data_callback(
    AAudioStream*, void* user_data, void* audio_data, int32_t num_frames) {
    auto* self = static_cast<AAudioOutput*>(user_data);
    if (!self || !self->spu2_ || num_frames <= 0) {
        if (audio_data && num_frames > 0) {
            std::memset(audio_data, 0, static_cast<std::size_t>(num_frames * 2) * sizeof(int16_t));
        }
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    self->spu2_->render_stereo(static_cast<s16*>(audio_data), static_cast<int>(num_frames));
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

bool AAudioOutput::start(SPU2* spu2) {
    if (running_.load() || !spu2) return true;
    spu2_ = spu2;

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        ALOGE("No se pudo crear AAudioStreamBuilder");
        return false;
    }

    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSampleRate(builder, SPU2::SAMPLE_RATE);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(builder, &AAudioOutput::data_callback, this);

    aaudio_result_t res = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);

    if (res != AAUDIO_OK || !stream_) {
        ALOGE("Error abriendo stream AAudio: %d", res);
        stream_ = nullptr;
        return false;
    }

    res = AAudioStream_requestStart(stream_);
    if (res != AAUDIO_OK) {
        ALOGE("Error iniciando stream AAudio: %d", res);
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }

    running_.store(true);
    ALOGI("SPU2 AAudio activo @ 48 kHz estereo (baja latencia)");
    return true;
}

void AAudioOutput::stop() {
    if (!running_.exchange(false)) return;
    if (stream_) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }
}

} // namespace ps2
