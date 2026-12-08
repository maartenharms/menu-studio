#pragma once

#include "PCH.h"

// A texture by path through the engine's loader, for the image sphere, as
// Fitting Room's TextureLoad does: a BSShaderTextureSet with the path in slot
// 0, loaded by the set's vfunc 38. The engine's cache shares by path and sees
// archives. A missing file gives the engine's placeholder, not a null.
namespace MTB::BackdropImage {

    // a_rooted is "Data\Textures\...", from BackdropImagePolicy::Rooted. Null
    // when the load faults or can't run on this runtime.
    [[nodiscard]] RE::NiPointer<RE::NiSourceTexture> Load(const std::string& a_rooted);

}  // namespace MTB::BackdropImage
