// Pure C++20 multi-voice stereo software mixer for clean-room host audio playback.
// Supports 48 simultaneous SFX voices + dedicated VO (with next-chain) + dedicated Music,
// linear resampling, stock-matched 2D/3D spatial panning/rolloff, smooth gain ramping,
// and soft master limiting. Zero SDL or guest-memory dependencies for headless unit testing.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace audio_mixer {

constexpr std::size_t kMaxSfxVoices = 48;
constexpr std::uint32_t kDefaultOutputRate = 48000;
constexpr std::uint32_t kDumpOutputRate = 44100;
constexpr std::uint16_t kDefaultBufferFrames = 512;
constexpr std::uint16_t kMinBufferFrames = 256;
constexpr std::uint16_t kMaxBufferFrames = 4096;
constexpr float kSfxBaseScale = 0.5f;  // Matches im::SoundManager::playSound (0x1c9ec8)
constexpr float kDefaultMinRange = 5.0f;
constexpr float kDefaultMaxRange = 30.0f;
constexpr float kPi = 3.14159265358979323846f;

// Normalizes an optional audio_buffer_frames setting to an SDL-safe power-of-two frame count.
// Values <= 0 select kDefaultBufferFrames.
inline std::uint16_t sanitize_buffer_frames(int requested) {
    if (requested <= 0) return kDefaultBufferFrames;
    if (requested <= int(kMinBufferFrames)) return kMinBufferFrames;
    if (requested >= int(kMaxBufferFrames)) return kMaxBufferFrames;
    std::uint16_t p = kMinBufferFrames;
    while (p < std::uint16_t(requested) && p < kMaxBufferFrames) {
        p = std::uint16_t(p << 1);
    }
    return p;
}

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool is_zero() const { return x == 0.0f && y == 0.0f && z == 0.0f; }
};

struct Clip {
    std::vector<float> samples;  // interleaved mono or stereo float PCM in [-1, 1]
    std::uint32_t sample_rate = 22050;
    std::uint16_t channels = 1;
    std::uint32_t frame_count = 0;
    std::uint32_t loop_start = 0;
    bool loop = false;
};

struct SpatialGains {
    float left = 1.0f;
    float right = 1.0f;
    bool culled = false;
};

// Computes left/right gains matching Dead Space Mobile's SoundEngine::Set2DPos / Set3DPos.
// mode 0 = centered 2D; mode 1 = 2D stereo pan only; mode 2 = 3D inverse-square rolloff + pan.
inline SpatialGains compute_spatial_gains(int mode, const Vec3& listener_pos, const Vec3& listener_fwd,
                                          const Vec3& sound_pos, float base_gain, float min_range, float max_range,
                                          bool check_cull) {
    if (mode <= 0 || sound_pos.is_zero()) {
        return {base_gain, base_gain, false};
    }
    const float rx = sound_pos.x - listener_pos.x;
    const float ry = sound_pos.y - listener_pos.y;
    const float rz = sound_pos.z - listener_pos.z;
    const float dist_sq = rx * rx + ry * ry + rz * rz;

    float gain = base_gain;
    if (mode == 2) {
        const float min_r = min_range > 0.0f ? min_range : kDefaultMinRange;
        const float max_r = max_range > min_r ? max_range : std::max(kDefaultMaxRange, min_r);
        if (check_cull && dist_sq > max_r * max_r) {
            return {0.0f, 0.0f, true};
        }
        const float clamped_sq = std::clamp(dist_sq, min_r * min_r, max_r * max_r);
        gain = base_gain * ((min_r * min_r) / clamped_sq);
    }

    // Horizontal angle between listener forward and listener->sound vector.
    float pan = 0.0f;  // -1 = full left, 0 = center, +1 = full right
    const float fwd_xz = listener_fwd.x * listener_fwd.x + listener_fwd.z * listener_fwd.z;
    const float rel_xz = rx * rx + rz * rz;
    if (fwd_xz > 1e-8f && rel_xz > 1e-8f) {
        // Right vector in right-handed Y-up: right = fwd x up = (-fwd.z, 0, fwd.x) or (fwd.z, 0, -fwd.x).
        // Stock Set2DPos computes atan2(fwd.x, fwd.z) - atan2(rel.x, rel.z).
        const float ang = std::atan2(listener_fwd.x, listener_fwd.z) - std::atan2(rx, rz);
        pan = std::clamp(std::sin(ang), -1.0f, 1.0f);
    }

    // Equal-power stereo panlaw: center = 1.0/1.0 (boosted sqrt(2) so centered 3D matches 2D loudness).
    const float theta = (pan + 1.0f) * (kPi * 0.25f);  // [0 .. pi/2]
    constexpr float kSqrt2 = 1.4142135623730950488f;
    const float l = std::min(1.0f, std::cos(theta) * kSqrt2);
    const float r = std::min(1.0f, std::sin(theta) * kSqrt2);
    return {gain * l, gain * r, false};
}

class Mixer {
public:
    explicit Mixer(std::uint32_t output_rate = 44100) : output_rate_(output_rate ? output_rate : 44100) {}

    void set_output_rate(std::uint32_t rate) {
        std::lock_guard<std::mutex> lk(mu_);
        if (rate > 0) output_rate_ = rate;
    }

    std::uint32_t output_rate() const {
        std::lock_guard<std::mutex> lk(mu_);
        return output_rate_;
    }

    void set_listener(const Vec3& pos, const Vec3& fwd) {
        std::lock_guard<std::mutex> lk(mu_);
        listener_pos_ = pos;
        listener_fwd_ = fwd;
        for (auto& v : sfx_) {
            if (v.active && !v.stopping && v.mode > 0 && !v.pos.is_zero()) {
                update_sfx_voice_gains_locked(v, false);
            }
        }
    }

    void set_sfx_volume(float vol) {
        std::lock_guard<std::mutex> lk(mu_);
        sfx_volume_ = std::clamp(vol, 0.0f, 1.0f);
        for (auto& v : sfx_) {
            if (v.active && !v.stopping) update_sfx_voice_gains_locked(v, false);
        }
        if (vo_.active && !vo_.stopping) {
            vo_.target_l = sfx_volume_;
            vo_.target_r = sfx_volume_;
        }
    }

    void set_music_volume(float vol) {
        std::lock_guard<std::mutex> lk(mu_);
        music_volume_ = std::clamp(vol, 0.0f, 1.0f);
        if (music_.active && !music_.stopping) {
            music_.target_l = music_volume_;
            music_.target_r = music_volume_;
        }
    }

    float sfx_volume() const {
        std::lock_guard<std::mutex> lk(mu_);
        return sfx_volume_;
    }

    float music_volume() const {
        std::lock_guard<std::mutex> lk(mu_);
        return music_volume_;
    }

    void set_sfx_paused(bool paused) {
        std::lock_guard<std::mutex> lk(mu_);
        if (paused) {
            if (vo_.active) vo_.paused = true;
            for (auto& v : sfx_) {
                if (v.active) begin_stop_locked(v);
            }
        } else {
            if (vo_.active) vo_.paused = false;
        }
    }

    void set_music_paused(bool paused) {
        std::lock_guard<std::mutex> lk(mu_);
        music_paused_ = paused;
        if (music_.active) music_.paused = paused;
    }

    // Plays an SFX clip. Returns a positive handle (>= 1) or -1 if culled/silent/invalid.
    int play_sfx(const std::string& event_name, std::shared_ptr<const Clip> clip, int mode, const Vec3& pos,
                 float min_range, float max_range, bool force_loop = false) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!clip || clip->frame_count == 0 || clip->channels == 0 || sfx_volume_ <= 0.0f) return -1;

        const SpatialGains sg =
            compute_spatial_gains(mode, listener_pos_, listener_fwd_, pos, sfx_volume_ * kSfxBaseScale, min_range,
                                  max_range, true);
        if (sg.culled) return -1;

        // Suppress rapid duplicate bursts of the exact same non-looping event within 25 ms.
        const bool is_loop = force_loop || clip->loop;
        if (!is_loop) {
            const std::uint64_t dup_window = (std::uint64_t(output_rate_) * 25u) / 1000u;
            for (const auto& v : sfx_) {
                if (v.active && !v.stopping && v.event_name == event_name &&
                    mixed_frames_ - v.start_frame < dup_window) {
                    return v.handle;
                }
            }
        }

        // Find a free slot; if all 48 are busy, prefer stealing a stopping voice, else oldest non-looping, else oldest.
        Voice* slot = nullptr;
        for (auto& v : sfx_) {
            if (!v.active) {
                slot = &v;
                break;
            }
        }
        if (!slot) {
            for (auto& v : sfx_) {
                if (v.stopping && (!slot || v.born_seq < slot->born_seq)) slot = &v;
            }
        }
        if (!slot) {
            for (auto& v : sfx_) {
                if (!v.loop && (!slot || v.born_seq < slot->born_seq)) slot = &v;
            }
        }
        if (!slot) {
            slot = &sfx_[0];
            for (auto& v : sfx_) {
                if (v.born_seq < slot->born_seq) slot = &v;
            }
        }

        const int handle = next_handle_++;
        if (next_handle_ <= 0) next_handle_ = 1;

        *slot = Voice{};
        slot->active = true;
        slot->handle = handle;
        slot->born_seq = ++seq_;
        slot->start_frame = mixed_frames_;
        slot->event_name = event_name;
        slot->clip = std::move(clip);
        slot->mode = mode;
        slot->pos = pos;
        slot->min_range = min_range;
        slot->max_range = max_range;
        slot->loop = is_loop;
        slot->cur_l = sg.left;
        slot->cur_r = sg.right;
        slot->target_l = sg.left;
        slot->target_r = sg.right;
        return handle;
    }

    // Plays a VO clip (replaces any active VO, queues optional next_event for chaining).
    void play_vo(const std::string& event_name, const std::string& next_event, std::shared_ptr<const Clip> clip) {
        std::lock_guard<std::mutex> lk(mu_);
        pending_vo_next_.clear();
        vo_chain_ready_ = false;
        if (!clip || clip->frame_count == 0 || clip->channels == 0 || sfx_volume_ <= 0.0f) {
            vo_ = Voice{};
            return;
        }
        vo_ = Voice{};
        vo_.active = true;
        vo_.handle = -1;
        vo_.born_seq = ++seq_;
        vo_.start_frame = mixed_frames_;
        vo_.event_name = event_name;
        vo_.clip = std::move(clip);
        vo_.cur_l = sfx_volume_;
        vo_.cur_r = sfx_volume_;
        vo_.target_l = sfx_volume_;
        vo_.target_r = sfx_volume_;
        pending_vo_next_ = next_event;
    }

    // Pops the next chained VO event name once the active VO completes.
    bool poll_vo_chain(std::string& next_event_out) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!vo_chain_ready_ || pending_vo_next_.empty()) return false;
        next_event_out = std::move(pending_vo_next_);
        pending_vo_next_.clear();
        vo_chain_ready_ = false;
        return true;
    }

    void play_music(const std::string& event_name, std::shared_ptr<const Clip> clip) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!clip || clip->frame_count == 0 || clip->channels == 0) {
            begin_stop_locked(music_);
            return;
        }
        music_ = Voice{};
        music_.active = true;
        music_.paused = music_paused_;
        music_.handle = -1;
        music_.born_seq = ++seq_;
        music_.start_frame = mixed_frames_;
        music_.event_name = event_name;
        music_.loop = clip->loop;
        music_.clip = std::move(clip);
        music_.cur_l = 0.0f;  // smooth fade-in
        music_.cur_r = 0.0f;
        music_.target_l = music_volume_;
        music_.target_r = music_volume_;
    }

    void stop_music() {
        std::lock_guard<std::mutex> lk(mu_);
        if (music_.active) begin_stop_locked(music_);
    }

    void stop_sfx(int handle, const std::string& event_name) {
        std::lock_guard<std::mutex> lk(mu_);
        if (handle >= 0) {
            for (auto& v : sfx_) {
                if (v.active && v.handle == handle && (event_name.empty() || v.event_name == event_name)) {
                    begin_stop_locked(v);
                    return;
                }
            }
        } else if (handle == -1 && !event_name.empty()) {
            for (auto& v : sfx_) {
                if (v.active && v.event_name == event_name) begin_stop_locked(v);
            }
        }
    }

    void set_sfx_position(int handle, const std::string& event_name, const Vec3& pos) {
        std::lock_guard<std::mutex> lk(mu_);
        if (handle < 0) return;
        for (auto& v : sfx_) {
            if (v.active && !v.stopping && v.handle == handle && (event_name.empty() || v.event_name == event_name)) {
                if (v.mode > 0) {
                    v.pos = pos;
                    update_sfx_voice_gains_locked(v, false);
                }
                return;
            }
        }
    }

    bool is_playing(int handle, const std::string& event_name) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (event_name.empty()) return false;
        if (handle >= 0) {
            for (const auto& v : sfx_) {
                if (v.active && !v.stopping && v.handle == handle) return v.event_name == event_name;
            }
            return false;
        }
        for (const auto& v : sfx_) {
            if (v.active && !v.stopping && v.event_name == event_name) return true;
        }
        if (vo_.active && !vo_.stopping && vo_.event_name == event_name) return true;
        return false;
    }

    void stop_all_one_shots() {
        std::lock_guard<std::mutex> lk(mu_);
        pending_vo_next_.clear();
        vo_chain_ready_ = false;
        if (vo_.active) begin_stop_locked(vo_);
        for (auto& v : sfx_) {
            if (v.active) begin_stop_locked(v);
        }
    }

    void stop_all() {
        std::lock_guard<std::mutex> lk(mu_);
        pending_vo_next_.clear();
        vo_chain_ready_ = false;
        vo_ = Voice{};
        music_ = Voice{};
        for (auto& v : sfx_) v = Voice{};
    }

    std::size_t active_sfx_count() const {
        std::lock_guard<std::mutex> lk(mu_);
        std::size_t n = 0;
        for (const auto& v : sfx_) {
            if (v.active && !v.stopping) ++n;
        }
        return n;
    }

    // Renders `frames` stereo int16 frames into `out_interleaved` (2 * frames int16_t values).
    void mix_s16(std::int16_t* out_interleaved, std::size_t frames) {
        if (!out_interleaved || frames == 0) return;
        std::lock_guard<std::mutex> lk(mu_);
        mix_buf_.assign(frames * 2, 0.0f);

        mix_voice_locked(music_, frames, false);
        mix_voice_locked(vo_, frames, true);
        for (auto& v : sfx_) {
            if (v.active) mix_voice_locked(v, frames, false);
        }
        mixed_frames_ += frames;

        // Soft limiter (linear up to +/-0.85, smooth tanh knee above) to prevent harsh clipping.
        for (std::size_t i = 0; i < frames * 2; ++i) {
            float x = mix_buf_[i];
            if (x > 0.85f) {
                x = 0.85f + 0.15f * std::tanh((x - 0.85f) / 0.15f);
            } else if (x < -0.85f) {
                x = -0.85f + 0.15f * std::tanh((x + 0.85f) / 0.15f);
            }
            const float scaled = std::clamp(x * 32767.0f, -32768.0f, 32767.0f);
            out_interleaved[i] = static_cast<std::int16_t>(std::lrintf(scaled));
        }
    }

private:
    struct Voice {
        bool active = false;
        bool paused = false;
        bool stopping = false;
        bool loop = false;
        int handle = -1;
        std::uint64_t born_seq = 0;
        std::uint64_t start_frame = 0;
        std::string event_name;
        std::shared_ptr<const Clip> clip;
        double playhead = 0.0;  // in clip frames
        int mode = 0;
        Vec3 pos;
        float min_range = kDefaultMinRange;
        float max_range = kDefaultMaxRange;
        float cur_l = 0.0f, cur_r = 0.0f;
        float target_l = 0.0f, target_r = 0.0f;
    };

    void begin_stop_locked(Voice& v) {
        if (!v.active) return;
        v.stopping = true;
        v.target_l = 0.0f;
        v.target_r = 0.0f;
        if (v.paused || (v.cur_l < 1e-4f && v.cur_r < 1e-4f)) {
            v = Voice{};
        }
    }

    void update_sfx_voice_gains_locked(Voice& v, bool check_cull) {
        const SpatialGains sg =
            compute_spatial_gains(v.mode, listener_pos_, listener_fwd_, v.pos, sfx_volume_ * kSfxBaseScale,
                                  v.min_range, v.max_range, check_cull);
        v.target_l = sg.left;
        v.target_r = sg.right;
    }

    void mix_voice_locked(Voice& v, std::size_t frames, bool is_vo) {
        if (!v.active || v.paused || !v.clip) return;
        const Clip& c = *v.clip;
        if (c.frame_count == 0 || c.channels == 0) {
            v = Voice{};
            return;
        }
        const double step = double(c.sample_rate) / double(output_rate_);
        // ~5 ms gain ramp per sample to eliminate clicks on stop/pan/volume changes.
        const float ramp = 1.0f / std::max(1.0f, float(output_rate_) * 0.005f);
        const std::uint32_t loop_start = std::min(c.loop_start, c.frame_count > 0 ? c.frame_count - 1 : 0);

        for (std::size_t f = 0; f < frames; ++f) {
            auto approach = [ramp](float& cur, float target) {
                const float d = target - cur;
                if (std::fabs(d) <= ramp) cur = target;
                else cur += (d > 0.0f ? ramp : -ramp);
            };
            approach(v.cur_l, v.target_l);
            approach(v.cur_r, v.target_r);

            if (v.stopping && v.cur_l <= 1e-4f && v.cur_r <= 1e-4f) {
                v = Voice{};
                return;
            }

            if (v.playhead >= double(c.frame_count)) {
                if (v.loop && !v.stopping) {
                    const double span = double(c.frame_count - loop_start);
                    if (span > 0.0) {
                        v.playhead = double(loop_start) + std::fmod(v.playhead - double(loop_start), span);
                    } else {
                        v.playhead = 0.0;
                    }
                } else {
                    const bool had_vo = is_vo && !v.stopping;
                    v = Voice{};
                    if (had_vo && !pending_vo_next_.empty()) vo_chain_ready_ = true;
                    return;
                }
            }

            const std::uint32_t i0 = static_cast<std::uint32_t>(v.playhead);
            const float frac = static_cast<float>(v.playhead - double(i0));
            std::uint32_t i1 = i0 + 1;
            if (i1 >= c.frame_count) {
                i1 = v.loop ? loop_start : (c.frame_count - 1);
            }

            float sl = 0.0f, sr = 0.0f;
            if (c.channels == 1) {
                const float s = c.samples[i0] + (c.samples[i1] - c.samples[i0]) * frac;
                sl = s;
                sr = s;
            } else {
                const std::size_t ch = c.channels;
                const float l0 = c.samples[std::size_t(i0) * ch + 0];
                const float l1 = c.samples[std::size_t(i1) * ch + 0];
                const float r0 = c.samples[std::size_t(i0) * ch + 1];
                const float r1 = c.samples[std::size_t(i1) * ch + 1];
                sl = l0 + (l1 - l0) * frac;
                sr = r0 + (r1 - r0) * frac;
            }

            mix_buf_[f * 2 + 0] += sl * v.cur_l;
            mix_buf_[f * 2 + 1] += sr * v.cur_r;
            v.playhead += step;
        }
    }

    mutable std::mutex mu_;
    std::uint32_t output_rate_ = 44100;
    float sfx_volume_ = 1.0f;
    float music_volume_ = 1.0f;
    bool music_paused_ = false;
    Vec3 listener_pos_{};
    Vec3 listener_fwd_{0.0f, 0.0f, 1.0f};
    std::array<Voice, kMaxSfxVoices> sfx_{};
    Voice vo_{};
    Voice music_{};
    std::string pending_vo_next_;
    bool vo_chain_ready_ = false;
    int next_handle_ = 1;
    std::uint64_t seq_ = 0;
    std::uint64_t mixed_frames_ = 0;
    std::vector<float> mix_buf_;
};

}  // namespace audio_mixer
