#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "audio_mixer.h"

namespace {

std::shared_ptr<audio_mixer::Clip> make_dc_clip(std::uint32_t frames, float val, std::uint32_t rate = 22050,
                                                std::uint16_t ch = 1, bool loop = false,
                                                std::uint32_t loop_start = 0) {
    auto c = std::make_shared<audio_mixer::Clip>();
    c->sample_rate = rate;
    c->channels = ch;
    c->frame_count = frames;
    c->loop = loop;
    c->loop_start = loop_start;
    c->samples.assign(std::size_t(frames) * ch, val);
    return c;
}

void test_spatial_math() {
    using namespace audio_mixer;
    const Vec3 lpos{0.0f, 0.0f, 0.0f};
    const Vec3 lfwd{0.0f, 0.0f, 1.0f};

    // Mode 0: centered, never culled
    auto g0 = compute_spatial_gains(0, lpos, lfwd, {100.0f, 0.0f, 0.0f}, 0.5f, 5.0f, 30.0f, true);
    assert(!g0.culled && std::fabs(g0.left - 0.5f) < 1e-5f && std::fabs(g0.right - 0.5f) < 1e-5f);

    // Mode 2: culled beyond max_range
    auto gc = compute_spatial_gains(2, lpos, lfwd, {0.0f, 0.0f, 31.0f}, 0.5f, 5.0f, 30.0f, true);
    assert(gc.culled);

    // Mode 2: directly in front at distance 10 (min=5 -> inverse-square = 25/100 = 0.25)
    auto gf = compute_spatial_gains(2, lpos, lfwd, {0.0f, 0.0f, 10.0f}, 1.0f, 5.0f, 30.0f, true);
    assert(!gf.culled && std::fabs(gf.left - 0.25f) < 1e-4f && std::fabs(gf.right - 0.25f) < 1e-4f);

    // Mode 1: directly to the side pans cleanly without distance rolloff
    auto gs_pos = compute_spatial_gains(1, lpos, lfwd, {10.0f, 0.0f, 0.0f}, 1.0f, 5.0f, 30.0f, true);
    auto gs_neg = compute_spatial_gains(1, lpos, lfwd, {-10.0f, 0.0f, 0.0f}, 1.0f, 5.0f, 30.0f, true);
    assert(!gs_pos.culled && !gs_neg.culled);
    assert(std::fabs(gs_pos.left - gs_neg.right) < 1e-4f);
    assert(std::fabs(gs_pos.left - gs_pos.right) > 0.5f);
}

void test_polyphony_and_handles() {
    audio_mixer::Mixer mixer(44100);
    auto clip = make_dc_clip(2205, 0.1f, 22050, 1);  // 100 ms at 22050 Hz

    // Launch 20 distinct simultaneous SFX (far past Android's 6-slot ceiling).
    std::vector<int> handles;
    for (int i = 0; i < 20; ++i) {
        int h = mixer.play_sfx("sfx_" + std::to_string(i), clip, 0, {}, 5.0f, 30.0f);
        assert(h > 0);
        handles.push_back(h);
    }
    assert(mixer.active_sfx_count() == 20);
    assert(mixer.is_playing(handles[0], "sfx_0"));
    assert(mixer.is_playing(-1, "sfx_19"));

    // Stop one by handle, verify only that one stops.
    mixer.stop_sfx(handles[0], "sfx_0");
    assert(!mixer.is_playing(handles[0], "sfx_0"));
    assert(mixer.is_playing(handles[1], "sfx_1"));

    // Mix 500 ms -> all 100 ms clips finish cleanly and output returns to silence.
    std::vector<std::int16_t> out(4410 * 2);
    mixer.mix_s16(out.data(), 4410);  // first 100 ms: non-silent & limited cleanly
    assert(out[0] > 1000 && out[0] <= 32767);
    mixer.mix_s16(out.data(), 4410);  // next 100 ms: finished -> silent
    assert(mixer.active_sfx_count() == 0);
    assert(out[4409 * 2] == 0);
}

void test_vo_chaining_and_looping() {
    audio_mixer::Mixer mixer(44100);
    auto vo_clip = make_dc_clip(2205, 0.5f, 22050, 1);  // 100 ms
    mixer.play_vo("vo_part1", "vo_part2", vo_clip);
    assert(mixer.is_playing(-1, "vo_part1"));

    std::string next;
    assert(!mixer.poll_vo_chain(next));

    std::vector<std::int16_t> out(5000 * 2);  // ~113 ms -> VO finishes
    mixer.mix_s16(out.data(), 5000);
    assert(!mixer.is_playing(-1, "vo_part1"));
    assert(mixer.poll_vo_chain(next) && next == "vo_part2");
    assert(!mixer.poll_vo_chain(next));  // consumed once

    // Looped music keeps playing indefinitely until stop_music()
    auto mus = make_dc_clip(256, 0.25f, 22050, 2, true, 64);
    mixer.play_music("bgm_theme", mus);
    mixer.mix_s16(out.data(), 5000);
    assert(out[4999 * 2] > 5000);

    // Pause silences immediately; stop_music ramps cleanly to zero
    mixer.set_music_paused(true);
    mixer.mix_s16(out.data(), 512);
    assert(out[0] == 0 && out[511 * 2] == 0);
    mixer.set_music_paused(false);
    mixer.stop_music();
    mixer.mix_s16(out.data(), 1024);
    assert(out[1023 * 2] == 0);
}

void test_output_rate_and_buffer_frames() {
    assert(audio_mixer::sanitize_buffer_frames(0) == 512);
    assert(audio_mixer::sanitize_buffer_frames(-64) == 512);
    assert(audio_mixer::sanitize_buffer_frames(100) == 256);
    assert(audio_mixer::sanitize_buffer_frames(256) == 256);
    assert(audio_mixer::sanitize_buffer_frames(512) == 512);
    assert(audio_mixer::sanitize_buffer_frames(700) == 1024);
    assert(audio_mixer::sanitize_buffer_frames(1024) == 1024);
    assert(audio_mixer::sanitize_buffer_frames(9000) == 4096);

    // 48 kHz native output rate resampling from 22,050 Hz source clip (100 ms -> ~4800 output frames)
    audio_mixer::Mixer mixer(48000);
    auto clip = make_dc_clip(2205, 0.5f, 22050, 1);
    const int h = mixer.play_sfx("rate48", clip, 0, {}, 5.0f, 30.0f);
    assert(h >= 0);
    std::vector<std::int16_t> out(2600 * 2);
    mixer.mix_s16(out.data(), 2400);  // 50 ms -> still playing
    assert(mixer.is_playing(h, "rate48"));
    assert(out[1200 * 2] > 2000);
    mixer.mix_s16(out.data(), 2600);  // 104 ms total -> finished
    assert(!mixer.is_playing(h, "rate48"));
}

}  // namespace

int main() {
    test_spatial_math();
    test_polyphony_and_handles();
    test_vo_chaining_and_looping();
    test_output_rate_and_buffer_frames();
    std::puts("audio_mixer_tests: PASS");
    return 0;
}
