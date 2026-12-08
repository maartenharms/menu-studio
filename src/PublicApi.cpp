#include "PCH.h"

#include "ActionBar.h"
#include "Declutter.h"
#include "SettingsUI.h"

// Menu Studio's C ABI for other plugins. Plain exports, found with
// GetModuleHandleW and GetProcAddress, so nothing links against us. Not
// Papyrus events, as the dressed menus pause the game and its scripts.
// Main thread only.

namespace {
    // 2 added the shot-focus calls, 3 settings pages
    constexpr std::uint32_t kApiVersion = 3;

    // Owners wanting the item preview hidden. FUCK holds one ask for us while
    // any owner here wants it.
    std::mutex            g_previewLock;
    std::set<std::string> g_previewOwners;
}

extern "C" {

// Bumped only when an export changes. A new export leaves it, as callers
// find each by name.
__declspec(dllexport) std::uint32_t MenuStudio_GetApiVersion() { return kApiVersion; }

// Keeps one actor showing and lit through every cull, e.g. a follower
// Fitting Room is dressing. The reference's form id, not the base NPC's; 0
// clears. False if it isn't a loaded actor. The caller clears it, as menu
// close doesn't.
__declspec(dllexport) bool MenuStudio_SetFramedCompanion(std::uint32_t a_refFormID) {
    if (a_refFormID == 0) {
        MTB::Declutter::SetFramedCompanion(RE::ActorHandle{});
        return true;
    }
    auto* form = RE::TESForm::LookupByID(a_refFormID);
    auto* actor = form ? form->As<RE::Actor>() : nullptr;
    if (!actor) {
        return false;
    }
    MTB::Declutter::SetFramedCompanion(actor->GetHandle());
    return true;
}

// Whether a sweep has run since the companion was set, so a caller can tell
// "not framed" from "not framed yet"
__declspec(dllexport) bool MenuStudio_FramedCompanionTookEffect() {
    return MTB::Declutter::FramedCompanionTookEffect();
}

// Whether this actor could be framed now, for a caller offering a choice.
// False when unloaded, unbuilt, in another cell or too far from the player.
// Being hidden doesn't count, as naming her shows her.
__declspec(dllexport) bool MenuStudio_CompanionCanBeFramed(std::uint32_t a_refFormID) {
    if (a_refFormID == 0) {
        return false;
    }
    auto* form = RE::TESForm::LookupByID(a_refFormID);
    auto* actor = form ? form->As<RE::Actor>() : nullptr;
    return MTB::Declutter::CouldFrameCompanion(actor);
}

// A button on the strip over the dressed menus. a_id, prefixed with your
// plugin's name, replaces or removes it later; a_label is its tooltip.
// a_iconPath is an image from Data (anything with a dot or slash), a Font
// Awesome glyph in UTF-8, "gi:" then a game-icons glyph (drawn in FUCK's
// game-icons font, as their codes overlap Font Awesome's), or empty for a
// default. The callback runs on FUCK's draw pass after the strip, so it may
// unregister itself. False without an id or callback.
__declspec(dllexport) bool MenuStudio_RegisterAction(const char* a_id,
                                                     const char* a_label,
                                                     const char* a_iconPath,
                                                     void (*a_onClick)()) {
    return MTB::ActionBar::Register(a_id, a_label, a_iconPath, a_onClick);
}

// Kept so older Fitting Rooms link. Menu Studio watches its editor window
// through FUCK now, and doesn't pause the world. False without an id.
__declspec(dllexport) bool MenuStudio_SetOwnerContext(const char* a_ownerId,
                                                      bool        a_active) {
    (void)a_active;
    return a_ownerId && *a_ownerId;
}

__declspec(dllexport) bool MenuStudio_SetOwnerWorldLive(const char* a_ownerId,
                                                        bool        a_live) {
    (void)a_live;
    return a_ownerId && *a_ownerId;
}

// Keeps the item's 3D preview and card hidden while any owner asks, through
// FUCK, beside SPII's own setting. False without an id.
__declspec(dllexport) bool MenuStudio_SetItemPreviewSuppressed(const char* a_ownerId,
                                                               bool a_active) {
    if (!a_ownerId || !*a_ownerId) {
        return false;
    }
    std::scoped_lock lock{ g_previewLock };
    if (a_active) {
        g_previewOwners.insert(a_ownerId);
    } else {
        g_previewOwners.erase(a_ownerId);
    }
    FUCK::SetItemPreviewHidden(!g_previewOwners.empty());
    return true;
}

// The menus a button shows in, as engine names, comma separated
// ("InventoryMenu, MagicMenu"). Empty for every menu, the default. Kept
// through re-registering. False when no button has that id.
__declspec(dllexport) bool MenuStudio_SetActionMenus(const char* a_id,
                                                     const char* a_menus) {
    return MTB::ActionBar::SetMenus(a_id, a_menus);
}

// Shows or hides a button, for a context finer than a menu. Kept through
// re-registering; the player's own hide in the panel is apart from it. False
// when no button has that id yet, as load order can run a caller first, so
// call it again later.
__declspec(dllexport) bool MenuStudio_SetActionVisible(const char* a_id,
                                                       bool a_visible) {
    return MTB::ActionBar::SetVisible(a_id, a_visible);
}

// Leaves a button showing but refuses it, with a_reason as its tooltip (the
// label when empty). Its symbol fades and it takes the click itself. Kept
// through re-registering, and fine every frame. False when no button has
// that id yet.
__declspec(dllexport) bool MenuStudio_SetActionEnabled(const char* a_id,
                                                       bool        a_enabled,
                                                       const char* a_reason) {
    return MTB::ActionBar::SetEnabled(a_id, a_enabled, a_reason);
}

// A charge along the button's foot, 0 to 1. Negative clears it, where 0
// draws it empty. Fine every frame. False when no button has that id.
__declspec(dllexport) bool MenuStudio_SetActionMeter(const char* a_id,
                                                     float       a_fraction) {
    return MTB::ActionBar::SetMeter(a_id, a_fraction);
}

// Takes the button off the strip. False when no button has that id.
__declspec(dllexport) bool MenuStudio_UnregisterAction(const char* a_id) {
    return MTB::ActionBar::Unregister(a_id);
}

// Whether Menu Studio's settings popup is up, so a widget sharing the screen
// can step aside for it, as RaceMenu Enhancer does over Fitting Room
__declspec(dllexport) bool MenuStudio_IsSettingsOpen() {
    return MTB::ActionBar::SettingsOpen();
}

// A button's screen rect as last drawn, min x, min y, max x, max y, so a
// tutorial can point at it. False when it hasn't been drawn lately
__declspec(dllexport) bool MenuStudio_GetActionRect(const char* a_id, float* a_out4) {
    ImVec2 min{};
    ImVec2 max{};
    if (!a_out4 || !MTB::ActionBar::DrawnRect(a_id, min, max)) {
        return false;
    }
    a_out4[0] = min.x;
    a_out4[1] = min.y;
    a_out4[2] = max.x;
    a_out4[3] = max.y;
    return true;
}

// The shot calls (API 2), kept so Fitting Room links, as SPII owns the
// camera now. They do nothing, and the pan query is always false.
__declspec(dllexport) void MenuStudio_FocusShotOnNode(const char*, float) {}

__declspec(dllexport) void MenuStudio_FocusShotOnAttachment(const char*, float) {}

__declspec(dllexport) void MenuStudio_ClearShotFocus() {}

__declspec(dllexport) bool MenuStudio_ShotWasPanned() { return false; }

// Another plugin's settings as a tab in Menu Studio's panel, after its own. The
// title is a translation key, the draw is called inside the tab on the render
// thread. Adding the same draw again replaces it
__declspec(dllexport) void MenuStudio_AddSettingsPage(const char* a_title, void (*a_draw)(void*), void* a_userdata) {
    MTB::SettingsUI::AddPage(a_title, a_draw, a_userdata);
}

__declspec(dllexport) void MenuStudio_RemoveSettingsPage(void (*a_draw)(void*)) { MTB::SettingsUI::RemovePage(a_draw); }

// The character editor, as the appearance button opens it: the menus closed
// first, and limited to the face unless the player set the full editor
__declspec(dllexport) void MenuStudio_OpenCharacterEditor() { MTB::ActionBar::OpenRaceMenu(); }

}  // extern "C"
