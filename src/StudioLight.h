#pragma once

namespace MTB {
    // The studio's own light in the void. Indoors, the cell's INTERIOR_DATA
    // takes the look's ambient, fill, directional and fog, the template's
    // inherit flags for those are cleared, its imagespace is neutralised, and
    // the sky re-ingests, as the renderer only reads cell lighting on attach.
    // Outdoors, the sun is parked. All saved on arm and put back on every exit.
    namespace StudioLight {
        void Apply();        // on the arm
        void LiveRefresh();  // a setting changed mid-menu
        void Restore();      // on disarm and ForceReset

        // An unpaused frame with the sky in kNone stops the rain loop for good,
        // so the sky's mode alone goes back as the last menu closes, and is
        // parked again if one reopens
        void RestoreSkyModeEarly();
        void ReparkSkyMode();

        // Outdoors there's no INTERIOR_DATA, and the sun isn't in the cell's
        // scene, so the declutter's light cut can't reach it. This parks the
        // sun, the cloud light and the sky's directional ambient through a
        // void, and gives them back everywhere else. Decided from the settings
        // each call, so the armed tick re-asserts it against Sky::Update in
        // the unpaused frames.
        void SyncExteriorSun();
    }
}
