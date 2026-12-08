cmake_minimum_required(VERSION 3.21)

# Menu Studio: scene dressing for Show Player In Inventory's menus. One DLL for
# SE 1.5.97 and AE 1.6.317 on, see VersionCheck.cpp. MTB:: is the old name's.
project(MenuStudio VERSION 2.0.0 LANGUAGES CXX)

# CommonLibSSE-NG as a submodule, without its tests. Its plugin helper only
# comes with the prebuilt package, so it's included here.
set(BUILD_TESTS OFF CACHE BOOL "CommonLibSSE-NG tests are not built by this consumer" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
include("${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake")
get_directory_property(MS_COMMONLIB_VERSION DIRECTORY extern/CommonLibSSE-NG DEFINITION CommonLibSSE_VERSION)
message(STATUS "MenuStudio builds on CommonLibSSE-NG ${MS_COMMONLIB_VERSION}")
find_package(imgui CONFIG REQUIRED)

# The version in the DLL, so crash loggers print it beside our name
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.rc.in"
               "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)

add_commonlibsse_plugin(${PROJECT_NAME}
    SOURCES
        "${CMAKE_CURRENT_BINARY_DIR}/version.rc"
        src/PCH.h
        src/plugin.cpp
        src/Offsets.h
        src/VersionCheck.h
        src/VersionCheck.cpp
        src/Studio.h
        src/Studio.cpp
        src/PublicApi.cpp
        src/Settings.h
        src/Settings.cpp
        src/SettingsUI.h
        src/SettingsUI.cpp
        src/ActionBar.h
        src/ActionBar.cpp
        src/RigLampPolicy.h
        src/Backdrop.h
        src/Backdrop.cpp
        src/BackdropPolicy.h
        src/BackdropAnchorPolicy.h
        src/BackdropImage.h
        src/BackdropImage.cpp
        src/BackdropImagePolicy.h
        src/BackdropManifest.h
        src/BackdropManifest.cpp
        src/BackdropPacks.h
        src/BackdropPacks.cpp
        src/CsCubemapBridge.h
        src/CsCubemapBridge.cpp
        src/CompanionShotPolicy.h
        src/Declutter.h
        src/Declutter.cpp
        src/DeclutterRefPolicy.h
        src/PathCullPolicy.h
        src/StudioLight.h
        src/StudioLight.cpp
        src/SunParkPolicy.h
        src/StudioRig.h
        src/StudioRig.cpp
        src/Transition.h
        src/Transition.cpp)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
target_include_directories(${PROJECT_NAME} PRIVATE extern)

# FUCK is reached at runtime through its C ABI, so only imgui's headers are needed
target_link_libraries(${PROJECT_NAME} PRIVATE imgui::imgui)
target_compile_definitions(${PROJECT_NAME} PRIVATE IMGUI_DEFINE_MATH_OPERATORS
    MS_COMMONLIB_VERSION="${MS_COMMONLIB_VERSION}")  # logged at load

# A PDB for Release, so a crash log's offset can be named. /OPT:REF and
# /OPT:ICF put back what /DEBUG turns off. The PDB isn't deployed.
target_compile_options(${PROJECT_NAME} PRIVATE /Zi)
target_link_options(${PROJECT_NAME} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
