// Table of linked settings added or changed since the last preset version.
// Target values come from the same list as a fresh selection in the menu.
#pragma once
#include "../core/core.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ub::preset {
inline constexpr int version = 1;
struct Change {
    int since;
    const char *section, *key;
    const char* plain;       // the default, for a key the older preset did not know
    const char* oldUltra;    // or what the older Ultra wrote. Its Frames had the value of today.
};
inline constexpr Change changes[] = {
    {1, "Graphics", "CharacterShadows", "0", nullptr},
    {1, "Graphics", "SceneryDistance",  "0", nullptr},
    {1, "Graphics", "GlassReflections", nullptr, "2"},
};
inline bool Changed(const char* key) {
    for (auto& c : changes) if (!strcmp(c.key, key)) return true;
    return false;
}
inline bool Available() { return Registered("GraphicsEffects") != nullptr; }
bool Included(const char* key);
const char* Target(const char* key, bool ultra);
bool Holds(bool ultra, const char* path);    // all other linked settings are still as the preset wrote them

inline bool Saved(const char* path, const char* s, const char* k, const char* def, char* out, size_t cap) {
#ifdef UB_MENU_TEST
    return GetPrivateProfileStringA(s, k, def, out, DWORD(cap), path) != 0;
#else
    return ReadSetting(s, k, def, out, cap, true) && *out;
#endif
}
inline bool Save(const char* path, const char* s, const char* k, const char* value) {
#ifdef UB_MENU_TEST
    return WritePrivateProfileStringA(s, k, value, path) != FALSE;
#else
    return WriteSetting(s, k, value);
#endif
}
template<size_t N> void Read(const char* path, const char* section, const char* key, char (&out)[N]) {
#ifdef UB_MENU_TEST
    Saved(path, section, key, "", out, N);
    if (auto comment = strchr(out, ';')) *comment = 0;
    for (size_t i = strlen(out); i && (out[i-1] == ' ' || out[i-1] == '\t'); ) out[--i] = 0;
#else
    // Read the saved value without startup overrides. Raw text is only
    // needed for the BeforePreset backup below.
    ReadSetting(section, key, "", out, N);
#endif
}

inline bool Stamp(const char* path) {
    if (!Available()) return false;
    char text[16];
    _itoa_s(version, text, 10);
    return Save(path, "Menu", "PresetVersion", text);
}

// Plan before Early (including CharacterShadows), write outside the loader
// lock at the start of the first tick. Never persist environment overrides.
struct Upgrade {
    const char* values[_countof(changes)]{};

    // Only for a preset that is still in force. Once the player has changed one of its values, the name alone says nothing.
    bool Plan(const char* path) {
        if (!Available()) return false;
        char value[64];
        Read(path, "Menu", "Preset", value);
        const bool ultra = !_stricmp(value, "ultra");
        if (!ultra && _stricmp(value, "frames")) return false;
        Read(path, "Menu", "PresetVersion", value);
        const int previous = atoi(value);
        if (previous >= version || !Holds(ultra, path)) return false;
        Upgrade next;
        for (unsigned i = 0; i < _countof(changes); ++i) {
            const auto& c = changes[i];
            if (!Included(c.key)) continue;
            const char* target = Target(c.key, ultra);
            Read(path, c.section, c.key, value);
            if (!strcmp(value, target)) continue;
            const bool old = c.plain ? !*value || !strcmp(value, c.plain) : ultra && !strcmp(value, c.oldUltra);
            if (previous < c.since && old) next.values[i] = target;
            else if (!c.plain) return false;
        }
        // A file that cannot be written keeps everything as it is, also for the modules that read it before the first tick.
#ifdef UB_MENU_TEST
        HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        CloseHandle(f);
#else
        if (!SettingsWritable()) return false;
#endif
        *this = next;
        return true;
    }
    const char* Lookup(const char* section, const char* key) const {
        for (unsigned i = 0; i < _countof(changes); ++i)
            if (values[i] && !_stricmp(section, changes[i].section) && !_stricmp(key, changes[i].key)) return values[i];
        return nullptr;
    }
    // What was there before stays in the file, with the player's comments: [Menu] BeforePreset1.
    bool Write(const char* path) const {
        if (!Available()) return false;
        char key[32], one[512], was[_countof(changes) * (sizeof one + 64)];
        sprintf_s(key, "BeforePreset%d", version);
        if (!Saved(path, "Menu", key, "", was, sizeof was)) {
            for (unsigned i = 0; i < _countof(changes); ++i) if (values[i]) {
                const auto& c = changes[i];
                if (!Saved(path, c.section, c.key, "(default)", one, sizeof one)) {
                    // A very long comment may exceed the backup field. Still
                    // keep the actual previous value if one was present.
                    char value[64];
                    Read(path, c.section, c.key, value);
                    if (*value) strcpy_s(one, value);
                }
                const size_t n = strlen(was);
                _snprintf_s(was + n, sizeof was - n, _TRUNCATE, "%s%s=%s", n ? ", " : "", changes[i].key, one);
                Log("Menu: %s goes from %s to %s", changes[i].key, one, values[i]);
            }
            if (*was && !Save(path, "Menu", key, was)) return false;
        }
        for (unsigned i = 0; i < _countof(changes); ++i)
            if (values[i] && !Save(path, changes[i].section, changes[i].key, values[i])) return false;
        return Stamp(path);  // retry an interrupted upgrade on the next launch
    }
};
} // namespace ub::preset
