#include "ps2/gs.h"
#include <algorithm>
#include <cmath>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#define PS2_HAS_NEON 1
#else
#define PS2_HAS_NEON 0
#endif

namespace ps2 {

namespace {

inline u32 pack_rgba8888(u8 r, u8 g, u8 b, u8 a = 0xFF) {
    return (static_cast<u32>(a) << 24) |
           (static_cast<u32>(b) << 16) |
           (static_cast<u32>(g) << 8)  |
           static_cast<u32>(r);
}

inline float edge_fn(float ax, float ay, float bx, float by, float cx, float cy) {
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

inline u8 clamp_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<u8>(v + 0.5f);
}

inline void fill_span_opaque(u32* dst, int count, u32 value, bool use_simd) {
    int i = 0;
#if PS2_HAS_NEON
    if (use_simd && count >= 4) {
        uint32x4_t vpx = vdupq_n_u32(value);
        for (; i + 8 <= count; i += 8) {
            vst1q_u32(dst + i, vpx);
            vst1q_u32(dst + i + 4, vpx);
        }
        for (; i + 4 <= count; i += 4) {
            vst1q_u32(dst + i, vpx);
        }
    }
#else
    (void)use_simd;
#endif
    for (; i < count; ++i) {
        dst[i] = value;
    }
}

} // namespace

bool GraphicsSynthesizer::has_neon_support() {
    return PS2_HAS_NEON != 0;
}

GraphicsSynthesizer::GraphicsSynthesizer()
    : framebuffer_(static_cast<std::size_t>(DEFAULT_WIDTH * DEFAULT_HEIGHT), pack_rgba8888(8, 12, 24)),
      zbuffer_(static_cast<std::size_t>(DEFAULT_WIDTH * DEFAULT_HEIGHT), 0u),
      vram_(GS_VRAM_SIZE, 0) {
    reset();
}

GraphicsSynthesizer::~GraphicsSynthesizer() {
    stop_workers();
}

void GraphicsSynthesizer::set_worker_threads(int threads) {
    int clamped = std::clamp(threads, 1, 4);
    if (clamped == worker_threads_) return;
    stop_workers();
    worker_threads_ = clamped;
    if (worker_threads_ > 1) {
        start_workers(worker_threads_ - 1);
    }
}

void GraphicsSynthesizer::start_workers(int count) {
    pool_stop_ = false;
    job_epoch_ = 0;
    jobs_remaining_ = 0;
    job_ranges_.resize(static_cast<std::size_t>(count));
    workers_.reserve(static_cast<std::size_t>(count));

    for (int id = 0; id < count; ++id) {
        workers_.emplace_back([this, id]() {
            u64 local_epoch = 0;
            for (;;) {
                std::pair<int, int> range{0, 0};
                const std::function<void(int, int)>* job = nullptr;
                {
                    std::unique_lock<std::mutex> lock(pool_mutex_);
                    pool_cv_.wait(lock, [&]() {
                        return pool_stop_ || job_epoch_ != local_epoch;
                    });
                    if (pool_stop_) return;
                    local_epoch = job_epoch_;
                    range = job_ranges_[static_cast<std::size_t>(id)];
                    job = current_job_;
                }

                if (job && range.first <= range.second) {
                    (*job)(range.first, range.second);
                }

                {
                    std::lock_guard<std::mutex> lock(pool_mutex_);
                    --jobs_remaining_;
                    if (jobs_remaining_ == 0) {
                        done_cv_.notify_one();
                    }
                }
            }
        });
    }
}

void GraphicsSynthesizer::stop_workers() {
    if (workers_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(pool_mutex_);
        pool_stop_ = true;
    }
    pool_cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

void GraphicsSynthesizer::dispatch_bands(int y0, int y1, const std::function<void(int, int)>& fn) {
    int rows = y1 - y0 + 1;
    if (worker_threads_ <= 1 || workers_.empty() || rows < 64) {
        fn(y0, y1);
        return;
    }

    int total_slices = static_cast<int>(workers_.size()) + 1;
    int band = (rows + total_slices - 1) / total_slices;

    {
        std::lock_guard<std::mutex> lock(pool_mutex_);
        current_job_ = &fn;
        jobs_remaining_ = static_cast<int>(workers_.size());
        for (std::size_t i = 0; i < workers_.size(); ++i) {
            int sy0 = y0 + static_cast<int>(i + 1) * band;
            int sy1 = std::min(y1, sy0 + band - 1);
            job_ranges_[i] = {sy0, sy1};
        }
        ++job_epoch_;
    }
    pool_cv_.notify_all();

    int main_y1 = std::min(y1, y0 + band - 1);
    if (y0 <= main_y1) {
        fn(y0, main_y1);
    }

    {
        std::unique_lock<std::mutex> lock(pool_mutex_);
        done_cv_.wait(lock, [&]() { return jobs_remaining_ == 0; });
        current_job_ = nullptr;
    }
}

void GraphicsSynthesizer::reset() {
    fill_span_opaque(framebuffer_.data(), width_ * height_, pack_rgba8888(8, 12, 24), simd_enabled_);
    fill_span_opaque(zbuffer_.data(), width_ * height_, 0u, simd_enabled_);
    std::fill(vram_.begin(), vram_.end(), 0);
    pmode_ = smode2_ = dispfb1_ = display1_ = dispfb2_ = display2_ = bgcolor_ = csr_ = imr_ = 0;
    prim_ = 0;
    cur_r_ = cur_g_ = cur_b_ = 0xFF;
    cur_a_ = 0x80;
    z_test_enable_ = false;
    z_test_mode_ = 1;
    z_mask_ = false;
    offset_x_ = 0.0f;
    offset_y_ = 0.0f;
    scissor_x0_ = 0;
    scissor_y0_ = 0;
    scissor_x1_ = width_ - 1;
    scissor_y1_ = height_ - 1;
    vq_count_ = 0;
    trx_active_ = false;
    primitives_drawn_ = 0;
    pixels_written_.store(0, std::memory_order_relaxed);
}

u64 GraphicsSynthesizer::read_priv(u32 offset) const {
    switch (offset & 0x1FF0u) {
        case 0x0000: return pmode_;
        case 0x0020: return smode2_;
        case 0x0070: return dispfb1_;
        case 0x0080: return display1_;
        case 0x0090: return dispfb2_;
        case 0x00A0: return display2_;
        case 0x00E0: return bgcolor_;
        case 0x1000: return csr_;
        case 0x1010: return imr_;
        default: return 0;
    }
}

void GraphicsSynthesizer::write_priv(u32 offset, u64 value) {
    switch (offset & 0x1FF0u) {
        case 0x0000: pmode_ = value; break;
        case 0x0020: smode2_ = value; break;
        case 0x0070: dispfb1_ = value; break;
        case 0x0080: display1_ = value; break;
        case 0x0090: dispfb2_ = value; break;
        case 0x00A0: display2_ = value; break;
        case 0x00E0: {
            bgcolor_ = value;
            u8 r = static_cast<u8>(value & 0xFF);
            u8 g = static_cast<u8>((value >> 8) & 0xFF);
            u8 b = static_cast<u8>((value >> 16) & 0xFF);
            fill_span_opaque(framebuffer_.data(), width_ * height_, pack_rgba8888(r, g, b), simd_enabled_);
            break;
        }
        case 0x1000:
            if (value & (1ULL << 9)) {
                reset();
            } else {
                csr_ &= ~(value & 0x1FULL);
            }
            break;
        case 0x1010: imr_ = value; break;
        default: break;
    }
}

void GraphicsSynthesizer::on_vsync() {
    csr_ |= (1ULL << 3);
    csr_ ^= (1ULL << 13);
}

void GraphicsSynthesizer::write_internal(u8 reg, u64 value) {
    switch (reg) {
        case 0x00: // PRIM
            prim_ = value;
            vq_count_ = 0;
            break;

        case 0x01: // RGBAQ
            cur_r_ = static_cast<u8>(value & 0xFF);
            cur_g_ = static_cast<u8>((value >> 8) & 0xFF);
            cur_b_ = static_cast<u8>((value >> 16) & 0xFF);
            cur_a_ = static_cast<u8>((value >> 24) & 0xFF);
            break;

        case 0x04: // XYZF2
        case 0x05: // XYZ2
            submit_vertex(value, true);
            break;

        case 0x0C: // XYZF3
        case 0x0D: // XYZ3
            submit_vertex(value, false);
            break;

        case 0x18: // XYOFFSET_1
        case 0x19: // XYOFFSET_2
            offset_x_ = static_cast<float>(value & 0xFFFFu) / 16.0f;
            offset_y_ = static_cast<float>((value >> 32) & 0xFFFFu) / 16.0f;
            break;

        case 0x40: // SCISSOR_1
        case 0x41: // SCISSOR_2
            scissor_x0_ = std::clamp(static_cast<int>(value & 0x7FFu), 0, width_ - 1);
            scissor_x1_ = std::clamp(static_cast<int>((value >> 16) & 0x7FFu), 0, width_ - 1);
            scissor_y0_ = std::clamp(static_cast<int>((value >> 32) & 0x7FFu), 0, height_ - 1);
            scissor_y1_ = std::clamp(static_cast<int>((value >> 48) & 0x7FFu), 0, height_ - 1);
            break;

        case 0x47: // TEST_1 (ZTE = bit 16, ZTST = bits 18:17)
        case 0x48: // TEST_2
            z_test_enable_ = ((value >> 16) & 1u) != 0;
            z_test_mode_   = static_cast<u8>((value >> 17) & 3u);
            break;

        case 0x4E: // ZBUF_1 (ZMSK = bit 32)
        case 0x4F: // ZBUF_2
            z_mask_ = ((value >> 32) & 1u) != 0;
            break;

        case 0x51: // TRXPOS
            trx_dst_x_ = static_cast<u32>((value >> 32) & 0x7FFu);
            trx_dst_y_ = static_cast<u32>((value >> 48) & 0x7FFu);
            break;

        case 0x52: // TRXREG
            trx_width_  = static_cast<u32>(value & 0xFFFu);
            trx_height_ = static_cast<u32>((value >> 32) & 0xFFFu);
            break;

        case 0x53: // TRXDIR
            trx_active_ = ((value & 0x3u) == 0);
            trx_cur_x_ = 0;
            trx_cur_y_ = 0;
            break;

        case 0x54: // HWREG
            write_hwreg(value);
            break;

        default:
            break;
    }
}

void GraphicsSynthesizer::write_hwreg(u64 value) {
    if (!trx_active_ || trx_width_ == 0 || trx_height_ == 0) return;

    u64 written = 0;
    for (int i = 0; i < 2; ++i) {
        u32 px = static_cast<u32>((value >> (i * 32)) & 0xFFFFFFFFu);
        int x = static_cast<int>(trx_dst_x_ + trx_cur_x_);
        int y = static_cast<int>(trx_dst_y_ + trx_cur_y_);
        if (x >= 0 && x < width_ && y >= 0 && y < height_) {
            u8 r = static_cast<u8>(px & 0xFF);
            u8 g = static_cast<u8>((px >> 8) & 0xFF);
            u8 b = static_cast<u8>((px >> 16) & 0xFF);
            framebuffer_[static_cast<std::size_t>(y * width_ + x)] = pack_rgba8888(r, g, b, 0xFF);
            ++written;
        }
        ++trx_cur_x_;
        if (trx_cur_x_ >= trx_width_) {
            trx_cur_x_ = 0;
            ++trx_cur_y_;
            if (trx_cur_y_ >= trx_height_) {
                trx_active_ = false;
                break;
            }
        }
    }
    pixels_written_.fetch_add(written, std::memory_order_relaxed);
}

void GraphicsSynthesizer::submit_vertex(u64 xyz_value, bool drawing_kick) {
    Vertex v;
    v.x = (static_cast<float>(xyz_value & 0xFFFFu) / 16.0f) - offset_x_;
    v.y = (static_cast<float>((xyz_value >> 16) & 0xFFFFu) / 16.0f) - offset_y_;
    v.z = static_cast<u32>((xyz_value >> 32) & 0xFFFFFFFFu);
    v.r = cur_r_;
    v.g = cur_g_;
    v.b = cur_b_;
    v.a = cur_a_;

    u8 prim_type = static_cast<u8>(prim_ & 0x7u);
    if (prim_type == 5 && vq_count_ >= 3) {
        vq_[1] = vq_[2];
        vq_[2] = v;
    } else {
        vq_[0] = vq_[1];
        vq_[1] = vq_[2];
        vq_[2] = v;
        if (vq_count_ < 3) ++vq_count_;
    }

    if (drawing_kick) {
        rasterize_primitive();
    }
}

void GraphicsSynthesizer::rasterize_primitive() {
    u8 prim_type = static_cast<u8>(prim_ & 0x7u);
    switch (prim_type) {
        case 0:
            draw_point(vq_[2]);
            vq_count_ = 0;
            break;
        case 1:
            if (vq_count_ >= 2) {
                draw_line(vq_[1], vq_[2]);
                vq_count_ = 0;
            }
            break;
        case 2:
            if (vq_count_ >= 2) {
                draw_line(vq_[1], vq_[2]);
            }
            break;
        case 3:
            if (vq_count_ >= 3) {
                draw_triangle(vq_[0], vq_[1], vq_[2]);
                vq_count_ = 0;
            }
            break;
        case 4:
        case 5:
            if (vq_count_ >= 3) {
                draw_triangle(vq_[0], vq_[1], vq_[2]);
            }
            break;
        case 6:
            if (vq_count_ >= 2) {
                draw_sprite(vq_[1], vq_[2]);
                vq_count_ = 0;
            }
            break;
        default:
            break;
    }
}

bool GraphicsSynthesizer::depth_test_pass(u32 src_z, u32 dst_z) const {
    if (!z_test_enable_) return true;
    switch (z_test_mode_) {
        case 0: return false;         // NEVER
        case 1: return true;          // ALWAYS
        case 2: return src_z >= dst_z; // GEQUAL (standard PS2 3D: higher Z = closer)
        case 3: return src_z > dst_z;  // GREATER
        default: return true;
    }
}

void GraphicsSynthesizer::plot_pixel(int x, int y, u8 r, u8 g, u8 b, u8 a, u32 z) {
    if (x < scissor_x0_ || x > scissor_x1_ || y < scissor_y0_ || y > scissor_y1_) return;
    if (x < 0 || x >= width_ || y < 0 || y >= height_) return;

    std::size_t idx = static_cast<std::size_t>(y * width_ + x);
    if (z_test_enable_) {
        if (!depth_test_pass(z, zbuffer_[idx])) return;
        if (!z_mask_) zbuffer_[idx] = z;
    }

    bool alpha_blend = (prim_ & (1ULL << 6)) != 0;
    if (alpha_blend && a < 0x80) {
        u32 dst = framebuffer_[idx];
        u32 dr = dst & 0xFFu;
        u32 dg = (dst >> 8) & 0xFFu;
        u32 db = (dst >> 16) & 0xFFu;
        u32 alpha = std::min<u32>(a, 0x80u);
        u32 inv = 0x80u - alpha;
        u8 or_ = static_cast<u8>((r * alpha + dr * inv) >> 7);
        u8 og  = static_cast<u8>((g * alpha + dg * inv) >> 7);
        u8 ob  = static_cast<u8>((b * alpha + db * inv) >> 7);
        framebuffer_[idx] = pack_rgba8888(or_, og, ob, 0xFF);
    } else {
        framebuffer_[idx] = pack_rgba8888(r, g, b, 0xFF);
    }
    pixels_written_.fetch_add(1, std::memory_order_relaxed);
}

void GraphicsSynthesizer::draw_point(const Vertex& v) {
    plot_pixel(static_cast<int>(std::floor(v.x)), static_cast<int>(std::floor(v.y)), v.r, v.g, v.b, v.a, v.z);
    ++primitives_drawn_;
}

void GraphicsSynthesizer::draw_line(const Vertex& v0, const Vertex& v1) {
    bool gouraud = (prim_ & (1ULL << 3)) != 0;
    float dx = v1.x - v0.x;
    float dy = v1.y - v0.y;
    int steps = static_cast<int>(std::max(std::fabs(dx), std::fabs(dy)));
    if (steps == 0) {
        plot_pixel(static_cast<int>(v0.x), static_cast<int>(v0.y), v1.r, v1.g, v1.b, v1.a, v1.z);
        ++primitives_drawn_;
        return;
    }
    float inv_steps = 1.0f / static_cast<float>(steps);
    for (int i = 0; i <= steps; ++i) {
        float t = static_cast<float>(i) * inv_steps;
        int x = static_cast<int>(std::floor(v0.x + dx * t));
        int y = static_cast<int>(std::floor(v0.y + dy * t));
        u32 z = static_cast<u32>(static_cast<float>(v0.z) + (static_cast<float>(v1.z) - static_cast<float>(v0.z)) * t);
        if (gouraud) {
            u8 r = clamp_u8(v0.r + (v1.r - v0.r) * t);
            u8 g = clamp_u8(v0.g + (v1.g - v0.g) * t);
            u8 b = clamp_u8(v0.b + (v1.b - v0.b) * t);
            u8 a = clamp_u8(v0.a + (v1.a - v0.a) * t);
            plot_pixel(x, y, r, g, b, a, z);
        } else {
            plot_pixel(x, y, v1.r, v1.g, v1.b, v1.a, z);
        }
    }
    ++primitives_drawn_;
}

void GraphicsSynthesizer::draw_triangle(const Vertex& v0, const Vertex& v1, const Vertex& v2) {
    float area = edge_fn(v0.x, v0.y, v1.x, v1.y, v2.x, v2.y);
    if (std::fabs(area) < 0.001f) return;

    const Vertex a = v0;
    const Vertex b = (area > 0.0f) ? v1 : v2;
    const Vertex c = (area > 0.0f) ? v2 : v1;
    const float inv_area = 1.0f / std::fabs(area);

    int min_x = std::max(scissor_x0_, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    int max_x = std::min(scissor_x1_, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    int min_y = std::max(scissor_y0_, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    int max_y = std::min(scissor_y1_, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
    if (min_x > max_x || min_y > max_y) return;

    bool gouraud     = (prim_ & (1ULL << 3)) != 0;
    bool alpha_blend = (prim_ & (1ULL << 6)) != 0;

    dispatch_bands(min_y, max_y, [&](int ys, int ye) {
        draw_triangle_band(a, b, c, inv_area, min_x, max_x, ys, ye,
                           gouraud, alpha_blend, v2.r, v2.g, v2.b, v2.a);
    });
    ++primitives_drawn_;
}

void GraphicsSynthesizer::draw_triangle_band(
    const Vertex& a, const Vertex& b, const Vertex& c,
    float inv_area, int min_x, int max_x, int y_start, int y_end,
    bool gouraud, bool alpha_blend, u8 flat_r, u8 flat_g, u8 flat_b, u8 flat_a) {

    const float dx0 = c.y - b.y, dy0 = b.x - c.x;
    const float dx1 = a.y - c.y, dy1 = c.x - a.x;
    const float dx2 = b.y - a.y, dy2 = a.x - b.x;

    const float start_px = static_cast<float>(min_x) + 0.5f;
    const float start_py = static_cast<float>(y_start) + 0.5f;

    float w0_row = edge_fn(b.x, b.y, c.x, c.y, start_px, start_py);
    float w1_row = edge_fn(c.x, c.y, a.x, a.y, start_px, start_py);
    float w2_row = edge_fn(a.x, a.y, b.x, b.y, start_px, start_py);

    const float dr_dx = (dx0 * a.r + dx1 * b.r + dx2 * c.r) * inv_area;
    const float dg_dx = (dx0 * a.g + dx1 * b.g + dx2 * c.g) * inv_area;
    const float db_dx = (dx0 * a.b + dx1 * b.b + dx2 * c.b) * inv_area;
    const float da_dx = (dx0 * a.a + dx1 * b.a + dx2 * c.a) * inv_area;
    const float dz_dx = (dx0 * static_cast<float>(a.z) +
                         dx1 * static_cast<float>(b.z) +
                         dx2 * static_cast<float>(c.z)) * inv_area;

    const u32 flat_px = pack_rgba8888(flat_r, flat_g, flat_b, 0xFF);
    const bool zte = z_test_enable_;
    [[maybe_unused]] const u8 zmode = z_test_mode_;
    const bool zwrite = zte && !z_mask_;
    u64 local_pixels = 0;

#if PS2_HAS_NEON
    const float32x4_t v_lane = {0.0f, 1.0f, 2.0f, 3.0f};
    const float32x4_t v_zero = vdupq_n_f32(0.0f);
    const float32x4_t v_255  = vdupq_n_f32(255.0f);
    const float32x4_t v_half = vdupq_n_f32(0.5f);
    const uint32x4_t  v_alpha_ff = vdupq_n_u32(0xFF000000u);
    const float32x4_t v_dx0_4 = vdupq_n_f32(dx0 * 4.0f);
    const float32x4_t v_dx1_4 = vdupq_n_f32(dx1 * 4.0f);
    const float32x4_t v_dx2_4 = vdupq_n_f32(dx2 * 4.0f);
    const float32x4_t v_dr_4  = vdupq_n_f32(dr_dx * 4.0f);
    const float32x4_t v_dg_4  = vdupq_n_f32(dg_dx * 4.0f);
    const float32x4_t v_db_4  = vdupq_n_f32(db_dx * 4.0f);
    const float32x4_t v_dz_4  = vdupq_n_f32(dz_dx * 4.0f);
    const uint32x4_t  v_flat  = vdupq_n_u32(flat_px);
    const bool neon_z_ok = !zte || zmode == 1 || zmode == 2;
#endif

    for (int y = y_start; y <= y_end; ++y) {
        std::size_t row_off = static_cast<std::size_t>(y * width_);
        u32* row_ptr = framebuffer_.data() + row_off;
        u32* zrow_ptr = zbuffer_.data() + row_off;

        float w0 = w0_row, w1 = w1_row, w2 = w2_row;
        float r_row = (w0_row * a.r + w1_row * b.r + w2_row * c.r) * inv_area;
        float g_row = (w0_row * a.g + w1_row * b.g + w2_row * c.g) * inv_area;
        float b_row = (w0_row * a.b + w1_row * b.b + w2_row * c.b) * inv_area;
        float a_row = (w0_row * a.a + w1_row * b.a + w2_row * c.a) * inv_area;
        float z_row = (w0_row * static_cast<float>(a.z) +
                       w1_row * static_cast<float>(b.z) +
                       w2_row * static_cast<float>(c.z)) * inv_area;
        float cr = r_row, cg = g_row, cb = b_row, ca = a_row, cz = z_row;
        int x = min_x;

#if PS2_HAS_NEON
        if (simd_enabled_ && !alpha_blend && neon_z_ok && (max_x - x + 1) >= 4) {
            float32x4_t vw0 = vmlaq_n_f32(vdupq_n_f32(w0), v_lane, dx0);
            float32x4_t vw1 = vmlaq_n_f32(vdupq_n_f32(w1), v_lane, dx1);
            float32x4_t vw2 = vmlaq_n_f32(vdupq_n_f32(w2), v_lane, dx2);
            float32x4_t vcr = vmlaq_n_f32(vdupq_n_f32(cr), v_lane, dr_dx);
            float32x4_t vcg = vmlaq_n_f32(vdupq_n_f32(cg), v_lane, dg_dx);
            float32x4_t vcb = vmlaq_n_f32(vdupq_n_f32(cb), v_lane, db_dx);
            float32x4_t vcz = vmlaq_n_f32(vdupq_n_f32(cz), v_lane, dz_dx);

            for (; x + 3 <= max_x; x += 4) {
                uint32x4_t m0 = vcgeq_f32(vw0, v_zero);
                uint32x4_t m1 = vcgeq_f32(vw1, v_zero);
                uint32x4_t m2 = vcgeq_f32(vw2, v_zero);
                uint32x4_t mask = vandq_u32(vandq_u32(m0, m1), m2);

                if (vmaxvq_u32(mask) != 0) {
                    uint32x4_t vz = vcvtq_u32_f32(vmaxq_f32(vcz, v_zero));
                    uint32x4_t vdst_z = vld1q_u32(zrow_ptr + x);
                    if (zte && zmode == 2) {
                        mask = vandq_u32(mask, vcgeq_u32(vz, vdst_z));
                    }

                    if (vmaxvq_u32(mask) != 0) {
                        uint32x4_t src_px;
                        if (gouraud) {
                            uint32x4_t ur = vcvtq_u32_f32(vaddq_f32(vminq_f32(vmaxq_f32(vcr, v_zero), v_255), v_half));
                            uint32x4_t ug = vcvtq_u32_f32(vaddq_f32(vminq_f32(vmaxq_f32(vcg, v_zero), v_255), v_half));
                            uint32x4_t ub = vcvtq_u32_f32(vaddq_f32(vminq_f32(vmaxq_f32(vcb, v_zero), v_255), v_half));
                            src_px = vorrq_u32(
                                vorrq_u32(ur, vshlq_n_u32(ug, 8)),
                                vorrq_u32(vshlq_n_u32(ub, 16), v_alpha_ff)
                            );
                        } else {
                            src_px = v_flat;
                        }
                        uint32x4_t dst_px = vld1q_u32(row_ptr + x);
                        vst1q_u32(row_ptr + x, vbslq_u32(mask, src_px, dst_px));
                        if (zwrite) {
                            vst1q_u32(zrow_ptr + x, vbslq_u32(mask, vz, vdst_z));
                        }
                        local_pixels += 4;
                    }
                }

                vw0 = vaddq_f32(vw0, v_dx0_4);
                vw1 = vaddq_f32(vw1, v_dx1_4);
                vw2 = vaddq_f32(vw2, v_dx2_4);
                vcr = vaddq_f32(vcr, v_dr_4);
                vcg = vaddq_f32(vcg, v_dg_4);
                vcb = vaddq_f32(vcb, v_db_4);
                vcz = vaddq_f32(vcz, v_dz_4);
            }

            float steps = static_cast<float>(x - min_x);
            w0 = w0_row + dx0 * steps;
            w1 = w1_row + dx1 * steps;
            w2 = w2_row + dx2 * steps;
            cr = r_row  + dr_dx * steps;
            cg = g_row  + dg_dx * steps;
            cb = b_row  + db_dx * steps;
            ca = a_row  + da_dx * steps;
            cz = z_row  + dz_dx * steps;
        }
#endif

        for (; x <= max_x; ++x) {
            if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                u32 zval = (cz > 0.0f) ? static_cast<u32>(cz) : 0u;
                if (!alpha_blend) {
                    if (!zte || depth_test_pass(zval, zrow_ptr[x])) {
                        row_ptr[x] = gouraud
                            ? pack_rgba8888(clamp_u8(cr), clamp_u8(cg), clamp_u8(cb), 0xFF)
                            : flat_px;
                        if (zwrite) zrow_ptr[x] = zval;
                        ++local_pixels;
                    }
                } else {
                    u8 pr = gouraud ? clamp_u8(cr) : flat_r;
                    u8 pg = gouraud ? clamp_u8(cg) : flat_g;
                    u8 pb = gouraud ? clamp_u8(cb) : flat_b;
                    u8 pa = gouraud ? clamp_u8(ca) : flat_a;
                    plot_pixel(x, y, pr, pg, pb, pa, zval);
                }
            }
            w0 += dx0; w1 += dx1; w2 += dx2;
            cr += dr_dx; cg += dg_dx; cb += db_dx; ca += da_dx; cz += dz_dx;
        }

        w0_row += dy0; w1_row += dy1; w2_row += dy2;
    }

    pixels_written_.fetch_add(local_pixels, std::memory_order_relaxed);
}

void GraphicsSynthesizer::draw_sprite(const Vertex& v0, const Vertex& v1) {
    int x0 = std::max(scissor_x0_, static_cast<int>(std::floor(std::min(v0.x, v1.x))));
    int x1 = std::min(scissor_x1_, static_cast<int>(std::ceil(std::max(v0.x, v1.x))) - 1);
    int y0 = std::max(scissor_y0_, static_cast<int>(std::floor(std::min(v0.y, v1.y))));
    int y1 = std::min(scissor_y1_, static_cast<int>(std::ceil(std::max(v0.y, v1.y))) - 1);
    if (x0 > x1 || y0 > y1) return;

    bool alpha_blend = (prim_ & (1ULL << 6)) != 0;
    dispatch_bands(y0, y1, [&](int ys, int ye) {
        draw_sprite_band(x0, x1, ys, ye, v1.r, v1.g, v1.b, v1.a, v1.z, alpha_blend);
    });
    ++primitives_drawn_;
}

void GraphicsSynthesizer::draw_sprite_band(
    int x0, int x1, int y_start, int y_end, u8 r, u8 g, u8 b, u8 a, u32 z, bool alpha_blend) {
    int span = x1 - x0 + 1;
    bool fast_opaque = (!alpha_blend || a >= 0x80) && (!z_test_enable_ || z_test_mode_ == 1);
    if (fast_opaque) {
        u32 px = pack_rgba8888(r, g, b, 0xFF);
        bool write_z = z_test_enable_ && !z_mask_;
        for (int y = y_start; y <= y_end; ++y) {
            std::size_t off = static_cast<std::size_t>(y * width_ + x0);
            fill_span_opaque(framebuffer_.data() + off, span, px, simd_enabled_);
            if (write_z) {
                fill_span_opaque(zbuffer_.data() + off, span, z, simd_enabled_);
            }
        }
        pixels_written_.fetch_add(
            static_cast<u64>(span) * static_cast<u64>(y_end - y_start + 1),
            std::memory_order_relaxed
        );
    } else {
        for (int y = y_start; y <= y_end; ++y) {
            for (int x = x0; x <= x1; ++x) {
                plot_pixel(x, y, r, g, b, a, z);
            }
        }
    }
}

} // namespace ps2
