#pragma once

// The rig's switch. The strip's lightbulb turns it off for the session beside
// the saved bStudioRig, which it never writes. The rig only, not the cell
// light or the backdrop. RigAllowed and the lightbulb both ask here, so they
// can't disagree.
namespace MTB::RigLampPolicy {
    struct RigFacts {
        bool savedOn = false;      // bStudioRig
        bool spaceAllows = false;  // the void, or bRigWithoutSpace in Off and Scene view
        bool sessionOff = false;   // the lightbulb, this session only
    };

    struct Lamp {
        bool visible = false;  // there's a rig to switch
        bool lit = false;      // and it's on, the rig's own condition
    };

    [[nodiscard]] constexpr Lamp ChooseLamp(RigFacts a_facts) {
        const bool visible = a_facts.savedOn && a_facts.spaceAllows;
        return { .visible = visible, .lit = visible && !a_facts.sessionOff };
    }

    // Why the lightbulb refuses, one reason at a time, the setting first
    enum class Refusal {
        kNone,
        kSwitchedOff,  // bStudioRig is off
        kNoSpace,      // Off or Scene view without bRigWithoutSpace
    };

    [[nodiscard]] constexpr Refusal WhyNoLamp(RigFacts a_facts) {
        if (!a_facts.savedOn) {
            return Refusal::kSwitchedOff;
        }
        if (!a_facts.spaceAllows) {
            return Refusal::kNoSpace;
        }
        return Refusal::kNone;
    }
}
