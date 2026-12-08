#include "PCH.h"

#include "Settings.h"

#include "BackdropPacks.h"

namespace {
    // FUCK's settings for this plugin, so the file sits where FUCK keeps them all
    FUCK::PluginSettings& Ini() {
        static FUCK::PluginSettings ini;
        return ini;
    }

    std::string Lower(std::string a_text) {
        std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return a_text;
    }

    constexpr std::array<MTB::LightPreset, 5> kLightPresets{ {
        { "studio", { 96, 96, 100, 0 }, { 160, 155, 150, 0 }, { 13, 13, 15, 0 }, { 80, 80, 84, 0 },
          { { 255, 242, 222, 0 }, 1.0f }, { { 184, 199, 230, 0 }, 1.0f }, { { 255, 255, 255, 0 }, 1.0f } },
        { "bright", { 148, 148, 152, 0 }, { 255, 250, 242, 0 }, { 16, 16, 19, 0 }, { 132, 132, 138, 0 },
          { { 255, 250, 240, 0 }, 1.3f }, { { 235, 240, 250, 0 }, 1.1f }, { { 255, 255, 255, 0 }, 1.2f } },
        { "warm",   { 105, 88, 70, 0 }, { 200, 160, 110, 0 }, { 18, 12, 8, 0 },  { 96, 78, 60, 0 },
          { { 255, 190, 120, 0 }, 1.15f }, { { 200, 150, 100, 0 }, 0.7f }, { { 255, 220, 180, 0 }, 1.0f } },
        { "cool",   { 78, 88, 105, 0 }, { 140, 160, 200, 0 }, { 10, 12, 18, 0 }, { 70, 80, 96, 0 },
          { { 200, 220, 255, 0 }, 1.0f }, { { 120, 150, 220, 0 }, 0.65f }, { { 220, 235, 255, 0 }, 1.4f } },
        { "dusk",   { 70, 60, 80, 0 },  { 180, 120, 90, 0 },  { 14, 10, 16, 0 }, { 76, 64, 84, 0 },
          { { 255, 160, 90, 0 }, 1.2f }, { { 150, 110, 200, 0 }, 0.7f }, { { 255, 200, 150, 0 }, 1.3f } },
    } };

    const MTB::LightPreset* FindPreset(std::string_view a_name) {
        for (const auto& preset : kLightPresets) {
            if (a_name == preset.name) {
                return &preset;
            }
        }
        return nullptr;
    }

    // A saved name against a preset's, ignoring case, as packs keep their
    // author's casing and saved names are lowered
    bool NameMatches(std::string_view a_name, const char* a_key) {
        std::size_t i = 0;
        for (; i < a_name.size(); ++i) {
            const unsigned char k = static_cast<unsigned char>(a_key[i]);
            if (k == '\0') {
                return false;
            }
            if (std::tolower(static_cast<unsigned char>(a_name[i])) != std::tolower(k)) {
                return false;
            }
        }
        return a_key[i] == '\0';
    }

    const MTB::StagePreset* FindStage(std::string_view a_name) {
        for (const auto& stage : MTB::BackdropPacks::Stages()) {
            if (NameMatches(a_name, stage.name)) {
                return &stage;
            }
        }
        return nullptr;
    }

    const MTB::BackgroundPreset* FindBackground(std::string_view a_name) {
        for (const auto& bg : MTB::BackdropPacks::Backgrounds()) {
            if (NameMatches(a_name, bg.name)) {
                return &bg;
            }
        }
        return nullptr;
    }

    // The clock's look: a preset by the hour, tinted towards the season's
    const char* TimePresetName(float a_hour) {
        if (a_hour < 5.0f) return "cool";    // deep night
        if (a_hour < 7.0f) return "dusk";    // dawn glow
        if (a_hour < 17.0f) return "studio"; // day
        if (a_hour < 19.0f) return "dusk";   // sunset
        if (a_hour < 22.0f) return "warm";   // candlelit evening
        return "cool";                       // night
    }
    // Months from Morning Star (0) to Evening Star (11)
    struct SeasonBlend {
        const char* name;
        const char* preset;  // none, no tint
        float       t;
    };
    SeasonBlend SeasonFor(std::uint32_t a_month) {
        switch (a_month) {
        case 2: case 3: case 4:
            return { "spring", nullptr, 0.0f };
        case 5: case 6: case 7:
            return { "summer", "bright", 0.20f };
        case 8: case 9: case 10:
            return { "autumn", "warm", 0.20f };
        default:  // Sun's Dusk, Evening Star, Morning Star, Sun's Dawn
            return { "winter", "cool", 0.25f };
        }
    }

    float LerpF(float a_from, float a_to, float a_t) {
        return a_from + (a_to - a_from) * a_t;
    }
    RE::Color LerpColor(const RE::Color& a_from, const RE::Color& a_to, float a_t) {
        RE::Color out;
        out.red   = static_cast<std::uint8_t>(LerpF(a_from.red, a_to.red, a_t) + 0.5f);
        out.green = static_cast<std::uint8_t>(LerpF(a_from.green, a_to.green, a_t) + 0.5f);
        out.blue  = static_cast<std::uint8_t>(LerpF(a_from.blue, a_to.blue, a_t) + 0.5f);
        return out;
    }

    // Colours as "R,G,B", read only when they parse and written only where they
    // differ from the default
    void ReadColor(const CSimpleIniA& a_ini, const char* a_section, const char* a_key, RE::Color& a_out) {
        int r = 0, g = 0, b = 0;
        if (const char* raw = a_ini.GetValue(a_section, a_key, nullptr);
            raw && std::sscanf(raw, " %d , %d , %d", &r, &g, &b) == 3) {
            a_out.red = static_cast<std::uint8_t>(std::clamp(r, 0, 255));
            a_out.green = static_cast<std::uint8_t>(std::clamp(g, 0, 255));
            a_out.blue = static_cast<std::uint8_t>(std::clamp(b, 0, 255));
        }
    }

    void WriteColor(CSimpleIniA& a_ini, const char* a_section, const char* a_key, const RE::Color& a_value,
                    const RE::Color& a_default) {
        if (a_value.red == a_default.red && a_value.green == a_default.green && a_value.blue == a_default.blue) {
            a_ini.Delete(a_section, a_key, true);
            return;
        }
        a_ini.SetValue(a_section, a_key, fmt::format("{},{},{}", a_value.red, a_value.green, a_value.blue).c_str());
    }

    // Sets as a comma list, in a fixed order so the file doesn't churn
    void ReadSet(const CSimpleIniA& a_ini, const char* a_section, const char* a_key,
                 std::unordered_set<std::string>& a_out) {
        const char* raw = a_ini.GetValue(a_section, a_key, nullptr);
        if (!raw) {
            return;
        }
        a_out.clear();
        std::string_view list{ raw };
        while (!list.empty()) {
            const auto comma = list.find(',');
            auto       item = list.substr(0, comma);
            const auto first = item.find_first_not_of(" \t");
            if (first != std::string_view::npos) {
                const auto last = item.find_last_not_of(" \t");
                a_out.emplace(item.substr(first, last - first + 1));
            }
            if (comma == std::string_view::npos) {
                break;
            }
            list.remove_prefix(comma + 1);
        }
    }

    void WriteSet(CSimpleIniA& a_ini, const char* a_section, const char* a_key,
                  const std::unordered_set<std::string>& a_value, const std::unordered_set<std::string>& a_default) {
        if (a_value == a_default) {
            a_ini.Delete(a_section, a_key, true);
            return;
        }
        std::vector<std::string> sorted{ a_value.begin(), a_value.end() };
        std::sort(sorted.begin(), sorted.end());
        std::string list;
        for (const auto& item : sorted) {
            list += list.empty() ? item : "," + item;
        }
        a_ini.SetValue(a_section, a_key, list.c_str());
    }

    using Fields = FUCK::INI::Fields<MTB::Settings>;

    const Fields& GeneralFields() {
        static const Fields fields{ "General", {
            { "bEnabled", &MTB::Settings::enabled },
            { "bActionBar", &MTB::Settings::actionBar },
            { "bFullRaceMenu", &MTB::Settings::fullRaceMenu },
            { "fMaxDeltaTime", &MTB::Settings::maxDeltaTime },
            { "bSleekTransitions", &MTB::Settings::sleekTransitions },
            { "fTransitionOut", &MTB::Settings::transitionOutSeconds },
            { "bSleekExit", &MTB::Settings::sleekExit },
            { "fExitHoldSeconds", &MTB::Settings::exitHoldSeconds },
        } };
        return fields;
    }

    const Fields& SpaceFields() {
        static const Fields fields{ "Space", {
            { "iMode", &MTB::Settings::declutterModeIni },
            { "fHideRadius", &MTB::Settings::soloHideRadius },
            { "bHideLightRefs", &MTB::Settings::hideLightRefs },
            { "bCutCellLights", &MTB::Settings::cutCellLights },
            { "bCutSunLight", &MTB::Settings::cutSunLight },
            { "bHidePlayerForCompanion", &MTB::Settings::hidePlayerForCompanion },
            { "bVoidEngine", &MTB::Settings::voidEngine },
            { "bStandardizeLighting", &MTB::Settings::standardizeLighting },
            { "bStudioLightWithoutSpace", &MTB::Settings::studioLightWithoutSpace },
        } };
        return fields;
    }

    // Read first, as they decide the defaults for the tweaks below
    const Fields& PresetFields() {
        static const Fields fields{ "Presets", {
            { "sStage", &MTB::Settings::backdropStage },
            { "sBackground", &MTB::Settings::backdropBackground },
            { "sLight", &MTB::Settings::lightPreset },
        } };
        return fields;
    }

    // Tweaks on the presets, against the presets' own values
    const Fields& BackdropFields() {
        static const Fields fields{ "Backdrop", {
            { "sFloorMesh", &MTB::Settings::backdropFloorMesh },
            { "sDomeMesh", &MTB::Settings::backdropDomeMesh },
            { "sShellMesh", &MTB::Settings::backdropShellMesh },
            { "sStarsMesh", &MTB::Settings::backdropStarsMesh },
            { "sBackgroundImage", &MTB::Settings::backdropBackgroundImage },
            { "fFloorRadius", &MTB::Settings::backdropFloorRadius },
            { "fDomeRadius", &MTB::Settings::backdropDomeRadius },
            { "fFloorZ", &MTB::Settings::backdropFloorZ },
            { "fDomeZ", &MTB::Settings::backdropDomeZ },
            { "fBrightness", &MTB::Settings::backdropBrightness },
            { "fImageBrightness", &MTB::Settings::backdropImageBrightness },
            { "fVoidBrightnessCap", &MTB::Settings::voidBrightnessCap },
            { "bLockBackgroundAngle", &MTB::Settings::backgroundFaceCamera },
            { "fBackgroundYaw", &MTB::Settings::backgroundYawOffset },
        } };
        return fields;
    }

    const Fields& LightingFields() {
        static const Fields fields{ "Lighting", {
            { "bMatchTimeAndSeason", &MTB::Settings::matchTimeAndSeason },
            { "bCustomRig", &MTB::Settings::customRig },
            { "bVoidColorOverride", &MTB::Settings::voidColorOverride },
            { "fFogNear", &MTB::Settings::lightFogNear },
            { "fFogFar", &MTB::Settings::lightFogFar },
            { "bStudioRig", &MTB::Settings::studioRig },
            { "bRigWithoutSpace", &MTB::Settings::rigWithoutSpace },
            { "fRigBrightness", &MTB::Settings::rigBrightness },
        } };
        return fields;
    }

    // The colours and rig looks, over what the preset set
    void ReadLook(const CSimpleIniA& a_ini, MTB::Settings& a_cfg) {
        ReadColor(a_ini, "Lighting", "rAmbient", a_cfg.lightAmbient);
        ReadColor(a_ini, "Lighting", "rDirectional", a_cfg.lightDirectional);
        ReadColor(a_ini, "Lighting", "rFog", a_cfg.lightFog);
        ReadColor(a_ini, "Lighting", "rFill", a_cfg.lightFill);
        ReadColor(a_ini, "Lighting", "rVoidColor", a_cfg.voidColor);
        const auto rig = [&](const char* a_name, MTB::Settings::RigLight& a_light) {
            a_light.enabled = a_ini.GetBoolValue("Lighting", fmt::format("b{}", a_name).c_str(), a_light.enabled);
            ReadColor(a_ini, "Lighting", fmt::format("r{}Color", a_name).c_str(), a_light.color);
            a_light.intensity = static_cast<float>(
                a_ini.GetDoubleValue("Lighting", fmt::format("f{}Intensity", a_name).c_str(), a_light.intensity));
        };
        rig("RigKey", a_cfg.rigKey);
        rig("RigFill", a_cfg.rigFill);
        rig("RigRim", a_cfg.rigRim);
    }

    void WriteLook(CSimpleIniA& a_ini, const MTB::Settings& a_cfg, const MTB::Settings& a_base) {
        WriteColor(a_ini, "Lighting", "rAmbient", a_cfg.lightAmbient, a_base.lightAmbient);
        WriteColor(a_ini, "Lighting", "rDirectional", a_cfg.lightDirectional, a_base.lightDirectional);
        WriteColor(a_ini, "Lighting", "rFog", a_cfg.lightFog, a_base.lightFog);
        WriteColor(a_ini, "Lighting", "rFill", a_cfg.lightFill, a_base.lightFill);
        WriteColor(a_ini, "Lighting", "rVoidColor", a_cfg.voidColor, a_base.voidColor);
        const auto rig = [&](const char* a_name, const MTB::Settings::RigLight& a_light,
                             const MTB::Settings::RigLight& a_default) {
            const auto enabledKey = fmt::format("b{}", a_name);
            if (a_light.enabled == a_default.enabled) {
                a_ini.Delete("Lighting", enabledKey.c_str(), true);
            } else {
                a_ini.SetBoolValue("Lighting", enabledKey.c_str(), a_light.enabled);
            }
            WriteColor(a_ini, "Lighting", fmt::format("r{}Color", a_name).c_str(), a_light.color, a_default.color);
            const auto intensityKey = fmt::format("f{}Intensity", a_name);
            if (std::fabs(a_light.intensity - a_default.intensity) < 1e-4f) {
                a_ini.Delete("Lighting", intensityKey.c_str(), true);
            } else {
                a_ini.SetValue("Lighting", intensityKey.c_str(), fmt::format("{:g}", a_light.intensity).c_str());
            }
        };
        rig("RigKey", a_cfg.rigKey, a_base.rigKey);
        rig("RigFill", a_cfg.rigFill, a_base.rigFill);
        rig("RigRim", a_cfg.rigRim, a_base.rigRim);
    }
}

namespace MTB {
    Settings& Settings::GetSingleton() {
        static Settings instance;
        return instance;
    }

    std::span<const LightPreset> Settings::LightPresets() {
        return kLightPresets;
    }

    std::span<const StagePreset> Settings::StagePresets() {
        return BackdropPacks::Stages();
    }

    std::span<const BackgroundPreset> Settings::BackgroundPresets() {
        return BackdropPacks::Backgrounds();
    }

    bool Settings::ApplyStagePreset(std::string_view a_name) {
        const auto* stage = FindStage(a_name);
        if (!stage) {
            return false;
        }
        backdropFloorMesh   = stage->floorMesh;
        backdropFloorRadius = stage->floorRadius;
        backdropFloorZ      = stage->floorZ;
        backdropStage       = stage->name;
        return true;
    }

    bool Settings::ApplyBackgroundPreset(std::string_view a_name) {
        const auto* bg = FindBackground(a_name);
        if (!bg) {
            return false;
        }
        backdropDomeMesh        = bg->mesh;
        backdropDomeRadius      = BackdropPolicy::ClampBackgroundRadius(bg->radius);
        backdropDomeZ           = bg->z;
        backdropBackground      = bg->name;
        backdropBackgroundImage = bg->image ? bg->image : "";
        backgroundFaceCamera    = bg->faceCamera;
        backgroundYawOffset     = bg->yaw;
        return true;
    }

    float Settings::FloorHeight() const {
        const auto* stage = FindStage(backdropStage);
        if (!stage || stage->floorRadius <= 0.0f) {
            return backdropFloorZ;
        }
        return backdropFloorZ * backdropFloorRadius / stage->floorRadius;
    }

    std::span<const StagePiece> Settings::ActiveStageExtras() const {
        const auto* stage = FindStage(backdropStage);
        return stage ? stage->extras : std::span<const StagePiece>{};
    }

    void Settings::TakePresetRig(const LightPreset& a_preset) {
        rigKey.color      = a_preset.key.color;
        rigKey.intensity  = a_preset.key.intensity;
        rigFill.color     = a_preset.fillLight.color;
        rigFill.intensity = a_preset.fillLight.intensity;
        rigRim.color      = a_preset.rim.color;
        rigRim.intensity  = a_preset.rim.intensity;
    }

    // Back to the mood's own rig, leaving the custom one
    void Settings::DropCustomRig() {
        customRig = false;
        if (const auto* preset = FindPreset(lightPreset)) {
            TakePresetRig(*preset);
        }
    }

    bool Settings::ApplyLightPreset(std::string_view a_name) {
        for (const auto& preset : kLightPresets) {
            if (a_name == preset.name) {
                lightAmbient     = preset.ambient;
                lightDirectional = preset.directional;
                lightFog         = preset.fog;
                lightFill        = preset.fill;
                // The rig's colours and strengths follow the preset, though which
                // lights are on stays the player's, and a custom rig keeps its own
                if (!customRig) {
                    TakePresetRig(preset);
                }
                lightPreset = preset.name;
                return true;
            }
        }
        return false;
    }

    Settings::LookValues Settings::CurrentLook() const {
        LookValues look{ lightAmbient, lightDirectional, lightFog, lightFill,
                       rigKey, rigFill, rigRim };
        if (!matchTimeAndSeason) {
            return look;
        }
        auto* calendar = RE::Calendar::GetSingleton();
        const auto* base = calendar ? FindPreset(TimePresetName(calendar->GetHour())) : nullptr;
        if (!base) {
            return look;
        }
        look.ambient     = base->ambient;
        look.directional = base->directional;
        look.fog         = base->fog;
        look.fill        = base->fill;
        look.key.color       = base->key.color;
        look.key.intensity   = base->key.intensity;
        look.fillLight.color     = base->fillLight.color;
        look.fillLight.intensity = base->fillLight.intensity;
        look.rim.color       = base->rim.color;
        look.rim.intensity   = base->rim.intensity;

        const auto season = SeasonFor(calendar->GetMonth());
        if (const auto* tint = season.preset ? FindPreset(season.preset) : nullptr) {
            const float t = season.t;
            look.ambient     = LerpColor(look.ambient, tint->ambient, t);
            look.directional = LerpColor(look.directional, tint->directional, t);
            look.fog         = LerpColor(look.fog, tint->fog, t);
            look.fill        = LerpColor(look.fill, tint->fill, t);
            look.key.color       = LerpColor(look.key.color, tint->key.color, t);
            look.key.intensity   = LerpF(look.key.intensity, tint->key.intensity, t);
            look.fillLight.color     = LerpColor(look.fillLight.color, tint->fillLight.color, t);
            look.fillLight.intensity = LerpF(look.fillLight.intensity, tint->fillLight.intensity, t);
            look.rim.color       = LerpColor(look.rim.color, tint->rim.color, t);
            look.rim.intensity   = LerpF(look.rim.intensity, tint->rim.intensity, t);
        }
        return look;
    }

    std::string Settings::DescribeTimeAndSeason() const {
        auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return "no calendar";
        }
        const float hour = calendar->GetHour();
        const auto season = SeasonFor(calendar->GetMonth());
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%02d:%02d %s: %s%s%s",
                      static_cast<int>(hour),
                      static_cast<int>((hour - static_cast<int>(hour)) * 60.0f),
                      calendar->GetMonthName().c_str(), TimePresetName(hour),
                      season.preset ? " + " : "", season.preset ? season.name : "");
        return buf;
    }

    // Only what each tab shows, so INI-only keys stay
    void Settings::ResetTab(SettingsTab a_tab) {
        const Settings& d = Defaults();
        switch (a_tab) {
        case SettingsTab::kMenus:
            menus = d.menus;
            spaceMenus = d.spaceMenus;
            actionBar = d.actionBar;
            fullRaceMenu = d.fullRaceMenu;
            hiddenActions.clear();
            break;
        case SettingsTab::kScene:
            declutterModeIni = d.declutterModeIni;
            declutterMode = declutterModeIni;  // live for the menu that's open
            ApplyBackgroundPreset(d.backdropBackground);
            ApplyStagePreset(d.backdropStage);
            backdropImageBrightness = d.backdropImageBrightness;
            voidColorOverride = d.voidColorOverride;
            voidColor = d.voidColor;
            break;
        case SettingsTab::kLighting:
            matchTimeAndSeason = d.matchTimeAndSeason;
            customRig = d.customRig;
            ApplyLightPreset(d.lightPreset);
            studioRig = d.studioRig;
            rigWithoutSpace = d.rigWithoutSpace;
            rigBrightness = d.rigBrightness;
            rigKey.enabled = d.rigKey.enabled;
            rigFill.enabled = d.rigFill.enabled;
            rigRim.enabled = d.rigRim.enabled;
            break;
        }
    }

    // The defaults with this one's presets, which the tweaks on them are against
    Settings Settings::PresetBase(const Settings& a_defaults) const {
        Settings base = a_defaults;
        base.ApplyStagePreset(backdropStage);
        base.ApplyBackgroundPreset(backdropBackground);
        base.ApplyLightPreset(lightPreset);
        return base;
    }

    void Settings::Read(const CSimpleIniA& a_ini, const Settings& a_defaults) {
        GeneralFields().Load(a_ini, *this, a_defaults);
        SpaceFields().Load(a_ini, *this, a_defaults);
        menus = a_defaults.menus;
        hiddenActions = a_defaults.hiddenActions;
        spaceMenus = a_defaults.spaceMenus;
        ReadSet(a_ini, "General", "sMenus", menus);
        ReadSet(a_ini, "General", "sHiddenActions", hiddenActions);
        ReadSet(a_ini, "Space", "sSpaceMenus", spaceMenus);

        PresetFields().Load(a_ini, *this, a_defaults);
        backdropStage = Lower(backdropStage);
        backdropBackground = Lower(backdropBackground);
        lightPreset = Lower(lightPreset);
        if (!ApplyStagePreset(backdropStage)) {
            ApplyStagePreset(a_defaults.backdropStage);
        }
        if (!ApplyBackgroundPreset(backdropBackground)) {
            ApplyBackgroundPreset(a_defaults.backdropBackground);
        }
        if (!ApplyLightPreset(lightPreset)) {
            ApplyLightPreset(a_defaults.lightPreset);
        }

        // The presets are the tweaks' defaults
        const Settings base = PresetBase(a_defaults);
        BackdropFields().Load(a_ini, *this, base);
        LightingFields().Load(a_ini, *this, a_defaults);
        voidColor = a_defaults.voidColor;
        rigKey.enabled = a_defaults.rigKey.enabled;
        rigFill.enabled = a_defaults.rigFill.enabled;
        rigRim.enabled = a_defaults.rigRim.enabled;
        ReadLook(a_ini, *this);
        // A chosen mood's rig is the mood's own, so older tweaks to it go
        if (!customRig) {
            DropCustomRig();
        }
    }

    const Settings& Settings::Defaults() {
        static const Settings shipped = [] {
            Settings out;
            const Settings code;
            Ini().LoadDefaults([&](CSimpleIniA& a_ini) { out.Read(a_ini, code); });
            return out;
        }();
        return shipped;
    }

    void Settings::Load() {
        // The packs first, as the defaults' presets may name one
        BackdropPacks::Scan();
        const Settings& d = Defaults();
        Ini().Load([&](CSimpleIniA& a_ini) { Read(a_ini, d); });

        maxDeltaTime = maxDeltaTime >= 0.001f && maxDeltaTime <= 0.5f ? maxDeltaTime : d.maxDeltaTime;
        transitionOutSeconds = std::clamp(transitionOutSeconds, 0.0f, 1.0f);
        exitHoldSeconds = std::clamp(exitHoldSeconds, 0.0f, 0.30f);
        declutterModeIni = std::clamp(declutterModeIni, 0, 3);
        declutterMode = declutterModeIni;
        soloHideRadius = std::clamp(soloHideRadius, 512.0f, 16384.0f);
        backdropFloorRadius = std::clamp(backdropFloorRadius, 64.0f, 4096.0f);
        backdropDomeRadius = BackdropPolicy::ClampBackgroundRadius(backdropDomeRadius);
        backdropFloorZ = std::clamp(backdropFloorZ, -512.0f, 512.0f);
        backdropDomeZ = std::clamp(backdropDomeZ, -4096.0f, 4096.0f);
        backdropBrightness = std::clamp(backdropBrightness, 0.0f, 4.0f);
        backdropImageBrightness = std::clamp(backdropImageBrightness, 0.05f, 2.0f);
        voidBrightnessCap = std::clamp(voidBrightnessCap, 0.02f, 0.35f);
        backgroundYawOffset = std::clamp(backgroundYawOffset, -180.0f, 180.0f);
        lightFogNear = std::clamp(lightFogNear, 256.0f, 20000.0f);
        lightFogFar = std::clamp(lightFogFar, lightFogNear, 40000.0f);
        rigBrightness = std::clamp(rigBrightness, 0.0f, 4.0f);
        for (auto* light : { &rigKey, &rigFill, &rigRim }) {
            light->intensity = std::clamp(light->intensity, 0.0f, 4.0f);
        }
        ++revision;
    }

    void Settings::Save() {
        const Settings& d = Defaults();
        const Settings base = PresetBase(d);

        Ini().Save([&](CSimpleIniA& a_ini) {
            GeneralFields().Save(a_ini, *this, d);
            SpaceFields().Save(a_ini, *this, d);
            WriteSet(a_ini, "General", "sMenus", menus, d.menus);
            WriteSet(a_ini, "General", "sHiddenActions", hiddenActions, d.hiddenActions);
            WriteSet(a_ini, "Space", "sSpaceMenus", spaceMenus, d.spaceMenus);
            PresetFields().Save(a_ini, *this, d);
            BackdropFields().Save(a_ini, *this, base);
            LightingFields().Save(a_ini, *this, d);
            WriteLook(a_ini, *this, base);
        });
        ++revision;
    }
}
