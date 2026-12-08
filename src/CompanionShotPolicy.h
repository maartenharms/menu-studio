#pragma once

// Whether the player and a framed companion are one shot. The rig, the
// declutter and the public API all ask here, so they agree.
namespace MTB::CompanionShotPolicy {
    // Apart, as one distance let a follower a floor up pass on height alone
    struct Separation {
        float horizontal{ 0.0f };
        float vertical{ 0.0f };  // above and below alike
    };

    [[nodiscard]] inline Separation SeparationOf(float a_dx, float a_dy, float a_dz) {
        return { std::sqrt(a_dx * a_dx + a_dy * a_dy), a_dz < 0.0f ? -a_dz : a_dz };
    }

    // How far apart they can stand. Also what stops a companion left set from
    // hiding the player in every later menu, as nothing clears it.
    inline constexpr float kSpreadEnter = 250.0f;
    inline constexpr float kSpreadLeave = 320.0f;

    // Much tighter up and down: about half a person's height covers a step or
    // a dais, and a full height is another floor
    inline constexpr float kRiseEnter = 72.0f;
    inline constexpr float kRiseLeave = 108.0f;

    // In under Enter, out only over Leave, so someone standing near the line
    // doesn't strobe the lights or blink in and out, which matters under Souls
    [[nodiscard]] constexpr bool CloseEnough(const Separation& a_sep, bool a_latched) {
        return a_sep.horizontal <= (a_latched ? kSpreadLeave : kSpreadEnter);
    }

    [[nodiscard]] constexpr bool SameLevel(const Separation& a_sep, bool a_latched) {
        return a_sep.vertical <= (a_latched ? kRiseLeave : kRiseEnter);
    }

    [[nodiscard]] constexpr bool InShot(const Separation& a_sep, bool a_latched) {
        return CloseEnough(a_sep, a_latched) && SameLevel(a_sep, a_latched);
    }
}
