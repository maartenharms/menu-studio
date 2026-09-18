#pragma once

// The studio rig's session switch, and the lamp that would say which way it
// stands.
//
// Design approved by the user on 2026-09-02, after 1.1.6 shipped: Left Ctrl
// toggles the rig for the SESSION, a runtime flag beside the saved bStudioRig
// that is never written to the INI and never read from it. A small lamp at
// the end of the action bar showed which way it stood for one field look and
// was hidden the same day (the user: it looked bad, and the strip is not to
// grow). The table below still answers `visible`: it is the key's gate, "is
// there a rig to switch right now", and the lamp can come back on it
// unchanged. The hint lives on the Lighting tab's "Studio rig" tooltip
// instead. Two flags on purpose. A
// hotkey that silently rewrote the saved preference would be next month's "my
// lights have been off for a week" report, with the panel's own checkbox as
// the only witness. See [[a-saved-default-outlives-the-default]] and
// [[a-preference-and-a-capability-must-not-share-a-flag]].
//
// The rig only: key, fill and rim, the thing Settings::RigAllowed gates. Not
// the standardized cell light, not the backdrop.
//
// Engine-free by construction. The input sink and RigAllowed both bring their
// facts here, so a lamp could never disagree with the lights: lit IS the rig's
// own apply condition, computed once.

namespace MTB::RigLampPolicy {

    struct RigFacts {
        // bStudioRig, the panel's own switch, saved.
        bool savedOn = false;
        // The rig has somewhere to shine: the void family, or bRigWithoutSpace
        // in Off and Scene view, or a Souls-live menu keeping the rig up.
        bool spaceAllows = false;
        // Left Ctrl, or a click on the lamp, this game session only. Gone at
        // the next game start.
        bool sessionOff = false;
    };

    struct Lamp {
        // There is something for a switch to switch: the rig COULD light the
        // character right now. False in Off and Scene view unless "also light
        // in Off and Scene view" is on, and false while the panel's own switch
        // is off. The key's gate, and the lamp's draw condition if it is drawn.
        bool visible = false;
        // And it is lit: exactly the rig's own apply condition.
        bool lit = false;
    };

    [[nodiscard]] constexpr Lamp ChooseLamp(RigFacts a_facts) {
        const bool visible = a_facts.savedOn && a_facts.spaceAllows;
        return { .visible = visible, .lit = visible && !a_facts.sessionOff };
    }

    // ── The strip's lightbulb (2026-09-14) ─────────────────────────────────
    //
    // A FULL TILE this time, the user's call after Fuzzles' widget covered the
    // strip and the two of them settled a fourth button: click switches the
    // rig for the session, right click opens its settings. The 09-02 lamp
    // vanished when there was no rig to switch; a tile does what every other
    // tile does with a failed precondition and REFUSES WITH A REASON (see
    // ActionBar::SetEnabled), so the tooltip has to know which precondition
    // it was. One reason at a time, the panel's own switch first: with
    // bStudioRig off the view does not matter yet, and the Lighting tab that
    // the right click opens is where both are put right.
    enum class Refusal {
        kNone,         // ChooseLamp(...).visible: there is a rig to switch
        kSwitchedOff,  // bStudioRig is off in the Lighting tab
        kNoSpace,      // Off or Scene view without "also light in Off and Scene view"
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

    // ── The key, as a tap ──────────────────────────────────────────────────
    //
    // ⚠ NOT THE DOWN EDGE, AND NOT THE PAUSE. The first cut toggled on Left
    // Ctrl's down edge under Bubble::IsBubbleActive(), and the field answered
    // inside Fitting Room's editor: "l ctrl toggle doesn't work inside of
    // FR". The editor asks the world to keep running (owner world-live), so
    // "armed and paused" was false for the whole of the one session the key
    // is wanted in most. And the editor is where Ctrl is a MODIFIER: Ctrl+Z
    // undoes a change, so a down-edge toggle would flip the lights on every
    // undo. Hence a TAP: Left Ctrl goes down with the gates holding, nothing
    // else goes down while it is held, and it comes up with the gates still
    // holding. A held Ctrl repeats every frame and moves nothing here.
    //
    // Read at Bubble's input tap, upstream of FLICK, for the same reason the
    // camera is: inside the editor the pointer is over a FLICK window, and
    // FLICK swallows the whole queue while one of its windows holds the mouse.
    struct TapFacts {
        // A counted menu with the studio session entered, or a Souls-live
        // menu keeping the rig up. The session, never the pause.
        bool sessionLive = false;
        // The character editor keeps its own keyboard.
        bool raceMenuOpen = false;
        // ChooseLamp(...).visible: there is a rig to switch right now.
        bool lampVisible = false;
    };

    [[nodiscard]] constexpr bool GatesHold(TapFacts a_facts) {
        return a_facts.sessionLive && !a_facts.raceMenuOpen && a_facts.lampVisible;
    }

    // Carried between events by the tap's owner.
    struct TapState {
        bool armed = false;    // Left Ctrl went down with the gates holding
        bool chorded = false;  // another key or button went down while held
    };

    [[nodiscard]] constexpr TapState OnControlDown(TapFacts a_facts) {
        return { .armed = GatesHold(a_facts), .chorded = false };
    }

    // Any other key's or mouse button's DOWN edge while Left Ctrl is held.
    [[nodiscard]] constexpr TapState OnOtherDown(TapState a_state) {
        return { .armed = a_state.armed, .chorded = true };
    }

    struct TapVerdict {
        TapState state;  // always spent: a release ends the press either way
        bool     toggle = false;
    };

    [[nodiscard]] constexpr TapVerdict OnControlUp(TapState a_state, TapFacts a_facts) {
        return { .state = TapState{},
                 .toggle = a_state.armed && !a_state.chorded && GatesHold(a_facts) };
    }

}  // namespace MTB::RigLampPolicy
