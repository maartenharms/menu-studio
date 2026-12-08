#pragma once

#include "BackdropPolicy.h"

namespace MTB {
    // A set piece, from a [PieceN] section
    struct ParsedPiece {
        std::string mesh;
        float       x = 0.0f, y = 0.0f, z = 0.0f;
        float       fitRadius = 0.0f;  // scaled so its bound is this, else by scale
        float       scale = 1.0f;
        float       yawDeg = 0.0f;
        bool        tint = false;
    };

    // A background, from [Background] or [BackgroundN], so one file can hold dozens
    struct ParsedBackground {
        std::string name;      // from the pack's name when not given
        std::string image;     // a DDS, for an image background
        std::string dome;      // a dome mesh, otherwise
        std::string thumb;     // a card picture, a PNG under textures
        float       radius = BackdropPolicy::kBackgroundRadiusDefault;
        float       z = 0.0f;
        bool        faceCamera = false;
        float       yaw = 0.0f;
    };

    // A pack's manifest, in plain types. Not valid means skip the pack, and
    // the warnings say why or what was dropped.
    struct ParsedPack {
        std::string id;      // the file's stem
        std::string name;    // [Pack] name, required
        std::string author;  // [Pack] author
        std::string group;   // [Pack] group, the panel's heading

        bool                          hasBackground = false;  // backgrounds non-empty
        std::vector<ParsedBackground> backgrounds;
        // The first background, mirrored here by the parser
        std::string bgImage;
        std::string bgDome;
        float       bgRadius = BackdropPolicy::kBackgroundRadiusDefault;
        float       bgZ = 0.0f;
        bool        bgFaceCamera = false;
        float       bgYaw = 0.0f;

        bool        hasStage = false;
        std::string floorMesh;
        float       floorRadius = 600.0f;
        float       floorZ = -10.0f;
        std::vector<ParsedPiece> extras;

        bool                     valid = false;
        std::vector<std::string> warnings;
    };

    // A manifest from its text, with no file access
    ParsedPack ParseBackdropManifest(std::string_view a_iniText, std::string_view a_packId);
}
