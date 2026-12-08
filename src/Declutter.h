#pragma once

namespace MTB {
    // Hides what crowds or blocks the player while the scene is up: nearby
    // actors and furniture in scene view, and in the void everything but the
    // cast, plus the world's grass, land, LOD, water and weather. Only app-cull
    // flags, all handed back on disarm, menu close and ForceReset, so nothing
    // reaches AI, cells or saves.
    namespace Declutter {
        // Sweeps and hides, adding to what's hidden. Main thread, while armed.
        void Refresh();

        // Shows everything this hid, and only that. Safe on any path.
        void RestoreAll();

        // Sky::Update un-culls its branch every unpaused frame, so through a
        // close, a switch and the exit hold the sky's culls are put back each
        // frame. Nothing unless this arm culled them.
        void ReassertWorldFeederCulls();

        // A second actor the shot is about, spared every cull as the player and
        // their mount are. Set through the public API. The caller clears it,
        // as RestoreAll also runs when a setting changes mid-menu. Takes effect
        // on the next sweep; TookEffect says whether that's run yet.
        void SetFramedCompanion(RE::ActorHandle a_actor);
        [[nodiscard]] RE::ActorHandle FramedCompanion();
        [[nodiscard]] bool FramedCompanionTookEffect();

        // The player is off screen so the companion has the shot (bHidePlayerForCompanion),
        // read from the cull flag so the rig and this agree on who's showing
        [[nodiscard]] bool PlayerHiddenForCompanion();

        // Whether we want him off screen, for the Is3rdPersonVisible hook. The
        // intent, as the engine sets the flag from what the hook returns.
        [[nodiscard]] bool PlayerHideIntent();

        // Whether this actor could be framed now, for a picker to warn before
        // she's chosen. No hysteresis.
        [[nodiscard]] bool CouldFrameCompanion(RE::Actor* a_actor);

        // Who another camera shows in the player's place, as SPII does a
        // follower, or null. Not a merchant, as the studio stays out of barter then
        [[nodiscard]] RE::Actor* ShownOther();

        // Whether a prop (the bench or seat in use, the chest being looted)
        // reaches within a_radius of the player across the ground
        [[nodiscard]] bool PropWithin(float a_radius);
    }
}
