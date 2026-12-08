#pragma once

namespace FUCK {
    enum class CameraEvent : int;
}

// A strip of FUCK icon buttons at the top-right of the menus the studio dresses.
// Any plugin adds its own through PublicApi.cpp, so Fitting Room puts its button
// here without Menu Studio knowing it.
namespace MTB::ActionBar {

    // Nothing passed or returned, as anything through here is ABI forever
    using Callback = void (*)();

    // Adds a button, or replaces the one under a_id keeping its place. a_iconPath
    // is an image from Data, a Font Awesome glyph, "gi:" then a game-icons glyph,
    // or empty for a default glyph. False without an id or a callback.
    bool Register(const char* a_id, const char* a_label, const char* a_iconPath, Callback a_onClick);

    // The menus a button shows in, comma separated, empty for every menu
    bool SetMenus(const char* a_id, const char* a_menus);

    // The owner's show or hide, for a context finer than a menu. The player's own
    // hide in the panel is apart from it.
    bool SetVisible(const char* a_id, bool a_visible);

    // Leaves the button showing but refuses it, with a_reason as its tooltip
    bool SetEnabled(const char* a_id, bool a_enabled, const char* a_reason);

    // A charge along the button's foot, 0 to 1, negative for none
    bool SetMeter(const char* a_id, float a_fraction);

    bool Unregister(const char* a_id);

    // After FUCK::Connect: the window, Menu Studio's own buttons and the watch on
    // Fitting Room's editor
    void Install();

    // Each frame, for the character editor button's owed open
    void Tick();
    void OnCameraEvent(FUCK::CameraEvent a_event, const char* a_context);
    void ResetEditorLaunch();

    // Closes the menus and opens the character editor once the world's back,
    // limited to the face unless the full editor is set or ShowRaceMenu NG is on
    void OpenRaceMenu();

    // ShowRaceMenu NG is loaded and switched on, so a change of race or sex keeps
    // the character's skills, stats and level, and the full editor is safe
    [[nodiscard]] bool ShowRaceMenuNGEnabled();

    [[nodiscard]] std::size_t Count();

    // The settings popup is up, as last drawn
    [[nodiscard]] bool SettingsOpen();

    // A button's screen rect as last drawn, false when it hasn't been drawn lately
    [[nodiscard]] bool DrawnRect(const char* a_id, ImVec2& a_min, ImVec2& a_max);

    struct Info {
        std::string id;
        std::string label;
    };

    // Every button in strip order, hidden ones too, for the panel's list
    [[nodiscard]] std::vector<Info> Snapshot();
}
