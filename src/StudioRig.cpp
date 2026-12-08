#include "PCH.h"

#include "StudioRig.h"

#include "CompanionShotPolicy.h"
#include "Declutter.h"
#include "Offsets.h"
#include "Settings.h"
#include "Transition.h"

#include "FUCK/FUCK_Camera.h"

namespace {
    // po3's layout, checked against the 1.5.97 AddLight (its shadow branch
    // reads +0x01 and +0x08). Dynamic, as a static light added mid-session
    // never joins the geometry's light lists, while dynamic ones are gathered
    // each frame, as a torch equipped in a paused menu is.
    struct LightCreateParams {
        bool                dynamic{ true };        // 00
        bool                shadowLight{ false };   // 01
        bool                portalStrict{ false };  // 02
        bool                affectLand{ true };     // 03
        bool                affectWater{ false };   // 04
        bool                neverFades{ true };     // 05
        float               fov{ 0.0f };            // 08
        float               falloff{ 1.0f };        // 0C
        float               nearDistance{ 5.0f };   // 10
        float               depthBias{ 1.0f };      // 14
        std::uint32_t       sceneGraphIndex{ 0 };   // 18
        RE::NiAVObject*     restrictedNode{ nullptr };  // 20
        void*               lensFlareData{ nullptr };   // 28
    };
    static_assert(sizeof(LightCreateParams) == 0x30);

    using CreatePointLight_t = RE::NiPointLight* (*)();
    using AddLight_t = RE::BSLight* (*)(RE::ShadowSceneNode*, RE::NiLight*,
                                        const LightCreateParams*);
    using RemoveLight_t = void (*)(RE::ShadowSceneNode*, RE::NiPointer<RE::BSLight>&);

    REL::Relocation<CreatePointLight_t> g_createPointLight{ MTB::Offsets::NiPointLightCreate };
    REL::Relocation<AddLight_t>         g_addLight{ MTB::Offsets::ShadowSceneAddLight };
    REL::Relocation<RemoveLight_t>      g_removeLight{ MTB::Offsets::ShadowSceneRemoveLight };

    struct RigSpec {
        const char* name;
        float       angleOffset;  // radians from the subject's facing
        float       distance;
        float       zOffset;
        RE::NiColor color;
        float       radius;
        float       fade;
    };
    // The subject faces the camera, so the key is front-left and high, the
    // fill front-right and low, and the rim behind and high
    constexpr std::array<RigSpec, 3> kRig{ {
        { "MTB_RigKey", 0.66f, 150.0f, 115.0f, { 1.00f, 0.95f, 0.87f }, 380.0f, 2.0f },
        { "MTB_RigFill", -0.84f, 175.0f, 55.0f, { 0.72f, 0.78f, 0.90f }, 420.0f, 1.0f },
        { "MTB_RigRim", 3.27f, 130.0f, 150.0f, { 1.00f, 1.00f, 1.00f }, 320.0f, 1.6f },
    } };

    struct ActiveLight {
        RE::NiPointer<RE::NiPointLight> node;
        RE::NiPointer<RE::BSLight>      bsLight;
    };
    std::array<ActiveLight, kRig.size()> g_active{};
    bool g_rigUp = false;

    // What the rig is pointed at. Alone, spread is 0 and everything below is
    // the plain one-subject arithmetic.
    struct Framing {
        RE::NiPoint3  centre{};
        float         heading{ 0.0f };
        float         spread{ 0.0f };  // between the two subjects
        std::uint32_t subject{ 0 };    // who the key's on: the companion when framed
    };

    Framing g_framing{};  // as the lights were last placed

    // A pair's front is the camera's, as two people have no one facing. The
    // bearing from a_centre to the camera, as a Skyrim yaw (0 along +Y), or
    // a_fallback with the camera near overhead, where atan2 gives noise. A
    // whole unit, as a person is about 120 tall.
    float CameraBearing(const RE::NiPoint3& a_centre, float a_fallback) {
        auto* cam = RE::PlayerCamera::GetSingleton();
        auto* root = cam ? cam->cameraRoot.get() : nullptr;
        if (!root) {
            return a_fallback;
        }
        const RE::NiPoint3 d = root->world.translate - a_centre;
        if (std::fabs(d.x) < 1.0f && std::fabs(d.y) < 1.0f) {
            return a_fallback;
        }
        return std::atan2(d.x, d.y);
    }

    bool g_pairLatched = false;  // CompanionShotPolicy hysteresis, reset by Apply

    // Why the rig is lighting one subject, logged once per reason
    enum class Reject { kNone, kNoCompanion, kNoTarget3D, kCulled, kOtherCell, kTooFar,
                        kDifferentLevel };
    Reject g_lastReject = Reject::kNone;

    const char* RejectWhy(Reject a_r) {
        switch (a_r) {
        case Reject::kNoTarget3D:     return "the companion has no 3D";
        case Reject::kOtherCell:      return "the companion is in another cell";
        case Reject::kTooFar:         return "they're too far apart for one shot";
        case Reject::kDifferentLevel: return "one is above the other";
        default:                      return "";
        }
    }

    // The body's facing rather than the heading, as camera turns and the spin
    // turn the 3D and leave the heading behind, which would key the back
    float BodyFacing(RE::Actor* a_actor) {
        if (const auto* body = a_actor->Get3D(false)) {
            const auto& r = body->local.rotate;
            return std::atan2(r.entry[0][1], r.entry[1][1]);
        }
        return a_actor->GetAngleZ();
    }

    Framing ComputeFraming(RE::PlayerCharacter* a_player) {
        Framing f;
        f.centre = a_player->GetPosition();
        f.heading = BodyFacing(a_player);
        f.subject = a_player->GetFormID();

        // Someone shown in the player's place is lit alone
        if (auto* other = MTB::Declutter::ShownOther(); other && !FUCK::IsCameraSubject(a_player)) {
            g_pairLatched = false;
            g_lastReject = Reject::kNone;
            f.centre = other->GetPosition();
            f.heading = BodyFacing(other);
            f.subject = other->GetFormID();
            return f;
        }

        const auto reject = [&](Reject a_why) -> Framing {
            g_pairLatched = false;
            if (g_lastReject != a_why) {
                g_lastReject = a_why;
                if (const char* why = RejectWhy(a_why); *why) {
                    spdlog::debug("studio rig: lighting the player alone, as {}.", why);
                }
            }
            return f;
        };

        const auto companion = MTB::Declutter::FramedCompanion().get();
        if (!companion || companion.get() == a_player) {
            return reject(Reject::kNoCompanion);
        }
        auto* other3D = companion->Get3D();
        if (!other3D) {
            return reject(Reject::kNoTarget3D);
        }
        // Not a reject: the sweep that culled her ran before she was named,
        // and the next one shows her. Still culled sweeps later is a fault.
        if (other3D->GetAppCulled() && g_lastReject != Reject::kCulled) {
            g_lastReject = Reject::kCulled;
            spdlog::debug("studio rig: the companion is still culled from before she was named.");
        }
        auto* cell = a_player->GetParentCell();
        if (!cell || companion->GetParentCell() != cell) {
            return reject(Reject::kOtherCell);
        }
        const auto other = companion->GetPosition();
        // The player's off screen, so she's lit alone. Declutter's answer, so
        // the two agree on who's showing.
        if (MTB::Declutter::PlayerHiddenForCompanion()) {
            g_pairLatched = false;
            g_lastReject = Reject::kNone;
            f.centre = other;
            f.heading = BodyFacing(companion.get());
            f.spread = 0.0f;
            f.subject = companion->GetFormID();
            return f;
        }
        const RE::NiPoint3 d = other - f.centre;
        const auto sep = MTB::CompanionShotPolicy::SeparationOf(d.x, d.y, d.z);
        if (!MTB::CompanionShotPolicy::SameLevel(sep, g_pairLatched)) {
            return reject(Reject::kDifferentLevel);
        }
        if (!MTB::CompanionShotPolicy::CloseEnough(sep, g_pairLatched)) {
            return reject(Reject::kTooFar);
        }
        const float spread = f.centre.GetDistance(other);

        g_pairLatched = true;
        g_lastReject = Reject::kNone;
        f.spread = spread;
        f.centre = RE::NiPoint3{ (f.centre.x + other.x) * 0.5f,
                                 (f.centre.y + other.y) * 0.5f,
                                 (f.centre.z + other.z) * 0.5f };
        f.heading = CameraBearing(f.centre, f.heading);
        f.subject = companion->GetFormID();
        return f;
    }

    // A pair: the lights step back by half the spread, so the two stand where
    // one did, and the reach scales by the same factor. It multiplies, as
    // brightness follows distance over radius, and adding to both would slide
    // the far subject along the falloff. It can't hold the three-point ratio
    // for both subjects at once; that would take two rigs. 1 alone.
    float RigScale(const RigSpec& a_spec, const Framing& a_f) {
        if (a_f.spread <= 0.0f || a_spec.distance <= 0.0f) {
            return 1.0f;
        }
        return (a_spec.distance + a_f.spread) / a_spec.distance;
    }

    // Height scales too, as the engine shades on 3D distance and a fixed
    // height would flatten the key into a frontal wash and rake the rim
    // across the floor
    RE::NiPoint3 LightWorldPos(const RigSpec& a_spec, const Framing& a_f) {
        const float a = a_f.heading + a_spec.angleOffset;
        const float d = a_spec.distance + a_f.spread * 0.5f;
        return RE::NiPoint3{ a_f.centre.x + std::sin(a) * d,
                             a_f.centre.y + std::cos(a) * d,
                             a_f.centre.z + a_spec.zOffset * RigScale(a_spec, a_f) };
    }

    float LightRadius(const RigSpec& a_spec, const Framing& a_f) {
        return a_spec.radius * RigScale(a_spec, a_f);
    }

    // Only a real change re-places the lights, as people sway a unit or two.
    // Headings wrap, so they're compared the short way round, or a bearing
    // crossing pi would read as a full turn.
    bool FramingMoved(const Framing& a_now, const Framing& a_was) {
        constexpr float kTwoPi = 6.2831853f;
        float dh = std::fmod(a_now.heading - a_was.heading, kTwoPi);
        if (dh > kTwoPi * 0.5f) {
            dh -= kTwoPi;
        } else if (dh < -kTwoPi * 0.5f) {
            dh += kTwoPi;
        }
        return a_now.centre.GetDistance(a_was.centre) > 8.0f ||
               std::fabs(a_now.spread - a_was.spread) > 8.0f ||
               std::fabs(dh) > 0.05f;
    }

    // The shadow scene node the lights went to, held until Remove, as finding
    // it again from the player at teardown can fail and leave the rig lighting
    // gameplay until a load. As NiAVObject, as its NiNode base is private in NG.
    RE::NiPointer<RE::NiAVObject> g_ssnHold;

    // Colour and strength from the look in effect each tick, so sliders and
    // the clock show at once, times the transition's fade
    void PushConfig(std::size_t a_index, RE::NiPointLight* a_light,
                    const MTB::Settings::LookValues& a_look) {
        const auto& cfg = MTB::Settings::GetSingleton();
        const auto& lc = a_index == 0 ? a_look.key
                       : a_index == 1 ? a_look.fillLight
                                      : a_look.rim;
        auto& data = a_light->GetLightRuntimeData();
        data.diffuse = RE::NiColor{ lc.color.red / 255.0f, lc.color.green / 255.0f,
                                    lc.color.blue / 255.0f };
        data.fade = lc.enabled
                        ? kRig[a_index].fade * lc.intensity * cfg.rigBrightness *
                              MTB::Transition::Value()
                        : 0.0f;
    }

    // By RTTI name, as NG's private NiNode base blocks netimmerse_cast
    RE::ShadowSceneNode* FindShadowSceneNode(RE::NiAVObject* a_from) {
        for (auto* node = a_from ? a_from->parent : nullptr; node; node = node->parent) {
            if (const auto* rtti = node->GetRTTI();
                rtti && rtti->name && std::strcmp(rtti->name, "ShadowSceneNode") == 0) {
                return reinterpret_cast<RE::ShadowSceneNode*>(node);
            }
        }
        return nullptr;
    }
}

namespace MTB::StudioRig {
    // Hung off the player's scene parent, never the backdrop, so it needs no
    // space and can run in Off and Scene view (bRigWithoutSpace)
    void Apply() {
        const auto& cfg = Settings::GetSingleton();
        if (g_rigUp || !cfg.RigAllowed()) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* playerRoot = player ? player->Get3D(false) : nullptr;
        auto* parent = playerRoot ? playerRoot->parent : nullptr;
        auto* ssn = FindShadowSceneNode(playerRoot);
        if (!parent || !ssn) {
            spdlog::warn("studio rig: no scene parent or shadow scene node, so no rig.");
            return;
        }
        g_ssnHold = RE::NiPointer<RE::NiAVObject>{ reinterpret_cast<RE::NiAVObject*>(ssn) };

        g_pairLatched = false;
        g_lastReject = Reject::kNone;
        const Framing framing = ComputeFraming(player);
        g_framing = framing;

        // In the parent's space, without assuming it's an identity transform
        const auto& pw = parent->world;
        const auto pwRotInv = pw.rotate.Transpose();
        const float invScale = pw.scale != 0.0f ? 1.0f / pw.scale : 1.0f;

        int up = 0;
        for (std::size_t i = 0; i < kRig.size(); ++i) {
            const auto& spec = kRig[i];
            auto* light = g_createPointLight();
            if (!light) {
                continue;
            }
            light->name = spec.name;
            const float radius = LightRadius(spec, framing);
            auto& data = light->GetLightRuntimeData();
            data.ambient = RE::NiColor{ 0.0f, 0.0f, 0.0f };
            data.radius = RE::NiPoint3{ radius, radius, radius };
            PushConfig(i, light, cfg.CurrentLook());

            const RE::NiPoint3 world = LightWorldPos(spec, framing);
            parent->AttachChild(light, true);
            light->local.translate = (pwRotInv * (world - pw.translate)) * invScale;
            light->world.rotate = RE::NiMatrix3();
            light->world.translate = world;
            light->world.scale = 1.0f;
            // A new light's bound is zero, and lights are gathered by bound, so
            // it would light nothing
            light->worldBound.center = world;
            light->worldBound.radius = radius;

            LightCreateParams params{};
            auto* bsLight = g_addLight(ssn, light, &params);
            if (!bsLight) {
                spdlog::warn("studio rig: the engine refused '{}'.", spec.name);
                if (auto* p = light->parent) {
                    p->DetachChild2(light);
                }
                continue;
            }
            g_active[i].node = RE::NiPointer<RE::NiPointLight>{ light };
            g_active[i].bsLight = RE::NiPointer<RE::BSLight>{ bsLight };
            ++up;
        }
        g_rigUp = up > 0;
    }

    void Tick() {
        const auto& cfg = MTB::Settings::GetSingleton();
        // The rig turned off or on, or the space changed, mid-menu
        if (g_rigUp && !cfg.RigAllowed()) {
            MTB::StudioRig::Remove();
            return;
        }
        if (!g_rigUp && cfg.RigAllowed()) {
            MTB::StudioRig::Apply();
        }
        if (!g_rigUp) {
            return;
        }
        // Follows the framing, as a companion can be named long after the rig
        // went up
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            const Framing now = ComputeFraming(player);
            // Alone it isn't re-placed as the subject moves, or under Souls it
            // would chase a walking player each frame, and a spin turns them
            // in its light. A new subject always re-places (Fitting Room's NPC
            // with the player hidden is alone too), as does a pair moving or
            // breaking up.
            const bool pairInvolved = now.spread > 0.0f || g_framing.spread > 0.0f;
            const bool subjectChanged = now.subject != g_framing.subject;
            if (subjectChanged || (pairInvolved && FramingMoved(now, g_framing))) {
                for (std::size_t i = 0; i < g_active.size(); ++i) {
                    auto* light = g_active[i].node.get();
                    // The light's own parent, as an equip or a load door can
                    // move the player's, and local and world would then be in
                    // different spaces
                    auto* parent = light ? light->parent : nullptr;
                    if (!light || !parent) {
                        continue;
                    }
                    const auto& pw = parent->world;
                    const auto pwRotInv = pw.rotate.Transpose();
                    const float invScale = pw.scale != 0.0f ? 1.0f / pw.scale : 1.0f;
                    const auto& spec = kRig[i];
                    const RE::NiPoint3 world = LightWorldPos(spec, now);
                    const float radius = LightRadius(spec, now);
                    light->local.translate = (pwRotInv * (world - pw.translate)) * invScale;
                    light->world.translate = world;
                    light->worldBound.center = world;
                    light->worldBound.radius = radius;
                    light->GetLightRuntimeData().radius =
                        RE::NiPoint3{ radius, radius, radius };
                }
                g_framing = now;
            }
        }
        // The engine can recompute world data or reset bounds, so they're held
        // as placed, and un-culled in case a sweep's restore flagged them
        const auto look = cfg.CurrentLook();
        for (std::size_t i = 0; i < g_active.size(); ++i) {
            if (auto* light = g_active[i].node.get()) {
                light->worldBound.center = light->world.translate;
                light->worldBound.radius = light->GetLightRuntimeData().radius.x;
                if (light->GetAppCulled()) {
                    light->SetAppCulled(false);
                }
                PushConfig(i, light, look);
            }
        }
    }

    // The fade alone, no placing, as the world's live again
    void PushFade() {
        if (!g_rigUp) {
            return;
        }
        const auto look = MTB::Settings::GetSingleton().CurrentLook();
        for (std::size_t i = 0; i < g_active.size(); ++i) {
            if (auto* light = g_active[i].node.get()) {
                PushConfig(i, light, look);
            }
        }
    }

    void ToggleThisSession(const char* a_source) {
        auto& cfg = MTB::Settings::GetSingleton();
        cfg.rigOffThisSession = !cfg.rigOffThisSession;
        spdlog::info("studio rig: {} turned the lights {} for this session.", a_source,
                     cfg.rigOffThisSession ? "off" : "on");
    }

    void Remove() {
        if (!g_rigUp) {
            g_ssnHold.reset();
            return;
        }
        // The held node, or a fresh find from the player as a fallback
        auto* ssn = g_ssnHold
            ? reinterpret_cast<RE::ShadowSceneNode*>(g_ssnHold.get())
            : FindShadowSceneNode(
                  RE::PlayerCharacter::GetSingleton()
                      ? RE::PlayerCharacter::GetSingleton()->Get3D(false)
                      : nullptr);
        int leaked = 0;
        for (auto& active : g_active) {
            if (active.bsLight) {
                if (ssn) {
                    g_removeLight(ssn, active.bsLight);
                } else {
                    ++leaked;
                }
            }
            active.bsLight.reset();
            if (active.node) {
                if (auto* p = active.node->parent) {
                    p->DetachChild2(active.node.get());
                }
                active.node.reset();
            }
        }
        g_rigUp = false;
        g_ssnHold.reset();
        if (leaked > 0) {
            spdlog::warn("studio rig: {} light(s) couldn't be taken out, as the shadow scene "
                         "node was gone, so they may light gameplay until a load.",
                         leaked);
        }
    }
}
