#include "RigLampPolicy.h"

#include <cstdio>
#include <initializer_list>

static int g_failures = 0;
#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);   \
            ++g_failures;                                                      \
        }                                                                      \
    } while (false)

int main() {
    namespace P = MTB::RigLampPolicy;
    using P::ChooseLamp;

    // ── The lamp ───────────────────────────────────────────────────────────
    // Design approved 2026-09-02: a half-size lamp after the last tile, lit
    // while the rig is on, dim while Left Ctrl has it off, and absent when the
    // rig could not light anything anyway.

    // The ordinary void session: saved on, the space allows, nothing pressed.
    {
        const auto lamp = ChooseLamp({ .savedOn = true, .spaceAllows = true,
                                       .sessionOff = false });
        CHECK(lamp.visible);
        CHECK(lamp.lit);
    }

    // Left Ctrl pressed once: the lamp stays, because the rig COULD light the
    // character, and dims, because it is not.
    {
        const auto lamp = ChooseLamp({ .savedOn = true, .spaceAllows = true,
                                       .sessionOff = true });
        CHECK(lamp.visible);
        CHECK(!lamp.lit);
    }

    // Off or Scene view without "also light in Off and Scene view": the rig
    // cannot apply, so there is nothing for a lamp to report, whichever way
    // the session flag stands.
    for (const bool sessionOff : { false, true }) {
        const auto lamp = ChooseLamp({ .savedOn = true, .spaceAllows = false,
                                       .sessionOff = sessionOff });
        CHECK(!lamp.visible);
        CHECK(!lamp.lit);
    }

    // The panel's own switch off: no lamp. The panel already says so, and a
    // lamp that stayed would invite Left Ctrl to override a saved preference.
    for (const bool spaceAllows : { false, true }) {
        for (const bool sessionOff : { false, true }) {
            const auto lamp = ChooseLamp({ .savedOn = false,
                                           .spaceAllows = spaceAllows,
                                           .sessionOff = sessionOff });
            CHECK(!lamp.visible);
            CHECK(!lamp.lit);
        }
    }

    // ⚠ THE PROPERTIES, over the whole table. Lit implies visible, the session
    // flag never lights anything, and lit is exactly "the rig applies", which
    // is what Settings::RigAllowed answers: the lamp and the lights are one
    // decision, so they cannot disagree.
    {
        int lit = 0;
        int visible = 0;
        for (const bool savedOn : { false, true }) {
            for (const bool spaceAllows : { false, true }) {
                for (const bool sessionOff : { false, true }) {
                    const auto lamp = ChooseLamp({ .savedOn = savedOn,
                                                   .spaceAllows = spaceAllows,
                                                   .sessionOff = sessionOff });
                    CHECK(!lamp.lit || lamp.visible);
                    CHECK(!(sessionOff && lamp.lit));
                    CHECK(lamp.lit == (savedOn && spaceAllows && !sessionOff));
                    lit += lamp.lit ? 1 : 0;
                    visible += lamp.visible ? 1 : 0;
                }
            }
        }
        CHECK(lit == 1);      // one row of eight lights the lamp
        CHECK(visible == 2);  // and one more shows it dim
    }
    static_assert(ChooseLamp({ .savedOn = true, .spaceAllows = true,
                               .sessionOff = true }).visible);
    static_assert(!ChooseLamp({ .savedOn = true, .spaceAllows = true,
                                .sessionOff = true }).lit);

    // ── The strip's lightbulb, a full tile (2026-09-14) ────────────────────
    // A tile refuses with a reason where the 09-02 lamp vanished, so the
    // policy also says WHICH precondition failed. The panel's switch outranks
    // the view: switching it on is the first thing the Lighting tab offers,
    // and the view question only exists once it is.
    {
        using P::Refusal;
        using P::WhyNoLamp;

        // The two rows with a lamp: on, and off for the session. Off for the
        // session is still a lamp to switch, so it is not a refusal.
        CHECK(WhyNoLamp({ .savedOn = true, .spaceAllows = true,
                          .sessionOff = false }) == Refusal::kNone);
        CHECK(WhyNoLamp({ .savedOn = true, .spaceAllows = true,
                          .sessionOff = true }) == Refusal::kNone);

        // Off or Scene view without "also light in Off and Scene view".
        CHECK(WhyNoLamp({ .savedOn = true, .spaceAllows = false,
                          .sessionOff = false }) == Refusal::kNoSpace);

        // The panel's own switch off, whatever the view says.
        CHECK(WhyNoLamp({ .savedOn = false, .spaceAllows = true,
                          .sessionOff = false }) == Refusal::kSwitchedOff);
        CHECK(WhyNoLamp({ .savedOn = false, .spaceAllows = false,
                          .sessionOff = false }) == Refusal::kSwitchedOff);

        // ⚠ THE PROPERTY, over the whole table: a reason exactly when there is
        // no lamp, and the session flag never makes one. The tile's disabled
        // state and its tooltip are one decision.
        for (const bool savedOn : { false, true }) {
            for (const bool spaceAllows : { false, true }) {
                for (const bool sessionOff : { false, true }) {
                    const P::RigFacts facts{ .savedOn = savedOn,
                                             .spaceAllows = spaceAllows,
                                             .sessionOff = sessionOff };
                    CHECK((WhyNoLamp(facts) == Refusal::kNone) ==
                          ChooseLamp(facts).visible);
                    CHECK(WhyNoLamp(facts) ==
                          WhyNoLamp({ .savedOn = savedOn, .spaceAllows = spaceAllows,
                                      .sessionOff = !sessionOff }));
                }
            }
        }
        static_assert(WhyNoLamp({ .savedOn = false, .spaceAllows = false,
                                  .sessionOff = false }) == Refusal::kSwitchedOff);
        static_assert(WhyNoLamp({ .savedOn = true, .spaceAllows = true,
                                  .sessionOff = true }) == Refusal::kNone);
    }

    // ── The key, as a TAP ──────────────────────────────────────────────────
    // Field 2026-09-02, inside Fitting Room's editor: "l ctrl toggle doesn't
    // work inside of FR". Two reasons, both answered by the shape below. The
    // editor asks the world to keep running, so the old gate (an armed AND
    // paused bubble) was false for the whole time it was open; the session,
    // not the pause, is the question. And the editor is where Ctrl is a
    // MODIFIER (Ctrl+Z undoes a change), so a toggle on the down edge would
    // flip the lights on every undo. The key is a tap now: down with the
    // gates holding, nothing else pressed while it is held, up with the gates
    // still holding.
    {
        using P::OnControlDown;
        using P::OnControlUp;
        using P::OnOtherDown;
        constexpr P::TapFacts live{ .sessionLive = true, .raceMenuOpen = false,
                                    .lampVisible = true };

        // The tap.
        {
            const auto down = OnControlDown(live);
            CHECK(down.armed);
            CHECK(!down.chorded);
            const auto up = OnControlUp(down, live);
            CHECK(up.toggle);
            CHECK(!up.state.armed);  // spent
            CHECK(!up.state.chorded);
        }

        // Ctrl+Z: a key went down while Ctrl was held, so the release is the
        // end of a shortcut, not a tap.
        {
            const auto held = OnOtherDown(OnControlDown(live));
            CHECK(held.armed);
            CHECK(held.chorded);
            const auto up = OnControlUp(held, live);
            CHECK(!up.toggle);
            CHECK(!up.state.armed);
        }

        // A chord, then a clean tap: the new down forgets the chord.
        {
            CHECK(!OnControlUp(OnOtherDown(OnControlDown(live)), live).toggle);
            const auto again = OnControlDown(live);
            CHECK(!again.chorded);
            CHECK(OnControlUp(again, live).toggle);
        }

        // A press that began outside the session (Ctrl held from gameplay, a
        // menu opened under it) never arms, so its release does nothing even
        // with the gates holding by then.
        {
            constexpr P::TapFacts outside{ .sessionLive = false, .raceMenuOpen = false,
                                           .lampVisible = true };
            const auto down = OnControlDown(outside);
            CHECK(!down.armed);
            CHECK(!OnControlUp(down, live).toggle);
        }

        // The gates are asked again at the release: a menu that closed under
        // a held Ctrl does not toggle a rig that is no longer there.
        {
            constexpr P::TapFacts gone{ .sessionLive = false, .raceMenuOpen = false,
                                        .lampVisible = true };
            CHECK(!OnControlUp(OnControlDown(live), gone).toggle);
        }

        // The character editor keeps its keyboard; a hidden lamp means there
        // is no rig to switch.
        {
            constexpr P::TapFacts editor{ .sessionLive = true, .raceMenuOpen = true,
                                          .lampVisible = true };
            constexpr P::TapFacts noRig{ .sessionLive = true, .raceMenuOpen = false,
                                         .lampVisible = false };
            CHECK(!OnControlDown(editor).armed);
            CHECK(!OnControlDown(noRig).armed);
            CHECK(!OnControlUp(OnControlDown(live), editor).toggle);
            CHECK(!OnControlUp(OnControlDown(live), noRig).toggle);
        }

        // A release with no press behind it (the plugin loaded mid-hold, or a
        // second up) toggles nothing.
        {
            CHECK(!OnControlUp(P::TapState{}, live).toggle);
            const auto spent = OnControlUp(OnControlDown(live), live).state;
            CHECK(!OnControlUp(spent, live).toggle);
        }

        // ⚠ THE PROPERTY: over every gate combination at the down and at the
        // up, a toggle needs all three gates at both ends and no chord.
        {
            int toggles = 0;
            for (int d = 0; d < 8; ++d) {
                for (int u = 0; u < 8; ++u) {
                    for (int chord = 0; chord < 2; ++chord) {
                        const P::TapFacts atDown{ .sessionLive = (d & 1) != 0,
                                                  .raceMenuOpen = (d & 2) != 0,
                                                  .lampVisible = (d & 4) != 0 };
                        const P::TapFacts atUp{ .sessionLive = (u & 1) != 0,
                                                .raceMenuOpen = (u & 2) != 0,
                                                .lampVisible = (u & 4) != 0 };
                        auto state = OnControlDown(atDown);
                        if (chord != 0) {
                            state = OnOtherDown(state);
                        }
                        const bool toggled = OnControlUp(state, atUp).toggle;
                        const bool expected = chord == 0 && d == 5 && u == 5;
                        CHECK(toggled == expected);
                        toggles += toggled ? 1 : 0;
                    }
                }
            }
            CHECK(toggles == 1);
        }
        static_assert(P::OnControlUp(P::OnControlDown(live), live).toggle);
        static_assert(!P::OnControlUp(P::OnOtherDown(P::OnControlDown(live)), live).toggle);
    }

    if (g_failures == 0) {
        std::printf("rig lamp policy tests passed\n");
    }
    return g_failures ? 1 : 0;
}
