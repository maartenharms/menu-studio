#pragma once

namespace MTB::DeclutterRefPolicy {
    struct Input {
        bool isPlayer{ false };
        bool isPlayerMount{ false };
        bool isOccupiedFurniture{ false };
        bool isDisabled{ false };
        bool isFramedCompanion{ false };
    };

    // The cheap checks before a ref's 3D is touched, as a disabled temporary
    // ref can be torn down while effect-heavy armour rebuilds the player's 3D
    [[nodiscard]] constexpr bool ShouldInspect3D(const Input& a_input) {
        return !a_input.isPlayer &&
               !a_input.isPlayerMount &&
               !a_input.isOccupiedFurniture &&
               !a_input.isDisabled &&
               !a_input.isFramedCompanion;
    }
}
