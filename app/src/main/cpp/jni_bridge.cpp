#include "audio_aaudio.h"
#include "cpu_affinity.h"
#include "ps2/ps2_system.h"
#include <android/log.h>
#include <android/native_window_jni.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <jni.h>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "PS2Droid", __VA_ARGS__)

namespace {

struct EmulatorRuntime {
    std::unique_ptr<ps2::PS2System> sys;
    ps2::AAudioOutput audio;
    ps2::CpuTopology cpu_topo;
    ANativeWindow* window = nullptr;
    std::mutex sys_mutex;
    std::mutex win_mutex;
    std::atomic<bool> running{false};
    std::atomic<bool> pin_big_cores{true};
    std::atomic<bool> affinity_dirty{true};
    std::atomic<bool> affinity_applied{false};
    std::thread emu_thread;

    std::mutex fb_mutex;
    std::vector<ps2::u32> latest_fb;
    bool fb_dirty = false;

    EmulatorRuntime()
        : latest_fb(ps2::GraphicsSynthesizer::DEFAULT_WIDTH *
                    ps2::GraphicsSynthesizer::DEFAULT_HEIGHT, 0xFF180C08u) {
        cpu_topo = ps2::detect_cpu_topology();
    }

    void present_native_window(const ps2::u32* fb, int width, int height) {
        std::lock_guard<std::mutex> wlock(win_mutex);
        if (!window) return;

        ANativeWindow_Buffer buf{};
        if (ANativeWindow_lock(window, &buf, nullptr) != 0) return;

        auto* dst = static_cast<ps2::u32*>(buf.bits);
        int copy_w = std::min(width, buf.width);
        int copy_h = std::min(height, buf.height);
        for (int y = 0; y < copy_h; ++y) {
            std::memcpy(
                dst + static_cast<std::size_t>(y * buf.stride),
                fb  + static_cast<std::size_t>(y * width),
                static_cast<std::size_t>(copy_w) * sizeof(ps2::u32)
            );
        }

        ANativeWindow_unlockAndPost(window);
    }

    void publish_fb(const ps2::u32* fb, int width, int height) {
        {
            std::lock_guard<std::mutex> flock(fb_mutex);
            std::size_t pixels = static_cast<std::size_t>(width * height);
            if (latest_fb.size() == pixels) {
                std::memcpy(latest_fb.data(), fb, pixels * sizeof(ps2::u32));
                fb_dirty = true;
            }
        }
        present_native_window(fb, width, height);
    }

    void start_thread() {
        if (running.exchange(true)) return;
        affinity_dirty.store(true);

        emu_thread = std::thread([this]() {
            using clock = std::chrono::steady_clock;
            constexpr auto frame_period = std::chrono::microseconds(16667);
            std::vector<ps2::u32> fb_copy(
                ps2::GraphicsSynthesizer::DEFAULT_WIDTH * ps2::GraphicsSynthesizer::DEFAULT_HEIGHT
            );

            while (running.load()) {
                if (affinity_dirty.exchange(false)) {
                    bool want_pin = pin_big_cores.load();
                    bool ok = ps2::pin_current_thread_to_big_cores(cpu_topo, want_pin);
                    affinity_applied.store(want_pin && ok);
                }

                auto t0 = clock::now();
                int w = 0, h = 0;
                {
                    std::lock_guard<std::mutex> lock(sys_mutex);
                    if (sys) {
                        if (!sys->is_paused()) {
                            sys->run_frame();
                        }
                        w = sys->fb_width();
                        h = sys->fb_height();
                        std::memcpy(fb_copy.data(), sys->framebuffer(),
                                    static_cast<std::size_t>(w * h) * sizeof(ps2::u32));
                    }
                }
                if (w > 0 && h > 0) {
                    publish_fb(fb_copy.data(), w, h);
                }
                auto elapsed = clock::now() - t0;
                if (elapsed < frame_period) {
                    std::this_thread::sleep_for(frame_period - elapsed);
                }
            }
        });
    }

    void stop_thread() {
        if (!running.exchange(false)) return;
        if (emu_thread.joinable()) {
            emu_thread.join();
        }
    }
};

EmulatorRuntime g_rt;

std::string jstring_to_std(JNIEnv* env, jstring s) {
    if (!s) return "";
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string out(chars ? chars : "");
    if (chars) env->ReleaseStringUTFChars(s, chars);
    return out;
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeInit(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys) {
        g_rt.sys = std::make_unique<ps2::PS2System>();
        g_rt.sys->load_builtin_demo();
        LOGI("PS2Droid complete core initialized (NEON=%d). Audio is started on demand.",
             ps2::GraphicsSynthesizer::has_neon_support() ? 1 : 0);
    }
    g_rt.start_thread();
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSetAudioActive(JNIEnv*, jobject, jboolean active) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys) return;
    if (active == JNI_TRUE) {
        if (!g_rt.audio.is_running()) g_rt.audio.start(&g_rt.sys->spu2());
    } else {
        g_rt.audio.stop();
    }
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeDestroy(JNIEnv*, jobject) {
    g_rt.stop_thread();
    g_rt.audio.stop();
    {
        std::lock_guard<std::mutex> wlock(g_rt.win_mutex);
        if (g_rt.window) {
            ANativeWindow_release(g_rt.window);
            g_rt.window = nullptr;
        }
    }
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSetSurface(JNIEnv* env, jobject, jobject surface) {
    std::lock_guard<std::mutex> wlock(g_rt.win_mutex);
    if (g_rt.window) {
        ANativeWindow_release(g_rt.window);
        g_rt.window = nullptr;
    }
    if (surface) {
        g_rt.window = ANativeWindow_fromSurface(env, surface);
        if (g_rt.window) {
            ANativeWindow_setBuffersGeometry(
                g_rt.window,
                ps2::GraphicsSynthesizer::DEFAULT_WIDTH,
                ps2::GraphicsSynthesizer::DEFAULT_HEIGHT,
                WINDOW_FORMAT_RGBA_8888
            );
        }
    }
}

JNIEXPORT jboolean JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeCopyFramebuffer(JNIEnv* env, jobject, jobject direct_buf) {
    if (!direct_buf) return JNI_FALSE;
    void* dst = env->GetDirectBufferAddress(direct_buf);
    jlong cap = env->GetDirectBufferCapacity(direct_buf);
    if (!dst || cap <= 0) return JNI_FALSE;

    std::lock_guard<std::mutex> flock(g_rt.fb_mutex);
    std::size_t bytes = g_rt.latest_fb.size() * sizeof(ps2::u32);
    if (static_cast<std::size_t>(cap) < bytes) return JNI_FALSE;

    std::memcpy(dst, g_rt.latest_fb.data(), bytes);
    bool was_dirty = g_rt.fb_dirty;
    g_rt.fb_dirty = false;
    return was_dirty ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeApplyPerfConfig(
    JNIEnv* env, jobject,
    jstring profile_name, jint gs_threads, jboolean simd_enabled,
    jint frame_skip, jint ee_budget, jboolean pin_big_cores) {

    g_rt.pin_big_cores.store(pin_big_cores == JNI_TRUE);
    g_rt.affinity_dirty.store(true);

    ps2::PerfConfig cfg;
    cfg.soc_profile_name  = jstring_to_std(env, profile_name);
    cfg.gs_worker_threads = static_cast<int>(gs_threads);
    cfg.simd_enabled      = (simd_enabled == JNI_TRUE);
    cfg.frame_skip        = static_cast<int>(frame_skip);
    cfg.ee_cycle_budget   = static_cast<ps2::u32>(ee_budget > 0 ? ee_budget : 80000);

    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) {
        g_rt.sys->apply_perf_config(cfg);
    }
}

JNIEXPORT jstring JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeGetCpuTopology(JNIEnv* env, jobject) {
    std::string summary = ps2::format_topology_summary(
        g_rt.cpu_topo, g_rt.affinity_applied.load()
    );
    return env->NewStringUTF(summary.c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeHasNeon(JNIEnv*, jobject) {
    return ps2::GraphicsSynthesizer::has_neon_support() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSetAudioMuted(JNIEnv*, jobject, jboolean muted) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) g_rt.sys->set_audio_muted(muted == JNI_TRUE);
}

JNIEXPORT jboolean JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeLoadDemo(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys) return JNI_FALSE;
    return g_rt.sys->load_builtin_demo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeLoadElf(JNIEnv* env, jobject, jbyteArray bytes, jstring label) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys || !bytes) return env->NewStringUTF("Sistema no inicializado");

    jsize len = env->GetArrayLength(bytes);
    std::vector<ps2::u8> buf(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));

    auto res = g_rt.sys->load_elf(buf.data(), buf.size(), jstring_to_std(env, label));
    return env->NewStringUTF(res.ok ? "OK" : res.error.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeLoadIsoFd(JNIEnv* env, jobject, jint fd, jstring label) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys || fd < 0) return env->NewStringUTF("Descriptor ISO inválido");

    auto res = g_rt.sys->load_iso_fd(static_cast<int>(fd), jstring_to_std(env, label));
    return env->NewStringUTF(res.ok ? "OK" : res.error.c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeLoadBios(JNIEnv* env, jobject, jbyteArray bytes, jstring label) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys || !bytes) return JNI_FALSE;

    jsize len = env->GetArrayLength(bytes);
    std::vector<ps2::u8> buf(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));

    return g_rt.sys->load_bios(buf.data(), buf.size(), jstring_to_std(env, label)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jbyteArray JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSaveState(JNIEnv* env, jobject) {
    std::vector<ps2::u8> state;
    {
        std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
        if (!g_rt.sys) return env->NewByteArray(0);
        state = g_rt.sys->save_state();
    }
    jbyteArray out = env->NewByteArray(static_cast<jsize>(state.size()));
    if (out && !state.empty()) {
        env->SetByteArrayRegion(out, 0, static_cast<jsize>(state.size()),
                                reinterpret_cast<const jbyte*>(state.data()));
    }
    return out;
}

JNIEXPORT jboolean JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeLoadState(JNIEnv* env, jobject, jbyteArray bytes) {
    if (!bytes) return JNI_FALSE;
    jsize len = env->GetArrayLength(bytes);
    if (len <= 0) return JNI_FALSE;
    std::vector<ps2::u8> buf(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));

    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (!g_rt.sys) return JNI_FALSE;
    return g_rt.sys->load_state(buf.data(), buf.size()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeReset(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) g_rt.sys->reset();
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSetPaused(JNIEnv*, jobject, jboolean paused) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) g_rt.sys->set_paused(paused == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeStepInstruction(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) {
        g_rt.sys->set_paused(true);
        g_rt.sys->step_instruction();
    }
}

JNIEXPORT void JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeSetPadButtons(JNIEnv*, jobject, jint mask) {
    std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
    if (g_rt.sys) g_rt.sys->set_pad_buttons(static_cast<ps2::u32>(mask));
}

JNIEXPORT jstring JNICALL
Java_com_ps2droid_emu_NativeEmulator_nativeGetDebugSummary(JNIEnv* env, jobject) {
    ps2::DebugSnapshot s;
    {
        std::lock_guard<std::mutex> lock(g_rt.sys_mutex);
        if (!g_rt.sys) return env->NewStringUTF("");
        s = g_rt.sys->get_debug_snapshot();
    }

    char hdr[768];
    std::snprintf(
        hdr, sizeof(hdr),
        "TITLE=%s\nSTATE=%s\nPC=0x%08X\nINSTR=0x%08X\nDISASM=%s\nFRAMES=%llu\n"
        "EE_OPS=%llu\nVU0_OPS=%llu\nVU1_OPS=%llu\nIOP_OPS=%llu\nVIF1=%llu\nDMAC=%llu\nGIF=%llu\nGS_PRIM=%llu\nSPU2=%d\n"
        "FRAME_US=%u\nNEON=%s\nGS_THREADS=%d\nSOC_PROFILE=%s\n"
        "REGS=v0:%08X a0:%08X s1:%04X s2:%04X s5:%04X s6:%04X sp:%08X ra:%08X\n",
        s.loaded_title.c_str(),
        s.halted ? "HALTED" : (s.paused ? "PAUSED" : "RUNNING"),
        s.pc,
        s.current_instr,
        s.disasm.c_str(),
        static_cast<unsigned long long>(s.frame_count),
        static_cast<unsigned long long>(s.instructions_executed),
        static_cast<unsigned long long>(s.vu0_ops),
        static_cast<unsigned long long>(s.vu1_ops),
        static_cast<unsigned long long>(s.iop_ops),
        static_cast<unsigned long long>(s.vif1_cmds),
        static_cast<unsigned long long>(s.dma_transfers),
        static_cast<unsigned long long>(s.gif_packets),
        static_cast<unsigned long long>(s.gs_primitives),
        s.spu2_voices,
        s.last_frame_us,
        s.simd_active ? "NEON" : "SCALAR",
        s.gs_threads,
        s.soc_profile.c_str(),
        static_cast<unsigned int>(s.gpr_lo[2] & 0xFFFFFFFFu),
        static_cast<unsigned int>(s.gpr_lo[4] & 0xFFFFFFFFu),
        static_cast<unsigned int>(s.gpr_lo[17] & 0xFFFFu),
        static_cast<unsigned int>(s.gpr_lo[18] & 0xFFFFu),
        static_cast<unsigned int>(s.gpr_lo[21] & 0xFFFFu),
        static_cast<unsigned int>(s.gpr_lo[22] & 0xFFFFu),
        static_cast<unsigned int>(s.gpr_lo[29] & 0xFFFFFFFFu),
        static_cast<unsigned int>(s.gpr_lo[31] & 0xFFFFFFFFu)
    );

    std::ostringstream oss;
    oss << hdr;
    int start = static_cast<int>(s.recent_logs.size()) - 5;
    if (start < 0) start = 0;
    for (int i = start; i < static_cast<int>(s.recent_logs.size()); ++i) {
        oss << "LOG=" << s.recent_logs[static_cast<std::size_t>(i)] << "\n";
    }
    return env->NewStringUTF(oss.str().c_str());
}

} // extern "C"
