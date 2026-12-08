#include "PCH.h"

#include "CompanionShotPolicy.h"
#include "Declutter.h"
#include "DeclutterRefPolicy.h"

#include "PathCullPolicy.h"
#include "Settings.h"

#include "FUCK/FUCK_Camera.h"

namespace {
    // Refs we culled, only those that were showing, so a restore never shows
    // what another mod hid. Handles, as a quickload kills the refs.
    std::vector<RE::ObjectRefHandle> g_hidden;

    // Nodes we culled. Held, so they live until RestoreAll, which runs before
    // any unload (menu close, disarm, ForceReset at kPreLoadGame).
    std::vector<RE::NiPointer<RE::NiAVObject>> g_hiddenNodes;

    // Once per arm, as the paused world grows no new lights or feeders.
    // RestoreAll clears them.
    bool g_cellLightsCut = false;
    bool g_worldFeedersCut = false;
    bool g_armSummaryLogged = false;

    // A room-bound interior's portal graph draws room and shared-portal
    // geometry directly, never through the scene walk that honours AppCulled,
    // and it swings in and out with the camera. So its shared node is parked
    // (nulled) while armed. Cells without room bounds run with it null, so the
    // engine survives that. The graph pointer is only compared, never
    // dereferenced unless it's still the live graph.
    RE::BSPortalGraph*                    g_parkedPortalGraph = nullptr;
    RE::NiPointer<RE::BSPortalSharedNode> g_parkedPortalNode;

    // On some first-person opens nothing un-culls the third-person body, so
    // it's pinned visible while armed and re-culled at restore. The companion
    // shot's player hide wins over it.
    bool g_playerPinApplied = false;

    // kAlwaysDraw on the cast, as the occlusion planes (vanilla and eFPS) cull
    // the character per piece against walls the void has hidden, and it's the
    // engine's bypass. The cast only: the planes keep hiding the room. Only
    // nodes that lacked it are recorded, so the restore clears just those.
    std::vector<RE::NiPointer<RE::NiAVObject>> g_alwaysDrawSet;

    // The cast lives under the parked shared node, so parking it would take
    // the character too. Any cast root under it is moved into the room that
    // holds the player while armed, and handed back to its first observed
    // parent at restore. Not onto cell3D: with the camera in a room the shadow
    // scene node draws only the visible rooms and its children from slot 4,
    // and cell3D sits under ObjectLODRoot in slot 3 (106322).
    struct ReparentedRoot {
        RE::NiPointer<RE::NiAVObject> root;
        RE::NiPointer<RE::NiNode>     oldParent;
    };
    std::vector<ReparentedRoot> g_reparented;

    // Always-draw with a unit bound, as a paused world never updates a new
    // node's bound and the cull (76553) skips radius 0
    RE::NiPointer<RE::NiNode> g_castHolder;

    RE::NiNode* CastHolder(RE::NiNode* a_room, RE::NiAVObject* a_cell3D) {
        if (!g_castHolder) {
            g_castHolder.reset(RE::NiNode::Create(0));
            if (!g_castHolder)
                return nullptr;
            g_castHolder->name = "MTB_CastHolder";
        }
        auto* const holder = g_castHolder.get();
        holder->GetFlags().set(RE::NiAVObject::Flag::kAlwaysDraw);
        holder->worldBound.radius = 1.0f;
        if (holder->parent != a_room) {
            if (holder->parent) {
                holder->parent->DetachChild(holder);
            }
            holder->local = a_room->world.Invert() * a_cell3D->world;
            holder->world = a_cell3D->world;
            a_room->AttachChild(holder, false);
        }
        return holder;
    }

    RE::NiNode* RoomHolding(RE::BSPortalGraph* a_graph, const RE::NiPoint3& a_at) {
        for (auto& room : a_graph->rooms) {
            auto* const bound = room ? room->GetRuntimeData().multiBound.get() : nullptr;
            if (bound && bound->QWithinPoint(a_at)) {
                return room.get();
            }
        }
        return nullptr;
    }

    // ShadowSceneNode inherits NiNode privately in this CommonLib, so
    // netimmerse_cast can't reach it. Found by RTTI name and reinterpreted, as
    // private inheritance keeps the layout.
    RE::ShadowSceneNode* ShadowSceneAbove(RE::NiAVObject* a_cell3D) {
        for (auto* up = a_cell3D ? a_cell3D->parent : nullptr; up; up = up->parent) {
            if (const auto* rtti = up->GetRTTI();
                rtti && rtti->name && std::strcmp(rtti->name, "ShadowSceneNode") == 0) {
                return reinterpret_cast<RE::ShadowSceneNode*>(up);
            }
        }
        return nullptr;
    }

    // Imagespace modifiers zeroed this arm, as a combat open can freeze a
    // projectile's blur mid-ramp over the studio. Raw pointers, as the
    // instance inherits NiObject privately in NG and NiPointer won't compile.
    // The restore only touches instances still in the engine's live list.
    struct ImodSave {
        RE::ImageSpaceModifierInstance* inst;
        float strength;
    };
    std::vector<ImodSave> g_imodSaves;

    RE::Actor* PlayerMount(RE::PlayerCharacter* a_player) {
        RE::ActorPtr mount;
        if (a_player && a_player->GetMount(mount)) {
            return mount.get();
        }
        return nullptr;
    }

    // A second actor the shot is about, set through the public API, e.g. a
    // follower Fitting Room is dressing
    RE::ActorHandle g_companion;
    bool            g_companionSwept = false;  // a sweep has run since it was set

    // The cast changed mid-arm, so the next Refresh restores before it sweeps,
    // as Refresh only hides and a newly named companion would stay culled
    bool g_castDirty = false;

    // Framed by another plugin's FUCK camera session, e.g. the follower SPII shows
    bool IsOtherSubject(const RE::TESObjectREFR* a_ref) {
        return a_ref && a_ref->Is(RE::FormType::ActorCharacter) &&
               FUCK::IsCameraSubject(
                   const_cast<RE::Actor*>(static_cast<const RE::Actor*>(a_ref)));
    }

    // Who survives the culls, resolved once per sweep. A companion has to be
    // spared by all four paths that can take an actor out of the shot: the
    // actor sweep, the ref sweep, the interior path cull (indoors a nearby
    // actor hangs on the player's branch) and the light cut (her torch).
    void CollectEffectNodes(RE::Actor* a_actor, std::vector<RE::NiPointer<RE::NiAVObject>>& a_out) {
        auto* const lists = a_actor ? RE::ProcessLists::GetSingleton() : nullptr;
        if (!lists) {
            return;
        }
        const auto          handle = a_actor->GetHandle();
        RE::BSSpinLockGuard guard(lists->magicEffectsLock);
        for (auto& ptr : lists->magicEffects) {
            auto* const temp = ptr.get();
            if (!temp || temp->GetType() != RE::TEMP_EFFECT_TYPE::kRefShader) {
                continue;
            }
            auto* const e = static_cast<RE::ShaderReferenceEffect*>(temp);
            if (e->target != handle) {
                continue;
            }
            if (e->lastRootNode) {
                a_out.emplace_back(e->lastRootNode.get());
            }
            for (auto& set : e->particleShaders) {
                auto* const prop = set.particleShaderProp.get();
                if (auto* const geom = prop ? prop->particleShaderGeometry.get() : nullptr) {
                    // a BSGeometry by single inheritance, only declared in CommonLib
                    a_out.emplace_back(reinterpret_cast<RE::NiAVObject*>(geom));
                }
            }
        }
    }

    struct Cast {
        RE::PlayerCharacter* player{ nullptr };
        RE::Actor*           mount{ nullptr };
        RE::Actor*           companion{ nullptr };
        // Both player models, as Get3D() gives the first-person one in first
        // person, and the studio shows the third-person body
        RE::NiAVObject*      playerRoot{ nullptr };     // third-person
        RE::NiAVObject*      playerRoot1st{ nullptr };  // first-person
        RE::NiAVObject*      companionRoot{ nullptr };

        // What the scene is about besides people: the bench or seat the player
        // or the companion is using, and the chest being looted
        std::vector<RE::TESObjectREFR*> props;
        std::vector<RE::NiAVObject*>    propRoots;
        // The cast's own spell visuals (a cloak's flames), which hang in the world's FX containers
        std::vector<RE::NiPointer<RE::NiAVObject>> effectNodes;

        [[nodiscard]] bool IsProp(const RE::TESObjectREFR* a_ref) const {
            return a_ref && std::find(props.begin(), props.end(), a_ref) != props.end();
        }

        [[nodiscard]] bool Has(const RE::TESObjectREFR* a_ref) const {
            return a_ref && (a_ref == player || a_ref == mount || a_ref == companion ||
                             IsOtherSubject(a_ref));
        }

        // Exact roots, for the walks over scene nodes. A descendant needs no
        // check, as culling is tested at the root.
        [[nodiscard]] bool HasNode(const RE::NiAVObject* a_node) const {
            return a_node && (a_node == playerRoot || a_node == playerRoot1st ||
                              a_node == companionRoot);
        }
    };

    Cast ResolveCast(RE::PlayerCharacter* a_player) {
        Cast c;
        c.player        = a_player;
        c.mount         = PlayerMount(a_player);
        c.playerRoot    = a_player ? a_player->Get3D(false) : nullptr;
        c.playerRoot1st = a_player ? a_player->Get3D(true) : nullptr;
        // The menus' targets, only while their menu's open, as the handles
        // outlive it
        auto*                            ui = RE::UI::GetSingleton();
        // A gift goes to whoever's being talked to, as SPII finds them
        RE::NiPointer<RE::TESObjectREFR> container;
        if (ui && ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME)) {
            container = RE::TESObjectREFR::LookupByHandle(RE::ContainerMenu::GetTargetRefHandle());
        } else if (ui && ui->IsMenuOpen(RE::GiftMenu::MENU_NAME)) {
            if (auto* topics = RE::MenuTopicManager::GetSingleton()) {
                container = topics->speaker.get() ? topics->speaker.get() : topics->lastSpeaker.get();
            }
        }
        CollectEffectNodes(a_player, c.effectNodes);
        if (const auto ptr = g_companion.get()) {
            c.companion     = ptr.get();
            c.companionRoot = ptr->Get3D();
        } else if (container && IsOtherSubject(container.get())) {
            // Whoever's inventory, or gift, another camera shows keeps their branch too
            c.companion     = static_cast<RE::Actor*>(container.get());
            c.companionRoot = container->Get3D();
        }

        const auto addProp = [&](RE::TESObjectREFR* a_ref) {
            if (auto* root = a_ref ? a_ref->Get3D() : nullptr; root && !c.IsProp(a_ref)) {
                c.props.push_back(a_ref);
                c.propRoots.push_back(root);
            }
        };
        if (a_player) {
            addProp(a_player->GetOccupiedFurniture().get().get());
        }
        if (c.companion) {
            CollectEffectNodes(c.companion, c.effectNodes);
            addProp(c.companion->GetOccupiedFurniture().get().get());
        }
        if (container && !container->As<RE::Actor>()) {
            addProp(container.get());
        }
        return c;
    }

    // The player stood down for a companion: what the cull flag reads, and
    // apart from it, what we want. The Is3rdPersonVisible hook reads the
    // intent, as the engine sets the flag from what the hook returns, so
    // keying the hook on the flag would latch.
    bool g_playerHidden = false;
    bool g_playerHideWanted = false;
    bool g_playerHideLogged = false;

    // The setting as last acted on, so turning it off mid-menu restores him,
    // which Refresh alone can't as it only hides
    bool g_lastPlayerHideSetting = true;

    bool g_hideLatched = false;  // CompanionShotPolicy hysteresis

    // Why the player isn't standing down, logged once per reason, as this runs
    // on every Refresh
    int g_lastDeclineCode = 0;

    void NoteDecline(int a_code, const char* a_why) {
        if (g_lastDeclineCode == a_code) {
            return;
        }
        g_lastDeclineCode = a_code;
        spdlog::info("declutter: the player isn't standing down: {}", a_why);
    }

    // Whether she's really a second subject: built, showing, in the player's
    // cell and close enough to share the shot. Standing the player down for
    // someone off screen leaves an empty frame, and the distance stops a
    // handle left set from hiding him in every later menu.
    bool CompanionIsOnScreen(RE::PlayerCharacter* a_player) {
        const auto ptr = g_companion.get();
        if (!ptr || ptr.get() == a_player) {
            NoteDecline(1, "no companion is set.");
            return g_hideLatched = false;
        }
        auto* root = ptr->Get3D();
        if (!root) {
            NoteDecline(2, "the companion has no 3D yet.");
            return g_hideLatched = false;
        }
        // Can happen when the actor sweep hid her before she was named, so the
        // decision lands before her exemption un-culls her
        if (root->GetAppCulled()) {
            NoteDecline(3, "the companion is culled.");
            return g_hideLatched = false;
        }
        auto* cell = a_player->GetParentCell();
        if (!cell || ptr->GetParentCell() != cell) {
            NoteDecline(4, "the companion is in another cell.");
            return g_hideLatched = false;
        }
        const RE::NiPoint3 d   = ptr->GetPosition() - a_player->GetPosition();
        const auto         sep = MTB::CompanionShotPolicy::SeparationOf(d.x, d.y, d.z);
        const bool         in  = MTB::CompanionShotPolicy::InShot(sep, g_hideLatched);
        if (!in) {
            NoteDecline(5, "the companion is too far away to share the shot.");
        } else {
            g_lastDeclineCode = 0;  // so a repeat of the last reason logs again
        }
        return g_hideLatched = in;
    }

    bool HideLoadedRef(RE::TESObjectREFR* a_ref, RE::NiAVObject* a_root) {
        if (!a_ref || !a_root || a_root->GetAppCulled()) {
            return false;
        }
        a_root->SetAppCulled(true);
        g_hidden.push_back(a_ref->GetHandle());
        return true;
    }

    bool HideRef(RE::TESObjectREFR* a_ref) {
        return HideLoadedRef(a_ref, a_ref ? a_ref->Get3D() : nullptr);
    }

    // The third-person body, as the player's Get3D() follows the camera and is
    // the first-person skeleton in first person
    RE::NiAVObject* PlayerBody3D(RE::PlayerCharacter* a_player) {
        return a_player ? a_player->Get3D(false) : nullptr;
    }

    // Kept as a node, not a handle, as RestoreAll re-derives a handle's root
    // with Get3D(), which would un-cull the first-person node and leave the
    // third-person body hidden in a live save
    bool HidePlayerBody(RE::NiAVObject* a_body) {
        if (!a_body || a_body->GetAppCulled()) {
            return false;
        }
        a_body->SetAppCulled(true);
        g_hiddenNodes.emplace_back(a_body);
        return true;
    }

    // Stands the player down so a framed companion has the shot. He stays in
    // the Cast, so the tree culls still spare a branch holding both of them.
    void ApplyPlayerHide(RE::PlayerCharacter* a_player) {
        if (MTB::Settings::GetSingleton().hidePlayerForCompanion &&
            CompanionIsOnScreen(a_player)) {
            // Before the cull, so the hook already answers "not visible" when
            // the engine decides this frame
            g_playerHideWanted = true;
            if (auto* root = PlayerBody3D(a_player)) {
                HidePlayerBody(root);
                // Read back, as another mod may have culled him first, and the
                // rig still needs to know he's off screen
                g_playerHidden = root->GetAppCulled();
                if (g_playerHidden && !g_playerHideLogged) {
                    g_playerHideLogged = true;
                    spdlog::info("declutter: the player stands down while the companion "
                                 "is framed.");
                }
                return;
            }
        }
        g_playerHideWanted = false;
        g_playerHidden     = false;
    }

    // The library's range sweep, with the callback taking a reference and nulls skipped
    template <class Fn>
    void ForEachRefInRange(RE::TES* a_tes, RE::PlayerCharacter* a_origin, float a_radius, Fn a_fn) {
        if (!a_tes || !a_origin || a_radius <= 0.0f) {
            return;
        }
        a_tes->ForEachReferenceInRange(a_origin, a_radius, [&](RE::TESObjectREFR* a_ref) {
            return a_ref ? a_fn(*a_ref) : RE::BSContainer::ForEachResult::kContinue;
        });
    }

    void HideNearbyActors(RE::PlayerCharacter* a_player, float a_radius) {
        auto* lists = RE::ProcessLists::GetSingleton();
        if (!lists) {
            return;
        }
        const auto playerPos = a_player->GetPosition();
        const Cast cast = ResolveCast(a_player);
        int hidden = 0;
        auto sweep = [&](RE::BSTArray<RE::ActorHandle>& a_handles) {
            for (auto& handle : a_handles) {
                auto actor = handle.get();
                if (!actor || cast.Has(actor.get())) {
                    continue;
                }
                if (actor->GetPosition().GetDistance(playerPos) > a_radius) {
                    continue;
                }
                if (HideRef(actor.get())) {
                    ++hidden;
                }
            }
        };
        sweep(lists->highActorHandles);
        sweep(lists->middleHighActorHandles);
        if (hidden > 0) {
            spdlog::debug("declutter: hid {} actor(s) within {:.0f} units.", hidden, a_radius);
        }
    }

    // An FX container holding a cast member's spell visuals keeps only the branches down to them. False when it holds
    // none, for the caller to cull it whole
    bool CullAroundEffects(RE::NiAVObject* a_container, const std::vector<RE::NiPointer<RE::NiAVObject>>& a_effects, int& a_hidden) {
        const auto leadsTo = [&](const RE::NiAVObject* a_node) {
            for (const auto& e : a_effects) {
                for (auto* n = e.get(); n; n = n->parent) {
                    if (n == a_node) {
                        return true;
                    }
                }
            }
            return false;
        };
        if (!leadsTo(a_container)) {
            return false;
        }
        const auto keepOnly = [&](auto&& a_self, RE::NiNode* a_node) -> void {
            for (auto& childPtr : a_node->GetChildren()) {
                auto* child = childPtr.get();
                if (!child || child->GetAppCulled()) {
                    continue;
                }
                if (std::ranges::any_of(a_effects, [child](const auto& e) { return e.get() == child; })) {
                    continue;  // the visual itself, whole
                }
                if (leadsTo(child)) {
                    if (auto* asNode = child->AsNode()) {
                        a_self(a_self, asNode);
                    }
                    continue;
                }
                child->SetAppCulled(true);
                g_hiddenNodes.emplace_back(child);
                ++a_hidden;
            }
        };
        if (auto* asNode = a_container->AsNode()) {
            keepOnly(keepOnly, asNode);
        }
        static std::size_t saidFor = 0;
        if (a_effects.size() != saidFor) {
            saidFor = a_effects.size();
            spdlog::info("declutter: kept the cast's spell visuals in an FX container ({} effect node(s)).", a_effects.size());
        }
        return true;
    }

    // Interiors in the void: only the node chains down to the cast render,
    // which takes out art no ref owns (candle flames, smoke, sparks) too.
    // Walked from cell3D down rather than from the player up, as a room-bound
    // interior parents the player under its portal geometry rather than the
    // cell's object list. Each node's fate is PathCullPolicy's.
    bool HideInteriorPathSiblings(RE::PlayerCharacter* a_player) {
        auto* cell = a_player->GetParentCell();
        if (!cell || !cell->IsInteriorCell()) {
            return false;
        }
        auto* loaded = cell->GetRuntimeData().loadedData;
        auto* cell3D = loaded ? loaded->cell3D.get() : nullptr;
        auto* playerRoot = a_player->Get3D();
        if (!cell3D || !playerRoot) {
            return false;
        }

        bool underCell = false;
        for (auto* n = playerRoot->parent; n; n = n->parent) {
            if (n == cell3D) {
                underCell = true;
                break;
            }
        }
        if (!underCell) {
            return false;
        }

        const Cast cast = ResolveCast(a_player);

        // The cast's roots, and every node on their chains up to cell3D. Chains
        // are about five nodes and the cast is small, so vectors beat sets.
        std::vector<const RE::NiAVObject*> keepRoots;
        std::vector<const RE::NiAVObject*> keepChain;
        const auto addChain = [&](RE::NiAVObject* a_root) {
            if (!a_root) {
                return;
            }
            // A member parented elsewhere (unloaded, mid-transition) adds
            // nothing, and the ref sweeps still spare her
            bool reachesCell = false;
            for (auto* n = a_root; n; n = n->parent) {
                if (n == cell3D) {
                    reachesCell = true;
                    break;
                }
            }
            if (!reachesCell) {
                return;
            }
            keepRoots.push_back(a_root);
            for (auto* n = a_root; n && n != cell3D; n = n->parent) {
                keepChain.push_back(n);
            }
        };
        addChain(cast.playerRoot);
        addChain(cast.playerRoot1st);
        addChain(cast.companionRoot);
        for (auto* root : cast.propRoots) {
            addChain(root);
        }
        for (const auto& node : cast.effectNodes) {
            addChain(node.get());
        }

        const auto contains = [](const std::vector<const RE::NiAVObject*>& a_set,
                                 const RE::NiAVObject* a_node) {
            return std::find(a_set.begin(), a_set.end(), a_node) != a_set.end();
        };

        // A cull goes all the way down, as the portal graph reaches rooms
        // directly and ignores a culled ancestor, though it honours each
        // node's own flag
        int hidden = 0;
        const auto descend = [&](auto&& a_self, RE::NiNode* a_node,
                                 bool a_offPath) -> void {
            for (auto& childPtr : a_node->GetChildren()) {
                auto* child = childPtr.get();
                if (!child) {
                    continue;
                }
                const char* nm = child->name.c_str();
                using MTB::PathCullPolicy::Action;
                switch (MTB::PathCullPolicy::Decide({
                    .isCastRoot     = !a_offPath && contains(keepRoots, child),
                    .isCastAncestor = !a_offPath && contains(keepChain, child),
                    .isOurs         = nm && std::strncmp(nm, "MTB_", 4) == 0,
                    .alreadyCulled  = child->GetAppCulled(),
                })) {
                case Action::kDescend:
                    if (auto* asNode = child->AsNode()) {
                        a_self(a_self, asNode, false);
                    }
                    break;
                case Action::kCull:
                    child->SetAppCulled(true);
                    g_hiddenNodes.emplace_back(child);
                    ++hidden;
                    if (auto* asNode = child->AsNode()) {
                        a_self(a_self, asNode, true);
                    }
                    break;
                case Action::kKeepWhole:
                case Action::kLeave:
                    // A child's flag is read before we set it, so our own deep
                    // cull is never cut short by itself
                    break;
                }
            }
        };
        descend(descend, cell3D, false);

        // Unnamed siblings two levels above the cell are global particle and
        // FX containers. Named roots (Sky, Weather, LODRoot) stay, and the
        // camera sits higher still.
        RE::NiAVObject* up = cell3D;
        for (int lvl = 0; lvl < 2 && up->parent; ++lvl) {
            auto* parent = up->parent;
            for (auto& sibPtr : parent->GetChildren()) {
                auto* sib = sibPtr.get();
                if (!sib || sib == up || sib->GetAppCulled()) {
                    continue;
                }
                if (const char* nm = sib->name.c_str(); nm && *nm) {
                    continue;
                }
                if (CullAroundEffects(sib, cast.effectNodes, hidden)) {
                    continue;
                }
                sib->SetAppCulled(true);
                g_hiddenNodes.emplace_back(sib);
                ++hidden;
            }
            up = parent;
        }

        if (hidden > 0) {
            spdlog::debug("declutter: culled {} interior node(s).", hidden);
        }

        // The portal park, every Refresh, so a fresh pointer the engine hands
        // the graph mid-arm goes down again. A second graph is left alone. With
        // no room around the player the node stays, as it draws them there.
        auto* const liveSsn   = ShadowSceneAbove(cell3D);
        auto* const liveGraph = liveSsn ? liveSsn->GetRuntimeData().portalGraph : nullptr;
        RE::NiNode* castRoom  = liveGraph && cast.playerRoot ? RoomHolding(liveGraph, cast.playerRoot->world.translate) : nullptr;
        static bool noRoomSaid = false;
        if (liveGraph && liveGraph->portalSharedNode && !castRoom && !noRoomSaid) {
            spdlog::info("declutter: no room holds the player, so the portal node stays in the graph.");
        }
        noRoomSaid = liveGraph && !castRoom;
        if (auto* ssn = castRoom ? liveSsn : nullptr) {
            if (auto* graph = ssn->GetRuntimeData().portalGraph) {
                if (graph->portalSharedNode) {
                    if (!g_parkedPortalGraph) {
                        g_parkedPortalGraph = graph;
                        g_parkedPortalNode  = graph->portalSharedNode;
                    }
                    if (graph == g_parkedPortalGraph) {
                        graph->portalSharedNode = nullptr;
                    }
                }
            }
        }

        // The cast out of the parked node, every Refresh, as the engine's room
        // tracking can hand a model back to the room mid-arm
        if (auto* holder = castRoom && g_parkedPortalNode ? CastHolder(castRoom, cell3D) : nullptr) {
            const auto underParkedNode = [&](RE::NiAVObject* a_root) {
                for (auto* n = a_root->parent; n; n = n->parent) {
                    if (n == g_parkedPortalNode.get()) {
                        return true;
                    }
                }
                return false;
            };
            for (auto* rootConst : keepRoots) {
                auto* root = const_cast<RE::NiAVObject*>(rootConst);
                if (root->parent == holder || !underParkedNode(root)) {
                    continue;
                }
                auto* oldParent = root->parent;
                // The first home is kept, not the room node a re-filed model
                // is pulled back out of
                const bool known = std::any_of(
                    g_reparented.begin(), g_reparented.end(),
                    [&](const ReparentedRoot& r) { return r.root.get() == root; });
                if (!known) {
                    g_reparented.push_back({ RE::NiPointer<RE::NiAVObject>(root),
                                             RE::NiPointer<RE::NiNode>(oldParent) });
                }
                RE::NiPointer<RE::NiAVObject> keepAlive(root);
                oldParent->DetachChild(root);
                holder->AttachChild(root, true);
                spdlog::info("declutter: moved '{}' out of the parked portal node into the player's room.",
                             root->name.c_str());
            }
            // This pass's walk ran before the move and culled the room, and a
            // later one only descends a culled ancestor
            for (auto* n = holder->parent; n && n != cell3D; n = n->parent) {
                const bool ours = std::any_of(g_hiddenNodes.begin(), g_hiddenNodes.end(),
                                              [&](const RE::NiPointer<RE::NiAVObject>& a_p) { return a_p.get() == n; });
                if (ours && n->GetAppCulled()) {
                    n->SetAppCulled(false);
                }
            }
        }

        // The player pin, after the walk and the move
        if (!g_playerHideWanted && cast.playerRoot &&
            cast.playerRoot->GetAppCulled()) {
            g_playerPinApplied = true;
            cast.playerRoot->SetAppCulled(false);
        }

        // kAlwaysDraw over the cast, every Refresh, so a node rebuilt mid-arm
        // (an equip change) picks it up
        const auto grant = [&](auto&& a_self, RE::NiAVObject* a_obj) -> void {
            if (!a_obj) {
                return;
            }
            using Flag = RE::NiAVObject::Flag;
            if (!a_obj->GetFlags().all(Flag::kAlwaysDraw)) {
                a_obj->GetFlags().set(Flag::kAlwaysDraw);
                g_alwaysDrawSet.emplace_back(a_obj);
            }
            if (auto* node = a_obj->AsNode()) {
                for (auto& childPtr : node->GetChildren()) {
                    a_self(a_self, childPtr.get());
                }
            }
        };
        grant(grant, cast.playerRoot);
        grant(grant, cast.playerRoot1st);
        grant(grant, cast.companionRoot);
        return true;
    }

    // The same FX containers sit above exterior cell roots, so the same
    // unnamed-sibling cull, two levels up
    void HideExteriorAboveCell(RE::PlayerCharacter* a_player) {
        const Cast cast = ResolveCast(a_player);
        auto* cell = a_player->GetParentCell();
        if (!cell || cell->IsInteriorCell()) {
            return;
        }
        auto* loaded = cell->GetRuntimeData().loadedData;
        auto* cell3D = loaded ? loaded->cell3D.get() : nullptr;
        if (!cell3D) {
            return;
        }
        int hidden = 0;
        RE::NiAVObject* up = cell3D;
        for (int lvl = 0; lvl < 2 && up->parent; ++lvl) {
            auto* parent = up->parent;
            for (auto& sibPtr : parent->GetChildren()) {
                auto* sib = sibPtr.get();
                if (!sib || sib == up || sib->GetAppCulled()) {
                    continue;
                }
                if (const char* nm = sib->name.c_str(); nm && *nm) {
                    continue;
                }
                if (CullAroundEffects(sib, cast.effectNodes, hidden)) {
                    continue;
                }
                sib->SetAppCulled(true);
                g_hiddenNodes.emplace_back(sib);
                ++hidden;
            }
            up = parent;
        }
        if (hidden > 0) {
            spdlog::debug("declutter: culled {} unnamed root(s) above the exterior cell.", hidden);
        }
    }

    // Every loaded ref near the player, except the cast and their props (the
    // bench or seat in use, the chest being looted)
    void HideEverythingElse(RE::PlayerCharacter* a_player, float a_radius) {
        auto* tes = RE::TES::GetSingleton();
        if (!tes) {
            return;
        }
        const auto occupied = a_player->GetOccupiedFurniture();
        const Cast cast = ResolveCast(a_player);
        const bool hideLights = MTB::Settings::GetSingleton().hideLightRefs;
        int hidden = 0;
        ForEachRefInRange(
            tes, a_player, a_radius, [&](RE::TESObjectREFR& a_ref) {
                // Before Get3D, so the cast and disabled refs aren't touched
                const bool isPlayer = &a_ref == a_player;
                const bool isMount = &a_ref == cast.mount;
                const bool isCompanion = (cast.companion && &a_ref == cast.companion) ||
                                         (!isPlayer && IsOtherSubject(&a_ref));
                const bool exempt = isPlayer || isMount || isCompanion;
                const bool isOccupied = !exempt && (a_ref.GetHandle() == occupied || cast.IsProp(&a_ref));
                const bool disabled = !exempt && !isOccupied && a_ref.IsDisabled();
                if (!MTB::DeclutterRefPolicy::ShouldInspect3D({
                        .isPlayer = isPlayer,
                        .isPlayerMount = isMount,
                        .isOccupiedFurniture = isOccupied,
                        .isDisabled = disabled,
                        .isFramedCompanion = isCompanion,
                    })) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                auto* const root = a_ref.Get3D();
                if (!root || root->GetAppCulled()) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto* base = a_ref.GetBaseObject();
                if (!base) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                // A light ref's mesh is its flame and smoke art, and hiding it
                // usually keeps the light. bHideLightRefs off keeps them.
                if (base->GetFormType() == RE::FormType::Light && !hideLights) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                if (HideLoadedRef(&a_ref, root)) {
                    ++hidden;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        if (hidden > 0) {
            spdlog::debug("declutter: hid {} ref(s) within {:.0f} units.", hidden, a_radius);
        }
    }

    // A light keeps lighting under a culled parent, as only its own flag
    // takes it out of the gathering. So every NiLight is culled itself, except
    // the rig's (MTB_) and those on the cast, whose torch or Candlelight keeps
    // lighting them.
    int CutLightsUnder(RE::NiAVObject* a_obj, const Cast& a_cast) {
        if (!a_obj || a_cast.HasNode(a_obj)) {
            return 0;
        }
        if (const char* nm = a_obj->name.c_str();
            nm && std::strncmp(nm, "MTB_", 4) == 0) {
            return 0;
        }
        if (auto* light = netimmerse_cast<RE::NiLight*>(a_obj)) {
            if (!light->GetAppCulled()) {
                light->SetAppCulled(true);
                g_hiddenNodes.emplace_back(light);
                return 1;
            }
            return 0;
        }
        int cut = 0;
        if (auto* node = a_obj->AsNode()) {
            for (auto& child : node->GetChildren()) {
                cut += CutLightsUnder(child.get(), a_cast);
            }
        }
        return cut;
    }

    void CutCellLightSources(RE::PlayerCharacter* a_player) {
        auto* cell = a_player->GetParentCell();
        auto* loaded = cell ? cell->GetRuntimeData().loadedData : nullptr;
        auto* cell3D = loaded ? loaded->cell3D.get() : nullptr;
        auto* playerRoot = a_player->Get3D();
        if (!cell3D || !playerRoot) {
            return;
        }
        // Indoors from two levels up, as the FX roots there hold emitters too.
        // Outdoors the cell only, as the sun isn't a scene light.
        RE::NiAVObject* root = cell3D;
        if (cell->IsInteriorCell()) {
            for (int i = 0; i < 2 && root->parent; ++i) {
                root = root->parent;
            }
        }
        const Cast cast = ResolveCast(a_player);
        if (const int cut = CutLightsUnder(root, cast); cut > 0) {
            spdlog::debug("declutter: cut {} cell light(s).", cut);
        }
    }

    // The world's feeders that aren't refs, each culled at its engine root.
    // Not the skills menu's kFreezeFrameBackground, which renders the world
    // once and re-presents it, as a frozen frame can't hold a live character.
    //   grass   the grass manager's scene root, as the tg command does
    //   land    each attached cell's land quadrants
    //   LOD     distant land and water, plus the named LODRoot, Sky and Weather
    //   water   the water system's live planes, which slice the shell at foot height
    //   precip  rain and snow, which would hang frozen in the shell
    int CullNode(RE::NiAVObject* a_obj) {
        if (a_obj && !a_obj->GetAppCulled()) {
            a_obj->SetAppCulled(true);
            g_hiddenNodes.emplace_back(a_obj);
            return 1;
        }
        return 0;
    }

    // BGSGrassManager+0x68, the node the ToggleGrass handler flips. Not in
    // CommonLib, so a raw offset.
    RE::NiAVObject* GrassSceneRoot() {
        auto* mgr = RE::BGSGrassManager::GetSingleton();
        if (!mgr) {
            return nullptr;
        }
        return *reinterpret_cast<RE::NiAVObject**>(
            reinterpret_cast<std::uintptr_t>(mgr) + 0x68);
    }

    void CullLandOfCell(RE::TESObjectCELL* a_cell, int& a_quads) {
        if (!a_cell) {
            return;
        }
        auto* land = a_cell->GetRuntimeData().cellLand;
        auto* data = land ? land->loadedData : nullptr;
        if (!data) {
            return;
        }
        for (auto* mesh : data->mesh) {
            a_quads += CullNode(mesh);
        }
    }

    void CullWorldFeeders(RE::PlayerCharacter* a_player) {
        const int grass = CullNode(GrassSceneRoot());
        int quads = 0;
        int lod = 0;
        if (auto* tes = RE::TES::GetSingleton()) {
            CullLandOfCell(a_player->GetParentCell(), quads);
            if (auto* grid = tes->gridCells) {
                for (std::uint32_t x = 0; x < grid->length; ++x) {
                    for (std::uint32_t y = 0; y < grid->length; ++y) {
                        CullLandOfCell(grid->GetCell(x, y), quads);
                    }
                }
            }
            lod += CullNode(tes->lodLandRoot);
            lod += CullNode(tes->objLODWaterRoot);
            // By name up the player's chain. TES::objRoot ('ObjectLODRoot') is
            // the grid cell container despite its name, and the object and
            // tree LOD hang under the 'LODRoot' sibling. Sky is culled here
            // rather than by its mode, which Sky::Update reads and a paused
            // menu never runs.
            for (RE::NiNode* up = a_player->Get3D() ? a_player->Get3D()->parent : nullptr;
                 up; up = up->parent) {
                for (auto& childPtr : up->GetChildren()) {
                    auto* child = childPtr.get();
                    if (child && (child->name == "LODRoot" ||
                                  child->name == "Sky" ||
                                  child->name == "Weather")) {
                        lod += CullNode(child);
                    }
                }
            }
        }
        int water = 0;
        if (auto* ws = RE::TESWaterSystem::GetSingleton()) {
            for (auto& obj : ws->waterObjects) {
                if (obj) {
                    water += CullNode(obj->shape.get());
                }
            }
        }
        int precip = 0;
        if (auto* sky = RE::Sky::GetSingleton(); sky && sky->precip) {
            precip += CullNode(sky->precip->currentPrecip.get());
            precip += CullNode(sky->precip->lastPrecip.get());
        }
        spdlog::info("void engine: grass root {}, {} land quad(s), {} LOD root(s), "
                     "{} water plane(s), {} precip geom(s) culled.",
                     grass ? "culled" : "absent", quads, lod, water, precip);
    }

    // The live imagespace modifiers' strengths to zero, saved for the exit
    void NeutralizeActiveImods() {
        auto* tes = RE::TES::GetSingleton();
        if (!tes) {
            return;
        }
        int n = 0;
        for (auto& inst : tes->activeImageSpaceModifiers) {
            auto* raw = inst.get();
            if (raw && raw->strength != 0.0f) {
                g_imodSaves.push_back({ raw, raw->strength });
                raw->strength = 0.0f;
                ++n;
            }
        }
        if (n > 0) {
            spdlog::debug("void engine: zeroed {} imagespace modifier(s).", n);
        }
    }

    // Scene view: the room stays and only furniture goes, though not the
    // cast's props. Light refs stay, as the cell keeps its look.
    void HideSceneFurniture(RE::PlayerCharacter* a_player, float a_radius) {
        auto* tes = RE::TES::GetSingleton();
        if (!tes) {
            return;
        }
        const auto occupied = a_player->GetOccupiedFurniture();
        const Cast cast = ResolveCast(a_player);
        int hidden = 0;
        ForEachRefInRange(
            tes, a_player, a_radius, [&](RE::TESObjectREFR& a_ref) {
                if (&a_ref == a_player || a_ref.GetHandle() == occupied || cast.IsProp(&a_ref) ||
                    a_ref.IsDisabled()) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                const auto* base = a_ref.GetBaseObject();
                if (base && base->GetFormType() == RE::FormType::Furniture && HideRef(&a_ref)) {
                    ++hidden;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        if (hidden > 0) {
            spdlog::debug("declutter: hid {} furniture within {:.0f} units.", hidden, a_radius);
        }
    }

}

namespace MTB::Declutter {
    void SetFramedCompanion(RE::ActorHandle a_actor) {
        if (g_companion == a_actor) {
            return;
        }
        g_companion = a_actor;
        g_companionSwept = false;
        g_castDirty = true;
        if (const auto ptr = g_companion.get()) {
            spdlog::info("declutter: framing companion '{}' 0x{:08X}.", ptr->GetName(),
                         ptr->GetFormID());
        } else {
            spdlog::info("declutter: framed companion cleared.");
        }
    }

    RE::ActorHandle FramedCompanion() { return g_companion; }

    bool FramedCompanionTookEffect() { return g_companionSwept; }

    bool PlayerHideIntent() { return g_playerHideWanted; }

    bool PlayerHiddenForCompanion() { return g_playerHidden; }

    bool CouldFrameCompanion(RE::Actor* a_actor) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_actor || !player || a_actor == player) {
            return false;
        }
        if (!a_actor->Get3D()) {
            return false;
        }
        auto* cell = player->GetParentCell();
        if (!cell || a_actor->GetParentCell() != cell) {
            return false;
        }
        // Not culled-or-not, as our own sweep hides everyone else while a
        // dressed menu is open, and naming her is what shows her
        const RE::NiPoint3 d = a_actor->GetPosition() - player->GetPosition();
        return MTB::CompanionShotPolicy::InShot(
            MTB::CompanionShotPolicy::SeparationOf(d.x, d.y, d.z), false);
    }

    RE::Actor* ShownOther() {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return nullptr;
        }
        const Cast cast = ResolveCast(player);
        return cast.companion && IsOtherSubject(cast.companion) ? cast.companion : nullptr;
    }

    bool PropWithin(float a_radius) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        const Cast cast = ResolveCast(player);
        const auto here = player->GetPosition();
        for (std::size_t i = 0; i < cast.props.size(); ++i) {
            const auto there = cast.props[i]->GetPosition();
            const float apart = std::hypot(there.x - here.x, there.y - here.y);
            if (apart < a_radius + cast.propRoots[i]->worldBound.radius) {
                return true;
            }
        }
        return false;
    }

    void Refresh() {
        const auto& cfg = Settings::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || cfg.declutterMode == 0) {
            return;
        }
        if (g_lastPlayerHideSetting != cfg.hidePlayerForCompanion) {
            g_lastPlayerHideSetting = cfg.hidePlayerForCompanion;
            g_castDirty = true;
        }
        // Everything back, then the sweeps below hide against the new cast,
        // which also covers a swap
        if (g_castDirty) {
            g_castDirty = false;
            RestoreAll();
        }
        g_companionSwept = static_cast<bool>(g_companion.get());
        // Before the sweeps, so they all see one decision
        ApplyPlayerHide(player);
        if (cfg.IsVoidFamily()) {
            // Further with the void engine, so architecture past the usual
            // radius goes too. 16384 is a loaded exterior grid quadrant.
            const float radius = cfg.voidEngine
                ? std::max(cfg.soloHideRadius, 16384.0f)
                : cfg.soloHideRadius;
            // Actors first, as the process lists reach some the range walk
            // doesn't (mounts, summons mid-transition)
            HideNearbyActors(player, radius);
            HideInteriorPathSiblings(player);
            if (cfg.voidEngine) {
                HideExteriorAboveCell(player);
            }
            // The ref sweep as a safety net indoors, and the main pass outdoors
            HideEverythingElse(player, radius);
            if (cfg.cutCellLights && !g_cellLightsCut) {
                g_cellLightsCut = true;
                CutCellLightSources(player);
            }
            if (cfg.voidEngine && !g_worldFeedersCut) {
                g_worldFeedersCut = true;
                CullWorldFeeders(player);
                NeutralizeActiveImods();
            }
            if (!g_armSummaryLogged) {
                g_armSummaryLogged = true;
                auto* const cell = player->GetParentCell();
                spdlog::info("declutter: mode {}, {}, radius {:.0f}, {} ref(s) and {} node(s) "
                             "held down.",
                             cfg.declutterMode,
                             cell ? (cell->IsInteriorCell() ? "interior" : "exterior")
                                  : "no cell",
                             radius, g_hidden.size(), g_hiddenNodes.size());
            }
            return;
        }
        // Scene view: only actors and furniture leave
        HideNearbyActors(player, cfg.soloHideRadius);
        HideSceneFurniture(player, cfg.soloHideRadius);
    }

    // For the unpaused frames between a close and the teardown, where
    // Sky::Update un-culls its branch each frame and would flash the sky over
    // the studio. The armed menu is paused, so the culls hold there.
    void ReassertWorldFeederCulls() {
        if (!g_worldFeedersCut || !Settings::GetSingleton().voidEngine) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* root = player ? player->Get3D() : nullptr;
        if (!root) {
            return;
        }
        for (RE::NiNode* up = root->parent; up; up = up->parent) {
            for (auto& childPtr : up->GetChildren()) {
                auto* child = childPtr.get();
                if (child && (child->name == "LODRoot" ||
                              child->name == "Sky" ||
                              child->name == "Weather")) {
                    CullNode(child);
                }
            }
        }
    }

    void RestoreAll() {
        // The hide intent first, as the engine re-derives his cull from the
        // hook each frame, and would put it straight back
        g_playerHideWanted = false;
        g_playerHidden = false;
        g_playerHideLogged = false;
        g_lastDeclineCode = 0;

        // The imagespace strengths first, so no zero outlives the menu
        if (!g_imodSaves.empty()) {
            if (auto* tes = RE::TES::GetSingleton()) {
                for (auto& live : tes->activeImageSpaceModifiers) {
                    auto* raw = live.get();
                    if (!raw) {
                        continue;
                    }
                    for (auto& save : g_imodSaves) {
                        if (save.inst == raw) {
                            raw->strength = save.strength;
                            break;
                        }
                    }
                }
            }
            g_imodSaves.clear();
        }
        g_worldFeedersCut = false;
        g_armSummaryLogged = false;

        // The shared node back, only to the graph we parked it from. If the
        // cell died first, the engine rebuilt both and the pointer lets go.
        if (g_parkedPortalNode) {
            RE::NiAVObject* cell3D = nullptr;
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                if (auto* cell = player->GetParentCell()) {
                    if (auto* loaded = cell->GetRuntimeData().loadedData) {
                        cell3D = loaded->cell3D.get();
                    }
                }
            }
            auto* ssn   = ShadowSceneAbove(cell3D);
            auto* graph = ssn ? ssn->GetRuntimeData().portalGraph : nullptr;
            if (graph && graph == g_parkedPortalGraph) {
                graph->portalSharedNode = g_parkedPortalNode;
            }
        }
        // Each moved cast root back to its home. Both ends are held, so one
        // whose home died with the cell stays drawable and the engine re-files
        // it on the next unpaused frame.
        for (auto& moved : g_reparented) {
            auto* root = moved.root.get();
            auto* home = moved.oldParent.get();
            if (!root || !home || root->parent == home) {
                continue;
            }
            if (auto* parent = root->parent) {
                RE::NiPointer<RE::NiAVObject> keepAlive(root);
                parent->DetachChild(root);
                home->AttachChild(root, true);
            }
        }
        g_reparented.clear();
        if (g_castHolder && g_castHolder->parent) {
            g_castHolder->parent->DetachChild(g_castHolder.get());
        }
        g_parkedPortalGraph = nullptr;
        g_parkedPortalNode  = nullptr;

        // The first-person resting state back, as the pin found it
        if (g_playerPinApplied) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                if (auto* root3p = player->Get3D(false)) {
                    root3p->SetAppCulled(true);
                }
            }
        }
        g_playerPinApplied = false;

        // A node freed since (an equip change) is a dead entry nothing draws
        for (auto& objPtr : g_alwaysDrawSet) {
            if (auto* obj = objPtr.get()) {
                obj->GetFlags().reset(RE::NiAVObject::Flag::kAlwaysDraw);
            }
        }
        g_alwaysDrawSet.clear();

        if (g_hidden.empty() && g_hiddenNodes.empty()) {
            return;
        }
        int restored = 0;
        for (auto& handle : g_hidden) {
            auto ref = handle.get();
            auto* root = ref ? ref->Get3D() : nullptr;
            if (root && root->GetAppCulled()) {
                root->SetAppCulled(false);
                ++restored;
            }
        }
        int nodesRestored = 0;
        for (auto& node : g_hiddenNodes) {
            if (node && node->GetAppCulled()) {
                node->SetAppCulled(false);
                ++nodesRestored;
            }
        }
        spdlog::info("declutter: restored {}/{} ref(s) and {}/{} node(s).",
                     restored, g_hidden.size(), nodesRestored, g_hiddenNodes.size());
        g_hidden.clear();
        g_hiddenNodes.clear();
        g_cellLightsCut = false;
    }
}
