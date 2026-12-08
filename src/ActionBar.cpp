#include "PCH.h"

#include "ActionBar.h"

#include "Offsets.h"
#include "RigLampPolicy.h"
#include "Settings.h"
#include "SettingsUI.h"
#include "Studio.h"
#include "StudioRig.h"
#include "VersionCheck.h"

#include "FUCK/FUCK_Camera.h"
#include "FUCK/IconsFontAwesome6.h"

#include <atomic>
#include <chrono>

namespace MTB::ActionBar {
    namespace {
        constexpr const char* kLightsId = "MenuStudio.StudioLights";
        constexpr const char* kRaceMenuId = "MenuStudio.RaceMenu";
        constexpr std::string_view kFittingRoomId = "FittingRoom.Open";
        using Clock = std::chrono::steady_clock;

        // The editor's close fade and the host's return tween can both run after a tile click.
        constexpr auto kFittingRoomHandoff = std::chrono::milliseconds(350);
        std::atomic<Clock::duration::rep> g_hostMovieUntil{ 0 };
        constexpr const char* kDefaultGlyph = ICON_FA_PUZZLE_PIECE;
        constexpr ImVec4      kLampLit{ 0.87f, 0.72f, 0.35f, 1.0f };
        constexpr ImVec4      kMeterFill{ 0.62f, 0.48f, 0.88f, 0.85f };
        constexpr float       kSettingsScale = 0.85f;

        enum class Lamp { kNone, kOff, kLit };

        struct Entry {
            std::string              id;
            std::string              label;
            std::string              iconPath;
            std::string              glyph;
            bool                     gameIcon = false;  // drawn by FUCK's game-icons font, whose codes overlap Font Awesome's
            Callback                 onClick = nullptr;
            FUCK::Image              icon;  // loaded on first draw
            bool                     iconTried = false;
            std::vector<std::string> menus;  // empty for every menu
            bool                     hidden = false;  // the owner's hide
            bool                     disabled = false;
            std::string              disabledReason;
            std::string              hint;  // the tooltip in place of the label
            Lamp                     lamp = Lamp::kNone;
            float                    meter = -1.0f;  // 0 to 1, negative for none
            float                    width = 0.0f;  // as last drawn, which places the row
            ImVec2                   drawnMin{};
            ImVec2                   drawnMax{};
            Clock::rep               drawnAt = 0;
        };

        std::vector<Entry> g_entries;  // strip order, which is registration order

        // Last frame's window, for passing input through when the cursor's elsewhere
        ImVec2 g_lastPos{};
        ImVec2 g_lastSize{};

        // The strip's top-right corner, which stays put as buttons come and go
        ImVec2 g_corner{};
        bool   g_settingsOpen = false;  // the settings popup, as last drawn

        [[nodiscard]] std::vector<Entry>::iterator Find(const char* a_id) {
            return std::find_if(g_entries.begin(), g_entries.end(),
                                [a_id](const Entry& e) { return e.id == a_id; });
        }

        [[nodiscard]] bool ShowsIn(const Entry& a_e, const std::string& a_menu) {
            return a_e.menus.empty() ||
                   std::find(a_e.menus.begin(), a_e.menus.end(), a_menu) != a_e.menus.end();
        }

        [[nodiscard]] std::vector<std::string> SplitMenus(const char* a_csv) {
            std::vector<std::string> out;
            if (!a_csv) {
                return out;
            }
            std::string cur;
            const auto  flush = [&] {
                const auto first = cur.find_first_not_of(" \t");
                if (first != std::string::npos) {
                    const auto last = cur.find_last_not_of(" \t");
                    out.push_back(cur.substr(first, last - first + 1));
                }
                cur.clear();
            };
            for (const char* p = a_csv; *p; ++p) {
                if (*p == ',') {
                    flush();
                } else {
                    cur.push_back(*p);
                }
            }
            flush();
            return out;
        }

        [[nodiscard]] bool WouldDraw(const Entry& a_e, const std::string& a_menu) {
            return !a_e.hidden && !Settings::GetSingleton().IsActionHidden(a_e.id) &&
                   ShowsIn(a_e, a_menu);
        }

        // The row's width from each tile's own, so it's right the frame a tile
        // appears, rather than a frame late from the window's size
        // Room for the black half of a button's border, which FUCK draws outward
        [[nodiscard]] float RingRoom() { return FUCK::Scale(3.0f); }

        // Room after the last tile, so the row's end lines up with RaceMenu Enhancer's buttons below it
        [[nodiscard]] float EndRoom() { return FUCK::Scale(16.0f); }

        [[nodiscard]] float RowWidth(float a_gap) {
            if (Studio::RaceMenuOpen()) {
                return 0.0f;
            }
            // A tile not drawn yet is taken as wide as one that has been, as
            // they're all square icons
            float known = 0.0f;
            for (const auto& e : g_entries) {
                known = std::max(known, e.width);
            }
            const float fallback = known > 0.0f ? known : FUCK::GetFrameHeight();

            const auto menu = Studio::CurrentMenu();
            float      width = 0.0f;
            int        tiles = 0;
            for (const auto& e : g_entries) {
                if (WouldDraw(e, menu)) {
                    width += e.width > 0.0f ? e.width : fallback;
                    ++tiles;
                }
            }
            return tiles > 0 ? width + (tiles - 1) * a_gap : 0.0f;
        }

        void EnsureIcon(Entry& a_e) {
            if (a_e.iconTried || a_e.iconPath.empty()) {
                return;
            }
            a_e.iconTried = true;
            a_e.icon = FUCK::Image{ a_e.iconPath.c_str() };
            if (!a_e.icon.IsLoaded()) {
                spdlog::warn("action bar: '{}' icon '{}' didn't load, so it shows a glyph.", a_e.id,
                             a_e.iconPath);
            }
        }

        void ToggleLights() { StudioRig::ToggleThisSession("the strip's lightbulb"); }

        void OpenSettings() { FUCK::OpenPopup(SettingsUI::kPopupId); }

        void RefreshLightsTile() {
            const auto it = Find(kLightsId);
            if (it == g_entries.end()) {
                return;
            }
            const auto  facts = Settings::GetSingleton().RigLampFacts();
            const auto  lamp = RigLampPolicy::ChooseLamp(facts);
            const char* reason = "";
            switch (RigLampPolicy::WhyNoLamp(facts)) {
            case RigLampPolicy::Refusal::kSwitchedOff:
                reason = "$MMS_LightsOffInSettings"_T;
                break;
            case RigLampPolicy::Refusal::kNoSpace:
                reason = "$MMS_LightsNeedSpace"_T;
                break;
            case RigLampPolicy::Refusal::kNone:
                break;
            }
            it->disabled = !lamp.visible;
            it->disabledReason = reason;
            it->lamp = !lamp.visible ? Lamp::kNone : lamp.lit ? Lamp::kLit : Lamp::kOff;
            it->hint = lamp.lit ? "$MMS_ButtonLights"_T : "$MMS_ButtonLightsOff"_T;
        }

        // A square FUCK button with the entry's glyph. An image icon is drawn over
        // an invisible glyph, so it sits in the same button.
        [[nodiscard]] Callback DrawTile(Entry& a_e) {
            EnsureIcon(a_e);
            const bool        image = a_e.icon.IsLoaded();
            ImFont* const     gameIcons = a_e.gameIcon && !image ? FUCK::GetFont(FUCK::Font::kGameIcons) : nullptr;
            const bool        glyphShown = !image && (!a_e.gameIcon || gameIcons);
            const std::string label = (glyphShown ? a_e.glyph : std::string{ kDefaultGlyph }) + "##" + a_e.id;

            int colours = 0;
            if (image) {
                FUCK::PushStyleColor(ImGuiCol_Text, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
                ++colours;
            } else if (a_e.lamp == Lamp::kLit) {
                FUCK::PushStyleColor(ImGuiCol_Text, kLampLit);
                ++colours;
            } else if (a_e.lamp == Lamp::kOff) {
                FUCK::PushStyleColor(ImGuiCol_Text, FUCK::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ++colours;
            }
            if (gameIcons) {
                FUCK::PushFontScaled(gameIcons, 1.0f);
            }
            FUCK::BeginDisabled(a_e.disabled);
            const bool pressed = FUCK::Button(label.c_str());
            FUCK::EndDisabled();
            if (gameIcons) {
                FUCK::PopFont();
            }
            if (colours) {
                FUCK::PopStyleColor(colours);
            }

            const ImVec2 min = FUCK::GetItemRectMin();
            const ImVec2 max = FUCK::GetItemRectMax();
            const float  side = max.y - min.y;
            a_e.width = max.x - min.x;
            a_e.drawnMin = min;
            a_e.drawnMax = max;
            a_e.drawnAt = Clock::now().time_since_epoch().count();

            if (image) {
                const ImVec2 cursor = FUCK::GetCursorScreenPos();
                const float  size = std::floor(side * 0.6f);
                FUCK::SetCursorScreenPos(ImVec2{ std::floor(min.x + (max.x - min.x - size) * 0.5f),
                                                 std::floor(min.y + (side - size) * 0.5f) });
                FUCK::DrawImage(a_e.icon.GetID(), ImVec2{ size, size }, ImVec2{ 0.0f, 0.0f },
                                ImVec2{ 1.0f, 1.0f },
                                ImVec4{ 1.0f, 1.0f, 1.0f, a_e.disabled ? 0.4f : 1.0f });
                FUCK::SetCursorScreenPos(cursor);
            }

            // A charge along the button's foot, so the glyph stays clear
            if (a_e.meter >= 0.0f) {
                const float inset = std::max(2.0f, std::floor(side * 0.12f));
                const float height = std::max(2.0f, std::floor(side * 0.08f));
                const float width = (max.x - min.x - inset * 2.0f) * a_e.meter;
                if (width >= 1.0f) {
                    FUCK::DrawRectFilled(ImVec2{ min.x + inset, max.y - inset - height },
                                         ImVec2{ min.x + inset + width, max.y - inset }, kMeterFill);
                }
            }

            const std::string& tip = a_e.disabled && !a_e.disabledReason.empty() ? a_e.disabledReason
                                     : !a_e.hint.empty()                          ? a_e.hint
                                                                                  : a_e.label;
            FUCK::SetTooltip(tip.c_str());

            return pressed && !a_e.disabled ? a_e.onClick : nullptr;
        }

        void DrawBar() {
            const bool inEditor = Studio::RaceMenuOpen();  // no tiles, though the window still draws
            const auto menu = Studio::CurrentMenu();

            RefreshLightsTile();

            // Placed by hand along one row, as each tile is one button, in from the
            // window's edges by the black ring of a button's border, which reaches
            // outward and would be clipped there
            const float  ring = RingRoom();
            const ImVec2 row = FUCK::GetCursorScreenPos() + ImVec2{ ring, ring };
            const float  gap = FUCK::Scale(6.0f);
            float        x = row.x;
            ImVec2       extent = row;
            Callback     fired = nullptr;
            const char*  firedId = nullptr;
            for (auto& e : g_entries) {
                if (inEditor || !WouldDraw(e, menu)) {
                    continue;
                }
                FUCK::SetCursorScreenPos(ImVec2{ x, row.y });
                if (const Callback hit = DrawTile(e); hit && !fired) {
                    fired = hit;
                    firedId = e.id.c_str();
                }
                x += e.width + gap;
                const ImVec2 itemMax = FUCK::GetItemRectMax();
                extent = ImVec2{ std::max(extent.x, itemMax.x), std::max(extent.y, itemMax.y) };
            }
            // The ring's room on the far sides too, and room after the last tile,
            // then an item after the last cursor move, or ImGui reports the window
            FUCK::SetCursorScreenPos(extent);
            FUCK::Dummy(ImVec2{ ring + EndRoom(), ring });

            // After the strip has drawn, so a callback may unregister itself
            if (fired) {
                spdlog::info("action bar: '{}' clicked.", firedId);
                if (std::string_view{ firedId } == kFittingRoomId) {
                    g_hostMovieUntil.store((Clock::now() + kFittingRoomHandoff).time_since_epoch().count(),
                                           std::memory_order_relaxed);
                }
                fired();
            }

            // A popup rather than a window, as OpenPopup and BeginPopup must meet
            // in this window. Under the strip, right edges aligned, and scaled
            // down as RACE's windows are.
            const float pad = FUCK::Scale(12.0f);
            const float below = FUCK::Scale(6.0f);
            FUCK::PushScale(kSettingsScale);
            FUCK::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ pad, pad });
            // From the fixed corner, as last frame's size is a button off while
            // the row changes. A set size, so it scrolls with the bar at its edge.
            FUCK::SetNextWindowPos(ImVec2{ g_corner.x, g_corner.y + g_lastSize.y + below }, ImGuiCond_Always,
                                   ImVec2{ 1.0f, 0.0f });
            FUCK::SetNextWindowSize(ImVec2{ SettingsUI::PanelWidth(), FUCK::GetTextLineHeight() * 26.0f },
                                    ImGuiCond_Always);
            const bool settingsOpen = FUCK::BeginPopup(SettingsUI::kPopupId);
            g_settingsOpen = settingsOpen;
            FUCK::PopStyleVar();
            if (settingsOpen) {
                SettingsUI::DrawPanelBody();
                FUCK::EndPopup();
            }
            FUCK::PopScale();
        }

        class BarWindow : public FUCK::IWindow {
        public:
            const char* Id() const override { return "MS_ActionBar"; }
            const char* Title() const override { return "$MMS_Title"_T; }

            // In any menu the scene could dress, ticked or not, so its settings stay
            // in reach. Only the buttons setting and Enable hide it. Not outside
            // menus with the scene dressed by the key, as there's no cursor there
            bool IsOpen() const override {
                const auto& cfg = Settings::GetSingleton();
                const bool  open = cfg.enabled && cfg.actionBar && !g_entries.empty() &&
                                  (Studio::MenuOpen() || (Studio::Active() && !Studio::DressedByKey()));
                if (!open) {
                    g_settingsOpen = false;  // not drawn, so it can't be up
                }
                return open;
            }
            void SetOpen(bool) override {}

            // The screen's top-right corner, as RaceMenu Enhancer's buttons are, so
            // on ultrawide it stays at the edge rather than in from it with the
            // 1280x720 stage. The row grows left from there, sized from the tile
            // count so it doesn't jump a frame as one appears.
            void Draw() override {
                const ImVec2 padding = FUCK::GetCursorPos();
                const float  width = RowWidth(FUCK::Scale(6.0f)) + 2.0f * RingRoom() + EndRoom();
                const float  margin = FUCK::Scale(12.0f);
                g_corner = ImVec2{ FUCK::GetDisplaySize().x - margin, margin };
                FUCK::SetWindowPos(ImVec2{ std::max(0.0f, g_corner.x - width - padding.x * 2.0f), g_corner.y },
                                   ImGuiCond_Always);
                DrawBar();
                g_lastPos = FUCK::GetWindowPos();
                g_lastSize = FUCK::GetWindowSize();
            }

            // Input goes to the game unless the cursor's on the strip, a button's
            // held, or the settings popup's up
            FUCK::WindowFlags GetFlags() const override {
                // Not by FUCK's UI scale, as it's laid out on the menu's own
                auto flags = FUCK::WindowFlags::kNoDecoration | FUCK::WindowFlags::kNoBackground |
                             FUCK::WindowFlags::kAutoResize | FUCK::WindowFlags::kNoResize |
                             FUCK::WindowFlags::kCustomPosition | FUCK::WindowFlags::kNoMove |
                             FUCK::WindowFlags::kIgnoreUserScale;
                // Holding input here pauses the Scaleform movie, even after the tile's click.
                if (Clock::now().time_since_epoch().count() < g_hostMovieUntil.load(std::memory_order_relaxed)) {
                    return flags | FUCK::WindowFlags::kPassInputToGame;
                }
                const ImVec2 mouse = FUCK::GetMousePos();
                const bool   over = mouse.x >= g_lastPos.x && mouse.x <= g_lastPos.x + g_lastSize.x &&
                                  mouse.y >= g_lastPos.y && mouse.y <= g_lastPos.y + g_lastSize.y;
                if (!over && !FUCK::IsAnyItemActive() &&
                    !FUCK::IsPopupOpen(nullptr, FUCK::PopupFlags::kAnyPopup)) {
                    flags = flags | FUCK::WindowFlags::kPassInputToGame;
                }
                return flags;
            }
        };

        BarWindow g_window;

        // The character editor, as the console's showracemenu opens it, which is
        // just UIMessageQueue::AddMessage(raceSexMenu, kShow). Not through
        // Script::CompileAndRun, whose AE id is missing from 1.6.1170. The click
        // is on FUCK's draw pass, so a task takes it to the main thread, and the
        // editor can't open over the inventory. Close the menus and wait for
        // SPII's camera and the game's own transition to settle.
        bool          g_editorOpenPending = false;
        std::uint32_t g_editorOpenFrames = 0;
        std::uint32_t g_editorSettleFrames = 0;
        constexpr unsigned kInventoryCamera = 1u << 0;
        constexpr unsigned kFittingRoomCamera = 1u << 1;
        std::atomic_uint g_launchCameras{ 0 };
        std::atomic_bool g_launchCameraChanged{ false };

        // A few frames, as another mod's close handler can restore a frame later,
        // and a cap so it can't wait forever
        constexpr std::uint32_t kEditorSettleFrames = 3;
        constexpr std::uint32_t kEditorWaitCap = 90;

    }

    bool ShowRaceMenuNGEnabled() {
        // Once, as SKSE's plugins are all loaded before anything here runs. Its
        // own ini can turn it off, for when it conflicts with another mod
        static const bool enabled = [] {
            if (!::GetModuleHandleW(L"ShowRaceMenu-NG.dll")) {
                return false;
            }
            CSimpleIniA ini;
            ini.SetUnicode();
            const bool read = ini.LoadFile("Data\\SKSE\\Plugins\\ShowRaceMenu-NG.ini") >= 0;
            const bool on = !read || ini.GetBoolValue("General", "bEnabled", true);
            spdlog::info("action bar: ShowRaceMenu NG is {}, so the character editor button opens the {} editor",
                         on ? "on" : "loaded but switched off", on ? "full" : "chosen");
            return on;
        }();
        return enabled;
    }

    void OpenRaceMenu() {
        if (!VersionCheck::IdOk(Offsets::UIMessageQueueAddMessage)) {
            spdlog::warn("action bar: UIMessageQueue::AddMessage isn't in this runtime's "
                         "Address Library, so the character editor button does nothing.");
            return;
        }
        auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        tasks->AddTask([] {
            auto* queue = RE::UIMessageQueue::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            if (!queue || !ui || g_editorOpenPending || ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
                return;
            }
            if (const auto menu = Studio::CurrentMenu(); !menu.empty()) {
                queue->AddMessage(menu, RE::UI_MESSAGE_TYPE::kForceHide, nullptr);
            }
            g_editorOpenPending = true;
            g_editorOpenFrames = 0;
            g_editorSettleFrames = 0;
            // The tween menu too, as the inventory opened from I sits in it, and
            // left open it holds the HUD, the cursor and the camera all session
            if (ui->IsMenuOpen(RE::TweenMenu::MENU_NAME)) {
                queue->AddMessage(RE::TweenMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kForceHide, nullptr);
            }
        });
    }

    namespace {
        [[nodiscard]] bool BackInGameplay() {
            auto* ui = RE::UI::GetSingleton();
            return ui && !Studio::MenuOpen() && !ui->GameIsPaused() &&
                   !ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) && !ui->IsMenuOpen(RE::TweenMenu::MENU_NAME) &&
                   !ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) && !ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) &&
                   !ui->IsMenuOpen(RE::MagicMenu::MENU_NAME) && !ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME);
        }

        [[nodiscard]] bool GameplayCameraReady() {
            const auto* camera = RE::PlayerCamera::GetSingleton();
            return camera && camera->currentState &&
                   camera->currentState->id != RE::CameraState::kTween &&
                   camera->currentState->id != RE::CameraState::kPCTransition;
        }

        void FireEditorOpen() {
            auto* queue = RE::UIMessageQueue::GetSingleton();
            auto* strings = RE::InterfaceStrings::GetSingleton();
            if (!queue || !strings) {
                return;
            }
            // Limited, as the face sculptor is, so a change of race or sex can't
            // reset the character from an inventory button, unless the player
            // asked for the full editor or ShowRaceMenu NG keeps their stats
            if (!Settings::GetSingleton().fullRaceMenu && !ShowRaceMenuNGEnabled() &&
                VersionCheck::IdOk(Offsets::RaceMenuLimitedFlag)) {
                REL::Relocation<std::uint8_t*> flag{ Offsets::RaceMenuLimitedFlag };
                *flag.get() = 1;
            }
            queue->AddMessage(strings->raceSexMenu, RE::UI_MESSAGE_TYPE::kShow, nullptr);
        }
    }

    void OnCameraEvent(FUCK::CameraEvent a_event, const char* a_context) {
        if (!a_context) {
            return;
        }
        unsigned camera = 0;
        if (_stricmp(a_context, "ShowPlayerInInventory") == 0 || _stricmp(a_context, "Show Player In Inventory") == 0) {
            camera = kInventoryCamera;
        } else if (_stricmp(a_context, "Fitting Room") == 0) {
            camera = kFittingRoomCamera;
        }
        if (camera == 0) {
            return;
        }
        if (a_event == FUCK::CameraEvent::kBegan) {
            g_launchCameras.fetch_or(camera);
            g_launchCameraChanged.store(true);
        } else if (a_event == FUCK::CameraEvent::kEnded) {
            g_launchCameras.fetch_and(~camera);
            g_launchCameraChanged.store(true);
        }
    }

    void ResetEditorLaunch() {
        g_editorOpenPending = false;
        g_launchCameras.store(0);
        g_launchCameraChanged.store(false);
    }

    void Tick() {
        if (!g_editorOpenPending) {
            return;
        }
        ++g_editorOpenFrames;
        // Wait for both clients to release the camera, then allow time for SPII to restore its FOV and player facing.
        // Restart the count even if a session began and ended between ticks.
        if (g_launchCameraChanged.exchange(false) || g_launchCameras.load() != 0 ||
            !BackInGameplay() || !GameplayCameraReady()) {
            g_editorSettleFrames = 0;
        } else if (++g_editorSettleFrames > kEditorSettleFrames) {
            g_editorOpenPending = false;
            FireEditorOpen();
            return;
        }
        if (g_editorOpenFrames >= kEditorWaitCap) {
            g_editorOpenPending = false;
            const auto cameras = g_launchCameras.load();
            spdlog::warn("action bar: character editor launch cancelled after {} frames (SPII camera: {}, Fitting Room camera: {}).",
                         g_editorOpenFrames, (cameras & kInventoryCamera) != 0, (cameras & kFittingRoomCamera) != 0);
        }
    }

    bool Register(const char* a_id, const char* a_label, const char* a_iconPath, Callback a_onClick) {
        if (!a_id || !*a_id || !a_onClick) {
            spdlog::warn("action bar: refused a button with no id or callback.");
            return false;
        }
        const std::string label = a_label && *a_label ? a_label : a_id;
        // A dot or slash is an image path from Data, "gi:" then a glyph is a
        // game-icons one, and anything else short a Font Awesome glyph
        std::string       icon = a_iconPath ? a_iconPath : "";
        const bool        gameIcon = icon.starts_with("gi:");
        if (gameIcon) {
            icon.erase(0, 3);
        }
        const bool        isPath = !gameIcon && icon.find_first_of("./\\") != std::string::npos;
        const std::string imagePath = isPath ? icon : "";
        const std::string glyph = !icon.empty() && !isPath ? icon : kDefaultGlyph;

        if (const auto it = Find(a_id); it != g_entries.end()) {
            it->label = label;
            it->glyph = glyph;
            it->gameIcon = gameIcon;
            if (imagePath != it->iconPath) {
                it->iconPath = imagePath;
                it->icon.Reset();
                it->iconTried = false;
            }
            it->onClick = a_onClick;
            return true;
        }
        Entry e;
        e.id = a_id;
        e.label = label;
        e.iconPath = imagePath;
        e.glyph = glyph;
        e.gameIcon = gameIcon;
        e.onClick = a_onClick;
        g_entries.push_back(std::move(e));
        spdlog::info("action bar: '{}' registered, with {}.", a_id,
                     gameIcon ? "a game-icons glyph" : isPath ? "an image" : "a glyph");
        return true;
    }

    bool SetMenus(const char* a_id, const char* a_menus) {
        if (!a_id || !*a_id) {
            return false;
        }
        const auto it = Find(a_id);
        if (it == g_entries.end()) {
            return false;
        }
        it->menus = SplitMenus(a_menus);
        return true;
    }

    bool SetVisible(const char* a_id, bool a_visible) {
        if (!a_id || !*a_id) {
            return false;
        }
        const auto it = Find(a_id);
        if (it == g_entries.end()) {
            return false;
        }
        it->hidden = !a_visible;
        return true;
    }

    bool SetMeter(const char* a_id, float a_fraction) {
        if (!a_id || !*a_id) {
            return false;
        }
        const auto it = Find(a_id);
        if (it == g_entries.end()) {
            return false;
        }
        it->meter = a_fraction < 0.0f ? -1.0f : std::clamp(a_fraction, 0.0f, 1.0f);
        return true;
    }

    bool SetEnabled(const char* a_id, bool a_enabled, const char* a_reason) {
        if (!a_id || !*a_id) {
            return false;
        }
        const auto it = Find(a_id);
        if (it == g_entries.end()) {
            return false;
        }
        it->disabled = !a_enabled;
        it->disabledReason = a_reason ? a_reason : "";
        return true;
    }

    bool Unregister(const char* a_id) {
        if (!a_id || !*a_id) {
            return false;
        }
        const auto it = Find(a_id);
        if (it == g_entries.end()) {
            return false;
        }
        g_entries.erase(it);
        return true;
    }

    std::size_t Count() { return g_entries.size(); }

    bool SettingsOpen() { return g_settingsOpen; }

    bool DrawnRect(const char* a_id, ImVec2& a_min, ImVec2& a_max) {
        const auto it = a_id ? Find(a_id) : g_entries.end();
        if (it == g_entries.end() ||
            Clock::now() - Clock::time_point{ Clock::duration{ it->drawnAt } } > std::chrono::milliseconds(250)) {
            return false;
        }
        a_min = it->drawnMin;
        a_max = it->drawnMax;
        return true;
    }

    std::vector<Info> Snapshot() {
        std::vector<Info> out;
        out.reserve(g_entries.size());
        for (const auto& e : g_entries) {
            out.push_back(Info{ e.id, e.label });
        }
        return out;
    }

    void Install() {
        FUCK::RegisterWindow(&g_window);
        // First on the row, as another mod may register before Install runs, and
        // shown in the inventory only while Fitting Room's editor is open
        Register(kRaceMenuId, "$MMS_ButtonAppearance"_T, ICON_FA_USER, &OpenRaceMenu);
        SetMenus(kRaceMenuId, "InventoryMenu");
        SetVisible(kRaceMenuId, false);
        if (const auto it = Find(kRaceMenuId); it != g_entries.end()) {
            std::rotate(g_entries.begin(), it, std::next(it));
        }
        static FUCK::WindowEventListener editorWatch{ [](const char* a_plugin, const char* a_window, bool a_open) {
            if (a_plugin && a_window && std::string_view{ a_plugin } == "Fitting Room" &&
                std::string_view{ a_window } == "OutfitSlotsEditor") {
                SetVisible(kRaceMenuId, a_open);
            }
        } };
        Register("MenuStudio.Settings", "$MMS_ButtonSettings"_T, ICON_FA_GEAR, &OpenSettings);
        Register(kLightsId, "$MMS_ButtonLights"_T, ICON_FA_LIGHTBULB, &ToggleLights);
    }
}
