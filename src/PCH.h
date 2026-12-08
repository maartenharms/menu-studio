#pragma once

#include "RE/Skyrim.h"
#include "SKSE/SKSE.h"

#include <spdlog/sinks/basic_file_sink.h>

// Beyond what CommonLib brings in
#include <deque>
#include <map>
#include <unordered_map>
#include <unordered_set>

// CommonLib keeps Win32 behind REX::W32, so it's brought in here once. Its GDI
// macro would rename every GetObject CommonLib declares to GetObjectW.
#include <Windows.h>
#ifdef GetObject
#    undef GetObject
#endif

#define FUCK_API_ENABLE_SIMPLEINI
#include <SimpleIni.h>
#include "FUCK/FUCK_API.h"

using namespace std::literals;
