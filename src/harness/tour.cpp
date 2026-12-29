// Test runs only: console commands at given times, to change levels and to quit the way the game itself does it.
//   UNBOUND_Harness_Tour=<file>  Lines: "<seconds to wait> <command>", for example "5 exit". The time counts from the moment the
// player of the current level exists, so loading does not count. Logs the memory and the level at every step.
//   TourControl=<file> also accepts one command on the unbound_tour_<pid> event.
//   @bots lists the pawns, @look <n> <distance> <yaw degrees> <height> [lift] puts the eye around pawn n (0 = the player), looking at its middle.
//   @lights and @shadows: see shadow_look.cpp.
//   @view x y z pitch yaw [roll vx vy vz] moves only the eye. Velocity is units/s.
//   @vsync 0|1 changes Vertical Sync the way the options page does.
#include "../core/paths.h"
#include "../core/script.h"
#include "start.h"
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#pragma comment(lib, "psapi.lib")

namespace ub { bool TourPreview(const char*, const char*); }
namespace ub { bool ShadowCommand(const wchar_t*); }
#include "events.h"
namespace {
// Test-only camera, in Unreal units and Rotator units. The pawn stays put.
struct Position { float x,y,z; };
struct Rotation { int pitch,yaw,roll; };
Position eye, velocity;
Rotation facing;
double begin;
bool moved, report;
void __fastcall View(void* pc, void*, Position* pos, Rotation* rot) {
    ((void(__thiscall*)(void*, Position*, Rotation*))0x5D94F0)(pc, pos, rot);
    if (report) {
        ub::Log("tour: eye %.3f %.3f %.3f %d %d %d",pos->x,pos->y,pos->z,rot->pitch,rot->yaw,rot->roll);
        report = false;
    }
    if (!moved) return;
    float t = float(ub::Now() - begin);
    *pos = {eye.x + velocity.x*t, eye.y + velocity.y*t, eye.z + velocity.z*t};
    *rot = facing;
}
HANDLE signal;
ub::paths::Path control;
struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } g_pad;   // XINPUT_STATE
bool TestPad(void* out) { memcpy(out, &g_pad, sizeof g_pad); return true; }
struct Step { double wait; std::wstring command; };
std::vector<Step> g_steps; size_t g_next; double g_since; void* g_player; double g_longest;
struct String { const wchar_t* data; int num, max; };

char* Controller() {
    char* e = ub::Global<char*>(0x1FF8B20);
    if (!e || ub::At<int>(e, 0x2C0) < 1) return nullptr;
    char* lp = **(char***)(e + 0x2BC);
    return lp ? ub::At<char*>(lp, 0x40) : nullptr;
}
// Pawns sorted by distance from the player, the player first. Offsets: WorldInfo.PawnList, Pawn.NextPawn, Actor.Location.
std::vector<char*> Pawns() {
    auto w = ub::Global<void*>(0x1FFBCA4); auto l = w ? ub::At<void*>(w, 0x50) : nullptr; auto a = l ? ub::At<char**>(l, 0x3C) : nullptr;
    std::vector<char*> v; if (!a || !a[0]) return v;
    try { v.reserve(200); }
    catch (const std::exception&) { static ub::MemoryWarning low; low("tour pawns"); return v; }
    for (char* p = ub::At<char*>(a[0], 0xCE4); p && v.size() < 200; p = ub::At<char*>(p, 0x1D0)) v.push_back(p);
    char* pc = Controller(); static int at = -1; if (at < 0 && pc) at = ub::FieldOffset(ub::ClassOf(pc), "Pawn");
    char* me = pc && at >= 0 ? ub::At<char*>(pc, at) : nullptr;
    Position o = me ? ub::At<Position>(me, 0xE8) : Position{};
    auto d = [&](char* p) { auto q = ub::At<Position>(p, 0xE8); return p == me ? -1.f : (q.x-o.x)*(q.x-o.x) + (q.y-o.y)*(q.y-o.y) + (q.z-o.z)*(q.z-o.z); };
    std::sort(v.begin(), v.end(), [&](char* x, char* y) { return d(x) < d(y); });
    return v;
}
void Tick(float dt) {
    if (g_next >= g_steps.size() && !signal) return;
    char* pc = Controller(); const double now = ub::Now();
    static bool checkReady;
    static double ready;
    if (!pc) { g_player = nullptr; ready = 0; return; }
    if (checkReady) {
        ready = ub::LevelReady() ? ready + dt : 0;
        if (ready > 0.5) {
            ub::Log("tour: level ready after travel");
            checkReady = false;
        }
    }
    if (pc != g_player) { g_player = pc; g_since = now; g_longest = 0; }
    if (now - g_since > 1) g_longest = dt > g_longest ? dt : g_longest;
    Step request{};
    if (g_next >= g_steps.size()) {
        if (WaitForSingleObject(signal, 0) != WAIT_OBJECT_0) return;
        FILE* f = _wfopen(control, L"r");
        char line[256]{};
        if (!f) return;
        fgets(line, sizeof line, f); fclose(f);
        line[strcspn(line,"\r\n")] = 0;
        if (!line[0]) return;
        try { request.command.assign(line, line + strlen(line)); }
        catch (const std::exception&) { static ub::MemoryWarning low; low("tour command"); return; }
    }
    Step& s = g_next < g_steps.size() ? g_steps[g_next] : request;
    if (now - g_since < s.wait) return;
    PROCESS_MEMORY_COUNTERS_EX m{}; m.cb = sizeof m; GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m);
    MEMORYSTATUSEX v{ sizeof v }; GlobalMemoryStatusEx(&v); DWORD handles = 0; GetProcessHandleCount(GetCurrentProcess(), &handles);
    ub::Log("tour: step %u after %.1f s: %ls | %u MB in use, %u MB of addresses left, %lu handles, longest frame %.1f ms", (unsigned)g_next + 1, now - g_since,
        s.command.c_str(), (unsigned)(m.PrivateUsage >> 20), (unsigned)(v.ullAvailVirtual >> 20), handles, g_longest * 1000);
    ++g_next; g_since = now; g_longest = 0;
    if (s.command[0] == L'@') {                                     // "@shot": the next picture is saved
        if (s.command == L"@shot") { char n[64]; sprintf_s(n, "unbound_shot_%lu", GetCurrentProcessId()); if (HANDLE e = OpenEventA(EVENT_MODIFY_STATE, FALSE, n)) { SetEvent(e); CloseHandle(e); } }
        else if (s.command == L"@freeze") ub::Shared().fixedStep = 1e-6;       // game time stands still, pictures go on
        else if (s.command == L"@unplug") ub::Shared().testPad = nullptr;
        else if (!s.command.compare(0, 5, L"@pad ")) {              // "@pad <buttons hex> <lx> <ly> [rx ry]": a second controller next to the real ones
            unsigned b = 0; int x = 0, y = 0, rx = 0, ry = 0;
            swscanf_s(s.command.c_str() + 5, L"%x %d %d %d %d", &b, &x, &y, &rx, &ry);
            g_pad.buttons = (WORD)b; g_pad.lx = (SHORT)x; g_pad.ly = (SHORT)y;
            g_pad.rx = (SHORT)rx; g_pad.ry = (SHORT)ry; ++g_pad.packet; ub::Shared().testPad = TestPad;
        }
        else if (s.command == L"@go") ub::Shared().fixedStep = 0;
        else if (s.command == L"@hold" || s.command == L"@release") {
            // WorldInfo.bPlayersOnly keeps a combat checkpoint repeatable.
            auto w = ub::Global<void*>(0x1FFBCA4);
            auto l = w ? ub::At<void*>(w, 0x50) : nullptr;
            auto a = l ? ub::At<void**>(l, 0x3C) : nullptr;
            if (a && a[0] && ub::FieldOffset(ub::ClassOf(a[0]), "bPlayersOnly") == 0x1D0) {
                auto& flags = ub::At<unsigned>(a[0],0x1D0);
                if (s.command == L"@hold") flags |= 0x400;
                else flags &= ~0x400u;
                ub::Log("tour: players only %u",(flags & 0x400) != 0);
            }
        }
        else if (s.command.size() > 7 && !s.command.compare(0, 5, L"@key ")) {
            char** names = ub::Global<char**>(0x204E7D8);
            auto client = ub::At<char*>(ub::Global<void*>(0x1FF8B20), 0x2C8);
            for (int i = 1; client && names && i < ub::Global<int>(0x204E7DC); ++i)
                if (names[i] && !_wcsicmp((wchar_t*)(names[i] + 0x10), s.command.c_str() + 7)) {
                    ub::SendKey(client + 0x3C, ub::At<void*>(client, 0x44), i, s.command[5] == L'1');
                    break;
                }
        }
        else if (s.command == L"@vsync 0" || s.command == L"@vsync 1") {   // what the options page calls for a changed Vertical Sync (TdUIScene.SetVideoSettingValue), saving included
            const int was = ub::Global<int>(0x1FFA88C); ((void(__thiscall*)(void*, int, int))0x129E050)(nullptr, 0, s.command[7] - L'0');
            ub::Log("tour: vertical sync %d -> %d", was, ub::Global<int>(0x1FFA88C));
        }
        else if (s.command == L"@ready") { checkReady = true; ready = 0; }
        else if (s.command == L"@eye") report = true;
        else if (s.command == L"@player") moved = false;
        else if (s.command == L"@bots") {
            int i = 0;
            for (char* p : Pawns()) {
                char n[160]; ub::ObjectPath(p, n, sizeof n); auto q = ub::At<Position>(p, 0xE8); auto r = ub::At<Rotation>(p, 0xF4);
                char* c = ub::At<char*>(p, 0x5DC); // Mesh3p
                float time = ub::At<float>(ub::At<void**>(ub::At<void*>(ub::Global<void*>(0x1FFBCA4), 0x50), 0x3C)[0], 0xC34);
                ub::Log("bots: %d %s at %.0f %.0f %.0f yaw %.0f health %d, drawn %.2f s ago", i++, n, q.x, q.y, q.z, (r.yaw & 65535) * 360.0 / 65536, ub::At<int>(p, 0x2B8), c ? time - ub::At<float>(c, 0x1B0) : -1.f);
            }
        }
        else if (!s.command.compare(0, 6, L"@look ")) {
            int n = 0; float dist = 300, yaw = 0, up = 40, lift = 0;
            swscanf_s(s.command.c_str() + 6, L"%d %f %f %f %f", &n, &dist, &yaw, &up, &lift);
            auto pawns = Pawns();
            if (n >= 0 && n < (int)pawns.size()) {
                auto q = ub::At<Position>(pawns[n], 0xE8); const float a = yaw * 3.14159265f / 180;
                q.z += lift;
                eye = {q.x + dist * cosf(a), q.y + dist * sinf(a), q.z + up}; velocity = {}; begin = now; moved = true;
                facing = {int(atan2f(-up, dist) * 32768 / 3.14159265f), int((yaw + 180) * 65536 / 360) & 65535, 0};
            }
        }
        else if (ub::ShadowCommand(s.command.c_str())) {}
        else if (!s.command.compare(0, 6, L"@view ")) {
            velocity = {}; facing = {};
            moved = swscanf_s(s.command.c_str() + 6, L"%f %f %f %d %d %d %f %f %f",
                &eye.x, &eye.y, &eye.z, &facing.pitch, &facing.yaw, &facing.roll, &velocity.x, &velocity.y, &velocity.z) >= 5;
            begin = now;
        } else if (!s.command.compare(0, 9, L"@preview ")) {
            char key[64], value[32];
            if (swscanf_s(s.command.c_str() + 9, L"%63hs %31hs", key, unsigned(sizeof key), value, unsigned(sizeof value)) == 2)
                if (!ub::TourPreview(key, value)) ub::Log("tour: unknown live setting or value for %s", key);
        }
        return;
    }
    String command{ s.command.c_str(), (int)s.command.size() + 1, (int)s.command.size() + 1 }, answer{};   // the answer is not freed, a few bytes per step
    ((String*(__thiscall*)(void*, String*, const String*, int))ub::VT(pc, 0x118))(pc, &answer, &command, 0);
}
bool Early() {
    ub::paths::Path path; ub::paths::Diagnostic(path, "Tour");
    ub::paths::Diagnostic(control, "TourControl");
    if (control[0]) {
        char n[64]; sprintf_s(n,"unbound_tour_%lu",GetCurrentProcessId());
        signal = CreateEventA(nullptr,FALSE,FALSE,n);
    }
    if (!signal && !path[0]) return false;
    if (!ub::PatchCall(0xB40238,0x5D94F0,(void*)View,"tour camera")) return false;
    if (!path[0]) return true;
    FILE* f = nullptr; if (_wfopen_s(&f, path, L"r")) return false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        double wait = 0; int at = 0; if (sscanf_s(line, "%lf %n", &wait, &at) < 1 || !line[at]) continue;
        try {
            std::string c(line + at); while (!c.empty() && (unsigned char)c.back() <= ' ') c.pop_back();
            g_steps.push_back({ wait, std::wstring(c.begin(), c.end()) });
        } catch (const std::exception&) {
            fclose(f); g_steps.clear();
            static ub::MemoryWarning low; low("tour script"); return false;
        }
    }
    fclose(f); ub::Log("tour: %u steps", (unsigned)g_steps.size());
    return !g_steps.empty();
}
}
UB_MODULE(tour, "Tour", Early, nullptr, nullptr, Tick);
