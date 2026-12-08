#pragma once

namespace MTB::Transition {
    // One eased value fades the rig and backdrop in on the arm and out through
    // the teardown. Not an imagespace modifier, as one frozen mid-fade in a
    // paused menu would black the screen. Ours, set each frame, so no exit
    // can leave it half faded.
    void SetTarget(float a_target);  // 1 while armed, 0 from the close
    void Start(float a_value);       // a fresh arm's starting point
    void Snap(float a_value);        // at once, for disarm and ForceReset
    void Tick(float a_dt);

    [[nodiscard]] float Value();      // eased, 0 to 1
    [[nodiscard]] bool  FadingOut();  // the exit fade's running, which holds the teardown
}
