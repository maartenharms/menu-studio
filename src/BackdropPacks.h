#pragma once

#include "Settings.h"  // BackgroundPreset, StagePreset, StagePiece

namespace MTB::BackdropPacks {
    // The shipped presets and the packs in Data\FUCKs\Menu Studio\backdrops,
    // read again. Only with no dressed menu open (Settings::Load), as it
    // invalidates the spans below.
    void Scan();

    std::span<const BackgroundPreset> Backgrounds();  // built-ins first, then packs
    std::span<const StagePreset>      Stages();        // built-ins first, then packs

    // How many of Backgrounds() are the shipped ones, at the front
    std::size_t BuiltinBackgroundCount();

    // The author of the pack a preset came from, empty for shipped ones. Valid
    // until the next Scan.
    std::string_view AuthorOf(std::string_view a_presetName);
}
