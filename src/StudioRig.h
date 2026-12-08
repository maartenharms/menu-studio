#pragma once

// Three-point lighting on the framed character: key, fill and rim. Engine
// point lights registered with the shadow scene node, so no forms or placed
// refs, and nothing a save can see.
namespace MTB::StudioRig {
    void Apply();     // on the arm, after StudioLight::Apply
    void Tick();      // each armed frame
    void PushFade();  // the fade alone, through the teardown's grace frames
    void Remove();    // on every exit

    // The strip's lightbulb: the rig off or on for this game session
    // (Settings::rigOffThisSession, never saved). The next armed tick applies
    // it, as the Lighting tab's checkbox does.
    void ToggleThisSession(const char* a_source);
}
