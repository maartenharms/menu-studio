#pragma once

// Checks every engine address at load, see VersionCheck.cpp
namespace MTB::VersionCheck {
    // Once from SKSEPluginLoad, before any hook. Logs each address and decides
    // whether the frame driver can go in.
    void Run();

    // The frame driver's call site was found. Everything hangs off it, so
    // false means don't load.
    bool CriticalOk();

    // Whether the id is in this build's Address Library, as an absent one
    // quietly resolves to its neighbour's address
    bool IdOk(std::uint64_t a_id);
    bool IdOk(const REL::RelocationID& a_id);

    // The frame driver's call site inside Main::Update, 0 when not found
    std::ptrdiff_t DispatchCallOffset();
}
