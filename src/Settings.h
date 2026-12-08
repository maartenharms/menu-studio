#pragma once

#include "BackdropPolicy.h"
#include "RigLampPolicy.h"

namespace MTB {
    // A named light look: the cell's colours and the rig's three lights
    struct LightPreset {
        struct RigLook {
            RE::Color color;
            float     intensity;
        };
        const char* name;
        RE::Color   ambient, directional, fog, fill;
        RigLook     key, fillLight, rim;
    };

    // A set piece on a stage, placed relative to the floor
    struct StagePiece {
        const char* mesh;
        float       fitRadius;
        float       scale;
        float       x, y, z;
        float       yawDeg;
        bool        tint;
    };

    struct BackgroundPreset {
        const char* name;
        const char* mesh;        // the dome, empty for none
        float       radius, z;
        const char* image;       // a DDS for the image sphere, empty for none
        bool        faceCamera;  // locked to the camera, for images
        float       yaw;         // its turn when locked, in degrees
        const char* group = "";  // the panel's group, empty for the packs
        const char* thumb = "";  // a card picture, from textures
    };

    struct StagePreset {
        const char*                 name;
        const char*                 floorMesh;
        float                       floorRadius, floorZ;
        std::span<const StagePiece> extras;
    };

    enum class SettingsTab { kMenus, kScene, kLighting };

    class Settings {
    public:
        static Settings& GetSingleton();

        static std::span<const LightPreset>      LightPresets();
        static std::span<const StagePreset>      StagePresets();
        static std::span<const BackgroundPreset> BackgroundPresets();

        bool ApplyStagePreset(std::string_view a_name);
        bool ApplyBackgroundPreset(std::string_view a_name);
        bool ApplyLightPreset(std::string_view a_name);
        void TakePresetRig(const LightPreset& a_preset);
        void DropCustomRig();
        [[nodiscard]] std::span<const StagePiece> ActiveStageExtras() const;

        // The floor's height for its size. A platform grows from its origin, so
        // larger it would rise into the feet; the height scales with the size
        // from the stage's own.
        [[nodiscard]] float FloorHeight() const;

        // Through FUCK's plugin settings, as SPII's are. Only what differs from the
        // defaults is written, and a preset's own values count as defaults.
        void Load();
        void Save();

        // The code's defaults under the shipped settings.ini, so a value set back
        // to the shipped one isn't lost to it
        [[nodiscard]] static const Settings& Defaults();

        // What a panel tab shows back to the defaults. The caller saves.
        void ResetTab(SettingsTab a_tab);

        [[nodiscard]] bool IsBubbleMenu(const std::string& a_key) const { return menus.contains(a_key); }
        [[nodiscard]] bool IsActionHidden(const std::string& a_id) const { return hiddenActions.contains(a_id); }
        [[nodiscard]] bool MenuWantsSpace(const std::string& a_menu) const { return spaceMenus.contains(a_menu); }

        // The void and the dressing room, which cull the world and light the cast themselves
        [[nodiscard]] bool IsVoidFamily() const { return declutterMode == 2 || declutterMode == 3; }

        [[nodiscard]] RigLampPolicy::RigFacts RigLampFacts() const {
            return { .savedOn = studioRig,
                     .spaceAllows = IsVoidFamily() || rigWithoutSpace,
                     .sessionOff = rigOffThisSession };
        }
        [[nodiscard]] bool RigAllowed() const { return RigLampPolicy::ChooseLamp(RigLampFacts()).lit; }
        [[nodiscard]] bool CellLightAllowed() const {
            return standardizeLighting && (IsVoidFamily() || studioLightWithoutSpace);
        }

        // General
        bool  enabled = true;
        bool  actionBar = true;
        bool  fullRaceMenu = false;  // the appearance button opens race and sex too
        float maxDeltaTime = 0.05f;
        bool  sleekTransitions = true;
        float transitionInSeconds = 0.0f;  // the open snaps, as fading in shows the shell before the dome
        float transitionOutSeconds = 0.15f;
        bool  sleekExit = true;
        float exitHoldSeconds = 0.0f;

        // Which menus the scene dresses, by SPII's split (see Studio's SceneKey):
        // "ContainerMenu" is chests and bodies, ".Follower" and ".Pickpocket" a living
        // actor's, "GiftMenu" whoever's given a gift, "CraftingMenu" the staff
        // enchanter too
        std::unordered_set<std::string> menus{ "ContainerMenu", "ContainerMenu.Follower",
                                               "ContainerMenu.Pickpocket", "GiftMenu", "BarterMenu",
                                               "InventoryMenu", "MagicMenu", "CraftingMenu",
                                               "GridInventoryMenu" };
        // The player's own hides on the strip, kept as hidden so a new button shows
        std::unordered_set<std::string> hiddenActions;

        // Space. declutterModeIni is the chosen mode; declutterMode is the one in
        // effect for the menu that's open, as a menu can opt out (spaceMenus).
        int   declutterModeIni = 2;  // 0 off, 1 scene view, 2 void, 3 dressing room
        int   declutterMode = 2;
        // The menus showing the space, by the same keys as menus. INI only.
        std::unordered_set<std::string> spaceMenus{ "ContainerMenu", "ContainerMenu.Follower",
                                                    "ContainerMenu.Pickpocket", "GiftMenu", "BarterMenu",
                                                    "InventoryMenu", "MagicMenu", "CraftingMenu",
                                                    "GridInventoryMenu" };
        float soloHideRadius = 4096.0f;
        bool  hideLightRefs = true;           // flames and smoke on light refs too
        bool  cutCellLights = true;           // the cell's own lights, so the rig owns the cast
        bool  cutSunLight = true;
        bool  hidePlayerForCompanion = true;  // the player out of a companion's shot
        bool  voidEngine = true;              // grass, land, LOD and precipitation
        bool  standardizeLighting = true;     // the studio's own cell light in the void
        bool  studioLightWithoutSpace = false;

        // Backdrop. Stage and background are presets, and their meshes and placement
        // are tweaks on top of them.
        std::string backdropStage = "starlight";
        std::string backdropBackground = "blank";
        std::string backdropFloorMesh = "clutter\\nightingale\\nightingaleplatform.nif";
        std::string backdropDomeMesh = "interface\\intperkskydome.nif";
        std::string backdropShellMesh = "mtb\\voidshell.nif";
        std::string backdropStarsMesh;
        std::string backdropBackgroundImage;
        float       backdropFloorRadius = 600.0f;
        float       backdropDomeRadius = BackdropPolicy::kBackgroundRadiusDefault;
        float       backdropFloorZ = -10.0f;
        float       backdropDomeZ = 0.0f;
        float       backdropBrightness = 1.0f;
        float       backdropImageBrightness = 0.35f;
        float       voidBrightnessCap = 0.10f;
        bool        backgroundFaceCamera = false;  // turns with the camera, or stays fixed to the world
        float       backgroundYawOffset = 0.0f;    // its turn, in degrees

        // Lighting. The preset fills the colours and the rig's looks, unless the
        // time and season choose instead. A custom rig keeps its own looks
        // whichever mood is chosen.
        std::string lightPreset = "studio";
        bool        matchTimeAndSeason = true;
        bool        customRig = false;
        RE::Color   lightAmbient{ 96, 96, 100, 0 };
        RE::Color   lightDirectional{ 160, 155, 150, 0 };
        RE::Color   lightFog{ 13, 13, 15, 0 };
        RE::Color   lightFill{ 80, 80, 84, 0 };
        bool        voidColorOverride = false;
        RE::Color   voidColor{ 13, 13, 15, 0 };
        float       lightFogNear = 3000.0f;
        float       lightFogFar = 6000.0f;

        bool  studioRig = true;
        bool  rigWithoutSpace = false;  // the rig in Off and Scene view too
        float rigBrightness = 0.15f;
        struct RigLight {
            bool      enabled;
            RE::Color color;
            float     intensity;
        };
        RigLight rigKey{ true, { 255, 242, 222, 0 }, 1.0f };
        RigLight rigFill{ true, { 184, 199, 230, 0 }, 1.0f };
        RigLight rigRim{ true, { 255, 255, 255, 0 }, 1.0f };

        // The look in effect: the colours above, or the clock's when it chooses
        struct LookValues {
            RE::Color ambient, directional, fog, fill;
            RigLight  key, fillLight, rim;
        };
        [[nodiscard]] LookValues  CurrentLook() const;
        [[nodiscard]] std::string DescribeTimeAndSeason() const;  // "21:12 Frostfall: warm + autumn"

        // Runtime, never saved
        bool          rigOffThisSession = false;  // the strip's lightbulb
        std::uint32_t revision = 0;               // bumped on each load and save, for live changes

    private:
        Settings() = default;
        [[nodiscard]] Settings PresetBase(const Settings& a_defaults) const;
        void Read(const CSimpleIniA& a_ini, const Settings& a_defaults);
    };
}
