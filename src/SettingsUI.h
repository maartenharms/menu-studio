#pragma once

namespace MTB::SettingsUI {
    // kDataLoaded, before Settings::Load(), as the settings load through FUCK.
    // Connects, registers the sidebar page and installs the action bar.
    void Register();

    // Once a game is loaded. SPII's separate menu pose ships off; the first SPII
    // that has it gets it switched on, once, and after that it's the player's
    void SwitchOnSpiiSeparatePoseOnce();

    // The panel alone, drawn by the sidebar page and by the gear's popup
    void DrawPanelBody();

    // The popup's width, four background cards across, in the style it's drawn in
    [[nodiscard]] float PanelWidth();

    // Another plugin's settings as a tab after Menu Studio's own, by its title's
    // translation key. Its draw is called inside the tab, where it can open a
    // tab row of its own. Again with the same draw replaces it
    void AddPage(const char* a_title, void (*a_draw)(void*), void* a_userdata);
    void RemovePage(void (*a_draw)(void*));

    // The gear's popup, opened and drawn within the strip's window, as the two
    // calls have to meet in one context
    inline constexpr const char* kPopupId = "##ms_settings";
}
