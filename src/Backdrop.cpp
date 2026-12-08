#include "PCH.h"

#include "Backdrop.h"

#include "BackdropAnchorPolicy.h"
#include "BackdropImage.h"
#include "BackdropImagePolicy.h"
#include "CsCubemapBridge.h"
#include "Declutter.h"
#include "Offsets.h"
#include "Settings.h"
#include "Transition.h"

namespace {
    // BSModelDB::DBTraits::ArgsType, NG's layout. The demand adds "meshes\\"
    // itself and hands back the cache's template, shared with every placed
    // ref of that model, so it's cloned, never attached.
    struct ModelDBArgs {
        std::uint32_t lodMult{ 0 };
        std::uint32_t texLoadLevel{ 3 };
        bool          unk8{ true };
        bool          unk9{ false };
        bool          unkA{ true };
        bool          postProcess{ true };
    };
    static_assert(sizeof(ModelDBArgs) == 0xC);

    using DemandModel_t = std::int32_t (*)(const char*, RE::NiPointer<RE::NiNode>&,
                                           const ModelDBArgs&);
    // The engine's deep clone, as placed refs instance a template
    using NiClone_t = RE::NiAVObject* (*)(RE::NiAVObject*);

    REL::Relocation<DemandModel_t> g_demandModel{ MTB::Offsets::BSModelDBDemand };
    REL::Relocation<NiClone_t>     g_niClone{ MTB::Offsets::NiAVObjectClone };

    // Shader values the tint overwrites. A clone shares its properties and
    // materials with the cached template, so a write left in place would tint
    // every instance of the mesh after the menu. Saved at Apply, put back at Remove.
    struct TintBackup {
        RE::NiPointer<RE::BSGeometry> geom;
        bool                          isLighting{ false };
        bool                          hadOwnEmit{ false };
        bool                          hadEmissivePtr{ false };
        RE::NiColor                   emissive{};
        float                         emissiveMult{ 1.0f };
        RE::NiColorA                  baseColor{};
        float                         baseColorScale{ 1.0f };
    };

    // A piece to build. MTB_ in the name spares it from our own culls.
    struct PieceDef {
        std::string name;
        std::string mesh;
        std::string image;              // a DDS for the image sphere
        float       fitRadius{ 0.0f };  // scaled so its bound is this, when set
        float       scale{ 1.0f };      // otherwise
        float       x{ 0.0f }, y{ 0.0f }, z{ 0.0f };
        float       yawDeg{ 0.0f };
        bool        tint{ true };
        bool        dialable{ false };  // floor and dome, which the sliders refit
        bool        isDome{ false };    // picks the void's tint over the stage's
        bool        exactTint{ false }; // the tint colour as is, not a hue transfer
    };

    // The image sphere's texture swap, saved like TintBackup. The original
    // texture is held, as overwriting the material's pointer drops its ref.
    struct ImageBackup {
        RE::NiPointer<RE::BSGeometry>      geom;
        RE::NiPointer<RE::NiSourceTexture> tex;
        RE::BSFixedString                  path;
        float                              baseColorScale{ 1.0f };
    };

    struct Piece {
        PieceDef                      def;
        RE::NiPointer<RE::NiAVObject> node;
        std::vector<TintBackup>       tints;
        std::vector<ImageBackup>      images;
        float                         unitRadius{ 0.0f };  // bound radius at scale 1
    };
    std::vector<Piece> g_active;
    std::string   g_appliedStage;
    std::string   g_appliedBackground;
    int           g_appliedMode = 0;
    bool          g_up = false;
    bool          g_attemptedThisArm = false;  // so a bad path isn't retried every tick
    unsigned      g_settleRefitTicksRemaining = 0;
    unsigned      g_upTicks = 0;                // ticks since the pieces went up
    constexpr unsigned kOccluderTicks = 2;      // a new piece draws from the frame after
    std::uint32_t g_fitRevision = 0;

    // The resident occluder, see Backdrop.h. A null node is unbuilt.
    Piece g_occluder;

    RE::NiColor ToNi(const RE::Color& a_c) {
        return { a_c.red / 255.0f, a_c.green / 255.0f, a_c.blue / 255.0f };
    }
    RE::NiColor Lerp(const RE::NiColor& a_from, const RE::NiColor& a_to, float a_t) {
        return { a_from.red + (a_to.red - a_from.red) * a_t,
                 a_from.green + (a_to.green - a_from.green) * a_t,
                 a_from.blue + (a_to.blue - a_from.blue) * a_t };
    }

    // The floor takes the look's fill, as a lit stage. The void stays dark in
    // every look: the fog's hue with a little ambient, under a brightness cap.
    RE::NiColor PieceTint(const MTB::Settings::LookValues& a_look, bool a_isDome) {
        if (a_isDome) {
            RE::NiColor c = Lerp(ToNi(a_look.fog), ToNi(a_look.ambient), 0.12f);
            const float cap = MTB::Settings::GetSingleton().voidBrightnessCap;
            if (const float maxc = (std::max)({ c.red, c.green, c.blue });
                maxc > cap && maxc > 0.0001f) {
                const float s = cap / maxc;
                c = { c.red * s, c.green * s, c.blue * s };
            }
            return c;
        }
        return ToNi(a_look.fill);
    }

    // The custom void colour, when set, replaces the look's for the whole void
    void PushTint(Piece& a_piece, const MTB::Settings::LookValues& a_look, float a_brightness) {
        RE::NiColor tint = PieceTint(a_look, a_piece.def.isDome);
        {
            const auto& cfg = MTB::Settings::GetSingleton();
            if (cfg.voidColorOverride) {
                tint = RE::NiColor{ cfg.voidColor.red / 255.0f,
                                    cfg.voidColor.green / 255.0f,
                                    cfg.voidColor.blue / 255.0f };
            }
        }
        for (auto& backup : a_piece.tints) {
            auto* geom = backup.geom.get();
            if (!geom) {
                continue;
            }
            auto* prop = geom->GetGeometryRuntimeData()
                             .shaderProperty
                             .get();
            if (backup.isLighting) {
                auto* lighting = static_cast<RE::BSLightingShaderProperty*>(prop);
                if (lighting->emissiveColor) {
                    *lighting->emissiveColor = tint;
                }
                lighting->emissiveMult = a_brightness;
            } else if (auto* material = static_cast<RE::BSEffectShaderMaterial*>(
                           static_cast<RE::BSEffectShaderProperty*>(prop)->material)) {
                if (a_piece.def.exactTint) {
                    // The shell is the void's skin, so it's the colour exactly
                    material->baseColor = RE::NiColorA{ tint.red, tint.green, tint.blue,
                                                        backup.baseColor.alpha };
                    material->baseColorScale = a_brightness;
                } else {
                    // Star domes are additive, so a dark tint would black the
                    // stars out. The look's hue at the material's own brightness.
                    const float origMax = (std::max)({ backup.baseColor.red,
                                                       backup.baseColor.green,
                                                       backup.baseColor.blue });
                    const float tintMax = (std::max)({ tint.red, tint.green, tint.blue });
                    const float gain = tintMax > 0.001f ? origMax / tintMax : 0.0f;
                    material->baseColor = RE::NiColorA{ tint.red * gain, tint.green * gain,
                                                        tint.blue * gain,
                                                        backup.baseColor.alpha };
                    material->baseColorScale = backup.baseColorScale * a_brightness;
                }
            }
        }
    }

    // The engine's own dithered object fade, on our clone's fade node, so
    // nothing shared. A root that isn't a fade node pops in.
    void PushPieceFade(Piece& a_piece, float a_t) {
        if (auto* node = a_piece.node.get()) {
            if (auto* fade = node->AsFadeNode()) {
                fade->GetRuntimeData().currentFade = a_t;
            }
        }
    }

    void RestoreTints(Piece& a_piece) {
        for (auto& backup : a_piece.tints) {
            auto* geom = backup.geom.get();
            if (!geom) {
                continue;
            }
            auto* prop = geom->GetGeometryRuntimeData()
                             .shaderProperty
                             .get();
            if (!prop) {
                continue;
            }
            if (backup.isLighting) {
                auto* lighting = static_cast<RE::BSLightingShaderProperty*>(prop);
                if (!backup.hadOwnEmit) {
                    lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kOwnEmit,
                                       false);
                }
                if (backup.hadEmissivePtr && lighting->emissiveColor) {
                    *lighting->emissiveColor = backup.emissive;
                }
                lighting->emissiveMult = backup.emissiveMult;
            } else if (auto* material = static_cast<RE::BSEffectShaderMaterial*>(
                           static_cast<RE::BSEffectShaderProperty*>(prop)->material)) {
                material->baseColor = backup.baseColor;
                material->baseColorScale = backup.baseColorScale;
            }
        }
        a_piece.tints.clear();
    }

    // Saves what the tint will write, and turns own-emit on for lighting
    // shaders so the emissive colour renders
    void CollectTints(Piece& a_piece) {
        RE::BSVisit::TraverseScenegraphGeometries(
            a_piece.node.get(), [&](RE::BSGeometry* a_geom) {
                auto* prop = a_geom->GetGeometryRuntimeData()
                                 .shaderProperty
                                 .get();
                if (auto* lighting = netimmerse_cast<RE::BSLightingShaderProperty*>(prop)) {
                    TintBackup backup;
                    backup.geom = RE::NiPointer<RE::BSGeometry>{ a_geom };
                    backup.isLighting = true;
                    backup.hadOwnEmit = lighting->flags.any(
                        RE::BSShaderProperty::EShaderPropertyFlag::kOwnEmit);
                    backup.hadEmissivePtr = lighting->emissiveColor != nullptr;
                    if (lighting->emissiveColor) {
                        backup.emissive = *lighting->emissiveColor;
                    }
                    backup.emissiveMult = lighting->emissiveMult;
                    if (!backup.hadOwnEmit) {
                        lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kOwnEmit,
                                           true);
                    }
                    a_piece.tints.push_back(std::move(backup));
                } else if (auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(prop)) {
                    // The dome keeps its Z-write, or the shell paints over it
                    // whenever it sorts later
                    if (auto* material =
                            static_cast<RE::BSEffectShaderMaterial*>(effect->material)) {
                        TintBackup backup;
                        backup.geom = RE::NiPointer<RE::BSGeometry>{ a_geom };
                        backup.isLighting = false;
                        backup.baseColor = material->baseColor;
                        backup.baseColorScale = material->baseColorScale;
                        a_piece.tints.push_back(std::move(backup));
                    }
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
    }

    // Points the image sphere's material at the pack's DDS. Written and put
    // back rather than swapped for a new material, as SetMaterial would run
    // the shared one through the cache's release and spoil the template.
    void ApplyImage(Piece& a_piece) {
        const std::string rooted = MTB::BackdropImagePolicy::Rooted(a_piece.def.image);
        auto              tex = MTB::BackdropImage::Load(rooted);
        if (!tex) {
            spdlog::warn("backdrop: image '{}' didn't load, so '{}' keeps its own texture.",
                         rooted, a_piece.def.name);
            return;
        }
        int repointed = 0;
        RE::BSVisit::TraverseScenegraphGeometries(
            a_piece.node.get(), [&](RE::BSGeometry* a_geom) {
                auto* prop = a_geom->GetGeometryRuntimeData()
                                 .shaderProperty
                                 .get();
                auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(prop);
                auto* material = effect ? static_cast<RE::BSEffectShaderMaterial*>(
                                              effect->material)
                                        : nullptr;
                if (!material) {
                    return RE::BSVisit::BSVisitControl::kContinue;
                }
                ImageBackup backup;
                backup.geom = RE::NiPointer<RE::BSGeometry>{ a_geom };
                backup.tex = material->sourceTexture;
                backup.path = material->sourceTexturePath;
                backup.baseColorScale = material->baseColorScale;
                a_piece.images.push_back(std::move(backup));
                material->sourceTexture = tex;
                material->sourceTexturePath = rooted.c_str();
                // The shared property caches its passes, which would keep
                // sampling an earlier arm's texture
                effect->DoClearRenderPasses();
                ++repointed;
                return RE::BSVisit::BSVisitControl::kContinue;
            });
        if (repointed == 0) {
            spdlog::warn("backdrop: '{}' has no effect-shader geometry for image '{}'. "
                         "Is the mesh voidimage.nif?",
                         a_piece.def.name, rooted);
        }

        // The pack's baked cubemap to Community Shaders, so armour reflects the
        // image rather than a stale screen capture. CS reads it from disk.
        const std::string cube = MTB::BackdropImagePolicy::CubeSibling(rooted);
        std::error_code   cubeEc;
        if (!cube.empty() && std::filesystem::exists(cube, cubeEc)) {
            MTB::CsCubemapBridge::Push(cube);
        }

        // CS's height fog over the sphere's radius reads as a grey veil on the
        // picture, so it's lifted clear of the studio while the image is up
        MTB::CsCubemapBridge::SetFogFloor(100000.0f);
    }

    void RestoreImage(Piece& a_piece) {
        for (auto& backup : a_piece.images) {
            auto* geom = backup.geom.get();
            if (!geom) {
                continue;
            }
            auto* prop = geom->GetGeometryRuntimeData()
                             .shaderProperty
                             .get();
            auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(prop);
            auto* material =
                effect ? static_cast<RE::BSEffectShaderMaterial*>(effect->material) : nullptr;
            if (!material) {
                continue;
            }
            material->sourceTexture = backup.tex;
            material->sourceTexturePath = backup.path;
            material->baseColorScale = backup.baseColorScale;
            effect->DoClearRenderPasses();
        }
        if (!a_piece.images.empty()) {
            MTB::CsCubemapBridge::Clear();
            MTB::CsCubemapBridge::ClearFogFloor();
        }
        a_piece.images.clear();
    }

    // The image's brightness from the panel, as a daylight picture blows out
    // over the dark studio
    void PushImageBrightness(Piece& a_piece, float a_brightness) {
        for (auto& backup : a_piece.images) {
            auto* geom = backup.geom.get();
            if (!geom) {
                continue;
            }
            auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(
                geom->GetGeometryRuntimeData()
                    .shaderProperty
                    .get());
            auto* material =
                effect ? static_cast<RE::BSEffectShaderMaterial*>(effect->material) : nullptr;
            if (material) {
                material->baseColorScale = a_brightness;
            }
        }
    }

    // A background's yaw in degrees: its turn, plus the camera's when it
    // follows the camera, so it frames the same whichever way the player faced
    float BackgroundYawDeg(const MTB::Settings& a_cfg, const Piece& a_piece) {
        if (!a_piece.def.isDome) {
            return 0.0f;
        }
        const float turn = a_cfg.backgroundYawOffset;
        if (!a_cfg.backgroundFaceCamera) {
            return turn;
        }
        auto* camera = RE::PlayerCamera::GetSingleton();
        const float camYaw = camera ? camera->GetRuntimeData2().yaw : 0.0f;
        return camYaw * 57.2957795f + turn;
    }

    // An update copies world into previousWorld, which motion vectors are taken
    // from, and the paused menu never updates the piece again, so after a move
    // it looks moving for good and anti-aliasing smears it until it's rebuilt.
    // So they're matched after each fit.
    void SettleMotion(RE::NiAVObject* a_obj) {
        if (!a_obj) {
            return;
        }
        a_obj->previousWorld = a_obj->world;
        if (auto* node = a_obj->AsNode()) {
            for (auto& child : node->GetChildren()) {
                SettleMotion(child.get());
            }
        }
    }

    // Placed at the player in the parent's space, without assuming the cell
    // root is an identity transform. Stage pieces sit on world axes around the
    // feet.
    void FitTransform(Piece& a_piece, RE::NiNode* a_parent,
                      const RE::NiPoint3& a_playerPos) {
        const auto& def = a_piece.def;
        const float fit = def.fitRadius > 0.0f
                              ? def.fitRadius / (std::max)(a_piece.unitRadius, 1.0f)
                              : def.scale;

        const auto& pw = a_parent->world;
        const auto pwRotInv = pw.rotate.Transpose();
        const float invScale = pw.scale != 0.0f ? 1.0f / pw.scale : 1.0f;
        const RE::NiPoint3 world{ a_playerPos.x + def.x, a_playerPos.y + def.y,
                                  a_playerPos.z + def.z };

        RE::NiMatrix3 yaw;
        if (def.yawDeg != 0.0f) {
            yaw.EulerAnglesToAxesZXY(0.0f, 0.0f,
                                     def.yawDeg * 0.017453293f);
        }
        auto* node = a_piece.node.get();
        node->local.rotate = pwRotInv * yaw;
        node->local.translate = (pwRotInv * (world - pw.translate)) * invScale;
        node->local.scale = fit * invScale;

        RE::NiUpdateData ctx;
        ctx.time = 0.0f;
        node->Update(ctx);
        SettleMotion(node);
    }

    // The pieces the settings ask for: the shell and background in the void
    // and the dressing room, the floor and extras in the dressing room only
    std::vector<PieceDef> BuildDefs(const MTB::Settings& a_cfg) {
        std::vector<PieceDef> defs;
        // The star dome is additive, so whatever's behind its dark parts (ENB
        // mist, stray FX) shows as the background. An opaque sphere just
        // outside it, the loading screen's, makes the void's skin ours.
        if (!a_cfg.backdropShellMesh.empty() && a_cfg.IsVoidFamily()) {
            PieceDef shell;
            shell.name = "MTB_BackdropShell";
            shell.mesh = a_cfg.backdropShellMesh;
            shell.fitRadius = a_cfg.backdropDomeRadius * 1.08f;
            shell.z = a_cfg.backdropDomeZ;
            shell.tint = true;
            shell.isDome = true;
            shell.exactTint = true;
            shell.dialable = true;
            defs.push_back(std::move(shell));
        }
        if (!a_cfg.backdropDomeMesh.empty() && a_cfg.IsVoidFamily()) {
            PieceDef dome;
            dome.name = "MTB_BackdropDome";
            dome.mesh = a_cfg.backdropDomeMesh;
            dome.fitRadius = a_cfg.backdropDomeRadius;
            dome.z = a_cfg.backdropDomeZ;
            // The image sphere shows as authored, as the void's tint would
            // black it out. The image goes only on it, never a vanilla dome.
            const bool imageSphere =
                a_cfg.backdropDomeMesh.find("voidimage") != std::string::npos;
            dome.tint = !imageSphere;
            if (imageSphere) {
                dome.image = a_cfg.backdropBackgroundImage;
            }
            // The flat void-colour sphere (Blank) takes the colour exactly
            dome.exactTint = a_cfg.backdropDomeMesh.find("voidcolor") != std::string::npos;
            dome.dialable = true;
            dome.isDome = true;
            defs.push_back(std::move(dome));
            // The skills menu's stars are a separate mesh. Additive against the
            // additive dome, so draw order doesn't matter, and centred lower
            // than the shell so their depth sort is settled.
            if (!a_cfg.backdropStarsMesh.empty()) {
                PieceDef stars;
                stars.name = "MTB_BackdropStars";
                stars.mesh = a_cfg.backdropStarsMesh;
                stars.fitRadius = a_cfg.backdropDomeRadius * 0.9f;
                stars.z = -300.0f;
                stars.tint = true;
                stars.dialable = true;
                stars.isDome = true;
                defs.push_back(std::move(stars));
            }
        }
        // The stage gives way to a bench, seat or chest in reach, as its raised
        // parts would cut through them
        if (a_cfg.declutterMode == 3 && !MTB::Declutter::PropWithin(a_cfg.backdropFloorRadius)) {
            if (!a_cfg.backdropFloorMesh.empty()) {
                PieceDef floor;
                floor.name = "MTB_BackdropFloor";
                floor.mesh = a_cfg.backdropFloorMesh;
                floor.fitRadius = a_cfg.backdropFloorRadius;
                floor.z = a_cfg.FloorHeight();
                floor.tint = true;
                floor.dialable = true;
                floor.isDome = false;
                defs.push_back(std::move(floor));
            }
            int index = 0;
            for (const auto& extra : a_cfg.ActiveStageExtras()) {
                PieceDef def;
                def.name = "MTB_StagePiece" + std::to_string(index++);
                def.mesh = extra.mesh;
                def.fitRadius = extra.fitRadius;
                def.scale = extra.scale;
                def.x = extra.x;
                def.y = extra.y;
                def.z = extra.z;
                def.yawDeg = extra.yawDeg;
                def.tint = extra.tint;
                defs.push_back(std::move(def));
            }
        }
        return defs;
    }
}

namespace MTB::Backdrop {
    void Apply() {
        const auto& cfg = Settings::GetSingleton();
        if (g_up || !cfg.IsVoidFamily()) {
            return;
        }
        g_attemptedThisArm = true;

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return;
        }
        auto* playerRoot = player->Get3D(false);
        auto* parent = playerRoot ? playerRoot->parent : nullptr;
        if (!parent) {
            spdlog::warn("backdrop: no scene parent, so no backdrop.");
            return;
        }

        const auto playerPos = player->GetPosition();
        const auto look = cfg.CurrentLook();
        auto defs = BuildDefs(cfg);
        g_active.clear();
        g_active.reserve(defs.size());
        g_settleRefitTicksRemaining = MTB::BackdropAnchorPolicy::kSettledRefitFrames;
        g_upTicks = 0;
        int up = 0;

        for (auto& def : defs) {
            RE::NiPointer<RE::NiNode> model;
            const ModelDBArgs args{};
            const auto code = g_demandModel(def.mesh.c_str(), model, args);
            if (code != 0 || !model) {
                spdlog::warn("backdrop: couldn't load '{}' (error {}), so it's skipped.",
                             def.mesh, code);
                continue;
            }

            auto* clone = g_niClone(model.get());
            if (!clone) {
                spdlog::warn("backdrop: couldn't clone '{}', so it's skipped.", def.mesh);
                continue;
            }
            auto& piece = g_active.emplace_back();
            piece.def = std::move(def);
            piece.node = RE::NiPointer<RE::NiAVObject>{ clone };
            clone->name = piece.def.name.c_str();

            // The template's bound, or one update's, or a guess
            float radius = clone->worldBound.radius;
            if (radius < 1.0f) {
                RE::NiUpdateData ctx;
                ctx.time = 0.0f;
                clone->Update(ctx);
                radius = clone->worldBound.radius;
            }
            if (radius < 1.0f) {
                spdlog::warn("backdrop: '{}' has no bound, so it's taken as 512 across.",
                             piece.def.mesh);
                radius = 512.0f;
            }
            piece.unitRadius = radius;

            parent->AttachChild(clone, true);
            piece.def.yawDeg = BackgroundYawDeg(cfg, piece);
            FitTransform(piece, parent, playerPos);
            if (piece.def.tint) {
                CollectTints(piece);
            }
            if (!piece.def.image.empty()) {
                ApplyImage(piece);
            }
            ++up;
        }

        g_up = up > 0;
        g_appliedStage = cfg.backdropStage;
        g_appliedBackground = cfg.backdropBackground;
        g_appliedMode = cfg.declutterMode;
        g_fitRevision = cfg.revision;
        if (g_up) {
            // At the transition's value, so a fresh arm fades in from 0 and a
            // mid-menu rebuild lands at full
            const float t = Transition::Value();
            for (auto& piece : g_active) {
                PushPieceFade(piece, t);
                PushTint(piece, look, cfg.backdropBrightness * t);
                PushImageBrightness(piece, cfg.backdropImageBrightness * t);
            }
            spdlog::info("backdrop: '{}'{}{} up, {} piece(s).", g_appliedBackground,
                         cfg.declutterMode == 3 ? " on " : "",
                         cfg.declutterMode == 3 ? g_appliedStage : std::string{}, up);
        }
    }

    void Warm() {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.IsVoidFamily()) {
            return;
        }
        static std::string s_warmed;
        const std::string sig = cfg.backdropShellMesh + "|" + cfg.backdropDomeMesh + "|" +
                                std::to_string(cfg.declutterMode);
        if (sig == s_warmed) {
            return;
        }
        for (const auto& def : BuildDefs(cfg)) {
            RE::NiPointer<RE::NiNode> model;
            const ModelDBArgs       args{};
            g_demandModel(def.mesh.c_str(), model, args);
        }
        s_warmed = sig;
    }

    bool OccluderShow() {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.IsVoidFamily() || cfg.backdropShellMesh.empty()) {
            return false;
        }
        // An untinted copy of the shell, just outside it (1.10 to its 1.08), so
        // the real shell is in front once it draws
        const auto occluderDef = [&cfg] {
            PieceDef d;
            d.name      = "MTB_GapOccluder";
            d.mesh      = cfg.backdropShellMesh;
            d.fitRadius = cfg.backdropDomeRadius * 1.10f;
            d.z         = cfg.backdropDomeZ;
            d.tint      = false;
            return d;
        };

        auto* player     = RE::PlayerCharacter::GetSingleton();
        auto* playerRoot = player ? player->Get3D(false) : nullptr;
        auto* parent     = playerRoot ? playerRoot->parent : nullptr;
        if (!parent) {
            return false;
        }
        // Built while it's alive and under the current parent, which a cell
        // change or 3D rebuild changes. Only the pointers are compared, so a
        // dead old parent is never touched.
        const bool resident = g_occluder.node && g_occluder.node->parent == parent;
        if (!resident) {
            g_occluder.node.reset();
            RE::NiPointer<RE::NiNode> model;
            const ModelDBArgs       args{};
            if (g_demandModel(cfg.backdropShellMesh.c_str(), model, args) != 0 || !model) {
                return false;
            }
            auto* clone = g_niClone(model.get());
            if (!clone) {
                return false;
            }
            g_occluder      = Piece{};
            g_occluder.def  = occluderDef();
            g_occluder.node = RE::NiPointer<RE::NiAVObject>{ clone };
            clone->name     = g_occluder.def.name.c_str();
            float radius = clone->worldBound.radius;
            if (radius < 1.0f) {
                RE::NiUpdateData u;
                u.time = 0.0f;
                clone->Update(u);
                radius = clone->worldBound.radius;
            }
            g_occluder.unitRadius = radius > 1.0f ? radius : 512.0f;
            parent->AttachChild(clone, true);
        }
        // Fitted and shown in the same frame, as the render's cull walk reads
        // the flag live
        g_occluder.def = occluderDef();  // the size and height may have moved
        FitTransform(g_occluder, parent, player->GetPosition());
        g_occluder.node->SetAppCulled(false);
        return resident;
    }

    void OccluderHide() {
        if (g_occluder.node) {
            g_occluder.node->SetAppCulled(true);
        }
    }

    void OccluderPrewarm() {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.IsVoidFamily() || cfg.backdropShellMesh.empty()) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* playerRoot = player ? player->Get3D(false) : nullptr;
        auto* parent = playerRoot ? playerRoot->parent : nullptr;
        if (!parent || (g_occluder.node && g_occluder.node->parent == parent)) {
            return;
        }
        Warm();
        OccluderShow();
        OccluderHide();
    }

    void OccluderDrop() {
        if (g_occluder.node) {
            if (auto* p = g_occluder.node->parent) {
                p->DetachChild2(g_occluder.node.get());
            }
            g_occluder.node.reset();
        }
    }

    void Tick() {
        const auto& cfg = Settings::GetSingleton();
        // The space changed mid-menu to one without a void
        if (g_up && !cfg.IsVoidFamily()) {
            Remove();
            OccluderHide();
            return;
        }
        if (!g_up) {
            if (cfg.IsVoidFamily() && !g_attemptedThisArm) {
                Apply();
            }
            if (!g_up) {
                return;
            }
        }

        // A save refits the pieces, and a new background, stage or space
        // rebuilds them, as those decide which pieces exist
        const bool refit = cfg.revision != g_fitRevision;
        const bool modeChanged = g_appliedMode != cfg.declutterMode;
        if (refit || modeChanged) {
            g_fitRevision = cfg.revision;
            const bool setChanged =
                modeChanged || g_appliedStage != cfg.backdropStage ||
                g_appliedBackground != cfg.backdropBackground;
            if (setChanged) {
                OccluderShow();  // over the frame before the new pieces draw
                Remove();
                Apply();
                return;
            }
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* playerRoot = player ? player->Get3D(false) : nullptr;
        auto* parent = playerRoot ? playerRoot->parent : nullptr;

        // A 3D rebuild (a sex change from a looks preset, say) moves the scene
        // parent, and the refit below skips pieces under another parent, so
        // the set goes up again under the new one
        if (parent) {
            const bool orphaned = std::any_of(g_active.begin(), g_active.end(), [&](const Piece& a_piece) {
                return a_piece.node && a_piece.node->parent != parent;
            });
            if (orphaned) {
                OccluderShow();
                Remove();
                Apply();
                return;
            }
        }

        // The occluder's job is done once the shell's drawing, and left up just
        // outside it, the two fight for the same depth and the background fizzes
        if (++g_upTicks == kOccluderTicks) {
            OccluderHide();
        }

        const auto look = cfg.CurrentLook();
        const float t = Transition::Value();
        for (auto& piece : g_active) {
            auto* node = piece.node.get();
            if (!node) {
                continue;
            }
            // A background facing the camera turns with it, refitted only when
            // the yaw moved
            const float wantYaw = BackgroundYawDeg(cfg, piece);
            const bool yawChanged = std::abs(wantYaw - piece.def.yawDeg) > 0.05f;
            const bool settleRefit =
                MTB::BackdropAnchorPolicy::ShouldRefitAfterArm(
                    piece.def.isDome, g_settleRefitTicksRemaining);
            if (piece.def.dialable && parent && node->parent == parent &&
                (refit || yawChanged || settleRefit)) {
                // The sliders' values. The shell stays 1.08 times the dome.
                if (refit) {
                    if (piece.def.exactTint && piece.def.isDome) {
                        piece.def.fitRadius = cfg.backdropDomeRadius * 1.08f;
                    } else {
                        piece.def.fitRadius = piece.def.isDome ? cfg.backdropDomeRadius
                                                               : cfg.backdropFloorRadius;
                    }
                    piece.def.z = piece.def.isDome ? cfg.backdropDomeZ : cfg.FloorHeight();
                }
                piece.def.yawDeg = wantYaw;
                FitTransform(piece, parent, player->GetPosition());
            }
            // A stray cull (another mod, or a sweep's restore) would blank it
            if (node->GetAppCulled()) {
                node->SetAppCulled(false);
            }
            PushPieceFade(piece, t);
            if (piece.def.tint) {
                PushTint(piece, look, cfg.backdropBrightness * t);
            }
            PushImageBrightness(piece, cfg.backdropImageBrightness * t);
        }
        if (g_settleRefitTicksRemaining > 0) {
            --g_settleRefitTicksRemaining;
        }
    }

    // The fade alone, no refits or rebuilds, as the pieces dissolve with the
    // world live again and Remove lands at the end. The occluder backs the
    // dithered shell meanwhile.
    void PushFade() {
        if (!g_up) {
            return;
        }
        OccluderShow();
        const auto& cfg = Settings::GetSingleton();
        const auto look = cfg.CurrentLook();
        const float t = Transition::Value();
        for (auto& piece : g_active) {
            PushPieceFade(piece, t);
            if (piece.def.tint) {
                PushTint(piece, look, cfg.backdropBrightness * t);
            }
            PushImageBrightness(piece, cfg.backdropImageBrightness * t);
        }
    }

    void Remove() {
        g_attemptedThisArm = false;
        g_settleRefitTicksRemaining = 0;
        if (!g_up) {
            return;
        }
        for (auto& piece : g_active) {
            RestoreTints(piece);
            RestoreImage(piece);
            if (piece.node) {
                if (auto* parent = piece.node->parent) {
                    parent->DetachChild2(piece.node.get());
                }
                piece.node.reset();
            }
        }
        g_active.clear();
        g_appliedStage.clear();
        g_appliedBackground.clear();
        g_appliedMode = 0;
        g_up = false;
    }
}
