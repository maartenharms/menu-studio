#pragma once

// The void's set pieces around the player: an opaque shell, the background
// dome or image sphere, and in the dressing room a stage floor and its extras
namespace MTB::Backdrop {
    void Apply();
    void Tick();
    void PushFade();  // the fade alone, through the teardown's grace frames
    void Remove();

    // Loads the configured meshes into the model cache, so the arm's Apply
    // finds them warm. Skips a set it's already warmed.
    void Warm();

    // A new piece can't occlude until the frame after it's attached, so the
    // world would show for a frame on open. So a plain copy of the shell stays
    // attached and culled, just outside the real one, and un-culling it is
    // immediate. OccluderShow says whether it was already built; when it had
    // to build it (first open, cell change), the caller defers the world's
    // cull a frame.
    bool OccluderShow();
    void OccluderHide();  // culled, kept attached for the next open
    void OccluderDrop();  // detached, for a load, as its parent dies

    // Builds the occluder hidden during gameplay, so the first open after a
    // load or a cell change doesn't show the world for a frame
    void OccluderPrewarm();
}
