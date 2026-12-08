#pragma once

// Each node's fate in the interior path cull, walked from cell3D down
namespace MTB::PathCullPolicy {
    struct Input {
        bool isCastRoot{ false };      // the player's or the companion's own root
        bool isCastAncestor{ false };  // on a cast member's chain up to cell3D
        bool isOurs{ false };          // MTB_, the rig's and the backdrop's
        // Culled before we got there, so it's left and not recorded, and the
        // restore can't show it
        bool alreadyCulled{ false };
    };

    enum class Action {
        kDescend,    // on the path: spare it and decide its children
        kKeepWhole,  // a cast root: spare all of it
        // Off the path: cull it and everything under it, as a room-bound
        // interior draws its rooms without asking their ancestors
        kCull,
        kLeave       // spare it, unrecorded
    };

    // The cast root first, as it's on the path too, and descending into it
    // would cull the player's own arms and armour
    [[nodiscard]] constexpr Action Decide(const Input& a_input) {
        if (a_input.isCastRoot) {
            return Action::kKeepWhole;
        }
        if (a_input.isCastAncestor) {
            return Action::kDescend;
        }
        if (a_input.isOurs || a_input.alreadyCulled) {
            return Action::kLeave;
        }
        return Action::kCull;
    }
}
