#pragma once

// How a pack's image path is spelt for the loader: "Data\Textures\...", from
// either slash, any case, with or without "textures\", in one place so no
// caller roots a rooted path
namespace MTB::BackdropImagePolicy {

    namespace detail {
        [[nodiscard]] inline bool StartsWithCi(std::string_view a_s, std::string_view a_prefix) {
            if (a_s.size() < a_prefix.size()) {
                return false;
            }
            for (std::size_t i = 0; i < a_prefix.size(); ++i) {
                const char a = a_s[i], b = a_prefix[i];
                const char la = (a >= 'A' && a <= 'Z') ? static_cast<char>(a + 32) : a;
                const char lb = (b >= 'A' && b <= 'Z') ? static_cast<char>(b + 32) : b;
                if (la != lb) {
                    return false;
                }
            }
            return true;
        }
    }  // namespace detail

    // Empty stays empty. The author's casing stays, as the engine ignores case.
    [[nodiscard]] inline std::string Rooted(std::string_view a_manifestPath) {
        if (a_manifestPath.empty()) {
            return {};
        }
        std::string path{ a_manifestPath };
        for (char& c : path) {
            if (c == '/') {
                c = '\\';
            }
        }
        while (!path.empty() && path.front() == '\\') {
            path.erase(path.begin());
        }
        if (detail::StartsWithCi(path, "data\\textures\\")) {
            return path;
        }
        if (detail::StartsWithCi(path, "textures\\")) {
            return "Data\\" + path;
        }
        return "Data\\Textures\\" + path;
    }

    // "x.dds" to "x_cube.dds", which the pack tools bake for reflections.
    // Empty without .dds.
    [[nodiscard]] inline std::string CubeSibling(std::string_view a_rootedImage) {
        constexpr std::string_view ext = ".dds";
        if (a_rootedImage.size() <= ext.size() ||
            !detail::StartsWithCi(a_rootedImage.substr(a_rootedImage.size() - ext.size()), ext)) {
            return {};
        }
        std::string cube{ a_rootedImage.substr(0, a_rootedImage.size() - ext.size()) };
        cube += "_cube.dds";
        return cube;
    }

    // "x.dds" to "x_thumb.png", the card picture, as FUCK reads PNG, not DDS
    [[nodiscard]] inline std::string ThumbSibling(std::string_view a_rootedImage) {
        constexpr std::string_view ext = ".dds";
        if (a_rootedImage.size() <= ext.size() ||
            !detail::StartsWithCi(a_rootedImage.substr(a_rootedImage.size() - ext.size()), ext)) {
            return {};
        }
        std::string thumb{ a_rootedImage.substr(0, a_rootedImage.size() - ext.size()) };
        thumb += "_thumb.png";
        return thumb;
    }

}  // namespace MTB::BackdropImagePolicy
