#pragma once

namespace MTB::SunParkPolicy {
    enum class Action {
        kPark,
        kRelease,
    };

    struct Input {
        bool enabled;      // bCutSunLight, which wins over the rest
        // The void, not CellLightAllowed, which bStudioLightWithoutSpace also
        // opens with the world on screen, and taking the sun there darkens it all
        bool worldHidden;
        bool exterior;     // interiors are the declutter's and the cell override's
    };

    [[nodiscard]] constexpr Action Decide(const Input& a_input) {
        return a_input.enabled && a_input.worldHidden && a_input.exterior
                   ? Action::kPark
                   : Action::kRelease;
    }
}
