#pragma once

namespace MTB::BackdropAnchorPolicy {
    inline constexpr unsigned kSettledRefitFrames = 4;

    // The arm can land while the scene parent's transform is still the last
    // gameplay frame's, so the spheres refit over the first few menu frames.
    // Stages don't need it.
    [[nodiscard]] constexpr bool ShouldRefitAfterArm(bool a_isDome, unsigned a_framesRemaining) {
        return a_isDome && a_framesRemaining > 0;
    }
}
