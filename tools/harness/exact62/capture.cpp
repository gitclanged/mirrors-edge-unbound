// Linked instead of play.obj by exact62/build.bat only. Both sides observe UWorld::Tick.
// Engine62 routes the Play callbacks around each individual step, including catch-up.
#include "core/script.h"
#include "core/step_hooks.h"
#include "harness/events.h"
#include "harness/start.h"
#include "frames.h"
#include <bit>
#include <xmmintrin.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using ub::At;
using ub::Global;
using Word = unsigned;
struct Input { double seconds; char key[64]; int event; float value, dt; int pad, index; };
std::vector<Input> tape;
FILE* out;
size_t next;
int step, length, settled;
int settleSteps = 63, loadingRate, requestedSmoothing = -1;
bool active, finished, pictures, candidate;
double zero;
void *bot, *trial, *mover, *fracture, *breakable, *weaponClass;
unsigned threadId;
int (__cdecl *draw)();
void (__cdecl *seed)(unsigned);
unsigned short draws[65536];
unsigned count;
bool tracking;

int __cdecl Observe() {
    int n = draw();
    if (GetCurrentThreadId() == threadId && tracking) {
        if (count < _countof(draws)) draws[count] = (unsigned short)n;
        ++count;
    }
    return n;
}
void* Controller() {
    auto engine = Global<void*>(0x1FF8B20);
    if (!engine || !At<int>(engine, 0x2C0)) return nullptr;
    auto local = *At<void**>(engine, 0x2BC);
    return local ? At<void*>(local, 0x40) : nullptr;
}
void* Info() {
    auto w = Global<void*>(0x1FFBCA4);
    auto level = w ? At<void*>(w, 0x50) : nullptr;
    return level && At<int>(level, 0x40) ? *At<void**>(level, 0x3C) : nullptr;
}
int Index(const char* key) {
    wchar_t name[64];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, key, -1, name, 64)) return 0;
    auto names = Global<char**>(0x204E7D8);
    for (int i = 1; i < Global<int>(0x204E7DC); ++i)
        if (names[i] && !_wcsicmp(name, (wchar_t*)(names[i] + 16))) return i;
    return 0;
}
void Fail(const char* reason) {
    ub::Log("ERROR exact62: %s at %d", reason, step);
    finished = true;
    if (out) fclose(out);
    out = nullptr;
}
void Send(double now, float dt) {
    if (next == tape.size() || tape[next].seconds > now + 1e-9) return;
    auto client = At<char*>(Global<void*>(0x1FF8B20), 0x2C8);
    if (!client || !At<void*>(client, 0x44)) return Fail("lost viewport");
    void* view = At<void*>(client, 0x44);
    while (next < tape.size() && tape[next].seconds <= now + 1e-9) {
        auto& e = tape[next++];
        if (e.event == 4)
            ub::Shared().originalAxis(client+0x3C, nullptr, view, 0, {e.index,0}, e.value, e.dt ? e.dt : dt, e.pad);
        else
            ub::Shared().originalKey(client+0x3C, nullptr, view, 0, {e.index,0}, e.event, e.value, e.pad);
        fprintf(out, "@%zu %.9f %d\n", next, now, step);
    }
}
void Picture(float dt) {
    if (active && !finished && pictures) Send(ub::Now() - zero, dt);
}
// The candidate's Play callbacks run per step. These run once per engine tick.
void PicturePre(float dt) { Picture(dt); }
void PicturePost(float) { frames::Post(); }
// Record mode (UNBOUND_Harness_Record=<tape>): from the first step of the tape on, every viewport event the game
// receives is kept with the step it counts in, the same step at which a replay sends it. Only the game's window
// delivers these events.
struct Taken { int step, index, event; float value, dt; int pad; };
std::vector<Taken> taken;
wchar_t recordPath[MAX_PATH];
bool recording;
ub::viewport::InputKey_t realKey;
ub::viewport::InputAxis_t realAxis;
int __fastcall RecordKey(void* self, void* edx, void* vp, int id, ub::viewport::FName key, int ev, float amount, int pad) {
    if (!finished) taken.push_back({step, key.index, ev, amount, 0, pad != 0});
    return realKey(self, edx, vp, id, key, ev, amount, pad);
}
int __fastcall RecordAxis(void* self, void* edx, void* vp, int id, ub::viewport::FName key, float d, float dt, int pad) {
    if (!finished) taken.push_back({step, key.index, 4, d, dt, pad != 0});
    return realAxis(self, edx, vp, id, key, d, dt, pad);
}
void SaveTape() {
    ub::Shared().originalKey = realKey;
    ub::Shared().originalAxis = realAxis;
    FILE* f = nullptr;
    if (_wfopen_s(&f, recordPath, L"w") || !f) return ub::Log("ERROR exact62: cannot write the recorded tape");
    auto names = Global<char**>(0x204E7D8);
    const int known = Global<int>(0x204E7DC);
    size_t skipped = 0;
    fprintf(f, "%d\n", length);
    for (auto& e : taken) {
        const wchar_t* w = e.index > 0 && e.index < known && names[e.index] ? (const wchar_t*)(names[e.index] + 16) : L"";
        char name[64] = {};
        int n = 0;
        for (; n < 63 && w[n] < 128 && (isalnum(w[n]) || w[n] == '_'); ++n) name[n] = char(w[n]);
        if (!n || w[n]) { ++skipped; continue; }
        fprintf(f, "%.17g %s %d %.9g %.9g %d\n", double(e.step) / 62, name, e.event, e.value, e.dt, e.pad);
    }
    const int error = ferror(f);
    if (fclose(f) || error) return ub::Log("ERROR exact62: cannot write the recorded tape");
    ub::Log("exact62: recorded %zu events in %d steps, %zu without a usable name", taken.size() - skipped, length, skipped);
}
void Before(float dt) {
    if (finished) return;
    if (!active) {
        if (!ub::LevelReady()) { settled = 0; return; }
        loadingRate = 0; // from here on, only 1/62 s for the reference
        if (++settled >= settleSteps - 4) frames::Arm(candidate);
        if (settled < settleSteps) return;
        std::unordered_map<std::string,int> names;
        for (auto& e : tape) {
            auto& index = names[e.key];
            if (!index) index = Index(e.key);
            e.index = index;
            if (!e.index) { ub::Log("exact62: unknown key %s", e.key); return Fail("key lookup"); }
        }
        active = true;
        zero = ub::Now();
        seed(62001);
        unsigned short cw;
        __asm { fnstcw cw }
        auto input = At<void*>(Controller(),0x420);
        // An explicit input fixture only. Some launches ignore TdInput.ini.
        // Set the requested property before the first event, never on a normal run.
        if (requestedSmoothing >= 0) {
            if (!input || ub::FieldOffset(ub::ClassOf(input),"bEnableMouseSmoothing") != 0xE4)
                return Fail("unexpected input layout");
            auto& flags = At<unsigned>(input,0xE4);
            if (int((flags>>11)&1) != requestedSmoothing) {
                ub::Log("exact62: applying requested game smoothing %d to PlayerInput",requestedSmoothing);
                flags ^= 0x800;
            }
        }
        ub::Log("exact62: FPU %04x MXCSR %08x smoothing %d",unsigned(cw),_mm_getcsr(),
                input ? int((At<unsigned>(input,0xE4)&0x800)!=0) : -1);
        ub::Log("exact62: begin, %d steps, %zu events", length, tape.size());
        if (recording) {
            realKey = ub::Shared().originalKey;
            realAxis = ub::Shared().originalAxis;
            ub::Shared().originalKey = RecordKey;
            ub::Shared().originalAxis = RecordAxis;
        }
    }
    if (!pictures || !step) Send(double(step)/62, dt);
    count = 0;
    tracking = !finished;
}
std::string Path(void* o) {
    char path[256];
    if (!o) return "-";
    ub::ObjectPath(o, path, sizeof path);
    return path;
}
std::string State(void* o) {
    auto frame = o ? At<void*>(o, 0x18) : nullptr;
    return Path(frame ? At<void*>(frame, 0x1C) : nullptr);
}
void Vector(void* a, unsigned off) {
    fprintf(out, " %08x %08x %08x", At<Word>(a,off), At<Word>(a,off+4), At<Word>(a,off+8));
}
void Pawn(void* pawn) {
    Vector(pawn,0xE8);
    Vector(pawn,0x100);
    unsigned move = At<unsigned char>(pawn,0x4FE);
    void* m = move < At<Word>(pawn,0x600) ? At<void**>(pawn,0x5FC)[move] : nullptr;
    fprintf(out, " %u %u %08x %d", unsigned(At<unsigned char>(pawn,0x68)), move,
            m ? At<Word>(m,0x88) : 0, At<int>(pawn,0x2B8));
}
void Level(void* level) {
    if (!level) return;
    auto list = At<void**>(level,0x3C);
    for (int i=0; i<At<int>(level,0x40); ++i) {
        void* a = list[i];
        if (!a) continue;
        if (ub::IsA(a,bot)) {
            fprintf(out, "B:%s", Path(a).c_str());
            Pawn(a);
            fprintf(out, " %s %s\n", State(a).c_str(), State(At<void*>(a,0x1CC)).c_str());
        } else if (ub::IsA(a,mover) || ub::IsA(a,fracture) || ub::IsA(a,breakable)) {
            bool breaks = ub::IsA(a,breakable);
            fprintf(out, "%c:%s", breaks ? 'G' : ub::IsA(a,mover) ? 'M' : 'F', Path(a).c_str());
            Vector(a,0xE8);
            Vector(a,0xF4);
            fprintf(out, " %u %u %s", (At<Word>(a,0x3C)>>4)&1, (At<Word>(a,0x40)>>30)&1, State(a).c_str());
            if (breaks) fprintf(out," %d",At<int>(a,0x2CC));
            fputc('\n',out);
        }
    }
}
void After(float dt) {
    tracking = false;
    if (!active || finished) return;
    if (count > _countof(draws)) return Fail("random buffer full");
    auto pc = Controller(), info = Info();
    auto p = pc ? At<void*>(pc,0x1C0) : nullptr;
    fprintf(out, "#%d %08x %zu\n", step, std::bit_cast<Word>(dt), next);
    if (p) {
        fputs("P",out);
        Pawn(p);
        Vector(pc,0xF4);
        auto gun = At<void*>(p,0x398);
        fprintf(out," %u %08x %s %d %s\n", (At<Word>(pc,0x52C)>>7)&1, At<Word>(pc,0x5A8),
                Path(gun ? ub::ClassOf(gun) : nullptr).c_str(),
                gun && ub::IsA(gun,weaponClass) ? At<int>(gun,0x370) : -1, State(pc).c_str());
    }
    if (info) {
        auto game = At<void*>(info,0xCC4);
        if (game && ub::IsA(game,trial)) {
            float start = At<float>(game,0x45C), last = At<float>(game,0x3DC), end = At<float>(game,0x460);
            float elapsed = (end > 0 ? end : At<float>(info,0xC34)) - start;
            if (recording && end > 0 && length > step + 125) length = step + 125;  // two seconds after the finish
            fprintf(out,"T %08x %d %d %d %08x %08x %s %s\n", std::bit_cast<Word>(elapsed),
                    At<int>(game,0x3D0), At<int>(game,0x3D4), At<int>(game,0x3D8),
                    std::bit_cast<Word>(last > 0 ? last-start : last), std::bit_cast<Word>(end > 0 ? end-start : end),
                    Path(At<void*>(game,0x3CC)).c_str(), Path(At<void*>(game,0x3C8)).c_str());
            fprintf(out,"! %08x %08x %08x %08x\n", At<Word>(info,0xC34), std::bit_cast<Word>(start),
                    std::bit_cast<Word>(last),std::bit_cast<Word>(end));
        }
        Level(At<void*>(Global<void*>(0x1FFBCA4),0x50));
        auto parts = At<void**>(info,0xBEC);
        for (int i=0; i<At<int>(info,0xBF0); ++i)
            if (parts[i] && (At<Word>(parts[i],0x60)&1)) Level(At<void*>(parts[i],0x44));
    }
    fputs("R",out);
    for (unsigned i=0; i<count; ++i) fprintf(out," %u",unsigned(draws[i]));
    fputc('\n',out);
    frames::Stepped(step, step + 1 == length);
    if (++step == length) {
        finished = true;
        if (recording) SaveTape();
        int error = ferror(out);
        if (fclose(out) || error) ub::Log("ERROR exact62: write failed");
        else ub::Log("exact62: done, %d steps, %zu events", step, next);
        out = nullptr;
    }
}
// The two stock-timing sites are exclusive to the separate reference link.
// The full link already owns them through Rate and Engine62.
constexpr uintptr_t clockSite = 0x404140, worldCall = 0xECD737, worldTick = 0xB5B830;
void (__cdecl *originalTime)();
void __cdecl Clock() {
    if (!(Global<int>(0x1F98620)&1)) return originalTime();
    double dt = loadingRate ? 1.0/loadingRate : ub::kStockDt;
    Global<double>(0x2027FA8) = Global<double>(0x1F98618) += dt;
    Global<double>(0x1F723E0) = dt;
}
void __fastcall World(void* world, void*, int type, float dt) {
    Before(dt);
    ((void(__thiscall*)(void*,int,float))worldTick)(world,type,dt);
    After(dt);
}
bool Early() {
    candidate = ub::steps::Find("Rate") && ub::CfgInt("Rate","EngineRate",0)==62;
    if (!ub::BlockRealInput()) return false;
    // Record mode keeps the viewport hooks for its own wrapper and lets real play through.
    if (GetEnvironmentVariableW(L"UNBOUND_Harness_Record",nullptr,0)) ub::Shared().blockInput = false;
    HMODULE crt = GetModuleHandleW(L"MSVCR80.dll");
    auto random = GetProcAddress(crt,"rand"), init = GetProcAddress(crt,"srand");
    constexpr uintptr_t slot = 0x1A8B7C8;
    if (!random || !init || Global<FARPROC>(0x1A8B614) != init) {
        ub::Log("ERROR exact62: unexpected random library");
        return false;
    }
    memcpy(&draw,&random,sizeof draw);
    memcpy(&seed,&init,sizeof seed);
    auto observer = Observe;
    if (!ub::PatchBytes(slot,&observer,&random,4,"exact62 rand import")) return false;
    if (candidate) {
        static ub::Module frame = {"PlayPictures",nullptr,nullptr,PicturePre,PicturePost,nullptr,true};
        static ub::ModuleReg registerFrame(&frame);
        return true;
    }
    if (!ub::steps::Find("Rate") && !ub::HookFn(clockSite,(void*)Clock,(void**)&originalTime,
        "\x55\x8B\xEC\x83\xEC\x18\xF6\x05\x20\x86\xF9\x01\x01",13,"reference clock")) return false;
    return ub::PatchCall(worldCall,worldTick,(void*)World,"reference world");
}
void Ready() {
    threadId = GetCurrentThreadId();
    settleSteps = ub::CfgInt("Harness","SettleSteps",63);
    requestedSmoothing = ub::CfgInt("Harness","GameSmoothing",-1);
    if (requestedSmoothing < -1 || requestedSmoothing > 1) return Fail("invalid smoothing fixture");
    if (!ub::steps::Find("Rate")) loadingRate = ub::CfgInt("Harness","LoadingRate",0);
    if (settleSteps<33 || loadingRate<0) return Fail("invalid settling interval");
    if (!candidate && ub::steps::Find("Rate")) ub::Shared().fixedStep = ub::kStockDt;
    pictures = candidate && ub::CfgBool("Harness","PlayPictures",false);
    bot = ub::FindObject("Class","TdGame.TdBotPawn");
    trial = ub::FindObject("Class","TdGame.TdSPTimeTrialGame");
    mover = ub::FindObject("Class","Engine.InterpActor");
    fracture = ub::FindObject("Class","Engine.FracturedStaticMeshActor");
    breakable = ub::FindObject("Class","GameFramework.GameBreakableActor");
    weaponClass = ub::FindObject("Class","TdGame.TdWeapon");
    if (!bot || !trial || !mover || !fracture || !breakable || !weaponClass) return Fail("missing class");
    wchar_t path[MAX_PATH];
    auto n = GetEnvironmentVariableW(L"UNBOUND_Harness_Record",recordPath,MAX_PATH);
    recording = n && n < MAX_PATH;
    length = recording ? ub::CfgInt("Harness","RecordSteps",62*900) : 0;
    n = GetEnvironmentVariableW(L"UNBOUND_Harness_Play",path,MAX_PATH);
    FILE* f = nullptr;
    if (!recording && n && n < MAX_PATH) _wfopen_s(&f,path,L"r");
    if (recording ? length < 1 : !f) return Fail(recording ? "invalid RecordSteps" : "missing tape");
    Input e{};
    bool ok = recording || fscanf_s(f,"%d",&length)==1 && length>0;
    while (ok && f) {
        int fields = fscanf_s(f,"%lf %63s %d %f %f %d",&e.seconds,e.key,(unsigned)sizeof e.key,&e.event,&e.value,&e.dt,&e.pad);
        if (fields == EOF) break;
        ok = fields==6 && std::isfinite(e.seconds) && std::isfinite(e.value) && std::isfinite(e.dt)
            && e.seconds>=0 && e.seconds*62 < length && (tape.empty() || e.seconds>=tape.back().seconds)
            && e.event>=0 && e.event<=4 && (e.pad==0 || e.pad==1);
        if (ok) tape.push_back(e);
    }
    if (f) fclose(f);
    if (!ok) return Fail("bad tape");
    n = GetEnvironmentVariableW(L"UNBOUND_Harness_Out",path,MAX_PATH);
    if (n && n < MAX_PATH) _wfopen_s(&out,path,L"wb");
    if (!out) return Fail("missing output");
    ub::Log("exact62: %s, pictures %d%s", candidate ? "engine62" : ub::steps::Find("Rate") ? "legacy" : "reference", pictures,
            recording ? ", recording real play" : "");
}
void Pre(float dt) { if (candidate) Before(dt); }
void Post(float dt) { if (candidate) After(dt); else frames::Post(); }
}
UB_MODULE(exact62, "Play", Early, Ready, Pre, Post);
