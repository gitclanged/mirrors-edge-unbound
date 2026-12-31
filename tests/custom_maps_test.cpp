// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW user32.lib
// Run the original package enumeration and cleanup on an in-memory cache.
// Capture travel at the script boundary. No game, settings or UI are started.
#include "game_image.h"
#include "../src/ui/menu.cpp"

namespace ub {
Module* Registered(const char*) { return nullptr; }
bool HasVulkanFile() { return false; }
bool HookScript(const char*,ScriptHandler) { return false; }
void ScriptCall::original() { done = true; }
void ReloadSettings() {}
bool WriteSetting(const char*,const char*,const char*) { return false; }
}

namespace {
BYTE gameInfo[0x370], data[0x40], fn[0xB0], cache[0x80], vtable[0x100];
bool offline;
int starts;
void __fastcall Start(void* self, void*, void* event, void* args, void*) {
    CHECK(self == data && event == fn);
    CHECK(!wcscmp(At<String>(args,0).data,L"Rooftops_p"));
    CHECK(!wcscmp(At<String>(args,24).data,L"TdGame.TdSPStoryGame"));
    CHECK(!At<String>(args,12).num && !At<String>(args,36).num);
    CHECK(!At<int>(args,48) && !At<int>(args,52));
    ++starts;
}
}
int main() {
    game::Load();
    CHECK(!memcmp((void*)0x10EA7C0,"\x6A\xFF\x68\xE9\x6D\x9C\x01",7));
    CHECK(!memcmp((void*)0x40C270,"\x55\x8B\xEC\x6A\xFF\x68\xB8\x0B\x8C\x01",10));
    CHECK(!memcmp((void*)processEvent,"\x55\x8B\xEC\x6A\xFF\x68\x58\xD6\x9C\x01",10));
    game::Jump(processEvent,(void*)Start);
    launcher.offlineMenu = []() -> void* { return offline ? gameInfo : nullptr; };
    launcher.ready = true;
    launcher.start.fn = fn;
    launcher.mode = 24;
    launcher.store = data;
    At<void*>(gameInfo,0x368) = data;
    At<void*>(data,0x34) = data;
    At<void*>(data,0) = vtable;
    At<uintptr_t>(vtable,0xF4) = processEvent;
    At<uintptr_t>(fn,0xAC) = 0x1148D50;
    ub::Global<void*>(0x200E450) = cache;
    At<uintptr_t>(cache,0) = 0x1CC4910;
    struct PackageSlot { String key, file; int links[2]; };
    PackageSlot packages[4]{};
    At<void*>(cache,4) = packages;
    At<int>(cache,0x20) = 4;
    At<int>(cache,0x28) = 0b1101; // second slot is unused
    int i = 0;
    for (auto path : {L"Maps\\SP01\\Edge_p.me1",L"Deleted.me1",L"Maps\\Mods\\Rooftops_p.me1",L"Other.upk"}) {
        int n = int(wcslen(path))+1;
        packages[i++].file = {path,n,n};
    }
    MapList maps;
    CHECK(!launcher.List(maps));
    offline = true;
    CHECK(launcher.List(maps) && maps.names.size() == 1);
    maps.Step(1);
    offline = false;
    CHECK(!launcher.Play(maps.Current()) && !starts);
    offline = true;
    CHECK(launcher.Play(maps.Current()) && starts == 1);
}
