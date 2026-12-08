#include "BackdropImage.h"

#include "VersionCheck.h"

namespace MTB::BackdropImage {

    namespace {

        // The texture set's creation: SE's ctor, AE's Create, as Fitting Room
        // uses. Checked first, so a missing id means no image rather than a crash.
        inline constexpr REL::RelocationID kCreateId{ 99886, 107172 };

        // Vfunc 38 loads one slot into an out pointer. CommonLib declares it as
        // SetTexture with the wrong signature, so it's called through the vtable.
        using LoadTexture_t = void(RE::BSTextureSet*, std::uint32_t,
                                   RE::NiPointer<RE::NiSourceTexture>&);

        // A DDS is someone else's bytes, so it's guarded. No C++ objects in this
        // frame, as MSVC won't mix __try with unwinding.
        __declspec(noinline) bool LoadTextureSEH(RE::BSTextureSet*                    a_set,
                                                 RE::NiPointer<RE::NiSourceTexture>* a_out,
                                                 std::uint32_t*                      a_code) {
            *a_code = 0;
            __try {
                auto* vtbl = *reinterpret_cast<std::uintptr_t**>(a_set);
                reinterpret_cast<LoadTexture_t*>(vtbl[38])(a_set, 0, *a_out);
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                *a_code = static_cast<std::uint32_t>(GetExceptionCode());
                return false;
            }
        }

        bool LoaderOk() {
            static const bool ok = [] {
                const bool present = MTB::VersionCheck::IdOk(kCreateId);
                if (!present) {
                    spdlog::warn("BackdropImage: the BSShaderTextureSet create id is "
                                 "absent on this runtime. Image packs show the "
                                 "shipped sphere this session.");
                }
                return present;
            }();
            return ok;
        }

    }  // namespace

    RE::NiPointer<RE::NiSourceTexture> Load(const std::string& a_rooted) {
        RE::NiPointer<RE::NiSourceTexture> tex;
        if (a_rooted.empty() || !LoaderOk()) {
            return tex;
        }
        RE::NiPointer<RE::BSShaderTextureSet> set{ RE::BSShaderTextureSet::Create() };
        if (!set) {
            return tex;
        }
        // SetTexturePath copies.
        set->SetTexturePath(RE::BSTextureSet::Texture::kDiffuse, a_rooted.c_str());
        std::uint32_t code = 0;
        if (!LoadTextureSEH(set.get(), &tex, &code)) {
            spdlog::warn("BackdropImage: '{}' FAULTED with 0x{:08X}.", a_rooted, code);
            tex.reset();
        }
        return tex;
    }

}  // namespace MTB::BackdropImage
