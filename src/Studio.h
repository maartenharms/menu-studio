#pragma once

// The scene's lifetime. Show Player In Inventory owns the camera and the
// character, so the studio only dresses the scene around them: space, backdrop,
// declutter, lighting and mood. It comes up while a scene menu is open and SPII
// is presenting the player, and comes down when either stops, or around the
// player outside menus by its hotkey.
namespace MTB::Studio {
    // The menu watcher, through FUCK, so after FUCK::Connect at kDataLoaded.
    void Register();

    // The frame driver and the player-hide answer, at plugin load. Needs
    // VersionCheck::Run first, as the frame driver's site comes from it.
    void InstallHook();

    // Drops everything on a load or a new game, as the menus and the scene graph
    // die with it and no close events follow.
    void ForceReset();

    // The scene is up, or holding through a close so a menu switch doesn't flash.
    [[nodiscard]] bool Active();

    // Dressed outside menus by the hotkey, which toggles it. Outside menus only
    [[nodiscard]] bool DressedByKey();
    void               ToggleByKey();

    // A menu the scene could dress is open, ticked or not, so the strip shows
    // there and its settings stay in reach
    [[nodiscard]] bool MenuOpen();

    [[nodiscard]] bool RaceMenuOpen();

    // The scene menu last opened, empty with none open.
    [[nodiscard]] std::string CurrentMenu();
}
