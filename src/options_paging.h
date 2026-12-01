// Pure math helpers for OptionsWindow horizontal page turns and snap animation.
#pragma once

#include <algorithm>
#include <cmath>

namespace patches {

struct SnapStep {
    float pos = 0.0f;
    bool done = false;
};

// Advance an in-flight horizontal page snap smoothly toward target (~110-130 ms
// across a ~392-unit page at any framerate from 20 FPS to 240 FPS).
inline SnapStep advance_options_snap(float current, int target, float dt_sec) {
    const float clamped_dt = std::clamp(dt_sec, 1.0f / 240.0f, 0.05f);
    const float goal = float(target);
    const float diff = goal - current;
    const float dist = std::fabs(diff);
    if (dist <= 0.5f) return {goal, true};

    constexpr float kEaseRate = 24.0f;     // exponential decay rate (1/s)
    constexpr float kMinSpeed = 2200.0f;   // layout units/s floor to eliminate sluggish tail
    const float ease_step = dist * (1.0f - std::exp(-kEaseRate * clamped_dt));
    const float linear_step = kMinSpeed * clamped_dt;
    const float step = std::max(ease_step, linear_step);
    if (step >= dist - 0.5f) return {goal, true};
    return {current + (diff > 0.0f ? step : -step), false};
}

struct PageTurn {
    bool valid = false;
    int target_page = 1;    // 1..page_count
    int target_scroll = 0;  // signed layout scroll_x
    unsigned mode = 0;      // 1 = next (scroll decreases), 2 = prev (scroll increases)
};

// Compute the next page turn from the current scroll (or the active snap target
// when retargeting an in-flight turn on rapid clicks / LB / RB presses).
inline PageTurn compute_options_turn(int current_scroll, int active_target_scroll, bool turning,
                                     int half, int page_count, int dir) {
    if (half == 0 || page_count < 1 || dir == 0) return {};
    const int step_dir = dir > 0 ? 1 : -1;
    const int base_scroll = turning ? active_target_scroll : current_scroll;
    const int p = int(std::ceil(float(base_scroll) / float(half) - 0.5f));
    const int page = p + 1;
    if ((step_dir > 0 && page >= page_count) || (step_dir < 0 && page <= 1)) return {};
    const int next_p = p + step_dir;
    const int target_scroll = next_p * half;
    const unsigned mode = target_scroll < current_scroll ? 1u : target_scroll > current_scroll ? 2u : 0u;
    return {true, std::clamp(next_p + 1, 1, page_count), target_scroll, mode};
}

}  // namespace patches
