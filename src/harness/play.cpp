// Test runs only: plays a fixed list of key presses in game time at an exact step size and logs the player every tick.
//   UNBOUND_Harness_Play=<script file>  UNBOUND_Harness_Step=<seconds>  UNBOUND_Harness_Out=<csv file>  UNBOUND_Harness_RealTime=0 (as fast as it can)
//   UNBOUND_Harness_Step=0: no fixed steps, the game's own clock like in real play. For frame rates; the runs are then not exactly alike.
//   UNBOUND_Harness_PlayPictures=1: keys as in real play. They go out at the first picture whose real time has reached the moment of their line, also
//   between two world steps of EngineRate=62. The rows stay one per world step. The log tells for every key the picture, the step in which it counted
//   and how much of that step had passed at the moment of the line. With a fixed step every picture is a step and its time is that of the step.
// Starts when every wanted part of the level is visible and the player may move (a time trial counts down first).
// Script lines (time in game seconds after the start):  "1.0 down W" | "2.0 up W" | "1.5 look <yaw counts per second> <seconds>" |
//   "1.0 pad <stick x> <stick y> <L2> <R2> [buttons]" (controller_probe.h; needs Harness.ControllerProbe=3) |
//   "1.0 swipe <x> <y> <to x> <to y> <seconds> [click]" | "1.0 turn <x> <y> <z deg/s> <seconds> [tilt]" (the same pad's touchpad and gyro) |
//   "1.5 mouse <counts right> <counts up>" (only with PlayPictures; what lies in one picture goes out as one movement, like from Windows) | "2.0 shot <name>" | "0 cmd setres 2560x1080w" | "5 end"
#include "../core/paths.h"
#include "../core/script.h"
#include "start.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "events.h"
#include "../core/step_hooks.h"

namespace ub {
void TraceTick(double t, void* pawn);
}
namespace {
struct Event { double t; char what[8]; char key[24]; double a, b; std::wstring command; };
std::vector<Event> g_script; size_t g_next; FILE* g_out; ub::paths::Path g_outPath;
double g_step, g_time = -1, g_settle; double g_lookRate, g_lookFrom, g_lookUntil; bool g_done, g_realPictures, g_pictures;
bool g_rate, g_walk;
double g_distance, g_horizontal;
float g_lastPos[3];
int oPawn = -1, oLoc, oVel, oRot, oPhys, oMove;

int NameIndex(const char* s) {
    char** n = ub::Global<char**>(0x204E7D8); int c = ub::Global<int>(0x204E7DC);
    wchar_t w[64]; int k = 0; for (; s[k]; ++k) w[k] = (wchar_t)s[k]; w[k] = 0;
    for (int i = 0; i < c; ++i) if (n[i] && _wcsicmp((wchar_t*)(n[i] + 0x10), w) == 0) return i;
    return 0;
}
char* Controller() {
    char* e = ub::Global<char*>(0x1FF8B20);
    if (!e || ub::At<int>(e, 0x2C0) < 1) return nullptr;
    char* lp = **(char***)(e + 0x2BC);
    return lp ? ub::At<char*>(lp, 0x40) : nullptr;
}
// Holds the fixed steps back to normal speed, so the run looks like the game.
void Pace() {
    static LARGE_INTEGER freq, start; LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); start = now; }
    for (;; QueryPerformanceCounter(&now)) {
        double left = g_time - (double)(now.QuadPart - start.QuadPart) / freq.QuadPart;
        if (left <= 0) return;
        if (left > 0.002) Sleep(1); else YieldProcessor();
    }
}
// ---- PlayPictures: the real time of every picture on the axis of the script, where the world steps lie at whole multiples of the step.
struct Sent { size_t line; double at; };                      // a key on its way: its line and the time of the picture that took it
std::vector<Sent> g_sent; size_t g_nextKey; int g_steps; bool g_anchor;
double g_picture, g_zero, g_now, g_stepWas, g_raw, g_drift;    // real time of this picture and of the script's 0, this picture and the last step on the axis
void (*g_nextPicture)(float, bool);
bool IsKey(const Event& e) { return !strcmp(e.what, "down") || !strcmp(e.what, "up") || !strcmp(e.what, "mouse"); }
char* World() { char* w = ub::Global<char*>(0x1FFBCA4); char* l = w ? ub::At<char*>(w, 0x50) : nullptr; char** a = l ? ub::At<char**>(l, 0x3C) : nullptr; return a ? a[0] : nullptr; }
// EngineRate=62 is about to draw. Its clock says how much real time this picture has beyond the last step.
void Stamp(float stamp, bool turned) {
    if (g_nextPicture) g_nextPicture(stamp, turned);
    if (g_time < 0 || g_done || !g_raw) return;
    const double at = g_time - ub::kStockDt + (stamp - g_raw);                    // g_time is already that of the next step
    if (g_anchor) { g_zero = g_picture - at; g_now = at; g_anchor = false; }
    else g_drift = std::max(g_drift, std::fabs(g_now - at));
}
void LogDrift() { if (g_realPictures) ub::Log("play: real time and the steps agreed within %.3f ms", g_drift * 1000); g_drift = 0; }
// The script's clock starts at 0 with the step that is about to run.
void StartClock() {
    if (!g_pictures) return;
    LogDrift();
    g_zero = g_picture; g_now = g_stepWas = g_raw = 0; g_steps = 0; g_anchor = g_realPictures; g_sent.clear();
    if (g_realPictures && ub::Shared().onWorldPicture != Stamp) { g_nextPicture = ub::Shared().onWorldPicture; ub::Shared().onWorldPicture = Stamp; }
}
void Picture(float dt) {                                      // before every picture, whether the world steps in it or not
    g_picture = ub::Now();
    if (g_time < 0 || g_done) return;
    g_now = !g_realPictures && g_step > 0 ? g_time : g_picture - g_zero;
    char* client = ub::At<char*>(ub::Global<char*>(0x1FF8B20), 0x2C8); void* view = ub::At<void*>(client, 0x44); float x = 0, y = 0;
    for (; g_nextKey < g_script.size(); ++g_nextKey) {
        const Event& e = g_script[g_nextKey]; const bool key = IsKey(e);
        if (!key && g_nextKey < g_next) continue;             // the step has dealt with it, perhaps a moment before this clock says so
        if (e.t > g_now + 1e-9 || (g_nextKey && e.t < g_script[g_nextKey - 1].t && g_next <= g_nextKey)) break;   // later, or the clock starts again here: a step does that
        if (!key) continue;
        if (e.what[0] == 'm') { x += (float)e.a; y += (float)e.b; }
        else ub::SendKey(client + 0x3C, view, NameIndex(e.key), e.what[0] == 'd');
        g_sent.push_back({ g_nextKey, g_now });
    }
    if (x) ub::SendAxis(client + 0x3C, view, NameIndex("MouseX"), x, dt);
    if (y) ub::SendAxis(client + 0x3C, view, NameIndex("MouseY"), y, dt);
}
double Interval(float dt) {
    // A long Engine62 update consumes all time due in one call.
    if (g_realPictures && dt != float(ub::kStockDt)) return dt;
    return g_step > 0 ? g_step : dt;
}
void CountStep(float dt) {                                    // the world is about to step: every key that is on its way counts now
    // g_time is the moment of a step of 1/62 s. A long one ends later.
    const double at = g_realPictures ? g_time + Interval(dt) - ub::kStockDt : g_step > 0 ? g_time : g_now, length = at - g_stepWas;
    for (const Sent& s : g_sent) {
        const Event& e = g_script[s.line];
        ub::Log("play: line %u, %s %s, moment %.6f, picture %.6f, step %d at %.6f, %.3f of the step", (unsigned)s.line, e.what, e.key, e.t, s.at, g_steps, at,
                length > 0 ? (e.t - g_stepWas) / length : 0);
    }
    g_sent.clear(); g_stepWas = at;
}
void EndStep() { ++g_steps; if (char* w = g_realPictures ? World() : nullptr) g_raw = ub::At<float>(w, 0xC38); }
// First in every picture, and it stays with the pictures when EngineRate=62 routes "Play" to the steps. Without the switch it does not exist.
void WithPictures() {
    static ub::Module pictures = { "PlayPictures", nullptr, nullptr, Picture, nullptr, nullptr, true };
    static ub::ModuleReg first(&pictures); g_pictures = true; ub::Log("play: keys go out with the pictures");
}

bool Early() {
    ub::paths::Path p; char v[64]; ub::paths::Diagnostic(p, "Play");
    if (!p[0]) return true;
    g_rate = ub::steps::Find("Rate") != nullptr;
    g_realPictures = ub::CfgInt("Rate", "EngineRate", 0) == 62 && ub::steps::Find("Engine62");
    ub::CfgStr("Harness", "Step", "0.016129032258", v, sizeof v); g_step = atof(v);
    ub::paths::Diagnostic(g_outPath, "Out");
    if (FILE* f = _wfopen(p, L"r")) {
        char l[200];
        try {
            while (fgets(l, sizeof l, f)) {
                Event e{}; char a[24] = "", b[24] = "";
                if (sscanf(l, "%lf %7s %23s %23s", &e.t, e.what, a, b) >= 2) { strcpy_s(e.key, a); e.a = atof(a); e.b = atof(b);
                    const bool rest = !strcmp(e.what, "cmd") || !strcmp(e.what, "pad") || !strcmp(e.what, "swipe") || !strcmp(e.what, "turn") || !strcmp(e.what, "place") || !strcmp(e.what, "slopes") || !strcmp(e.what, "speed") || !strcmp(e.what, "heights") || !strcmp(e.what, "lift") || !strcmp(e.what, "gun");
                    if (const char* c = rest ? strstr(l, e.what) : nullptr) { c += strlen(e.what); while (*c == ' ') ++c; e.command.assign(c, c + strlen(c)); while (!e.command.empty() && e.command.back() <= ' ') e.command.pop_back(); }
                    g_script.push_back(e);
                }
            }
            g_sent.reserve(g_script.size());
        } catch (const std::exception&) {
            fclose(f); g_script.clear();
            static ub::MemoryWarning low; low("play script"); return false;
        }
        fclose(f);
    }
    if (g_script.empty()) { ub::Log("ERROR play: empty or unreadable script"); return false; }
    if (!ub::BlockRealInput()) { ub::Log("ERROR play: cannot block real input"); return false; }
    if (!g_rate && g_step > 0) { ub::Log("play: no Rate, using engine time, no fixed-step comparison"); g_step = 0; }
    for (const Event& e : g_script)
        if (!strcmp(e.what, "down") && strlen(e.key) == 1 && strchr("WASDwasd", e.key[0])) g_walk = true;
    if (ub::CfgBool("Harness", "PlayPictures", false)) WithPictures();
    return true;
}
// The next presented picture goes to Harness.Shots (shot.cpp). The log says which moment of the script it is.
void Shoot(const char* name) {
    char event[40]; sprintf_s(event, "unbound_shot_%lu", GetCurrentProcessId());
    if (HANDLE h = OpenEventA(EVENT_MODIFY_STATE, FALSE, event)) { SetEvent(h); CloseHandle(h); }
    static int n; ub::Log("play: picture %d at %.3f s %s", n++, g_time, name);
}
// The player's own console command function. The answer is not freed.
void Console(void* pc, const std::wstring& text) {
    struct String { const wchar_t* data; int num, max; } command{ text.c_str(), (int)text.size() + 1, (int)text.size() + 1 }, answer{};
    ((String*(__thiscall*)(void*, String*, const String*, int))ub::VT(pc, 0x118))(pc, &answer, &command, 0); ub::Log("play: command %ls", text.c_str());
}
struct Point { float x, y, z; };
// "place x y z yaw": the game's own SetLocation, with its collision tests. The player falls from there. "speed x y z" gives them a speed.
void Place(char* pawn, char* pc, const std::wstring& text) {
    Point p{}; int yaw{};
    if (swscanf_s(text.c_str(), L"%f %f %f %d", &p.x, &p.y, &p.z, &yaw) < 4) { ub::Log("ERROR play: place"); return; }
    const int ok = ((int(__thiscall*)(void*, Point))0xEEDBF0)(pawn, p);
    int* view = &ub::At<int>(pc, oRot); view[0] = view[2] = 0; view[1] = yaw;
    memset(pawn + oVel, 0, sizeof(Point)); ub::At<float>(pawn, 0x72C) = p.z;
    ub::Log("%splay: placed at %.0f %.0f %.0f", ok ? "" : "ERROR ", p.x, p.y, p.z);
}
// "lift <units>": goes on exactly as before, only higher, as if the jump had started from a higher ledge
void Lift(char* pawn, float up) {
    Point p = ub::At<Point>(pawn, oLoc); p.z += up;
    const int ok = ((int(__thiscall*)(void*, Point))0xEEDBF0)(pawn, p);
    if (ok) ub::At<float>(pawn, 0x72C) += up;
    else ub::Log("ERROR play: no room to lift the player");
}
// "gun <class path>": the game's own hand-out of a starting weapon, for one weapon. The log then tells every change of its magazine.
void* g_gun; int g_rounds; bool g_guns;
void Gun(char* pawn, const std::wstring& text) {
    struct Item { int name, number; const wchar_t* cls; int num, max, ammo, clips; BYTE slot, pad[3]; };
    struct Items { Item* data; int num, max; };
    char* info = ub::At<char*>(ub::At<char*>(ub::At<void*>(ub::Global<void*>(0x1FFBCA4), 0x50), 0x3C), 0);
    void* game = info ? ub::At<void*>(info, 0xCC4) : nullptr;
    void* cls = ub::FindObject("Class", "TdGame.TdGameInfo"); void* give = ub::FindObject("Function", "TdGame.TdGameInfo.AddDefaultInventory");
    const int at = cls ? ub::FieldOffset(cls, "DefaultInventory") : -1;
    if (!game || !give || at < 0 || !ub::IsA(game, cls)) { ub::Log("ERROR play: no way to give a gun"); return; }
    Item item{ NameIndex("TdPlayerPawn"), 0, text.c_str(), (int)text.size() + 1, (int)text.size() + 1, -2, -2, 0, {} };
    Items& list = ub::At<Items>(game, at); const Items own = list; list = { &item, 1, 1 };
    void* args[1]{ pawn }; ((void(__thiscall*)(void*, void*, void*, void*))ub::VT(game, 0xF4))(game, give, args, nullptr);
    list = own; ub::Log("play: gun %ls", text.c_str());
}
void Rounds(char* pawn) {
    static void* const cls = ub::FindObject("Class", "TdGame.TdWeapon"); static const int ammo = cls ? ub::FieldOffset(cls, "AmmoCount") : -1;
    void* gun = ub::At<void*>(pawn, 0x398); if (!gun || ammo < 0 || !ub::IsA(gun, cls)) { if (g_gun) ub::Log("play: no gun in hand at %.3f s", g_time); g_gun = nullptr; return; }
    const int now = ub::At<int>(gun, ammo); if (gun != g_gun || now != g_rounds) ub::Log("play: magazine %d at %.3f s%s", now, g_time, gun != g_gun ? ", new gun" : "");
    g_gun = gun; g_rounds = now;
}
// "slopes x y half step top bottom": which roofs around there are steep enough to slide down?
// "heights x y half step top bottom": the first thing below top, one line per y
void Slopes(char* pawn, const std::wstring& text, bool heights = false) {
    float v[6]{};
    if (swscanf_s(text.c_str(), L"%f %f %f %f %f %f", v, v + 1, v + 2, v + 3, v + 4, v + 5) < 6) { ub::Log("ERROR play: slopes"); return; }
    void* trace = ub::FindObject("Function", "Engine.Actor.Trace");
    const int end = ub::FieldOffset(trace, "TraceEnd"), start = ub::FieldOffset(trace, "TraceStart"), hit = ub::FieldOffset(trace, "HitLocation"), info = ub::FieldOffset(trace, "HitInfo"), normal = ub::FieldOffset(trace, "HitNormal");
    if (!trace || end < 0 || start < 0 || hit < 0 || normal < 0 || info < 0) { ub::Log("ERROR play: no Trace"); return; }
    WORD* number = nullptr;                                   // ProcessEvent refuses functions with a number of their own: Trace has 277
    for (int o = 0x60; o < 0xC0 && !number; o += 2) if (ub::At<WORD>(trace, o) == 277) number = &ub::At<WORD>(trace, o);
    if (!number) { ub::Log("ERROR play: unknown Trace"); return; }
    *number = 0;
    int rays = 0, found = 0;
    std::string row;
    for (float x = v[0] - v[2]; x <= v[0] + v[2]; x += v[3]) for (float y = v[1] - v[2]; y <= v[1] + v[2]; y += v[3]) {
        float top = v[4];
        if (heights) {
            if (y == v[1] - v[2]) { if (!row.empty()) ub::Log("play: heights %s", row.c_str()); row = std::to_string((int)x) + ":"; }
            alignas(8) char args[256]{};
            ub::At<Point>(args, start) = {x, y, top}; ub::At<Point>(args, end) = {x, y, v[5]};
            ((void(__thiscall*)(void*, void*, void*, void*))ub::VT(pawn, 0xF4))(pawn, trace, args, nullptr); ++rays;
            const Point n = ub::At<Point>(args, normal);
            row += " " + (n.x || n.y || n.z ? std::to_string((int)std::lround(ub::At<Point>(args, hit).z)) : std::string("-"));
            continue;
        }
        for (int k = 0; k < 6 && top > v[5]; ++k) {
            alignas(8) char args[256]{};
            ub::At<Point>(args, start) = {x, y, top}; ub::At<Point>(args, end) = {x, y, v[5]};
            ((void(__thiscall*)(void*, void*, void*, void*))ub::VT(pawn, 0xF4))(pawn, trace, args, nullptr); ++rays;
            const Point h = ub::At<Point>(args, hit), n = ub::At<Point>(args, normal);
            if (!(n.x || n.y || n.z) || !(h.z < top)) break;
            if (n.z >= .6f && n.z < .9f && ++found < 4000) {
                // as in 0x12BEB80: the physical material of the hit, or that of its material, says whether the player slides here
                void* material = ub::At<void*>(args, info); void* physical = ub::At<void*>(args, info + 4);
                if (!physical && material) physical = ((void*(__thiscall*)(void*))ub::VT(material, 0x140))(material);
                char* property = physical ? ((char*(__cdecl*)(void*))0x11F9620)(ub::At<void*>(physical, 0x94)) : nullptr;
                ub::Log("play: slope %.0f %.0f %.0f normal %.3f %.3f %.3f%s", h.x, h.y, h.z, n.x, n.y, n.z,
                        !material && !physical ? " unknown" : !property ? " plain" : ub::At<unsigned>(property, 0x50) & 4 ? " slide" : " walk");
            }
            top = h.z - 200;
        }
    }
    *number = 277;
    if (!row.empty()) ub::Log("play: heights %s", row.c_str());
    ub::Log("play: %d rays, %d on slopes", rays, found);
}
void Pre(float dt) {
    if (g_script.empty() || g_done) return;
    char* pc = Controller(); if (!pc) return;
    if (oPawn < 0) {
        oPawn = ub::FieldOffset(ub::ClassOf(pc), "Pawn");
    }
    char* pawn = oPawn >= 0 ? ub::At<char*>(pc, oPawn) : nullptr; if (!pawn) return;
    static char* seen;
    if (seen != pawn) {                                       // (re)spawned: same 62 Hz settling time for every run
        void* c = ub::ClassOf(pawn); oLoc = ub::FieldOffset(c, "Location"); oVel = ub::FieldOffset(c, "Velocity"); oRot = ub::FieldOffset(ub::ClassOf(pc), "Rotation");
        oPhys = ub::FieldOffset(c, "Physics"); oMove = ub::FieldOffset(c, "MovementState");
        seen = pawn; g_settle = 2.0; g_time = -1;
        // In fixed-world runs the real frame timer and its limit stay in
        // control. Only the script's own timestamps use the exact step.
        if (g_realPictures) g_step = ub::kStockDt;
        else if (g_rate) ub::Shared().fixedStep = ub::kStockDt;
        ub::Log("play: player found at %.1f %.1f %.1f", ub::At<float>(pawn, oLoc), ub::At<float>(pawn, oLoc + 4), ub::At<float>(pawn, oLoc + 8));
    }
    static bool atOnce = ub::CfgBool("Harness", "AtOnce", false);           // a scene that plays by itself: nobody may move, the level still loads
    if (g_time < 0) {
        g_settle -= g_realPictures || !g_rate ? dt : ub::Shared().fixedStep;
        if (!atOnce && (g_settle > 0 || !ub::LevelReady())) return;
        g_time = 0; ub::Log("play: started");
        if (!g_realPictures) ub::Shared().fixedStep = g_step;
        g_distance = g_horizontal = 0;
        memcpy(g_lastPos, pawn + oLoc, sizeof g_lastPos);
        StartClock();
        if (static double begun; begun && ub::Now() - begun > .5) { ub::Log("play: died, the recording ends there"); if (g_out) fclose(g_out); g_out = nullptr; return; } else begun = ub::Now();
        g_out = _wfopen(g_outPath, L"w"); if (g_out) fprintf(g_out, "t,x,y,z,vx,vy,vz,pitch,yaw,physics,move\n"); return;
    }
    static bool pace = ub::CfgBool("Harness", "RealTime", true); if (!g_realPictures && pace && g_step > 0) Pace();
    char* client = ub::At<char*>(ub::Global<char*>(0x1FF8B20), 0x2C8); void* view = ub::At<void*>(client, 0x44);
    if (g_pictures) CountStep(dt);
    for (; g_next < g_script.size() && g_script[g_next].t <= g_time + 1e-9; ++g_next) {
        const Event& e = g_script[g_next];
        if (g_pictures && IsKey(e)) continue;                 // went out with its picture
        if (!strcmp(e.what, "down")) ub::SendKey(client + 0x3C, view, NameIndex(e.key), true);
        else if (!strcmp(e.what, "up")) ub::SendKey(client + 0x3C, view, NameIndex(e.key), false);
        else if (!strcmp(e.what, "look")) { g_lookRate = e.a; g_lookFrom = e.t; g_lookUntil = e.t + e.b; }
        else if (!strcmp(e.what, "shot")) Shoot(e.key);
        else if (!strcmp(e.what, "place")) Place(pawn, pc, e.command);
        else if (!strcmp(e.what, "slopes")) Slopes(pawn, e.command);
        else if (!strcmp(e.what, "heights")) Slopes(pawn, e.command, true);
        else if (!strcmp(e.what, "gun")) { Gun(pawn, e.command); g_guns = true; }
        else if (!strcmp(e.what, "lift")) Lift(pawn, (float)_wtof(e.command.c_str()));
        else if (!strcmp(e.what, "speed")) swscanf_s(e.command.c_str(), L"%f %f %f", &ub::At<float>(pawn, oVel), &ub::At<float>(pawn, oVel + 4), &ub::At<float>(pawn, oVel + 8));
        else if (!strcmp(e.what, "pad") || !strcmp(e.what, "swipe") || !strcmp(e.what, "turn")) {                    // the controller of Harness.ControllerProbe
            static auto pad = (void(*)(const char*))ub::Want("Harness.Pad");
            if (pad) { ub::Shared().padPlays = true; ub::Log("play: %s %ls (drives the player: slot %ld, last used %ld)", e.what, e.command.c_str(), ub::Shared().active, ub::Shared().padLast); pad(((*e.what == 'p' ? "" : e.what + std::string(" ")) + std::string(e.command.begin(), e.command.end())).c_str()); } else ub::Log("ERROR play: no controller module");
        }
        else if (!strcmp(e.what, "cmd")) Console(pc, e.command);
        else if (!strcmp(e.what, "end")) {
            g_done = true; if (g_out) fclose(g_out); g_out = nullptr; ub::Shared().fixedStep = 0;
            if (g_pictures) LogDrift();
            ub::Log("play: moved %.3f units (%.3f horizontal)", g_distance, g_horizontal);
            // Standing still is intentional in some look-only and cutscene scripts.
            if (g_walk && !(g_horizontal > 50)) ub::Log("ERROR play: movement keys but only %.1f units of horizontal movement", g_horizontal);
            else ub::Log("play: done");
            return;
        }
    }
    ub::TraceTick(g_time, pawn);
    double from = g_time > g_lookFrom ? g_time : g_lookFrom, step = Interval(dt), to = g_time + step < g_lookUntil ? g_time + step : g_lookUntil;   // same total at every rate
    if (to > from + 1e-9) ub::SendAxis(client + 0x3C, view, NameIndex("MouseX"), (float)(g_lookRate * (to - from)), (float)step);
}
void Post(float dt) {
    if (g_time < 0 || g_done) return;
    char* pc = Controller(); char* pawn = pc ? ub::At<char*>(pc, oPawn) : nullptr; g_time += Interval(dt);
    if (g_guns && pawn) Rounds(pawn);
    if (g_pictures) EndStep();
    if (!pawn) return;
    float* l = &ub::At<float>(pawn, oLoc);
    const double dx = l[0] - g_lastPos[0], dy = l[1] - g_lastPos[1], dz = l[2] - g_lastPos[2];
    g_horizontal += std::sqrt(dx*dx + dy*dy);
    g_distance += std::sqrt(dx*dx + dy*dy + dz*dz);
    memcpy(g_lastPos, l, sizeof g_lastPos);
    if (!g_out) return;
    float* v = &ub::At<float>(pawn, oVel); int* r = &ub::At<int>(pc, oRot);
    fprintf(g_out, "%.6f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d,%d,%d\n", g_time, l[0], l[1], l[2], v[0], v[1], v[2], r[0], r[1], ub::At<uint8_t>(pawn, oPhys), ub::At<uint8_t>(pawn, oMove));
}
} // namespace
UB_MODULE(play, "Play", Early, nullptr, Pre, Post);
