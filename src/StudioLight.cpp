#include "PCH.h"

#include "StudioLight.h"

#include "Offsets.h"
#include "Settings.h"
#include "SunParkPolicy.h"

namespace {
    RE::FormID g_cellID = 0;
    RE::INTERIOR_DATA g_saved{};
    RE::FormID g_imageSpaceID = 0;
    RE::ImageSpaceBaseData g_savedImage{};
    RE::Sky::Mode g_savedSkyMode = RE::Sky::Mode::kNone;
    bool g_skyParked = false;

    using SkyRefresh_t = void(__fastcall*)(RE::Sky*, float);
    REL::Relocation<SkyRefresh_t> g_skyForceInteriorRefresh{
        MTB::Offsets::SkyForceInteriorRefresh
    };

    // The sky reads INTERIOR_DATA, blended with the lighting template, when a
    // cell attaches and caches it, so writes show nothing until this forces
    // the engine's own re-ingest
    void ReingestCellLighting() {
        auto* sky = RE::Sky::GetSingleton();
        if (!sky) {
            return;
        }
        const auto skyAddr = reinterpret_cast<std::uintptr_t>(sky);
        // Sky+0x1D4 is the refresh's throttle timer, maxed so it runs now
        *reinterpret_cast<float*>(skyAddr + 0x1D4) = 1.0e9f;
        // And it does nothing while TESWaterSystem+0xB8 is set, so that's
        // cleared around the call
        REL::Relocation<RE::TESWaterSystem**> waterSingleton{
            MTB::Offsets::TESWaterSystemSingleton
        };
        auto* water = reinterpret_cast<std::uint8_t*>(*waterSingleton.get());
        std::uint8_t gate = water ? water[0xB8] : 0;
        if (water && gate) {
            water[0xB8] = 0;
        }
        g_skyForceInteriorRefresh(sky, 0.0f);
        if (water && gate) {
            water[0xB8] = gate;
        }
    }

    // The look in effect, chosen or the clock's (Settings::CurrentLook)
    void WriteLook(RE::INTERIOR_DATA* a_lighting) {
        const auto& cfg = MTB::Settings::GetSingleton();
        const auto look = cfg.CurrentLook();
        a_lighting->ambient = look.ambient;
        a_lighting->directional = look.directional;  // its rotation stays
        a_lighting->fogColorNear = look.fog;
        a_lighting->fogColorFar = look.fog;
        a_lighting->fogNear = cfg.lightFogNear;
        a_lighting->fogFar = cfg.lightFogFar;
        a_lighting->fogPower = 1.0f;
        a_lighting->fogClamp = 1.0f;
        auto& dalc = a_lighting->directionalAmbientLightingColors;
        dalc.directional.x.max = look.fill;
        dalc.directional.x.min = look.fill;
        dalc.directional.y.max = look.fill;
        dalc.directional.y.min = look.fill;
        dalc.directional.z.max = look.fill;
        dalc.directional.z.min = look.fill;
    }

    // The sun park. Without it an outdoor void is lit by a sun no one can see.
    //  - The sky's two directional lights are zeroed and culled. The gather
    //    skips a light whose own node is culled; the zeroes reach anything
    //    that reads it without asking. Read each frame, so no re-ingest.
    //  - BSShaderManager's directional ambient, the sky's fill on everything,
    //    is zeroed whole, as which slot is which axis isn't known, so a studio
    //    fill would be a guess. The rig fills out there instead.
    // Saved on the first call and rewritten on every later one, so the tick
    // can re-assert it.
    struct SavedLight {
        // The light we took, held, as a load or cell change in an open menu can
        // put another in the scene node's slot, and reading it again at release
        // would give one cell's daylight to another's sun
        RE::NiPointer<RE::NiLight> node{};
        RE::NiColor                diffuse{};
        RE::NiColor                ambient{};
        float                      fade{ 0.0f };
        bool                       culled{ false };
    };

    struct SunPark {
        bool            parked{ false };
        SavedLight      sun{};
        SavedLight      cloud{};
        RE::NiTransform ambient{};
        bool            haveAmbient{ false };
    };
    SunPark g_sunPark{};

    void SaveLight(RE::NiLight* a_light, SavedLight& a_saved) {
        a_saved.node.reset();
        if (!a_light) {
            return;
        }
        const auto& rt = a_light->GetLightRuntimeData();
        a_saved.diffuse = rt.diffuse;
        a_saved.ambient = rt.ambient;
        a_saved.fade = rt.fade;
        a_saved.culled = a_light->GetAppCulled();
        a_saved.node.reset(a_light);
    }

    void ZeroLight(RE::NiLight* a_light) {
        if (!a_light) {
            return;
        }
        auto& rt = a_light->GetLightRuntimeData();
        rt.diffuse = RE::NiColor{ 0.0f, 0.0f, 0.0f };
        rt.ambient = RE::NiColor{ 0.0f, 0.0f, 0.0f };
        rt.fade = 0.0f;
        a_light->SetAppCulled(true);
    }

    void ReleaseLight(SavedLight& a_saved) {
        if (auto* light = a_saved.node.get()) {
            auto& rt = light->GetLightRuntimeData();
            rt.diffuse = a_saved.diffuse;
            rt.ambient = a_saved.ambient;
            rt.fade = a_saved.fade;
            light->SetAppCulled(a_saved.culled);
        }
        a_saved.node.reset();
    }

    // BSShaderManager's state global, which CommonLib has no header for, so its
    // two fields are read by offset. Offsets.h has the layout, and VersionCheck
    // refuses to load where the id is wrong.
    REL::Relocation<std::uintptr_t> g_shaderState{ MTB::Offsets::ShaderManagerState };

    RE::ShadowSceneNode* WorldShadowScene() {
        auto* const* scenes =
            reinterpret_cast<RE::ShadowSceneNode* const*>(g_shaderState.address());
        return scenes[0];
    }

    RE::NiTransform* DirectionalAmbient() {
        return reinterpret_cast<RE::NiTransform*>(g_shaderState.address() + 0xC8);
    }

    RE::NiLight* SceneLight(RE::BSLight* a_light) {
        return a_light ? a_light->light.get() : nullptr;
    }

    // The sun from the shadow scene node rather than Sky::sun: the same object
    // in vanilla, but this one is by definition what the gather reads, and
    // CommonLib defines its light where Sky::sun's is only declared
    void ParkSun() {
        if (!g_sunPark.parked) {
            auto* ssn = WorldShadowScene();
            if (!ssn) {
                return;
            }
            auto& scene = ssn->GetRuntimeData();
            SaveLight(SceneLight(scene.sunLight), g_sunPark.sun);
            SaveLight(SceneLight(scene.cloudLight), g_sunPark.cloud);
            g_sunPark.ambient = *DirectionalAmbient();
            g_sunPark.haveAmbient = true;
            g_sunPark.parked = true;
        }

        // Every call, on the lights we saved rather than whatever's in the slot
        // now, so a sun swapped in mid-menu keeps its daylight, the safe way to fail
        ZeroLight(g_sunPark.sun.node.get());
        ZeroLight(g_sunPark.cloud.node.get());
        auto* ambient = DirectionalAmbient();
        for (auto& row : ambient->rotate.entry) {
            row[0] = 0.0f;
            row[1] = 0.0f;
            row[2] = 0.0f;
        }
        ambient->translate = RE::NiPoint3{ 0.0f, 0.0f, 0.0f };
    }

    void ReleaseSun() {
        if (!g_sunPark.parked) {
            return;
        }
        ReleaseLight(g_sunPark.sun);
        ReleaseLight(g_sunPark.cloud);
        if (g_sunPark.haveAmbient) {
            *DirectionalAmbient() = g_sunPark.ambient;
            g_sunPark.haveAmbient = false;
        }
        g_sunPark.parked = false;
    }
}

namespace MTB::StudioLight {
    void SyncExteriorSun() {
        const auto& cfg = Settings::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        const auto action = SunParkPolicy::Decide({
            .enabled = cfg.cutSunLight,
            .worldHidden = cfg.IsVoidFamily(),
            // No cell releases, as every unknown gives the daylight back
            .exterior = cell != nullptr && !cell->IsInteriorCell(),
        });
        if (action == SunParkPolicy::Action::kRelease) {
            ReleaseSun();
            return;
        }
        ParkSun();
    }

    void Apply() {
        const auto& cfg = Settings::GetSingleton();
        // First, as the sun has its own setting and bStandardizeLighting
        // mustn't decide it
        SyncExteriorSun();
        if (!cfg.standardizeLighting) {
            return;
        }
        // Off and Scene view keep the cell's look unless bStudioLightWithoutSpace,
        // apart from the rig, as this restyles the whole room
        if (!cfg.CellLightAllowed()) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        // Indoors the sky's mode goes to kInterior, which keeps INTERIOR_DATA's
        // fog in the ingest (kNone drops it). It does nothing else in a paused
        // menu, as Sky::Update reads it, and the sky itself is culled.
        if (!g_skyParked && cell && cell->IsInteriorCell()) {
            if (auto* sky = RE::Sky::GetSingleton()) {
                g_savedSkyMode = sky->mode.get();
                sky->mode = RE::Sky::Mode::kInterior;
                g_skyParked = true;
            }
        }
        if (g_cellID != 0) {
            return;  // already applied this arm
        }
        auto* lighting = cell && cell->IsInteriorCell() ? cell->GetLighting() : nullptr;
        if (!lighting) {
            return;
        }

        g_saved = *lighting;
        g_cellID = cell->GetFormID();

        // A channel inherited from the lighting template ignores the cell's
        // value, so those bits come off for what we write. The save restores them.
        using Inherit = RE::INTERIOR_DATA::Inherit;
        lighting->lightingTemplateInheritanceFlags.reset(
            Inherit::kAmbientColor, Inherit::kDirectionalColor, Inherit::kFogColor,
            Inherit::kFogNear, Inherit::kFogFar, Inherit::kFogPower, Inherit::kFogMax);

        WriteLook(lighting);

        // The cell's imagespace grades the frame afterwards, and its tint and
        // auto-exposure crush any fog colour into murk, so it's neutralised
        auto* xImg = cell->extraList.GetByType<RE::ExtraCellImageSpace>();
        if (auto* img = xImg ? xImg->imageSpace : nullptr) {
            g_savedImage = img->data;
            g_imageSpaceID = img->GetFormID();
            auto& d = img->data;
            d.tint.amount = 0.0f;
            d.cinematic.saturation = 1.0f;
            d.cinematic.brightness = 1.0f;
            d.cinematic.contrast = 1.0f;
            // The adaptation's speed to 0, freezing the exposure as it was, as it
            // drifts up over the dark studio and whites the void. Not its
            // strength, as zeroing that blew ENB's exposure to white.
            d.hdr.eyeAdaptSpeed = 0.0f;
        }

        ReingestCellLighting();
    }

    // The look written again into the overridden cell. Apply's save still
    // stands for Restore.
    void LiveRefresh() {
        // The sun first, as the cell test below would hide a bCutSunLight
        // change outdoors
        SyncExteriorSun();
        if (g_cellID == 0) {
            return;
        }
        auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(g_cellID);
        auto* lighting = cell ? cell->GetLighting() : nullptr;
        if (!lighting) {
            return;
        }
        WriteLook(lighting);
        ReingestCellLighting();
    }

    // The sleek exit's unpaused frames run Sky::Update with the parked mode,
    // which takes the weather as gone and stops a rain loop that only
    // restarts on a weather change. So the mode goes back at the close, with
    // the shell still hiding the sky.
    void RestoreSkyModeEarly() {
        if (!g_skyParked) {
            return;
        }
        if (auto* sky = RE::Sky::GetSingleton()) {
            sky->mode = g_savedSkyMode;
        }
        g_skyParked = false;
    }

    void ReparkSkyMode() {
        if (g_skyParked) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell || !cell->IsInteriorCell()) {
            return;
        }
        if (auto* sky = RE::Sky::GetSingleton()) {
            g_savedSkyMode = sky->mode.get();
            sky->mode = RE::Sky::Mode::kInterior;
            g_skyParked = true;
        }
    }

    void Restore() {
        // The sun first and always, as this runs on every exit, ForceReset
        // included, and a sun left parked is a black sky
        ReleaseSun();
        if (g_skyParked) {
            if (auto* sky = RE::Sky::GetSingleton()) {
                sky->mode = g_savedSkyMode;
            }
            g_skyParked = false;
        }
        if (g_imageSpaceID != 0) {
            if (auto* img = RE::TESForm::LookupByID<RE::TESImageSpace>(g_imageSpaceID)) {
                img->data = g_savedImage;
            }
            g_imageSpaceID = 0;
        }
        if (g_cellID == 0) {
            return;
        }
        if (auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(g_cellID)) {
            if (auto* lighting = cell->GetLighting()) {
                *lighting = g_saved;
            }
        }
        g_cellID = 0;
        // Through the ingest too, or the studio's light stays on screen until
        // the next cell load
        ReingestCellLighting();
    }
}
