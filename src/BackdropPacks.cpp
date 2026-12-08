#include "PCH.h"

#include "BackdropPacks.h"

#include "BackdropManifest.h"

#include <set>

namespace {
    using namespace MTB;

    // The shipped backgrounds and stages, as literals, so they need no interning.
    // Each has a card picture from tools/bake_shipped_thumbs.py, named after the
    // preset. A missing picture shows the name instead.
    constexpr std::array<BackgroundPreset, 5> kBuiltinBackgrounds{ {
        { "blank", "mtb\\voidcolor.nif", BackdropPolicy::kBackgroundRadiusDefault,
          0.0f, "", false, 0.0f,
          "", "mtb\\backdrops\\shipped\\blank.png" },
        { "constellation", "interface\\intperkskydome.nif",
          BackdropPolicy::kBackgroundRadiusDefault, 0.0f, "", false, 0.0f,
          "", "mtb\\backdrops\\shipped\\constellation.png" },
        { "vampire", "dlc01\\interface\\intvampireperkskydome.nif",
          BackdropPolicy::kBackgroundRadiusDefault, 0.0f, "", false, 0.0f,
          "", "mtb\\backdrops\\shipped\\vampire.png" },
        // Bethesda's spelling: interface\teatperkskydome.nif, in Skyrim - Meshes1.bsa
        { "aurora", "interface\\teatperkskydome.nif",
          BackdropPolicy::kBackgroundRadiusDefault, 0.0f, "", false, 0.0f,
          "", "mtb\\backdrops\\shipped\\aurora.png" },
        { "custom", "mtb\\voidimage.nif", BackdropPolicy::kBackgroundRadiusDefault,
          0.0f, "", false, 0.0f,
          "", "mtb\\backdrops\\shipped\\custom.png" },
    } };
    constexpr std::array<StagePreset, 1> kBuiltinStages{ {
        { "starlight", "clutter\\nightingale\\nightingaleplatform.nif", 600.0f, -10.0f, {} },
    } };

    // The sphere image packs share, whose clone takes the pack's texture
    constexpr const char* kImageSphereMesh = "mtb\\voidimage.nif";

    // Deques, so the interned strings and extras spans stay put until the next Scan
    std::deque<std::string>             g_strings;
    std::deque<std::vector<StagePiece>> g_extraStore;
    std::vector<BackgroundPreset>       g_backgrounds;
    std::vector<StagePreset>            g_stages;
    std::unordered_map<std::string, std::string> g_authorByName;

    const char* Intern(const std::string& a_s) {
        g_strings.push_back(a_s);
        return g_strings.back().c_str();
    }

    // Beside the settings in FUCK's folder for Menu Studio, which MO2's VFS
    // merges from every mod
    std::filesystem::path BackdropsDir() {
        return std::filesystem::path{ FUCK::GetConfigDirectory() } / "backdrops";
    }

    // Where Menu Studio 1.x read packs from, so packs players already made still load
    std::filesystem::path LegacyBackdropsDir() {
        return std::filesystem::path{ "Data" } / "SKSE" / "Plugins" / "MenuStudio" / "Backdrops";
    }

    // To UTF-8 directly, as path::string() narrows by the code page and throws
    // on a name it can't hold, such as a non-Latin pack's
    std::string PathToUtf8(const std::filesystem::path& a_path) {
        const auto s = a_path.u8string();
        return std::string(reinterpret_cast<const char*>(s.data()), s.size());
    }
}

namespace MTB::BackdropPacks {
    void Scan() {
        g_strings.clear();
        g_extraStore.clear();
        g_backgrounds.clear();
        g_stages.clear();
        g_authorByName.clear();

        for (const auto& b : kBuiltinBackgrounds) {
            g_backgrounds.push_back(b);
        }
        for (const auto& s : kBuiltinStages) {
            g_stages.push_back(s);
        }

        std::set<std::string, std::less<>> seen;  // file stems, so a pack in both folders loads once
        const auto scanDir = [&](const std::filesystem::path& dir) {
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec)) {
                spdlog::info("BackdropPacks: no '{}' folder.", dir.string());
                return;
            }

            int count = 0;
            try {
                for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                    try {
                        if (!entry.is_regular_file(ec)) {
                            continue;
                        }
                        const auto& path = entry.path();
                        if (_wcsicmp(path.extension().c_str(), L".ini") != 0) {
                            continue;
                        }
                        const std::string fileLabel = PathToUtf8(path.filename());
                        if (!seen.insert(PathToUtf8(path.stem())).second) {
                            continue;
                        }

                        std::ifstream in(path, std::ios::binary);
                        const std::string text{ std::istreambuf_iterator<char>(in),
                                                std::istreambuf_iterator<char>() };
                        const std::string id = PathToUtf8(path.stem());

                        ParsedPack pack = ParseBackdropManifest(text, id);
                        for (const auto& w : pack.warnings) {
                            spdlog::warn("BackdropPacks: {}: {}", fileLabel, w);
                        }
                        if (!pack.valid) {
                            continue;
                        }

                        const char* name = Intern(pack.name);
                        if (!pack.author.empty()) {
                            g_authorByName[pack.name] = pack.author;
                        }

                        const char* group = pack.group.empty() ? "" : Intern(pack.group);
                        for (const auto& parsed : pack.backgrounds) {
                            BackgroundPreset bg{};
                            bg.name = Intern(parsed.name);
                            if (!parsed.image.empty()) {
                                bg.mesh = kImageSphereMesh;
                                bg.image = Intern(parsed.image);
                            } else {
                                bg.mesh = Intern(parsed.dome);
                                bg.image = "";
                            }
                            bg.radius = parsed.radius;
                            bg.z = parsed.z;
                            bg.faceCamera = parsed.faceCamera;
                            bg.yaw = parsed.yaw;
                            bg.group = group;
                            bg.thumb = parsed.thumb.empty() ? "" : Intern(parsed.thumb);
                            if (!pack.author.empty()) {
                                g_authorByName[parsed.name] = pack.author;
                            }
                            g_backgrounds.push_back(bg);
                        }

                        if (pack.hasStage) {
                            g_extraStore.emplace_back();
                            auto& extras = g_extraStore.back();
                            for (const auto& e : pack.extras) {
                                extras.push_back(StagePiece{ Intern(e.mesh), e.fitRadius, e.scale,
                                                             e.x, e.y, e.z, e.yawDeg, e.tint });
                            }
                            StagePreset st{};
                            st.name = name;
                            st.floorMesh = Intern(pack.floorMesh);
                            st.floorRadius = pack.floorRadius;
                            st.floorZ = pack.floorZ;
                            st.extras = std::span<const StagePiece>{ extras };
                            g_stages.push_back(st);
                        }
                        ++count;
                    } catch (const std::exception& e) {
                        spdlog::warn("BackdropPacks: skipped a pack file: {}", e.what());
                    }
                }
            } catch (const std::exception& e) {
                spdlog::warn("BackdropPacks: directory scan aborted: {}", e.what());
            }
            spdlog::info("BackdropPacks: loaded {} pack(s) from '{}'.", count, dir.string());
        };
        scanDir(BackdropsDir());
        scanDir(LegacyBackdropsDir());
    }

    std::span<const BackgroundPreset> Backgrounds() {
        return g_backgrounds;
    }

    std::size_t BuiltinBackgroundCount() {
        return kBuiltinBackgrounds.size();
    }

    std::span<const StagePreset> Stages() {
        return g_stages;
    }

    std::string_view AuthorOf(std::string_view a_presetName) {
        const auto it = g_authorByName.find(std::string{ a_presetName });
        return it == g_authorByName.end() ? std::string_view{} : std::string_view{ it->second };
    }
}
