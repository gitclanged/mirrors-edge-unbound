// A preset saved by an older version, from the start of the game to the menu. The real settings, table and first tick, on files of its own.
#define UB_MENU_TEST
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int writes = -1;                                                     // so many still work, the next one fails
static BOOL WINAPI WriteIni(LPCSTR section, LPCSTR key, LPCSTR value, LPCSTR file) {
    if (!writes--) return SetLastError(ERROR_SHARING_VIOLATION), FALSE;
    return WritePrivateProfileStringA(section, key, value, file);
}
#define WritePrivateProfileStringA WriteIni
#include "../src/ui/menu.cpp"
#include "../src/core/core.cpp"
#include <cstdio>
#include <string>
#include "menu_parts.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
MH_STATUS WINAPI MH_Initialize() { return MH_OK; }
MH_STATUS WINAPI MH_CreateHook(LPVOID, LPVOID, LPVOID*) { return MH_OK; }
MH_STATUS WINAPI MH_EnableHook(LPVOID) { return MH_OK; }
const char* WINAPI MH_StatusToString(MH_STATUS) { return ""; }

namespace {
void __fastcall NoTick(void*, void*, float) {}
void Put(const char* section, const char* key, const char* value) { CHECK(WritePrivateProfileStringA(section, key, value, ub::g_ini)); }
std::string Get(const char* section, const char* key) {
    char b[600];
    GetPrivateProfileStringA(section, key, "-", b, sizeof b, ub::g_ini);
    return b;
}
// CharacterShadows, SceneryDistance and GlassReflections as they are in the file
std::string Three() { return Get("Graphics", "CharacterShadows") + " " + Get("Graphics", "SceneryDistance") + " " + Get("Graphics", "GlassReflections"); }

// As an older version saves a preset: all its values, without the keys it does not know.
void Saved(Preset p) {
    DeleteFileA(ub::g_ini);
    Put("Menu", "Preset", presets[p].value);
    for (auto& s : settings) if (auto v = Value(s.key, p)) if (!ub::preset::Changed(s.key)) Put(s.section, s.key, v);
    Put("Graphics", "GlassReflections", p == Ultra ? "2" : "0");
}
// What a module reads when the game starts and what the menu reads later must be the same.
void Launch() {
    ub::g_upgrade = {};
    ub::g_ready = false;
    ub::g_upgrading = ub::g_upgrade.Plan(ub::g_ini);
    const int early = ub::CfgInt("Graphics", "CharacterShadows", 0);
    ub::EngineTick(nullptr, nullptr, 0);
    CHECK(early == ub::CfgInt("Graphics", "CharacterShadows", 0));
}
bool Shown(Preset p, bool city) {                                           // by the menu, all modules there
    Changes c;
    for (int i = 0; i < count; ++i) {
        char v[128];
        ub::CfgStr(settings[i].section, settings[i].key, settings[i].fallback, v, sizeof v);
        c.used[i] = true;
        c.edits[i].Begin(settings[i], v, 0, false, city);
        CHECK(!c.edits[i].Dirty());
    }
    return c.Matches(p);
}
}

int main() {
    char temp[MAX_PATH];
    CHECK(GetTempPathA(MAX_PATH, temp) && GetTempFileNameA(temp, "ubp", 0, ub::g_ini));
    InitializeCriticalSection(&ub::g_logLock);
    ub::g_engineTick = NoTick;
    for (auto& c : ub::parts::choices)
        SetEnvironmentVariableA((std::string("UNBOUND_Parts_") + c.key).c_str(), nullptr);
    CHECK(DeleteFileA(ub::g_ini));
    CHECK(ub::parts::Selected(menu_test::Candidates()) == (ub::parts::Core | ub::parts::Players));
    Put("Parts", "FrameRate", "0 ; off");
    CHECK(ub::parts::Selected(menu_test::Candidates()) == (ub::parts::Core | (ub::parts::Players ^ ub::parts::Rate)));
    Put("Harness", "CounterLog", "ignore.csv");
    Put("Harness", "DebrisSight", "1");
    char recording[64];
    ub::CfgStr("Harness", "CounterLog", "", recording, sizeof recording);
#ifdef UB_RELEASE
    CHECK(!*recording && !ub::CfgBool("Harness", "DebrisSight", false));
#else
    CHECK(!strcmp(recording, "ignore.csv") && ub::CfgBool("Harness", "DebrisSight", false));
#endif
    CHECK(DeleteFileA(ub::g_ini));

    ub::g_modules = menu_test::Modules(ub::parts::Players);
    Launch();                                                               // no preset
    CHECK(Get("Menu", "PresetVersion") == "-");

    Put("Menu","VideoPage","0");
    Put("Menu","GamePage","0");
    CHECK(PageEnabled());
    Put("Menu","Page","0");
    CHECK(!PageEnabled());
    Put("Menu","Page","1");
    CHECK(PageEnabled());
    // Registered restart settings can be re-enabled even when the feature
    // itself is off. Disabling the whole module hides its rows.
    menu_test::vulkan = true;
    for (int i = 0; i < count; ++i) if (settings[i].mode == Restart) {
        const char* owner = settings[i].module;
        CHECK(Present(i));
        Put("Modules",owner,"0");
        CHECK(!Present(i));
        Put("Modules",owner,nullptr);
        CHECK(Present(i));
    }
    menu_test::vulkan = false;

    Saved(Ultra);
    Put("Graphics", "GlassReflections", "2 ; my own note");
    Launch();
    CHECK(Three() == "1 1 3" && Get("Menu", "PresetVersion") == "1" && Shown(Ultra, true) && Shown(Ultra, false));
    CHECK(Get("Menu", "BeforePreset1") == "CharacterShadows=(default), SceneryDistance=(default), GlassReflections=2 ; my own note");
    Put("Graphics", "GlassReflections", "2");                               // once only
    Launch();
    CHECK(Three() == "1 1 2");

    Saved(Ultra);                                                           // the installer has filled in the defaults; an effect set by the player stays
    Put("Graphics", "CharacterShadows", "0");
    Put("Graphics", "SceneryDistance", "2");
    Launch();
    CHECK(Three() == "1 2 3");

    Saved(Ultra);                                                           // the game ended after the first value
    Put("Menu", "BeforePreset1", "CharacterShadows=0, GlassReflections=2");
    Put("Graphics", "CharacterShadows", "1");
    Launch();
    CHECK(Three() == "1 1 3" && Get("Menu", "BeforePreset1") == "CharacterShadows=0, GlassReflections=2");

    Saved(Frames);
    Launch();
    CHECK(Three() == "0 0 0" && Shown(Frames, true));

    // Only the name is left: the player has changed a value or deleted its line.
    const char* const by[][3] = { { "Graphics", "GlassReflections", "1" }, { "Graphics", "GlassReflections", "0" }, { "Graphics", "GlassReflections", nullptr },
                                  { "Graphics", "Reflections", "1" }, { "Graphics", "FloorReflections", nullptr }, { "Physics", "EffectsRate", "62" } };
    for (auto& [section, key, value] : by) {
        Saved(Ultra);
        Put(section, key, value);
        const std::string before = Three();
        Launch();
        CHECK(Three() == before && Get("Menu", "PresetVersion") == "-");
    }
    for (auto value : { "1", "2" }) {
        Saved(Frames);
        Put("Graphics", "GlassReflections", value);
        Launch();
        CHECK(Get("Graphics", "GlassReflections") == value);
    }

    // The file is protected, or open in another program: everything stays as it is saved. Later it works.
    Saved(Ultra);
    CHECK(SetFileAttributesA(ub::g_ini, FILE_ATTRIBUTE_READONLY));
    Launch();
    CHECK(Three() == "- - 2" && !ub::CfgInt("Graphics", "CharacterShadows", 0));
    CHECK(SetFileAttributesA(ub::g_ini, FILE_ATTRIBUTE_NORMAL));
    HANDLE held = CreateFileA(ub::g_ini, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Launch();
    CHECK(Three() == "- - 2" && !ub::CfgInt("Graphics", "CharacterShadows", 0));
    CloseHandle(held);
    // Held for a moment at any of the five writes: that is no finished upgrade, all read the same, and the next launch does the rest.
    for (int n = 0; n <= 5; ++n) {
        Saved(Ultra);
        writes = n;
        Launch();
        CHECK(writes == (n < 5 ? -1 : 0) && ub::CfgInt("Graphics", "CharacterShadows", 0) == 1 && (Get("Menu", "PresetVersion") == "1") == (n == 5));
        writes = -1;
        Launch();
        CHECK(Three() == "1 1 3" && Get("Menu", "PresetVersion") == "1");
        CHECK(Get("Menu", "BeforePreset1") == "CharacterShadows=(default), SceneryDistance=(default), GlassReflections=2");
    }
    for (unsigned mask = 0; mask <= ub::parts::Players; ++mask) {
        const bool graphics = (mask & ub::parts::Graphics) != 0;
        for (auto preset : {Frames, Ultra}) {
            Saved(preset);
            for (auto& c : ub::parts::choices) {
                Put("Parts", c.key, mask & c.bit ? "1" : "0");
                CHECK(SetEnvironmentVariableA((std::string("UNBOUND_Parts_") + c.key).c_str(), mask & c.bit ? "0" : "1"));
            }
            auto head = menu_test::Candidates();
#ifdef UB_RELEASE
            CHECK(ub::parts::Selected(head) == (ub::parts::Core | mask));
#else
            CHECK(ub::parts::Selected(head) == (ub::parts::Core | (ub::parts::Players ^ mask)));
#endif
            for (auto& c : ub::parts::choices)
                CHECK(SetEnvironmentVariableA((std::string("UNBOUND_Parts_") + c.key).c_str(), nullptr));
            CHECK(ub::parts::Selected(head) == (ub::parts::Core | mask));
            ub::g_modules = ub::parts::Sort(head, ub::parts::Selected(head));
            for (auto& entry : ub::parts::order)
                CHECK(!!ub::Registered(entry.name) == !!(entry.hosts & (ub::parts::Core | mask)));
            // Mismatched values belonging to absent parts must be ignored.
            if (!(mask & ub::parts::Glass)) Put("Physics", "DebrisLies", "15");
            if (!(mask & ub::parts::Rate)) Put("Physics", "EffectsRate", "125");
            Put("Menu", "PresetVersion", "0");
            Put("Menu", "Note", "keep this");
            const auto before = menu_test::MenuSection(ub::g_ini);
            const auto oldValues = Three();
            Launch();
            CHECK(Get("Menu", "PresetVersion") == (graphics ? "1" : "0"));
            CHECK(Three() == (!graphics ? oldValues : preset == Ultra ? "1 1 3" : "0 0 0"));
            if (!graphics) CHECK(menu_test::MenuSection(ub::g_ini) == before);
            for (auto& listener : listeners) listener = [](const char*) {};
            Tabs tabs;
            tabs.Build(ub::preset::Available(), Present);
            CHECK(bool(tabs.num) == bool(mask));
            CHECK((tabs.list[Performance].num && tabs.list[Performance].items[1] == presetRow) == graphics);
            menu_test::vulkan = true;
            menu_test::SaveBoth(ub::g_ini, mask);
            CHECK(ub::parts::Selected(ub::g_modules) == (ub::parts::Core | mask));
            if (!(mask & ub::parts::Glass)) CHECK(Get("Physics", "DebrisLies") == "15");
            if (!(mask & ub::parts::Rate)) CHECK(Get("Physics", "EffectsRate") == "125");
            for (auto& c : ub::parts::choices) CHECK(Get("Parts", c.key) == (mask & c.bit ? "1" : "0"));
            if (!graphics) CHECK(menu_test::MenuSection(ub::g_ini) == before && Three() == oldValues);
        }
    }
    CHECK(DeleteFileA(ub::g_ini));
    puts("preset upgrade passed");
}
