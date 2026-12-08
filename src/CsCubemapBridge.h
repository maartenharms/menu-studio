#pragma once

// Community Shaders' cubemap override, found by export name at runtime. CS's
// screen capture can't see the image sphere, so armour would reflect the
// world; the pack's baked cubemap makes it reflect the image. A CS build
// without the exports makes every call do nothing. The cubemap has to be a
// loose file, as CS reads it from disk.
namespace MTB::CsCubemapBridge {

    // Whether CS has the override, logged once
    [[nodiscard]] bool Available();

    // Reflections from a cubemap ("Data\Textures\..."). True when CS took it.
    bool Push(const std::string& a_rootedCubeDds);

    // Reflections back to CS's capture. Safe with nothing pushed.
    void Clear();

    // Lifts CS's height fog clear of the studio while an image is up, as over
    // the sphere's radius it reads as a grey veil. ClearFogFloor puts it back.
    bool SetFogFloor(float a_units);
    void ClearFogFloor();

}  // namespace MTB::CsCubemapBridge
