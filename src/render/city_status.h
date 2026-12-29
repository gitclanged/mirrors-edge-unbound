#pragma once
#include "city_cache.h"
#include "../core/core.h"
#include <cwchar>

namespace ub::city {
inline const wchar_t* Progress::Text(wchar_t (&buf)[96]) const {
    switch (phase) {
    case Idle: return L"Start a level to prepare reflections for all buildings.";
    case Starting: return L"Checking maps for reflections.";
    case Preparing:
        swprintf_s(buf, L"Preparing map %u of %u.", unsigned(current), unsigned(total));
        return buf;
    case Current: return L"This map is ready. Save Settings to prepare all maps.";
    case Ready: return L"Reflections are ready for all maps.";
    case Missing: return L"city.exe is missing. Repair Unbound to prepare reflections.";
    case Disk:
        swprintf_s(buf, L"Reflections need %u GiB of free disk space. Free up space and try again.", kFreeGiB);
        return buf;
    case Busy: return L"Another copy of city.exe is preparing maps.";
    case Refused: return L"The renderer could not show the city. Using Mirror.";
    default: return L"city.exe failed to prepare reflections. See unbound.log.";
    }
}
} // namespace ub::city
