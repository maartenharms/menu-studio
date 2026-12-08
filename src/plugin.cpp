#include "PCH.h"

// The linker's base for this module, to ask Windows for our DLL's path

extern "C" IMAGE_DOS_HEADER __ImageBase;

#include "Settings.h"
#include "SettingsUI.h"
#include "Studio.h"
#include "VersionCheck.h"

namespace {
    constexpr auto kLogName = "MenuStudio.log";
    constexpr auto kVersion = "2.0.0";

    // The log in a_dir, or nullptr when it can't be opened there
    spdlog::sink_ptr OpenSink(const std::filesystem::path& a_dir) {
        const auto path = a_dir / kLogName;

        // The last session's kept as .prev.log, as the sink truncates. A failed
        // rename mustn't cost the log.
        std::error_code ec;
        auto            prev = path;
        prev.replace_extension(".prev.log");
        std::filesystem::rename(path, prev, ec);

        try {
            return std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        } catch (const std::exception&) {
            return nullptr;
        }
    }

    // This DLL's folder, which under MO2 lands in Overwrite. Empty when Windows
    // won't say.
    std::filesystem::path DllFolder() {
        wchar_t self[MAX_PATH]{};
        if (!GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), self, MAX_PATH)) {
            return {};
        }
        return std::filesystem::path(self).parent_path();
    }

    // The date and time for the first line, as the pattern has the time only
    std::string LocalNow() {
        const auto now = std::time(nullptr);
        std::tm    tm{};
        localtime_s(&tm, &now);
        char buf[32]{};
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
        return buf;
    }

    void SetupLog() {
        std::vector<spdlog::sink_ptr> sinks;
        std::string                   where;

        const auto documents = SKSE::log::log_directory();
        if (documents) {
            if (auto sink = OpenSink(*documents)) {
                sinks.push_back(std::move(sink));
                where = documents->string();
            }
        }

        // Beside the DLL when Documents can't be had
        if (sinks.empty()) {
            if (const auto dir = DllFolder(); !dir.empty()) {
                if (auto sink = OpenSink(dir)) {
                    sinks.push_back(std::move(sink));
                    where = where.empty() ? dir.string() : where + " AND " + dir.string();
                }
            }
        }

        if (sinks.empty()) {
            return;
        }

        auto logger = std::make_shared<spdlog::logger>("global", sinks.begin(), sinks.end());
        logger->set_level(spdlog::level::info);
        logger->flush_on(spdlog::level::info);

        spdlog::set_default_logger(std::move(logger));
        spdlog::set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");

        spdlog::info("Log written to: {}", where);
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg) {
        if (!a_msg) {
            return;
        }
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            // FUCK first, as the settings load through it
            MTB::SettingsUI::Register();
            MTB::Settings::GetSingleton().Load();
            // Without SPII there's no shot to dress, so it's said once
            if (!::GetModuleHandleW(L"ShowPlayerInInventory.dll")) {
                spdlog::warn("Show Player In Inventory isn't loaded, so Menu Studio has "
                             "no shot to dress and stays idle.");
            }
            MTB::Studio::Register();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            // A load with a menu open never sends its close
            MTB::Studio::ForceReset();
            break;
        case SKSE::MessagingInterface::kNewGame:
            MTB::Studio::ForceReset();
            MTB::SettingsUI::SwitchOnSpiiSeparatePoseOnce();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
            // The INI again, so edits apply without a relaunch. No menu's open here.
            MTB::Settings::GetSingleton().Load();
            // After SPII's own load, which may start its settings afresh
            MTB::SettingsUI::SwitchOnSpiiSeparatePoseOnce();
            break;
        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    SetupLog();
    // The DLL's write time, so the log says which build ran when several share
    // a version. Not __DATE__, which is per translation unit.
    std::string built = "unknown";
    {
        wchar_t path[MAX_PATH]{};
        if (GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH)) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            SYSTEMTIME                st{};
            if (GetFileAttributesExW(path, GetFileExInfoStandard, &fad) &&
                FileTimeToSystemTime(&fad.ftLastWriteTime, &st)) {
                built = fmt::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}Z", st.wYear, st.wMonth,
                                    st.wDay, st.wHour, st.wMinute, st.wSecond);
            }
        }
    }
    spdlog::info("MenuStudio {} loading (runtime {}), built {}, session {}.", kVersion,
                 a_skse->RuntimeVersion().string(), built, LocalNow());
    // SE 1.5.97 or AE from 1.6.317. Past that, VersionCheck decides from what it
    // finds, not from the version.
    const auto ver = a_skse->RuntimeVersion();
    if (ver != SKSE::RUNTIME_SSE_1_5_97 && ver < REL::Version(1, 6, 317, 0)) {
        spdlog::error("Unsupported Skyrim runtime {}: Menu Studio needs SE 1.5.97 or AE 1.6.317+.",
                      ver.string());
        return false;
    }

    MTB::VersionCheck::Run();
    if (!MTB::VersionCheck::CriticalOk()) {
        spdlog::error("Address self-check failed on runtime {}, so the frame driver has nowhere to "
                      "install. Not loading.",
                      ver.string());
        return false;
    }

    // log = false, or the library replaces our logger. 64 bytes of trampoline
    // had nothing spare.
    SKSE::Init(a_skse, { .log = false, .trampoline = true, .trampolineSize = 128 });

    MTB::Studio::InstallHook();

    auto* messaging = SKSE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(OnMessage)) {
        spdlog::error("Failed to register SKSE messaging listener; aborting load.");
        return false;
    }

    spdlog::info("MenuStudio loaded.");
    return true;
}
