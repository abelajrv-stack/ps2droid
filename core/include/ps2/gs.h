#pragma once

#include "ps2/types.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ps2 {

// Software Graphics Synthesizer (GS) renderer with:
// - 32-bit Z-Buffer (TEST_1 ZTE/ZTST + ZBUF_1 ZMSK) for real 3D depth occlusion
// - Incremental edge-function Gouraud rasterization
// - ARM64 NEON SIMD 4-pixel span & Z-tested Gouraud rasterizer
// - Persistent multi-threaded scanline-band worker pool (1..4 threads tuned per SoC)
class GraphicsSynthesizer {
public:
    static constexpr int DEFAULT_WIDTH  = 640;
    static constexpr int DEFAULT_HEIGHT = 448;

    GraphicsSynthesizer();
    ~GraphicsSynthesizer();

    GraphicsSynthesizer(const GraphicsSynthesizer&) = delete;
    GraphicsSynthesizer& operator=(const GraphicsSynthesizer&) = delete;

    void reset();

    void set_worker_threads(int threads);
    int  worker_threads() const { return worker_threads_; }
    void set_simd_enabled(bool enabled) { simd_enabled_ = enabled; }
    bool simd_enabled() const { return simd_enabled_; }
    static bool has_neon_support();

    u64  read_priv(u32 offset) const;
    void write_priv(u32 offset, u64 value);

    void write_internal(u8 reg, u64 value);
    void write_hwreg(u64 value);

    const u32* framebuffer() const { return framebuffer_.data(); }
    const u32* zbuffer() const { return zbuffer_.data(); }
    int width() const { return width_; }
    int height() const { return height_; }

    void on_vsync();

    u64 primitives_drawn() const { return primitives_drawn_; }
    u64 pixels_written() const { return pixels_written_.load(std::memory_order_relaxed); }
    void reset_frame_stats() {
        primitives_drawn_ = 0;
        pixels_written_.store(0, std::memory_order_relaxed);
    }

private:
    struct Vertex {
        float x = 0.0f;
        float y = 0.0f;
        u32 z = 0;
        u8 r = 0, g = 0, b = 0, a = 0x80;
    };

    void submit_vertex(u64 xyz_value, bool drawing_kick);
    void rasterize_primitive();
    void draw_point(const Vertex& v);
    void draw_line(const Vertex& v0, const Vertex& v1);
    void draw_triangle(const Vertex& v0, const Vertex& v1, const Vertex& v2);
    void draw_triangle_band(const Vertex& a, const Vertex& b, const Vertex& c,
                            float inv_area, int min_x, int max_x, int y_start, int y_end,
                            bool gouraud, bool alpha_blend, u8 flat_r, u8 flat_g, u8 flat_b, u8 flat_a);
    void draw_sprite(const Vertex& v0, const Vertex& v1);
    void draw_sprite_band(int x0, int x1, int y_start, int y_end, u8 r, u8 g, u8 b, u8 a, u32 z, bool alpha_blend);
    bool depth_test_pass(u32 src_z, u32 dst_z) const;
    void plot_pixel(int x, int y, u8 r, u8 g, u8 b, u8 a, u32 z = 0);

    void start_workers(int count);
    void stop_workers();
    void dispatch_bands(int y0, int y1, const std::function<void(int, int)>& fn);

    int width_ = DEFAULT_WIDTH;
    int height_ = DEFAULT_HEIGHT;
    std::vector<u32> framebuffer_;
    std::vector<u32> zbuffer_;
    std::vector<u8> vram_;

    // Privileged registers
    u64 pmode_    = 0;
    u64 smode2_   = 0;
    u64 dispfb1_  = 0;
    u64 display1_ = 0;
    u64 dispfb2_  = 0;
    u64 display2_ = 0;
    u64 bgcolor_  = 0;
    u64 csr_      = 0;
    u64 imr_      = 0;

    // Internal rendering state
    u64 prim_      = 0;
    u8  cur_r_     = 0xFF;
    u8  cur_g_     = 0xFF;
    u8  cur_b_     = 0xFF;
    u8  cur_a_     = 0x80;

    // 32-bit Z-buffer state (TEST_1 & ZBUF_1)
    bool z_test_enable_ = false;
    u8   z_test_mode_   = 1; // 0=NEVER, 1=ALWAYS, 2=GEQUAL (PS2 3D standard), 3=GREATER
    bool z_mask_        = false;

    float offset_x_ = 0.0f;
    float offset_y_ = 0.0f;

    int scissor_x0_ = 0;
    int scissor_y0_ = 0;
    int scissor_x1_ = DEFAULT_WIDTH - 1;
    int scissor_y1_ = DEFAULT_HEIGHT - 1;

    std::array<Vertex, 3> vq_{};
    int vq_count_ = 0;

    u32  trx_dst_x_ = 0;
    u32  trx_dst_y_ = 0;
    u32  trx_width_ = 0;
    u32  trx_height_ = 0;
    u32  trx_cur_x_ = 0;
    u32  trx_cur_y_ = 0;
    bool trx_active_ = false;

    int  worker_threads_ = 1;
    bool simd_enabled_   = true;

    std::vector<std::thread> workers_;
    std::mutex pool_mutex_;
    std::condition_variable pool_cv_;
    std::condition_variable done_cv_;
    bool pool_stop_ = false;
    u64  job_epoch_ = 0;
    int  jobs_remaining_ = 0;
    std::vector<std::pair<int, int>> job_ranges_;
    const std::function<void(int, int)>* current_job_ = nullptr;

    u64 primitives_drawn_ = 0;
    std::atomic<u64> pixels_written_{0};
};

} // namespace ps2
