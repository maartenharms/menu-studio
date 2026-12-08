#include "PCH.h"

#include "Studio.h"

#include "ActionBar.h"
#include "Backdrop.h"
#include "Declutter.h"
#include "Offsets.h"
#include "Settings.h"
#include "StudioLight.h"
#include "StudioRig.h"
#include "Transition.h"
#include "VersionCheck.h"

#include "FUCK/FUCK_Camera.h"

namespace {
    using namespace MTB;

    float QpcSeconds(std::uint64_t a_from, std::uint64_t a_to) {
        static const double freq = [] {
            LARGE_INTEGER f{};
            ::QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart);
        }();
        return static_cast<float>(static_cast<double>(a_to - a_from) / freq);
    }

    std::uint64_t QpcNow() {
        LARGE_INTEGER t{};
        ::QueryPerformanceCounter(&t);
        return static_cast<std::uint64_t>(t.QuadPart);
    }

    class Scene final {
    public:
        static Scene& Get() {
            static Scene s;
            return s;
        }

        void OnMenu(std::string_view a_name, bool a_opening);
        void OnCamera();
        void OnFrame();
        void ToggleByKey();
        void ForceReset();

        std::atomic<bool> armed{ false };
        std::atomic<bool> raceMenuOpen{ false };
        std::atomic<bool> byKey{ false };  // dressed outside menus by the hotkey

        std::string CurrentMenu() {
            std::scoped_lock lock{ menuLock_ };
            return currentMenu_;
        }

        // The open menu's key, as the panel's rows name them
        std::string CurrentKey() {
            std::scoped_lock lock{ menuLock_ };
            const auto it = openMenus_.find(currentMenu_);
            return it != openMenus_.end() ? it->second : std::string{};
        }

        bool AnyMenuOpen() {
            std::scoped_lock lock{ menuLock_ };
            return !openMenus_.empty();
        }

    private:
        // Whether the scene would come up over the open menus right now. SPII
        // presenting the player is the test, as the scene dresses its shot and
        // has nothing to dress without one.
        bool Wanted();
        bool WorldStopped();

        // An open menu the scene dresses, by its key as taken at the open
        bool DressedMenuOpen();

        void Arm();
        void BeginExit();
        void Tick(float a_dt);
        void Disarm();
        void HoldControls();
        void ReleaseControls();

        float StepClock();

        // Every open menu the scene could dress, by name to its key, whether
        // or not it's ticked, so ticking or unticking it takes effect at once
        std::mutex                         menuLock_;
        std::map<std::string, std::string> openMenus_;
        std::string                        currentMenu_;

        bool          applyOwed_{ false };
        std::uint32_t armedTicks_{ 0 };
        std::uint32_t appliedRevision_{ 0 };
        int           appliedMode_{ -1 };
        std::uint32_t appliedSweep_{ 0 };  // the sweep's settings as applied, see SweepSignature
        bool          exiting_{ false };
        std::uint64_t exitQpc_{ 0 };
        std::uint64_t lastQpc_{ 0 };
        bool          byKeyWas_{ false };

        REX::EnumSet<RE::ControlMap::UEFlag, std::uint32_t> heldControls_;
    };

    struct PlayerDispatchHook {
        static void thunk(RE::Main* a_main) {
            func(a_main);
            Scene::Get().OnFrame();
        }
        static inline REL::Relocation<decltype(thunk)> func;
    };

    // The engine derives the player's cull from this virtual every frame, so
    // Declutter's hide for a framed companion answers it here rather than
    // writing a flag the engine would clear.
    struct Is3rdPersonVisibleHook {
        static bool thunk(RE::PlayerCharacter* a_this) {
            if (Declutter::PlayerHideIntent()) {
                return false;
            }
            return func(a_this);
        }
        static inline REL::Relocation<decltype(thunk)> func;
    };

    // The menu's key in Settings::menus, by SPII's own split, so the two panels
    // line up. A living actor's inventory that is neither a follower's nor a
    // pickpocket's is a mod's, and SPII leaves it alone, so it has no key.
    std::string SceneKey(std::string_view a_name) {
        if (a_name == RE::CraftingMenu::MENU_NAME || a_name == "StaffCraftingMenu"sv) {
            return "CraftingMenu";
        }
        if (a_name != RE::ContainerMenu::MENU_NAME) {
            return std::string{ a_name };
        }
        const auto target =
            RE::TESObjectREFR::LookupByHandle(RE::ContainerMenu::GetTargetRefHandle());
        const auto* actor = target ? target->As<RE::Actor>() : nullptr;
        if (!actor || actor->IsDead()) {
            return "ContainerMenu";
        }
        switch (RE::ContainerMenu::GetContainerMode()) {
        case RE::ContainerMenu::ContainerMode::kNPCMode:
            return "ContainerMenu.Follower";
        case RE::ContainerMenu::ContainerMode::kPickpocket:
            return "ContainerMenu.Pickpocket";
        default:
            return {};
        }
    }

    // The keys the panel offers, as SceneKey gives every other menu its own name
    bool IsDressable(const std::string& a_key) {
        static const std::unordered_set<std::string> keys{
            "InventoryMenu", "MagicMenu", "BarterMenu", "CraftingMenu", "GridInventoryMenu",
            "ContainerMenu", "ContainerMenu.Follower", "ContainerMenu.Pickpocket", "GiftMenu"
        };
        return keys.contains(a_key);
    }

    // The space in effect for a menu, by its key, as one can opt out of it. The
    // chosen one outside menus, dressed by the key
    int EffectiveSpace(const Settings& a_cfg, const std::string& a_key) {
        if (a_key.empty()) {
            return a_cfg.declutterModeIni;
        }
        return a_cfg.declutterModeIni != 0 && !a_cfg.MenuWantsSpace(a_key) ? 0 : a_cfg.declutterModeIni;
    }

    // The settings the sweep reads once per arm, so a change sweeps again
    std::uint32_t SweepSignature(const Settings& a_cfg) {
        return static_cast<std::uint32_t>(a_cfg.voidEngine) | static_cast<std::uint32_t>(a_cfg.cutCellLights) << 1 |
               static_cast<std::uint32_t>(a_cfg.hideLightRefs) << 2 |
               static_cast<std::uint32_t>(a_cfg.soloHideRadius) << 3;
    }

    bool Scene::DressedMenuOpen() {
        const auto& cfg = Settings::GetSingleton();
        std::scoped_lock lock{ menuLock_ };
        return std::any_of(openMenus_.begin(), openMenus_.end(),
                           [&](const auto& a_menu) { return cfg.IsBubbleMenu(a_menu.second); });
    }

    // SPII showing the player, or a follower in their place. Not a merchant, as
    // their shop is the scene, so Apparel Preview alone is dressed in barter. Not
    // a pickpocket in a live menu (Skyrim Souls), as the one robbed walks on and
    // the player follows, off the stage and with their controls held
    bool Scene::Wanted() {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !(FUCK::IsCameraSubject(player) || Declutter::ShownOther())) {
            return false;
        }
        return CurrentKey() != "ContainerMenu.Pickpocket" || WorldStopped();
    }

    // The game's pause, or a scene menu that will pause it, as the open event can
    // land before the engine counts the menu's pause.
    bool Scene::WorldStopped() {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return false;
        }
        if (ui->GameIsPaused()) {
            return true;
        }
        std::scoped_lock lock{ menuLock_ };
        for (const auto& [name, key] : openMenus_) {
            if (const auto menu = ui->GetMenu(name); menu && menu->PausesGame()) {
                return true;
            }
        }
        return false;
    }

    float Scene::StepClock() {
        const auto  now = QpcNow();
        const float dt = lastQpc_ == 0 ? 0.0f : QpcSeconds(lastQpc_, now);
        lastQpc_ = now;
        return std::clamp(dt, 0.0f, Settings::GetSingleton().maxDeltaTime);
    }

    void Scene::OnMenu(std::string_view a_name, bool a_opening) {
        if (a_name == RE::RaceSexMenu::MENU_NAME) {
            raceMenuOpen = a_opening;
        }
        auto& cfg = Settings::GetSingleton();
        if (a_opening) {
            const auto key = SceneKey(a_name);
            if (!IsDressable(key)) {
                return;
            }
            {
                std::scoped_lock lock{ menuLock_ };
                openMenus_.insert_or_assign(std::string{ a_name }, key);
                currentMenu_ = a_name;
            }
            if (!cfg.IsBubbleMenu(key)) {
                return;
            }
            if (armed.load()) {
                // A menu switch, so the scene stays up and the sky mode the close
                // edge handed back is parked again.
                exiting_ = false;
                if (cfg.declutterMode != 0 && cfg.CellLightAllowed()) {
                    StudioLight::ReparkSkyMode();
                }
            } else if (cfg.enabled && Wanted()) {
                // Built here rather than on the next frame when SPII is already
                // presenting, as a warm occluder covers the world before the menu's
                // first frame renders.
                Arm();
            }
            return;
        }

        // By what was counted at the open, as a container's mode and target are
        // gone by its close.
        bool last = false;
        {
            std::scoped_lock lock{ menuLock_ };
            if (openMenus_.erase(std::string{ a_name }) == 0) {
                return;
            }
            last = std::none_of(openMenus_.begin(), openMenus_.end(),
                                [&](const auto& a_menu) { return cfg.IsBubbleMenu(a_menu.second); });
            if (openMenus_.empty()) {
                currentMenu_.clear();
            } else if (currentMenu_ == a_name) {
                currentMenu_ = openMenus_.begin()->first;
            }
        }
        // Not when dressed by the key, which carries on once the menus are down
        if (last && armed.load() && !byKey.load()) {
            BeginExit();
        }
    }

    // The scene going down, as the last dressed menu closes or the key is pressed
    // again. The sky mode goes back now, so weather audio survives the unpaused
    // frames of the exit.
    void Scene::BeginExit() {
        const auto& cfg = Settings::GetSingleton();
        StudioLight::RestoreSkyModeEarly();
        if (cfg.sleekExit && cfg.IsVoidFamily() && cfg.exitHoldSeconds <= 0.0f) {
            Disarm();
            return;
        }
        exiting_ = true;
        exitQpc_ = QpcNow();
        if (!cfg.sleekExit && cfg.transitionOutSeconds > 0.0f) {
            Transition::SetTarget(0.0f);
        }
    }

    // Outside menus only, as within one the menu decides. Pressing it as the
    // scene goes down brings it back
    void Scene::ToggleByKey() {
        auto* ui = RE::UI::GetSingleton();
        if (!Settings::GetSingleton().enabled || (ui && ui->GameIsPaused()) || DressedMenuOpen()) {
            return;
        }
        const bool on = !byKey.load();
        byKey = on;
        spdlog::info("studio: {} by the hotkey.", on ? "dressed" : "undressed");
    }

    // A session began or changed who it shows mid-menu (SPII's Apparel Preview
    // swapping the merchant and the player), so the scene follows at once. The
    // frame driver runs before the camera's update, so waiting for it shows
    // a frame of the old scene over the new shot.
    void Scene::OnCamera() {
        if (!Settings::GetSingleton().enabled || !DressedMenuOpen() || exiting_) {
            return;
        }
        if (Wanted()) {
            if (!armed.load()) {
                Arm();
                Tick(0.0f);
            }
        } else if (armed.load()) {
            Disarm();
        }
    }

    void Scene::Arm() {
        auto& cfg = Settings::GetSingleton();
        const auto menu = CurrentMenu();
        cfg.declutterMode = EffectiveSpace(cfg, CurrentKey());
        if (cfg.declutterMode != 0) {
            if (cfg.CellLightAllowed()) {
                StudioLight::ReparkSkyMode();
            }
            // A warm occluder blocks the world in the same frame, so the cull can
            // go now. A cold one lags a frame, so the cull waits for the second
            // tick and a frame of the real world shows instead of the blue void.
            if (cfg.IsVoidFamily()) {
                Backdrop::Warm();
                if (Backdrop::OccluderShow()) {
                    Declutter::Refresh();
                }
            } else {
                Declutter::Refresh();
            }
        }
        armed = true;
        exiting_ = false;
        applyOwed_ = true;
        armedTicks_ = 0;
        appliedRevision_ = cfg.revision;
        appliedMode_ = cfg.declutterMode;
        appliedSweep_ = SweepSignature(cfg);
        const std::string_view where = menu.empty() ? std::string_view{ "the world" } : std::string_view{ menu };
        spdlog::info("studio: up in {} (space {}).", where, cfg.declutterMode);
    }

    void Scene::Tick(float a_dt) {
        auto& cfg = Settings::GetSingleton();
        if (applyOwed_) {
            // Snapped to full, as fading in from nothing draws the opaque shell a
            // beat before the additive dome over it.
            applyOwed_ = false;
            Transition::Snap(1.0f);
            StudioLight::Apply();
            StudioRig::Apply();
            Backdrop::Apply();
        }
        ++armedTicks_;

        // Sky::Update repaints the sun in the unpaused frames of a switch, so it
        // is held down every tick rather than parked once.
        StudioLight::SyncExteriorSun();

        // Tick 2 is the deferred first cull of a cold occluder, then about four a
        // second, as the camera can move the occluder's corridor.
        if (armedTicks_ >= 2 && (armedTicks_ - 2) % 15 == 0) {
            Declutter::Refresh();
        }

        // A save mid-menu: the space for this menu again, a fresh sweep when it
        // or the sweep's settings changed, as the periodic one only adds hides,
        // and the cell light on or off
        if (cfg.revision != appliedRevision_) {
            appliedRevision_ = cfg.revision;
            cfg.declutterMode = EffectiveSpace(cfg, CurrentKey());
            if (cfg.declutterMode != appliedMode_ || SweepSignature(cfg) != appliedSweep_) {
                appliedMode_ = cfg.declutterMode;
                appliedSweep_ = SweepSignature(cfg);
                Declutter::RestoreAll();
                if (cfg.declutterMode != 0) {
                    Declutter::Refresh();
                }
            }
            if (cfg.CellLightAllowed()) {
                StudioLight::Apply();
            } else {
                StudioLight::Restore();
            }
            StudioLight::LiveRefresh();
        }

        Transition::SetTarget(1.0f);
        Transition::Tick(a_dt);
        StudioRig::Tick();
        Backdrop::Tick();
    }

    void Scene::Disarm() {
        auto& cfg = Settings::GetSingleton();
        Transition::Snap(0.0f);
        Declutter::RestoreAll();
        Backdrop::Remove();
        Backdrop::OccluderHide();  // resident and warm for the next open
        StudioRig::Remove();
        StudioLight::Restore();
        ReleaseControls();
        cfg.declutterMode = cfg.declutterModeIni;
        armed = false;
        exiting_ = false;
        applyOwed_ = false;
        spdlog::info("studio: down.");
    }

    // Under Skyrim Souls the world runs on under the menu, so the player's
    // controls are held instead and the scene comes up as in a paused one. Each
    // frame, as another mod can give a control back.
    // Not sneaking or fighting, as taking those stands the player up and
    // sheathes their weapons
    constexpr std::array kHeldControls{
        RE::ControlMap::UEFlag::kMovement, RE::ControlMap::UEFlag::kJumping,
        RE::ControlMap::UEFlag::kActivate
    };

    void Scene::HoldControls() {
        auto* map = RE::ControlMap::GetSingleton();
        if (!map) {
            return;
        }
        // The menu takes the movement key's release, so the game would keep the
        // player running the way they were going, off the stage and out of the
        // shot. The move and autorun are cleared each frame, and the player
        // stopped as the hold starts.
        if (auto* controls = RE::PlayerControls::GetSingleton()) {
            controls->data.moveInputVec = RE::NiPoint2{};
            controls->data.autoMove = false;
        }
        if (!heldControls_) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                player->StopMoving(1.0f);
            }
        }
        for (const auto flag : kHeldControls) {
            if (map->AreControlsEnabled(flag)) {
                heldControls_.set(flag);
                map->ToggleControls(flag, false, false);
            }
        }
    }

    // Only what this held goes back, as SPII holds looking and others their own.
    void Scene::ReleaseControls() {
        if (!heldControls_) {
            return;
        }
        if (auto* map = RE::ControlMap::GetSingleton()) {
            map->ToggleControls(heldControls_.get(), true, false);
        }
        heldControls_.reset();
    }

    void Scene::OnFrame() {
        auto&       cfg = Settings::GetSingleton();
        const float dt = StepClock();

        // The strip's owed character editor open, ahead of every early return,
        // as it fires once the menus are down.
        ActionBar::Tick();

        const bool menuUp = DressedMenuOpen();

        if (!cfg.enabled) {
            byKey = false;
            if (armed.load()) {
                Disarm();
            }
            return;
        }

        // The key let go of outside menus takes the scene down as a close does
        const bool keyed = byKey.load();
        if (byKeyWas_ && !keyed && !menuUp && armed.load() && !exiting_) {
            BeginExit();
        }
        byKeyWas_ = keyed;

        if (!menuUp && !keyed) {
            if (!armed.load()) {
                Backdrop::OccluderPrewarm();
                return;
            }
            // The close gap runs unpaused and Sky::Update un-culls its branch,
            // so the culls are pinned down until the scene comes down.
            Declutter::ReassertWorldFeederCulls();
            const float held = QpcSeconds(exitQpc_, QpcNow());
            if (cfg.sleekExit || cfg.transitionOutSeconds <= 0.0f) {
                // The instant cut, held through the switch window as a fade's
                // black doesn't reliably cover the restore under ENB.
                if (held >= cfg.exitHoldSeconds) {
                    Disarm();
                }
                return;
            }
            Transition::Tick(dt);
            StudioRig::PushFade();
            Backdrop::PushFade();
            if (held < cfg.exitHoldSeconds || Transition::FadingOut()) {
                return;
            }
            Disarm();
            return;
        }

        if (menuUp && !Wanted()) {
            if (armed.load()) {
                Disarm();
            }
            return;
        }

        // Pressed again as it goes down, so the exit's undone and the sky mode
        // it handed back parked again
        if (!armed.load()) {
            Arm();
        } else if (exiting_) {
            exiting_ = false;
            if (cfg.declutterMode != 0 && cfg.CellLightAllowed()) {
                StudioLight::ReparkSkyMode();
            }
        }
        // The world running, in a live menu or dressed by the key, so the sky's
        // culls are pinned down each frame, as Sky::Update un-culls its branch.
        // The controls only in a menu, as outside one the player's free to move
        const bool running = !WorldStopped();
        if (running) {
            Declutter::ReassertWorldFeederCulls();
        }
        if (running && menuUp) {
            HoldControls();
        } else {
            ReleaseControls();
        }
        Tick(dt);
    }

    void Scene::ForceReset() {
        {
            std::scoped_lock lock{ menuLock_ };
            openMenus_.clear();
            currentMenu_.clear();
        }
        auto& cfg = Settings::GetSingleton();
        byKey = false;
        byKeyWas_ = false;
        Transition::Snap(0.0f);
        Declutter::RestoreAll();
        Backdrop::Remove();
        Backdrop::OccluderDrop();  // its parent dies with the load
        StudioRig::Remove();
        ReleaseControls();
        StudioLight::Restore();
        cfg.declutterMode = cfg.declutterModeIni;
        armed = false;
        raceMenuOpen = false;
        exiting_ = false;
        applyOwed_ = false;
        lastQpc_ = 0;
    }
}

namespace MTB::Studio {
    void Register() {
        static FUCK::MenuEventListener listener{ [](const char* a_name, bool a_opening) {
            if (a_name) {
                Scene::Get().OnMenu(a_name, a_opening);
            }
        } };
        // Not on an end, as a client starting over ends then begins at once, and
        // the menu's close takes the scene down
        static FUCK::CameraEventListener camera{ [](FUCK::CameraEvent a_event, const char* a_context) {
            ActionBar::OnCameraEvent(a_event, a_context);
            if (a_event != FUCK::CameraEvent::kEnded) {
                Scene::Get().OnCamera();
            }
        } };
    }

    void InstallHook() {
        // The site comes from VersionCheck rather than a fixed offset, as builds
        // other than the hand-measured two find it by the call's target.
        const auto callOffset = VersionCheck::DispatchCallOffset();
        if (callOffset == 0) {
            spdlog::error("No player-dispatch call inside Main::Update on this runtime, "
                          "so the frame driver isn't installed.");
            return;
        }
        REL::Relocation<std::uintptr_t> site{ Offsets::MainUpdate, callOffset };
        // Another mod may have patched the site since VersionCheck read it, so the
        // byte is read again at the write.
        if (const auto byte = *reinterpret_cast<std::uint8_t*>(site.address()); byte != 0xE8) {
            spdlog::error("Main::Update+0x{:X} is 0x{:02X}, not a call, so another mod "
                          "patched it and the frame driver isn't installed.",
                          callOffset, byte);
            return;
        }
        auto& trampoline = SKSE::GetTrampoline();
        PlayerDispatchHook::func = trampoline.write_call<5>(
            site.address(), reinterpret_cast<std::uintptr_t>(&PlayerDispatchHook::thunk));
        spdlog::info("Frame driver installed at Main::Update+0x{:X}.", callOffset);

        REL::Relocation<std::uintptr_t> playerVtbl{ RE::VTABLE_PlayerCharacter[0] };
        Is3rdPersonVisibleHook::func = playerVtbl.write_vfunc(0x71, Is3rdPersonVisibleHook::thunk);
    }

    void ForceReset() {
        ActionBar::ResetEditorLaunch();
        Scene::Get().ForceReset();
    }

    bool Active() { return Scene::Get().armed.load(); }
    bool DressedByKey() { return Scene::Get().byKey.load(); }
    void ToggleByKey() { Scene::Get().ToggleByKey(); }
    bool MenuOpen() { return Scene::Get().AnyMenuOpen(); }
    bool RaceMenuOpen() { return Scene::Get().raceMenuOpen.load(); }
    std::string CurrentMenu() { return Scene::Get().CurrentMenu(); }
}
