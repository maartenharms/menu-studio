#include "PCH.h"

#include "SettingsUI.h"

#include "ActionBar.h"
#include "BackdropImagePolicy.h"
#include "BackdropPacks.h"
#include "Settings.h"
#include "Studio.h"

#include "FUCK/FUCK_Camera.h"
#include "FUCK/FUCK_ColorPalette.h"

namespace {
    using MTB::Settings;


    std::string TitleFirst(const char* a_name) {
        std::string s = a_name ? a_name : "";
        if (!s.empty()) {
            s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
        }
        return s;
    }

    // One per tab, each with its own ID, so they open and close apart
    bool Advanced(const char* a_id) {
        return FUCK::CollapsingHeader((std::string{ "$MMS_Advanced"_T } + "###" + a_id).c_str());
    }

    // Colours picked lately, shared by every colour row and kept in the INI
    constexpr const char* kRecentKey = "sRecentColours";

    FUCK::ColorPalette& Recents() {
        static FUCK::ColorPalette recents = [] {
            FUCK::ColorPalette palette{ 8 };
            FUCK::PluginSettings{}.Load([&](CSimpleIniA& a_ini) { palette.Load(a_ini, "Lighting", kRecentKey); });
            return palette;
        }();
        return recents;
    }

    void SaveRecents() {
        FUCK::PluginSettings{}.Save([](CSimpleIniA& a_ini) { Recents().Save(a_ini, "Lighting", kRecentKey); });
    }

    // A colour, with the recent ones under it to pick from
    bool ColorRow(const char* a_label, RE::Color& a_color) {
        float rgb[3]{ a_color.red / 255.0f, a_color.green / 255.0f, a_color.blue / 255.0f };
        bool  changed = FUCK::ColorEdit3(a_label, rgb);
        if (FUCK::IsItemDeactivatedAfterEdit() && Recents().Push(rgb)) {
            SaveRecents();
        }
        if (!Recents().Empty()) {
            const auto picked = Recents().Draw("##recent", rgb);
            changed |= picked.picked;
            if (picked.changed) {
                SaveRecents();
            }
        }
        if (!changed) {
            return false;
        }
        a_color.red = static_cast<std::uint8_t>(rgb[0] * 255.0f + 0.5f);
        a_color.green = static_cast<std::uint8_t>(rgb[1] * 255.0f + 0.5f);
        a_color.blue = static_cast<std::uint8_t>(rgb[2] * 255.0f + 0.5f);
        return true;
    }

    // A combo over a list of named presets, by name
    template <class T>
    bool PresetCombo(const char* a_label, std::span<const T> a_presets, const std::string& a_current, int& a_picked) {
        std::vector<std::string> shown;
        std::vector<const char*> names;
        shown.reserve(a_presets.size());
        a_picked = -1;
        for (int i = 0; i < static_cast<int>(a_presets.size()); ++i) {
            shown.push_back(TitleFirst(a_presets[i].name));
            if (a_current == a_presets[i].name) {
                a_picked = i;
            }
        }
        for (const auto& s : shown) {
            names.push_back(s.c_str());
        }
        return FUCK::Combo(a_label, &a_picked, names.data(), static_cast<int>(names.size())) && a_picked >= 0;
    }

    // SPII's own choices, read and written through FUCK as its page does, so it
    // takes a change at once. Its INI holds only what differs from its defaults.
    constexpr const char* kSpii = "ShowPlayerInInventory";

    struct SpiiChoices {
        bool inventory = true;
        bool magic = true;
        bool crafting = true;
        bool barter = true;
        bool merchant = true;
        bool containers = true;
        bool followers = true;
        bool gifts = true;
        bool pickpocket = true;
        bool upperBody = false;
    };

    SpiiChoices g_spii;
    int         g_spiiFrames = 0;  // read again about once a second, for changes on SPII's page

    bool SpiiLoaded() {
        static const bool loaded = ::GetModuleHandleW(L"ShowPlayerInInventory.dll") != nullptr;
        return loaded;
    }

    const SpiiChoices& Spii() {
        if (g_spiiFrames-- <= 0) {
            g_spiiFrames = 60;
            FUCK::PluginSettings(kSpii).Load([](CSimpleIniA& a_ini) {
                const SpiiChoices d;
                const auto get = [&](const char* a_key, bool a_default) {
                    return a_ini.GetBoolValue("General", a_key, a_default);
                };
                g_spii.inventory = get("bShowInventory", d.inventory);
                g_spii.magic = get("bShowMagic", d.magic);
                g_spii.crafting = get("bShowCrafting", d.crafting);
                g_spii.barter = get("bShowBarter", d.barter);
                g_spii.merchant = get("bShowMerchant", d.merchant);
                g_spii.containers = get("bShowContainers", d.containers);
                g_spii.followers = get("bShowFollowers", d.followers);
                g_spii.gifts = get("bShowGifts", d.gifts);
                g_spii.pickpocket = get("bShowPickpocket", d.pickpocket);
                g_spii.upperBody = get("bUpperBody", d.upperBody);
            });
        }
        return g_spii;
    }

    void WriteSpii(const char* a_key, bool a_value) {
        FUCK::PluginSettings(kSpii).Save([&](CSimpleIniA& a_ini) { a_ini.SetBoolValue("General", a_key, a_value); });
        g_spiiFrames = 0;
    }

    // Dresses the scene outside menus, unbound to start with. Kept with FUCK's
    // keybinds, mouse and keyboard apart from the gamepad
    FUCK::ManagedHotkey g_dressKey;

    const FUCK::INI::Fields<FUCK::ManagedHotkey> kDressKeys{ "Dress", {
        { "Key",    &FUCK::ManagedHotkey::kKey  },
        { "Mod1",   &FUCK::ManagedHotkey::kMod1 },
        { "Mod2",   &FUCK::ManagedHotkey::kMod2 },
        { "GPKey",  &FUCK::ManagedHotkey::gKey  },
        { "GPMod1", &FUCK::ManagedHotkey::gMod1 },
        { "GPMod2", &FUCK::ManagedHotkey::gMod2 },
    } };

    void SaveDressKey() {
        FUCK::PluginSettings{}.SaveKeybinds([](CSimpleIniA& a_ini) { kDressKeys.Save(a_ini, g_dressKey); });
    }

    // In SPII's order. The merchant is SPII's alone, as the studio stays out of
    // his shop, so it has no Menu Studio tick and sits under barter
    struct MenuRow {
        const char* label;
        const char* msKey;  // null for SPII's alone
        const char* spiiKey;
        bool SpiiChoices::*spii;
        const char* tip = nullptr;
    };

    // Translated once, as FUCK's translations last the session
    const std::array<MenuRow, 9>& MenuRows() {
        static const std::array<MenuRow, 9> rows{ {
            { "$MMS_MenuInventory"_T, "InventoryMenu", "bShowInventory", &SpiiChoices::inventory },
            { "$MMS_MenuMagic"_T, "MagicMenu", "bShowMagic", &SpiiChoices::magic },
            { "$MMS_MenuCrafting"_T, "CraftingMenu", "bShowCrafting", &SpiiChoices::crafting },
            { "$MMS_MenuBarter"_T, "BarterMenu", "bShowBarter", &SpiiChoices::barter, "$MMS_MenuBarterTT"_T },
            { "$MMS_MenuMerchant"_T, nullptr, "bShowMerchant", &SpiiChoices::merchant, "$MMS_MenuMerchantTT"_T },
            { "$MMS_MenuContainers"_T, "ContainerMenu", "bShowContainers", &SpiiChoices::containers },
            { "$MMS_MenuFollowers"_T, "ContainerMenu.Follower", "bShowFollowers", &SpiiChoices::followers },
            { "$MMS_MenuGifts"_T, "GiftMenu", "bShowGifts", &SpiiChoices::gifts },
            { "$MMS_MenuPickpocketing"_T, "ContainerMenu.Pickpocket", "bShowPickpocket", &SpiiChoices::pickpocket,
              "$MMS_MenuPickpocketingTT"_T },
        } };
        return rows;
    }

    // The background cards, and their box's padding as last drawn, as FUCK grows
    // it to clear deep corners
    constexpr float kCardW = 120.0f, kCardH = 60.0f, kLabelScale = 0.85f;

    // The space between cards, the theme's item spacing, as between its buttons
    float CardGap() { return FUCK::GetStyleVarVec(ImGuiStyleVar_ItemSpacing).x; }
    ImVec2          g_cardBoxPad{ -1.0f, -1.0f };

    ImVec2 CardBoxPad() {
        return g_cardBoxPad.x >= 0.0f ? g_cardBoxPad : FUCK::GetStyleVarVec(ImGuiStyleVar_WindowPadding);
    }

    // A checkbox's width as last drawn, for centring them in a table column
    float g_checkW = 0.0f;

    // Moves the cursor so an item a_width wide sits centred in what's left of the cell
    void CentreNext(float a_width) {
        const float slack = FUCK::GetContentRegionAvail().x - a_width;
        if (a_width > 0.0f && slack > 0.0f) {
            FUCK::SetCursorPosX(FUCK::GetCursorPos().x + std::floor(slack * 0.5f));
        }
    }

    bool CentredCheckbox(const char* a_id, bool* a_value) {
        const bool changed = FUCK::Checkbox(a_id, a_value, false, false);
        g_checkW = FUCK::GetItemRectSize().x;
        return changed;
    }

    void ToggleIn(std::unordered_set<std::string>& a_set, const std::string& a_key, bool a_on) {
        if (a_on) {
            a_set.insert(a_key);
        } else {
            a_set.erase(a_key);
        }
    }

    bool DrawMenus(Settings& a_cfg) {
        bool        dirty = false;
        const auto& spii = Spii();

        FUCK::SeparatorText("$MMS_Framing"_T);
        bool upper = spii.upperBody;
        FUCK::BeginDisabled(!SpiiLoaded());
        if (FUCK::Checkbox("$MMS_UpperBody"_T, &upper)) {
            WriteSpii("bUpperBody", upper);
        }
        FUCK::EndDisabled();
        FUCK::SetTooltip("$MMS_UpperBodyTT"_T);

        FUCK::SeparatorText("$MMS_WhichMenus"_T);
        // The checkbox columns as wide as their headings, centred over them
        const std::array<const char*, 2> heads{ "$MMS_Title"_T, "$MMS_SpiiTitle"_T };
        const float cellPad = 2.0f * FUCK::GetStyleVarVec(ImGuiStyleVar_CellPadding).x;
        if (FUCK::BeginTable("##menus", 3, FUCK::TableFlags::kSizingStretchSame)) {
            FUCK::TableSetupColumn("", FUCK::TableColumnFlags::kWidthStretch);
            for (const char* head : heads) {
                FUCK::TableSetupColumn(head, FUCK::TableColumnFlags::kWidthFixed,
                                       FUCK::CalcTextSize(head).x + cellPad);
            }
            FUCK::TableNextRow(1);  // ImGuiTableRowFlags_Headers, for the header row's colour
            FUCK::TableNextColumn();
            for (const char* head : heads) {
                FUCK::TableNextColumn();
                CentreNext(FUCK::CalcTextSize(head).x);
                FUCK::Text("%s", head);
            }
            for (const auto& row : MenuRows()) {
                const bool spiiOnly = row.msKey == nullptr;
                FUCK::TableNextRow();
                FUCK::TableNextColumn();
                if (spiiOnly) {
                    FUCK::Indent();
                }
                FUCK::AlignTextToFramePadding();
                FUCK::Text("%s", row.label);
                if (row.tip) {
                    FUCK::SetTooltip(row.tip);
                }
                if (spiiOnly) {
                    FUCK::Unindent();
                }
                FUCK::PushID(row.spiiKey);
                FUCK::TableNextColumn();
                if (!spiiOnly) {
                    bool on = a_cfg.IsBubbleMenu(row.msKey);
                    CentreNext(g_checkW);
                    if (CentredCheckbox("##ms", &on)) {
                        ToggleIn(a_cfg.menus, row.msKey, on);
                        dirty = true;
                    }
                }
                FUCK::TableNextColumn();
                bool shown = spii.*row.spii;
                FUCK::BeginDisabled(!SpiiLoaded() || (spiiOnly && !spii.barter));
                CentreNext(g_checkW);
                if (CentredCheckbox("##spii", &shown)) {
                    WriteSpii(row.spiiKey, shown);
                }
                FUCK::EndDisabled();
                FUCK::PopID();
            }
            FUCK::EndTable();
        }

        FUCK::SeparatorText("$MMS_Buttons"_T);
        dirty |= FUCK::Checkbox("$MMS_ButtonsOnScreen"_T, &a_cfg.actionBar);
        FUCK::SetTooltip("$MMS_ButtonsOnScreenTT"_T);
        FUCK::BeginDisabled(!a_cfg.actionBar);
        for (const auto& button : MTB::ActionBar::Snapshot()) {
            bool shown = !a_cfg.IsActionHidden(button.id);
            FUCK::PushID(button.id.c_str());
            FUCK::Indent();
            if (FUCK::Checkbox(button.label.c_str(), &shown)) {
                ToggleIn(a_cfg.hiddenActions, button.id, !shown);
                dirty = true;
            }
            FUCK::Unindent();
            FUCK::PopID();
        }
        FUCK::EndDisabled();
        // Shown on and locked while ShowRaceMenu NG is on, as the full editor's
        // always used then. The setting's kept for if it's ever removed
        if (MTB::ActionBar::ShowRaceMenuNGEnabled()) {
            bool always = true;
            FUCK::BeginDisabled(true);
            FUCK::Checkbox("$MMS_FullRaceMenu"_T, &always);
            FUCK::EndDisabled();
        } else {
            dirty |= FUCK::Checkbox("$MMS_FullRaceMenu"_T, &a_cfg.fullRaceMenu);
        }
        FUCK::SetTooltip("$MMS_FullRaceMenuTT"_T);

        // Outside menus, as within one the menu decides. Unmap in a column of its
        // own, by its width as last drawn, as the hotkey takes the row's far end
        FUCK::SeparatorText("$MMS_Hotkey"_T);
        static float s_unmapW = 0.0f;
        if (FUCK::BeginTable("##dresskey", 2, FUCK::TableFlags::kNone)) {
            FUCK::TableSetupColumn("", FUCK::TableColumnFlags::kWidthStretch);
            FUCK::TableSetupColumn("", FUCK::TableColumnFlags::kWidthFixed, s_unmapW);
            FUCK::TableNextRow();
            FUCK::TableNextColumn();
            FUCK::DrawManagedHotkey("$MMS_DressHotkey"_T, g_dressKey);
            FUCK::SetTooltip("$MMS_DressHotkeyTT"_T);
            FUCK::TableNextColumn();
            FUCK::BeginDisabled(g_dressKey.isBinding || (g_dressKey.kKey == 0 && g_dressKey.gKey == 0));
            if (FUCK::Button("$MMS_Unmap"_T)) {
                g_dressKey.Clear();
                SaveDressKey();
            }
            FUCK::EndDisabled();
            s_unmapW = FUCK::GetItemRectSize().x;
            FUCK::EndTable();
        }

        // FUCK's shared camera settings, which it saves itself, its speeds under
        // its own Camera Feel header
        FUCK::SeparatorText("$MMS_Camera"_T);
        FUCK::DrawCameraSettings(FUCK::CameraSettingsFlags::kSpeeds);
        return dirty;
    }

    // Background cards: the shipped ones, then each pack's group
    bool DrawBackgrounds(Settings& a_cfg) {
        bool       dirty = false;
        const auto backgrounds = Settings::BackgroundPresets();

        static std::unordered_map<std::string, FUCK::Image> s_thumbs;
        const auto thumbFor = [&](const MTB::BackgroundPreset& a_bg) -> FUCK::Image* {
            const bool hasThumb = a_bg.thumb && *a_bg.thumb;
            const bool hasImage = a_bg.image && *a_bg.image;
            if (!hasThumb && !hasImage) {
                return nullptr;
            }
            auto it = s_thumbs.find(a_bg.name);
            if (it == s_thumbs.end()) {
                FUCK::Image img;
                if (hasThumb) {
                    img = FUCK::Image{ MTB::BackdropImagePolicy::Rooted(a_bg.thumb).c_str() };
                }
                if (!img.IsLoaded() && hasImage) {
                    const std::string rooted = MTB::BackdropImagePolicy::Rooted(a_bg.image);
                    img = FUCK::Image{ MTB::BackdropImagePolicy::ThumbSibling(rooted).c_str() };
                    if (!img.IsLoaded()) {
                        img = FUCK::Image{ rooted.c_str() };
                    }
                }
                it = s_thumbs.emplace(a_bg.name, std::move(img)).first;
            }
            return it->second.IsLoaded() ? &it->second : nullptr;
        };

        const auto fitLabel = [](std::string a_name, float a_width) {
            if (FUCK::CalcTextSize(a_name.c_str()).x <= a_width) {
                return a_name;
            }
            while (a_name.size() > 1 && FUCK::CalcTextSize((a_name + "..").c_str()).x > a_width) {
                a_name.pop_back();
            }
            return a_name + "..";
        };

        constexpr ImVec4 kGold{ 0.87f, 0.72f, 0.35f, 1.0f };
        const ImVec2 cardPad = FUCK::GetStyleVarVec(ImGuiStyleVar_FramePadding);
        const ImVec2 rowGap = FUCK::GetStyleVarVec(ImGuiStyleVar_ItemSpacing);
        const float  cardOuterW = kCardW + 2.0f * cardPad.x;
        const float  cardOuterH = kCardH + 2.0f * cardPad.y;
        FUCK::SetWindowFontScale(kLabelScale);
        const float labelH = FUCK::CalcTextSize("A").y;
        FUCK::SetWindowFontScale(1.0f);
        const float rowPitch = cardOuterH + rowGap.y + labelH + rowGap.y;

        const auto drawCards = [&](const std::vector<int>& a_indices) {
            const float rowRight = FUCK::GetCursorScreenPos().x + FUCK::GetContentRegionAvail().x;
            bool        first = true;
            for (const int i : a_indices) {
                const auto& bg = backgrounds[i];
                if (!first && FUCK::GetItemRectMax().x + CardGap() + cardOuterW <= rowRight) {
                    FUCK::SameLine(0.0f, CardGap());
                }
                first = false;
                FUCK::PushID(i);
                FUCK::BeginGroup();
                const bool        selected = a_cfg.backdropBackground == bg.name;
                const std::string label = fitLabel(TitleFirst(bg.name), kCardW);
                bool              clicked = false;
                if (auto* thumb = thumbFor(bg)) {
                    if (selected) {
                        FUCK::PushStyleColor(ImGuiCol_Border, kGold);
                    }
                    // The picture fills the whole card, framed and clipped to the theme's corners
                    clicked = FUCK::ImageButton("##card", thumb->GetID(), ImVec2(cardOuterW, cardOuterH));
                    if (selected) {
                        FUCK::PopStyleColor(1);
                    }
                    const bool hovered = FUCK::IsItemHovered();
                    FUCK::SetWindowFontScale(kLabelScale);
                    selected ? FUCK::TextColored(kGold, "%s", label.c_str()) : FUCK::TextDisabled("%s", label.c_str());
                    FUCK::SetWindowFontScale(1.0f);
                    if (hovered) {
                        FUCK::SetTooltip(TitleFirst(bg.name).c_str());
                    }
                } else {
                    FUCK::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
                    FUCK::SetWindowFontScale(kLabelScale);
                    clicked = FUCK::Selectable(label.c_str(), selected, 0, ImVec2(cardOuterW, cardOuterH));
                    FUCK::SetWindowFontScale(1.0f);
                    FUCK::PopStyleVar(1);
                    FUCK::Dummy(ImVec2(cardOuterW, labelH));
                }
                FUCK::EndGroup();
                FUCK::PopID();
                if (clicked) {
                    a_cfg.ApplyBackgroundPreset(bg.name);
                    dirty = true;
                }
            }
        };

        const int builtins = std::min(static_cast<int>(MTB::BackdropPacks::BuiltinBackgroundCount()),
                                      static_cast<int>(backgrounds.size()));
        std::vector<int> shipped;
        for (int i = 0; i < builtins; ++i) {
            shipped.push_back(i);
        }
        std::vector<std::pair<std::string, std::vector<int>>> groups;
        for (int i = builtins; i < static_cast<int>(backgrounds.size()); ++i) {
            const char*       raw = backgrounds[i].group;
            const std::string label = raw && *raw ? raw : "$MMS_BackdropPacks"_T;
            auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == label; });
            if (it == groups.end()) {
                it = groups.insert(groups.end(), { label, {} });
            }
            it->second.push_back(i);
        }

        // As tall as the cards, up to three rows, so a few don't sit in an empty box
        const ImVec2 boxPad = CardBoxPad();
        const float  innerW = FUCK::GetContentRegionAvail().x - 2.0f * boxPad.x;
        const int    perRow = std::max(1, static_cast<int>((innerW + CardGap()) / (cardOuterW + CardGap())));
        const auto   rows = [perRow](std::size_t a_count) {
            return static_cast<float>((static_cast<int>(a_count) + perRow - 1) / perRow);
        };
        float contentH = rows(shipped.size()) * rowPitch;
        for (const auto& group : groups) {
            contentH += FUCK::GetFrameHeightWithSpacing() + rows(group.second.size()) * rowPitch;
        }
        const float boxH = 2.0f * boxPad.y + std::min(contentH, 3.0f * rowPitch) - rowGap.y;

        // The packs headed by their group, the shipped ones not, as they're always there
        FUCK::BeginChild("##bgcards", ImVec2(0.0f, boxH), true, 0);
        g_cardBoxPad = FUCK::GetCursorPos();  // where the contents start, which is the padding
        drawCards(shipped);
        for (const auto& [label, indices] : groups) {
            FUCK::SeparatorText(label.c_str());
            drawCards(indices);
        }
        FUCK::EndChild();
        return dirty;
    }

    bool DrawScene(Settings& a_cfg) {
        bool dirty = false;

        FUCK::SeparatorText("$MMS_Space"_T);
        const char* modes[] = { "$MMS_SpaceOff"_T, "$MMS_SpaceSceneView"_T, "$MMS_SpaceVoid"_T,
                                "$MMS_SpaceDressingRoom"_T };
        const char* tips[] = { "$MMS_SpaceOffTT"_T, "$MMS_SpaceSceneViewTT"_T, "$MMS_SpaceVoidTT"_T,
                               "$MMS_SpaceDressingRoomTT"_T };
        if (int mode = a_cfg.declutterModeIni; FUCK::Combo("$MMS_SpaceAroundYou"_T, &mode, modes, 4)) {
            a_cfg.declutterModeIni = mode;
            dirty = true;
        }
        FUCK::SetTooltip(tips[a_cfg.declutterModeIni]);

        if (a_cfg.declutterModeIni >= 2) {
            FUCK::SeparatorText("$MMS_Background"_T);
            dirty |= DrawBackgrounds(a_cfg);
            if (!a_cfg.backdropBackgroundImage.empty()) {
                dirty |= FUCK::SliderFloat("$MMS_ImageBrightness"_T, &a_cfg.backdropImageBrightness, 0.05f, 2.0f, "%.2f");
                FUCK::SetTooltip("$MMS_ImageBrightnessTT"_T);
            }
        }

        if (a_cfg.declutterModeIni == 3) {
            FUCK::SeparatorText("$MMS_Stage"_T);
            int picked = -1;
            if (PresetCombo("$MMS_Stage"_T, Settings::StagePresets(), a_cfg.backdropStage, picked)) {
                a_cfg.ApplyStagePreset(Settings::StagePresets()[picked].name);
                dirty = true;
            }
            if (picked >= 0) {
                if (const auto author = MTB::BackdropPacks::AuthorOf(Settings::StagePresets()[picked].name);
                    !author.empty()) {
                    FUCK::SetTooltip((std::string{ "$MMS_By"_T } + " " + std::string{ author }).c_str());
                }
            }
        }

        // The heights are the stage's and background's own, so only the sizes
        if (a_cfg.declutterModeIni < 2 || !Advanced("scene")) {
            return dirty;
        }
        FUCK::Indent();
        dirty |= FUCK::SliderFloat("$MMS_BackgroundSize"_T, &a_cfg.backdropDomeRadius,
                                   MTB::BackdropPolicy::kBackgroundRadiusMin, MTB::BackdropPolicy::kBackgroundRadiusMax,
                                   "%.0f");
        dirty |= FUCK::Checkbox("$MMS_FollowCamera"_T, &a_cfg.backgroundFaceCamera);
        FUCK::SetTooltip("$MMS_FollowCameraTT"_T);
        if (float turn = a_cfg.backgroundYawOffset * 0.017453293f;
            FUCK::SliderAngle("$MMS_BackgroundAngle"_T, &turn, -180.0f, 180.0f)) {
            a_cfg.backgroundYawOffset = turn * 57.2957795f;
            dirty = true;
        }
        dirty |= FUCK::Checkbox("$MMS_CustomVoidColour"_T, &a_cfg.voidColorOverride);
        FUCK::SetTooltip("$MMS_CustomVoidColourTT"_T);
        if (a_cfg.voidColorOverride) {
            dirty |= ColorRow("$MMS_VoidColour"_T, a_cfg.voidColor);
        }
        if (a_cfg.declutterModeIni == 3) {
            dirty |= FUCK::SliderFloat("$MMS_FloorSize"_T, &a_cfg.backdropFloorRadius, 64.0f, 2048.0f, "%.0f");
        }
        FUCK::Unindent();
        return dirty;
    }

    bool DrawLighting(Settings& a_cfg) {
        bool dirty = false;

        // A custom rig keeps its own colours and strengths over the chosen mood
        FUCK::SeparatorText("$MMS_Mood"_T);
        const char* moodSource[] = { "$MMS_MoodTimeAndSeason"_T, "$MMS_MoodChosen"_T, "$MMS_MoodCustom"_T };
        int         source = a_cfg.matchTimeAndSeason ? 0 : a_cfg.customRig ? 2 : 1;
        if (FUCK::Combo("$MMS_MoodFrom"_T, &source, moodSource, 3)) {
            a_cfg.matchTimeAndSeason = source == 0;
            if (source == 2) {
                a_cfg.customRig = true;
            } else if (a_cfg.customRig) {
                a_cfg.DropCustomRig();
            }
            dirty = true;
        }
        FUCK::SetTooltip("$MMS_MoodFromTT"_T);
        if (a_cfg.matchTimeAndSeason) {
            FUCK::TextDisabled("%s %s", "$MMS_MoodNow"_T, a_cfg.DescribeTimeAndSeason().c_str());
        } else if (int picked = -1;
                   PresetCombo("$MMS_Mood"_T, Settings::LightPresets(), a_cfg.lightPreset, picked)) {
            a_cfg.ApplyLightPreset(Settings::LightPresets()[picked].name);
            dirty = true;
        }

        FUCK::SeparatorText("$MMS_StudioRig"_T);
        dirty |= FUCK::Checkbox("$MMS_StudioRig"_T, &a_cfg.studioRig);
        FUCK::SetTooltip("$MMS_StudioRigTT"_T);
        if (!a_cfg.studioRig) {
            return dirty;
        }
        dirty |= FUCK::ScaledSliderFloat("$MMS_RigBrightness"_T, &a_cfg.rigBrightness, 0.0f, 3.0f, 100.0f);

        // Each light on or off, and its colour and strength with a custom rig,
        // as the mood or the clock sets them otherwise
        const bool custom = a_cfg.customRig && !a_cfg.matchTimeAndSeason;
        const auto rigRow = [&](const char* a_label, Settings::RigLight& a_light) {
            FUCK::PushID(a_label);
            dirty |= FUCK::Checkbox(a_label, &a_light.enabled);
            if (custom && a_light.enabled) {
                FUCK::Indent();
                dirty |= ColorRow("$MMS_Colour"_T, a_light.color);
                dirty |= FUCK::SliderFloat("$MMS_Intensity"_T, &a_light.intensity, 0.0f, 3.0f, "%.2f");
                FUCK::Unindent();
            }
            FUCK::PopID();
        };
        rigRow("$MMS_RigKey"_T, a_cfg.rigKey);
        rigRow("$MMS_RigFill"_T, a_cfg.rigFill);
        rigRow("$MMS_RigRim"_T, a_cfg.rigRim);

        if (!Advanced("lighting")) {
            return dirty;
        }
        FUCK::Indent();
        dirty |= FUCK::Checkbox("$MMS_RigWithoutSpace"_T, &a_cfg.rigWithoutSpace);
        FUCK::SetTooltip("$MMS_RigWithoutSpaceTT"_T);
        FUCK::Unindent();
        return dirty;
    }

    bool DrawReset(Settings& a_cfg, MTB::SettingsTab a_tab) {
        FUCK::Separator();
        if (!FUCK::Button("$MMS_ResetTab"_T)) {
            return false;
        }
        a_cfg.ResetTab(a_tab);
        if (a_tab == MTB::SettingsTab::kMenus) {
            g_dressKey.Clear();
            SaveDressKey();
        }
        return true;
    }

    // Other plugins' pages, added at load and drawn on the render thread
    struct Page {
        std::string title;
        void (*draw)(void*);
        void* userdata;
    };
    std::mutex        g_pagesLock;
    std::vector<Page> g_pages;

    void DrawPanel() {
        auto& cfg = Settings::GetSingleton();
        // Enable at the tab row's far end, centred on it, by its size as last drawn
        constexpr ImVec4 kOn{ 0.2f, 0.8f, 0.2f, 1.0f };
        constexpr ImVec4 kOff{ 0.8f, 0.2f, 0.2f, 1.0f };
        static ImVec2 s_enableSize{};
        std::vector<Page> pages;
        {
            std::scoped_lock lock{ g_pagesLock };
            pages = g_pages;
        }

        // ImGui shrinks tabs that don't fit and FLICK's label then clips, so Enable
        // takes its own line when it would squeeze them. Tab padding is FLICK's
        // 8 px at its 30 px reference font
        const float tabPad = FUCK::GetTextLineHeight() * 8.0f / 30.0f * 2.0f;
        float       tabsW  = 0.0f;
        const auto  addTab = [&](const char* a_label) {
            tabsW += FUCK::CalcTextSize(a_label, nullptr, true).x + tabPad +
                     FUCK::GetStyleVarVec(ImGuiStyleVar_ItemInnerSpacing).x;
        };
        addTab("$MMS_TabScene"_T);
        addTab("$MMS_TabLighting"_T);
        addTab("$MMS_TabMenus"_T);
        for (const auto& page : pages) {
            addTab(FUCK::Translate(page.title.c_str()));
        }
        const float avail     = FUCK::GetContentRegionAvail().x;
        const bool  ownLine   = tabsW > avail - s_enableSize.x - FUCK::GetStyleVarVec(ImGuiStyleVar_ItemSpacing).x;
        const ImVec2 row      = FUCK::GetCursorPos();
        FUCK::SetCursorPos(ImVec2{ row.x + avail - s_enableSize.x,
                                   row.y + (ownLine ? 0.0f : (FUCK::GetFrameHeight() - s_enableSize.y) * 0.5f) });
        FUCK::PushStyleColor(ImGuiCol_Text, cfg.enabled ? kOn : kOff);
        bool dirty = FUCK::Checkbox("$MMS_Enable"_T, &cfg.enabled, false);
        FUCK::PopStyleColor(1);
        s_enableSize = FUCK::GetItemRectSize();
        if (!ownLine) {
            FUCK::SetCursorPos(row);
        }

        // Greyed while off, the tabs still free to look through, and kept clear of Enable
        if (FUCK::BeginTabBarWithTrailing("##MenuStudio", ownLine ? 0.0f : s_enableSize.x)) {
            if (FUCK::BeginTabItem("$MMS_TabScene"_T)) {
                FUCK::BeginDisabled(!cfg.enabled);
                dirty |= DrawScene(cfg);
                dirty |= DrawReset(cfg, MTB::SettingsTab::kScene);
                FUCK::EndDisabled();
                FUCK::EndTabItem();
            }
            if (FUCK::BeginTabItem("$MMS_TabLighting"_T)) {
                FUCK::BeginDisabled(!cfg.enabled);
                dirty |= DrawLighting(cfg);
                dirty |= DrawReset(cfg, MTB::SettingsTab::kLighting);
                FUCK::EndDisabled();
                FUCK::EndTabItem();
            }
            if (FUCK::BeginTabItem("$MMS_TabMenus"_T)) {
                FUCK::BeginDisabled(!cfg.enabled);
                dirty |= DrawMenus(cfg);
                dirty |= DrawReset(cfg, MTB::SettingsTab::kMenus);
                FUCK::EndDisabled();
                FUCK::EndTabItem();
            }
            // After Menu Studio's own, and not greyed while it's off, as they
            // aren't its settings
            for (const auto& page : pages) {
                FUCK::PushID(page.title.c_str());
                if (FUCK::BeginTabItem(FUCK::Translate(page.title.c_str()))) {
                    page.draw(page.userdata);
                    FUCK::EndTabItem();
                }
                FUCK::PopID();
            }
            FUCK::EndTabBar();
        }

        if (dirty) {
            cfg.Save();
        }
    }

    class SettingsTool : public FUCK::ITool {
    public:
        const char* Name() const override { return "$MMS_Title"_T; }
        void        Draw() override { DrawPanel(); }

        // The hotkey bound as it's set, and pressed outside menus
        bool OnAsyncInput(const void* a_event) override {
            if (g_dressKey.isBinding) {
                if (FUCK::UpdateManagedHotkey(a_event, g_dressKey)) {
                    SaveDressKey();
                    return true;
                }
                return false;
            }
            if (!FUCK::IsMenuOpen() && FUCK::ProcessManagedHotkey(a_event, g_dressKey)) {
                MTB::Studio::ToggleByKey();
                return true;
            }
            return false;
        }
        void OnClose() override { FUCK::AbortManagedHotkey(g_dressKey); }
    };

    SettingsTool g_settingsTool;
}

namespace MTB::SettingsUI {
    void Register() {
        if (!FUCK::Connect("Menu Studio")) {
            return;  // Connect logs why
        }
        FUCK::PluginSettings{}.LoadKeybinds([](CSimpleIniA& a_ini) { kDressKeys.Load(a_ini, g_dressKey); });
        FUCK::RegisterTool(&g_settingsTool);
        ActionBar::Install();
    }

    void SwitchOnSpiiSeparatePoseOnce() {
        static bool tried = false;
        if (tried || !SpiiLoaded()) {
            return;
        }
        tried = true;

        bool done = false;
        FUCK::PluginSettings{}.Load([&](CSimpleIniA& a_ini) {
            done = a_ini.GetBoolValue("SPII", "bSeparatePoseSwitchedOn", false);
        });
        if (done) {
            return;
        }

        // 3.0.8 and older have no such option
        wchar_t path[MAX_PATH]{};
        ::GetModuleFileNameW(::GetModuleHandleW(L"ShowPlayerInInventory.dll"), path, MAX_PATH);
        const auto version = REL::GetFileVersion(path);
        if (!version || !(*version > REL::Version(3, 0, 8, 0))) {
            return;
        }

        WriteSpii("bSeparatePose", true);
        bool on = false;
        FUCK::PluginSettings(kSpii).Load([&](CSimpleIniA& a_ini) {
            on = a_ini.GetBoolValue("General", "bSeparatePose", false);
        });
        if (!on) {
            spdlog::warn("Couldn't switch on SPII {}'s separate menu pose; it'll be tried at the next launch.",
                         version->string("."));
            return;
        }
        FUCK::PluginSettings{}.Save([](CSimpleIniA& a_ini) {
            a_ini.SetBoolValue("SPII", "bSeparatePoseSwitchedOn", true);
        });
        spdlog::info("Switched on SPII {}'s separate menu pose, once. It's SPII's setting from here.",
                     version->string("."));
    }

    void DrawPanelBody() { DrawPanel(); }

    void AddPage(const char* a_title, void (*a_draw)(void*), void* a_userdata) {
        if (!a_title || !a_draw) {
            return;
        }
        std::scoped_lock lock{ g_pagesLock };
        std::erase_if(g_pages, [a_draw](const Page& a_page) { return a_page.draw == a_draw; });
        g_pages.push_back({ a_title, a_draw, a_userdata });
    }

    void RemovePage(void (*a_draw)(void*)) {
        std::scoped_lock lock{ g_pagesLock };
        std::erase_if(g_pages, [a_draw](const Page& a_page) { return a_page.draw == a_draw; });
    }

    // Four cards and their gaps, the box's padding, room for a scrollbar and
    // the popup's padding
    float PanelWidth() {
        const ImVec2 cardPad = FUCK::GetStyleVarVec(ImGuiStyleVar_FramePadding);
        const float  cards = 4.0f * (kCardW + 2.0f * cardPad.x) + 3.0f * CardGap();
        const float  box = cards + 2.0f * CardBoxPad().x;
        const float  scrollbar = FUCK::GetFrameHeight() * 0.6f;
        return box + scrollbar + 2.0f * FUCK::GetStyleVarVec(ImGuiStyleVar_WindowPadding).x;
    }
}
