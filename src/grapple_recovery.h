// Guard against the native Slasher grapple-start alignment stall (GrappleState::slasher_intro).
//
// In PlayableState::grapple / GrappleState::slasher_intro, GameObjectPlayable::updateGrapple waits
// for aiMoveTowards, aiFaceTowards (|step| <= 0.001 rad), both intro animations
// finishing (AnimPlayer3D::flags & kAnimFlagAnimating == 0), and pitch == 0.0f, with no timeout.
// Because ActionGrappleSlasher leaves the Slasher dynamic until
// stateTransitionGrapple(GrappleState::slasher_swipe_a) sends AI event 3 (which calls
// setImmovable(1)), tight geometry + 60 FPS substeps can let Bullet nudge the Slasher slightly
// every tick so aiFaceTowards never converges, softlocking the grapple with no
// escape prompt. Once both intro animations have finished and slasher_intro still
// fails to advance past a short grace window, recover by completing alignment
// and transitioning to GrappleState::slasher_swipe_a.
#pragma once

#include <algorithm>

namespace input {

class GrappleStartRecovery {
public:
    static constexpr int kGraceAfterAnimsMs = 500;
    static constexpr int kMaxDtMs = 100;

    void reset() { *this = {}; }

    // Returns true once per grapple when state 0 remains wedged after both intro anims finish.
    bool update(bool eligible, bool player_anim_playing, bool necro_anim_playing, int dt_ms) {
        if (!eligible) {
            reset();
            return false;
        }
        if (triggered_ || dt_ms <= 0) return false;
        if (player_anim_playing || necro_anim_playing) {
            stalled_ms_ = 0;
            return false;
        }
        stalled_ms_ += std::min(dt_ms, kMaxDtMs);
        if (stalled_ms_ >= kGraceAfterAnimsMs) {
            triggered_ = true;
            return true;
        }
        return false;
    }

    int stalled_ms() const { return stalled_ms_; }
    bool triggered() const { return triggered_; }

private:
    int stalled_ms_ = 0;
    bool triggered_ = false;
};

}  // namespace input
