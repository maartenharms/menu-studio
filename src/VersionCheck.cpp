#include "PCH.h"

#include "VersionCheck.h"

#include "Offsets.h"

// Checks each engine address at load and logs it with the bytes found there,
// so untested runtimes can load with the evidence in the log. Two traps:
//  - An id that resolves needn't exist. CommonLib's lookup is a lower_bound
//    that only fails past the end, so an absent id gives its neighbour.
//    IdOk is an exact match.
//  - A resolved address needn't fire. A build can inline the callee, and a
//    call site's byte offset doesn't survive a recompile, so LocateCall checks
//    the call's target and scans when the offset doesn't hold.

namespace {
    // How far into a function to look for a call, and how many int3 padding
    // bytes in a row mean we've walked off its end
    constexpr std::size_t kScanWindow = 0x1000;
    constexpr std::size_t kPadRun     = 4;

    bool           g_ran{ false };
    bool           g_criticalOk{ false };
    std::ptrdiff_t g_dispatchCall{ 0 };

    // Every id in this build's Address Library, from REL::Offset2ID, the only
    // public way to the table. It copies and sorts about 380k ids, once.
    const std::unordered_set<std::uint64_t>& IdSet() {
        static const std::unordered_set<std::uint64_t> set = [] {
            std::unordered_set<std::uint64_t> out;
            const REL::Offset2ID db{};
            out.reserve(db.size());
            for (const auto& entry : db) {
                out.insert(entry.id);
            }
            return out;
        }();
        return set;
    }

    // .text, so an address can be checked and a scan stays inside it
    std::pair<std::uintptr_t, std::uintptr_t> TextRange() {
        const auto seg = REL::Module::get().segment(REL::Segment::textx);
        return { seg.address(), seg.address() + seg.size() };
    }

    // Where the E8 call at a_site goes. The caller checked the byte.
    std::uintptr_t CallTarget(std::uintptr_t a_site) {
        const auto rel = *reinterpret_cast<const std::int32_t*>(a_site + 1);
        return static_cast<std::uintptr_t>(a_site + 5 + rel);
    }

    struct Located {
        std::ptrdiff_t offset{ 0 };  // from a_start, 0 when not found
        const char*    how{ "absent" };
    };

    // Runtimes where the hint was measured: 1.5.97, and 1.6.1130 to 1.6.1179
    // (from 1.6.1170). 1.7.99 on moved function bodies, so the hint is a guess
    // there and the call's target has to match.
    bool HintIsHandMeasured() {
        const auto v = REL::Module::get().version();
        return v == REL::Version(1, 5, 97, 0) ||
               (v >= REL::Version(1, 6, 1130, 0) && v < REL::Version(1, 7, 0, 0));
    }

    // The call to a_callee inside the function at a_start: the hint first, then
    // a scan wanting exactly one match on the target, as a bare E8 byte can be
    // another instruction's operand
    Located LocateCall(std::uintptr_t a_start, std::uintptr_t a_callee, std::ptrdiff_t a_hint) {
        if (a_start == 0 || a_callee == 0) {
            return {};
        }

        const auto [textLo, textHi] = TextRange();
        if (a_start < textLo || a_start >= textHi) {
            return {};
        }

        if (a_hint != 0 && a_start + static_cast<std::uintptr_t>(a_hint) + 5 < textHi) {
            const auto site = a_start + static_cast<std::uintptr_t>(a_hint);
            if (*reinterpret_cast<const std::uint8_t*>(site) == 0xE8 &&
                CallTarget(site) == a_callee) {
                return { a_hint, "hand-measured offset" };
            }
        }

        const auto*    code = reinterpret_cast<const std::uint8_t*>(a_start);
        const auto     room = static_cast<std::size_t>(textHi - a_start);
        const auto     span = (std::min)(kScanWindow, room > 5 ? room - 5 : 0);
        std::ptrdiff_t found = 0;
        int            hits = 0;
        std::size_t    pad = 0;

        for (std::size_t i = 0; i < span; ++i) {
            if (code[i] == 0xCC) {
                if (++pad >= kPadRun) {
                    break;
                }
                continue;
            }
            pad = 0;
            if (code[i] == 0xE8 && CallTarget(a_start + i) == a_callee) {
                found = static_cast<std::ptrdiff_t>(i);
                ++hits;
            }
        }

        if (hits == 1) {
            return { found, "located by scan" };
        }
        if (hits > 1) {
            spdlog::error("  call site: {} calls to the target inside the function, ambiguous, "
                          "refusing to guess.", hits);
            return {};
        }

        // Another mod's hook points the call at its trampoline, so nothing above
        // matches, and writing over it chains onto theirs. Only where the hint
        // was measured, as elsewhere an E8 there could be inside another
        // instruction.
        if (a_hint != 0 && HintIsHandMeasured() &&
            a_start + static_cast<std::uintptr_t>(a_hint) + 5 < textHi &&
            *reinterpret_cast<const std::uint8_t*>(a_start + a_hint) == 0xE8) {
            return { a_hint, "hand-measured offset, ALREADY HOOKED by another mod, chaining" };
        }
        return {};
    }

    enum class Kind {
        kCode,  // in .text, with its first bytes logged
        kData   // a global
    };

    struct Entry {
        const char*               name;
        const REL::RelocationID&  id;
        Kind                      kind;
    };

    // Offsets.h's table, in order. What's added there goes here too.
    const Entry kTable[] = {
        { "Main::Update",                  MTB::Offsets::MainUpdate,             Kind::kCode },
        { "Main::Update->playerDispatch",  MTB::Offsets::MainUpdatePlayerDispatch, Kind::kCode },
        { "UIMessageQueue::AddMessage",    MTB::Offsets::UIMessageQueueAddMessage, Kind::kCode },
        { "NiPointLight create",           MTB::Offsets::NiPointLightCreate,     Kind::kCode },
        { "ShadowSceneNode::AddLight",     MTB::Offsets::ShadowSceneAddLight,    Kind::kCode },
        { "ShadowSceneNode::RemoveLight",  MTB::Offsets::ShadowSceneRemoveLight, Kind::kCode },
        { "BSShaderManager::State",        MTB::Offsets::ShaderManagerState,     Kind::kData },
        { "Sky interior-light refresh",    MTB::Offsets::SkyForceInteriorRefresh, Kind::kCode },
        { "TESWaterSystem singleton",      MTB::Offsets::TESWaterSystemSingleton, Kind::kData },
        { "BSModelDB::Demand",             MTB::Offsets::BSModelDBDemand,        Kind::kCode },
        { "NiAVObject::Clone",             MTB::Offsets::NiAVObjectClone,        Kind::kCode },
    };

    std::string HexBytes(std::uintptr_t a_addr, std::size_t a_count) {
        const auto [textLo, textHi] = TextRange();
        std::string out;
        for (std::size_t i = 0; i < a_count; ++i) {
            const auto at = a_addr + i;
            if (at < textLo || at >= textHi) {
                break;  // only .text is safe to read
            }
            out += fmt::format("{:02X} ", *reinterpret_cast<const std::uint8_t*>(at));
        }
        return out.empty() ? "??" : out;
    }

    // One line per address, and whether it looks usable
    bool ReportEntry(const Entry& a_entry) {
        const auto id = a_entry.id.id();
        if (id == 0) {
            // An id left out on purpose for this runtime
            spdlog::info("  {:<32} n/a on this runtime.", a_entry.name);
            return false;
        }
        if (!MTB::VersionCheck::IdOk(id)) {
            spdlog::error("  {:<32} id {} ABSENT from this build's Address Library: the feature "
                          "using it is OFF (resolving it anyway would hand back a neighbouring "
                          "function).", a_entry.name, id);
            return false;
        }

        const auto addr = a_entry.id.address();
        const auto off  = a_entry.id.offset();
        if (a_entry.kind == Kind::kCode) {
            const auto [textLo, textHi] = TextRange();
            if (addr < textLo || addr >= textHi) {
                spdlog::error("  {:<32} id {} resolved to 0x{:X}, which is OUTSIDE .text.",
                              a_entry.name, id, off);
                return false;
            }
            spdlog::info("  {:<32} id {:<6} rva 0x{:06X}  [{}]", a_entry.name, id, off,
                         HexBytes(addr, 8));
        } else {
            spdlog::info("  {:<32} id {:<6} rva 0x{:06X}", a_entry.name, id, off);
        }
        return true;
    }
}

namespace MTB::VersionCheck {
    bool IdOk(std::uint64_t a_id) {
        return a_id != 0 && IdSet().contains(a_id);
    }

    bool IdOk(const REL::RelocationID& a_id) {
        return IdOk(a_id.id());
    }

    bool CriticalOk() {
        return g_criticalOk;
    }

    std::ptrdiff_t DispatchCallOffset() {
        return g_dispatchCall;
    }

    void Run() {
        if (g_ran) {
            return;
        }
        g_ran = true;

        // What a log is read against. Address Library formats: 1 SE, 2 AE up to
        // 1.6.1179, 5 from 1.7.99.
        const auto  ver    = REL::Module::get().version();
        const char* family = REL::Module::IsAE() ? "AE" : REL::Module::IsSE() ? "SE" : "VR";
        const int   format = ver >= REL::Version(1, 7, 99, 0) ? 5 : REL::Module::IsAE() ? 2 : 1;
        spdlog::info("--- address self-check, runtime {} ({}) ---", ver.string(), family);
        spdlog::info("  CommonLibSSE-NG {} (alandtse, branch ng); Address Library v5 flag set.",
                     MS_COMMONLIB_VERSION);

        // Logged first, as with no Address Library CommonLib dies here
        spdlog::info("  reading Address Library (format {})...", format);
        const auto ids = IdSet().size();
        spdlog::info("  Address Library: {} ids.", ids);
        spdlog::info("  hand-measured hints: {}.",
                     HintIsHandMeasured() ? "trusted on this runtime"
                                          : "NOT trusted on this runtime, every site must name its callee");

        for (const auto& entry : kTable) {
            ReportEntry(entry);
        }

        // The frame driver, the one address whose failure stops the load.
        // address() only on ids that passed IdOk, as an id past the database's
        // end raises a message box.
        const auto dispatch =
            (IdOk(Offsets::MainUpdate) && IdOk(Offsets::MainUpdatePlayerDispatch))
                ? LocateCall(Offsets::MainUpdate.address(),
                             Offsets::MainUpdatePlayerDispatch.address(),
                             Offsets::DispatchCallOffsetHint())
                : Located{};
        g_dispatchCall = dispatch.offset;
        if (g_dispatchCall != 0) {
            spdlog::info("  frame driver: Main::Update+0x{:X} ({}).", g_dispatchCall, dispatch.how);
        } else {
            spdlog::error("  frame driver: NO call to the player dispatch found inside "
                          "Main::Update. Menu Studio cannot work on this runtime.");
        }
        g_criticalOk = g_dispatchCall != 0;
        spdlog::info("--- self-check {} ---", g_criticalOk ? "PASSED" : "FAILED");
    }
}
