// OpenGL capability resolution for Mesa/ARM64 and desktop drivers.
// Keeps version/extension gating and shadow-atlas sizing deterministic and
// testable without requiring a live GL context.
#pragma once

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <string_view>

namespace render::gl_caps {

constexpr int kMinRenderWidth = 320;
constexpr int kMinRenderHeight = 240;

inline bool parse_positive_int(std::string_view s, int& out) {
    if (s.empty()) return false;
    long long v = 0;
    for (unsigned char ch : s) {
        if (!std::isdigit(ch)) return false;
        v = v * 10 + (ch - '0');
        if (v > INT_MAX) return false;
    }
    if (v <= 0) return false;
    out = int(v);
    return true;
}

inline bool is_below_min_render_target(int w, int h, int min_w = kMinRenderWidth, int min_h = kMinRenderHeight) {
    return w < min_w || h < min_h;
}

inline bool parse_gl_version(const char* version_str, int& major, int& minor) {
    major = 0;
    minor = 0;
    if (!version_str) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(version_str);
    while (*p && !std::isdigit(*p)) ++p;
    if (!*p) return false;
    int maj = 0;
    while (*p && std::isdigit(*p)) {
        maj = maj * 10 + (*p - '0');
        if (maj > 99) return false;
        ++p;
    }
    if (*p != '.') return false;
    ++p;
    if (!std::isdigit(*p)) return false;
    int min = 0;
    while (*p && std::isdigit(*p)) {
        min = min * 10 + (*p - '0');
        if (min > 99) return false;
        ++p;
    }
    major = maj;
    minor = min;
    return true;
}

inline bool version_at_least(int major, int minor, int req_major, int req_minor) {
    return major > req_major || (major == req_major && minor >= req_minor);
}

inline int clamp_pow2_down(int limit, int desired, int minimum) {
    if (limit < minimum) return 0;
    int cap = std::min(limit, desired);
    int v = 1;
    while ((v << 1) <= cap) v <<= 1;
    return v >= minimum ? v : 0;
}

struct Inputs {
    int gl_major = 0;
    int gl_minor = 0;
    bool have_clip_proc = false;
    bool ext_clip_control = false;
    bool have_sampler_procs = false;
    bool ext_sampler_objects = false;
    bool ext_aniso = false;
    float reported_max_aniso = 1.0f;
    bool have_gbuf_procs = false;
    int max_draw_buffers = 0;
    int max_color_attachments = 0;
    int max_texture_size = 0;
};

struct Resolved {
    bool clip_control_ok = false;
    bool samplers_ok = false;
    bool aniso_ok = false;
    int max_aniso = 1;
    bool gbuf_ok = false;
    int shadow_size = 0;  // 2048 down to 256 (0 = unavailable)
    int tile_size = 0;    // 1024 down to 128 for 4x6 atlas (0 = unavailable)
    int bake_size = 0;    // 512 down to 64 for 16x8 atlas (0 = unavailable)
};

inline Resolved resolve(const Inputs& in) {
    Resolved out;
    out.clip_control_ok = in.have_clip_proc && (version_at_least(in.gl_major, in.gl_minor, 4, 5) || in.ext_clip_control);
    out.samplers_ok = in.have_sampler_procs && (version_at_least(in.gl_major, in.gl_minor, 3, 3) || in.ext_sampler_objects);
    out.aniso_ok = version_at_least(in.gl_major, in.gl_minor, 4, 6) || in.ext_aniso;
    if (out.aniso_ok && std::isfinite(in.reported_max_aniso)) {
        out.max_aniso = std::clamp(int(in.reported_max_aniso), 1, 16);
    } else {
        out.max_aniso = 1;
    }
    out.gbuf_ok = in.have_gbuf_procs && version_at_least(in.gl_major, in.gl_minor, 3, 0) &&
                  in.max_draw_buffers >= 3 && in.max_color_attachments >= 3;
    const int mt = std::max(0, in.max_texture_size);
    out.shadow_size = clamp_pow2_down(mt, 2048, 256);
    out.tile_size = clamp_pow2_down(mt / 6, 1024, 128);
    out.bake_size = clamp_pow2_down(mt / 16, 512, 64);
    return out;
}

inline void clamp_render_target_dims(int& w, int& h, int max_dim) {
    if (max_dim <= 0 || (w <= max_dim && h <= max_dim)) return;
    double scale = std::min(double(max_dim) / double(std::max(1, w)),
                            double(max_dim) / double(std::max(1, h)));
    w = std::max(1, std::min(max_dim, int(std::floor(w * scale))));
    h = std::max(1, std::min(max_dim, int(std::floor(h * scale))));
}

}  // namespace render::gl_caps
