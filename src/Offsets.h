#pragma once

namespace MTB::Offsets {
    // Every engine address used, as (SE, AE) Address Library ids. AE was worked
    // out on 1.6.1170 and matched to SE by decompile. VersionCheck::Run checks
    // them on whatever build is running.

    // Main::Update, which holds the frame driver's call site
    inline constexpr REL::RelocationID MainUpdate{ 35565, 36564 };

    // The player update Main::Update calls each frame. VersionCheck finds the
    // call site by this target rather than trusting a byte offset.
    inline constexpr REL::RelocationID MainUpdatePlayerDispatch{ 35578, 36581 };

    // CommonLib's ids, repeated so the check proves them first. An absent id
    // resolves to its neighbour: CommonLib's AE id for Script::CompileAndRun
    // (21890) is missing from 1.6.1170, and the call went to 21891 and crashed.
    inline constexpr REL::RelocationID UIMessageQueueAddMessage{ 13530, 13631 };

    // The bool RaceSexMenu reads on open to hide race and sex, as
    // Game.ShowLimitedRaceMenu() sets it. The menu clears it itself. Both ids
    // checked against that native's write
    inline constexpr REL::RelocationID RaceMenuLimitedFlag{ 519837, 406380 };

    // The rig's lights, made without forms or refs, as po3's Light Placer does.
    // StudioRig.cpp mirrors AddLight's params.
    inline constexpr REL::RelocationID NiPointLightCreate{ 69582, 70966 };     // () -> NiPointLight*
    inline constexpr REL::RelocationID ShadowSceneAddLight{ 99692, 106326 };   // (SSN*, NiLight*, params*) -> BSLight*
    inline constexpr REL::RelocationID ShadowSceneRemoveLight{ 99698, 106332 };// (SSN*, NiPointer<BSLight>&)

    // BSShaderManager::State, for the sun park. Two fields, at the same offsets
    // on SE and AE:
    //   +0x00  ShadowSceneNode* shadowSceneNode[4], slot 0 the world's, whose
    //          sunLight and cloudLight are what the renderer uses
    //   +0xC8  NiTransform directionalAmbientTransform, the sky's fill
    // CommonLib's ids, from a newer header than we build against.
    inline constexpr REL::RelocationID ShaderManagerState{ 513211, 390951 };

    // The sky's forced interior refresh, which reads the cell's lighting again,
    // as it otherwise does only on attach. Held off by a timer at Sky+0x1D4 and
    // a water system flag, see StudioLight.
    inline constexpr REL::RelocationID SkyForceInteriorRefresh{ 25690, 26237 };

    // The water system, whose +0xB8 byte holds the refresh above off
    inline constexpr REL::RelocationID TESWaterSystemSingleton{ 514290, 400450 };

    // The backdrop's meshes: the model cache's template, then a deep clone
    inline constexpr REL::RelocationID BSModelDBDemand{ 74040, 75782 };
    inline constexpr REL::RelocationID NiAVObjectClone{ 68835, 70187 };

    // Where the call sits in Main::Update, as measured on 1.5.97 and 1.6.1170.
    // A hint only, as a byte offset is one binary's: VersionCheck tries it,
    // then scans for the call by its target, and callers take its answer.
    inline std::ptrdiff_t DispatchCallOffsetHint() {
        return REL::Relocate(std::ptrdiff_t{ 0x28E }, std::ptrdiff_t{ 0x2A7 });
    }
}
