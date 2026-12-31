// The log queue, the patched places (run as x86 code) and the rules of src/core/smooth.cpp.
#define GAME_DELETING 0x5C107FF0
#define GAME_CLOCK 0x5C00FBF7
#include "../src/core/core.h"
static DWORD watchResult;
static bool watcherStarted;
#define MsgWaitForMultipleObjects(...) watchResult
#define CreateThread(...) (watcherStarted = true, nullptr)
#include "../src/core/smooth.cpp"
#undef CreateThread
#undef MsgWaitForMultipleObjects
#include "../src/core/logqueue.h"
#include <cstdio>
#include <string>
#pragma comment(lib, "user32.lib")

namespace ub {
bool HookFn(uintptr_t, void*, void**, const char*, size_t, const char*) { return true; }
bool PatchBytes(uintptr_t, const void*, const void*, size_t, const char*) { return true; }
bool PatchCall(uintptr_t, uintptr_t, void*, const char*) { return true; }
int CfgInt(const char*, const char*, int d) { return d; }
bool CfgBool(const char*, const char*, bool d) { return d; }
void Log(const char*, ...) {}
double Now() { return 0; }
ModuleReg::ModuleReg(Module*) {}
}
int fails;
void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }

ub::LogQueue q; volatile bool stop; CRITICAL_SECTION one;
DWORD WINAPI Writer(void*) { while (!stop) { WaitForSingleObject(q.wake, 50); q.Drain(); } return 0; }
DWORD WINAPI Talk(void* who) {
    char b[64];
    for (int i = 0; i < 20000; ++i) { int n = sprintf_s(b, "%d %d some text to fill the line\r\n", (int)(size_t)who, i); EnterCriticalSection(&one); while (q.Room() < (uint32_t)n) { SetEvent(q.wake); Sleep(1); } q.Put(b, n); LeaveCriticalSection(&one); } // a busy PC may starve the writer: dropping lines is tested below
    return 0;
}
std::string Read(const char* p) { std::string s; if (FILE* f = fopen(p, "rb")) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); } return s; }

void TestQueue() {
    char dir[MAX_PATH], path[MAX_PATH]; GetTempPathA(MAX_PATH, dir); GetTempFileNameA(dir, "ub", 0, path); InitializeCriticalSection(&one);
    q.file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD w; WriteFile(q.file, "first\r\n", 7, &w, nullptr);
    q.start = 7; q.wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE t = CreateThread(nullptr, 0, Writer, nullptr, 0, nullptr), a[3]; for (int i = 0; i < 3; ++i) a[i] = CreateThread(nullptr, 0, Talk, (void*)(size_t)i, 0, nullptr);
    WaitForMultipleObjects(3, a, TRUE, INFINITE); q.Wait(2000); Check("waiting for the disk", q.tail == q.head); stop = true; SetEvent(q.wake); WaitForSingleObject(t, INFINITE);
    q.Put("last\r\n", 6); q.Drain();                           // what happens at the end of the process
    uint32_t end = q.tail; q.tail = end - 6; q.Drain();         // a writer stopped between writing and noting it: written twice in the same place
    std::string s = Read(path); int next[3] = {}, bad = 0; size_t at = 7;
    Check("start kept", s.compare(0, 7, "first\r\n") == 0);
    while (at < s.size() - 6) { size_t e = s.find('\n', at); int who = -1, i = -1; sscanf(s.c_str() + at, "%d %d", &who, &i); if (who < 0 || who > 2 || next[who]++ != i) ++bad; at = e + 1; }
    Check("every line, once, in order", !bad && next[0] == 20000 && next[1] == 20000 && next[2] == 20000 && q.lost == 0);
    Check("last line once", s.size() > 12 && s.compare(s.size() - 6, 6, "last\r\n") == 0 && s.compare(s.size() - 12, 6, "last\r\n") != 0);
    // The writer hangs: the queue fills up, the caller waits once, and the log says later how many lines are missing.
    uint32_t before = q.tail; ULONGLONG t0 = GetTickCount64(); int put = 0;
    while (!q.lost) { q.Put("0123456789abcdef0123456789abcde\n", 32); ++put; }
    for (int i = 0; i < 1000; ++i) q.Put("x\r\n", 3);        // no more waiting. Lines that still fit must not slip in before the note
    Check("a full queue holds the game up once", GetTickCount64() - t0 < 10000);       // a wait for each line would take 50 s and more
    uint32_t missing = q.lost; q.Drain(); q.Put("after\r\n", 7); q.Drain(); s = Read(path); char note[48]; sprintf_s(note, "(%u lines lost)\r\nafter\r\n", missing);
    Check("lost lines are counted", missing == 1001 && q.lost == 0 && s.size() > 40 && s.compare(s.size() - strlen(note), strlen(note), note) == 0);
    Check("and the rest is there", q.tail - before == (put - 1) * 32u + strlen(note));
    CloseHandle(q.file); DeleteFileA(path);
}

// Is the register state what the game's code around the patched places expects?
int g_eax, g_edi, g_looked;
void TestClock() {
    bool room = VirtualAlloc((void*)0x5C000000, 0x200000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); Check("room for the test", room); if (!room) return;
    int& deleting = *(int*)GAME_DELETING; deleting = 1; g_deleted = 0;
    __asm {
        pushad
        mov edi, 0
        mov eax, 5
        call DivideBy100
        mov g_eax, eax
        call Deleted
        mov g_edi, edi
        popad
    }
    Check("without a deletion the stock division goes on", g_eax == 0x51EB851F && g_deleted == 1);
    Check("the replaced store is done", deleting == 0 && g_edi == 0);
    // After a deletion the return address is replaced: put a stub there that notes it and comes back.
    static void* back; static int esp0, esp1;
    uint8_t* stub = (uint8_t*)GAME_CLOCK; stub[0] = 0xFF; stub[1] = 0x25; *(void***)(stub + 2) = &back;
    __asm {
        pushad
        mov back, offset arrived
        mov esp0, esp
        call DivideBy100
        jmp done
    arrived:
        mov g_looked, 1
    done:
        mov esp1, esp
        popad
    }
    Check("after a deletion the clock is read", g_looked == 1 && g_deleted == 0); Check("stack balanced", esp0 == esp1);
}

int main() {
    g_first = 1;
    Ready();
    Check("no watcher without a wake event", !watcherStarted);
    watchResult = WAIT_FAILED;
    Check("stop after a failed wait", !WaitForChange());
    watchResult = WAIT_OBJECT_0;
    Check("normal wake", WaitForChange());
    TestQueue(); TestClock();
    for (bool rare : { false, true }) for (int hz : { 30, 62, 72, 100, 144, 500, 650, 1000, 4000 }) {    // rare: something else lets the streamer run only 62 times a second
        Scan s; float clock = 0, dt = hz == 62 ? (float)ub::kStockDt : 1.f / hz; double sum = 0, phase = 0, skipped = 0; uint32_t most = 0; int runs = 0;
        for (int f = 0; f < hz * 10; ++f) {
            uint32_t may = s.Bytes(clock, dt); phase += dt; skipped += dt;
            if (rare && phase + 1e-7 < ub::kStockDt) continue;
            phase = fmod(phase, ub::kStockDt); clock += (float)skipped; skipped = 0; sum += may; most = std::max(most, may); ++runs;
            if (f % 7 == 0) clock = 0;                                                                   // the streamer starts its clock again after each round
        }
        double want = (hz <= 62 ? hz : 62) * 10.0 * kTextureBytes; char what[80]; sprintf_s(what, "texture detail per second at %d Hz, %s: %.3f", hz, rare ? "62 runs" : "every frame", sum / want);
        Check(what, fabs(sum / want - 1) < .01); if (hz <= 62) Check("exactly the stock amount", most == kTextureBytes && sum == (double)runs * kTextureBytes);
    }
    { Scan s; uint32_t n = 0; for (int i = 0; i < 100000; ++i) n = s.Bytes(5, .001f); Check("nothing saved up while the streamer rests", n < kTextureBytes * 1.07); }
    Check("last two cores", LastCores(0xFF, 2) == 0xC0 && LastCores(0xF0F, 5) == 0xF08 && LastCores(3, 5) == 3 && CountCores(0xF0F) == 8);
    CoreTime t0[3]{}, t1[3]{ { 0, 700, 300, 250, 62, 0 }, { 0, 600, 400, 0, 19, 0 }, { 900, 950, 50, 90, 30, 0 } };
    Check("cores with device work", Interrupted(t0, t1, 3) == 5);
    { CoreTime a[8]{}, b[8]{}; auto set = [&](int i, int share) { b[i] = { 0, 1000, 0, share, 0, 0 }; }; for (int i = 0; i < 8; ++i) set(i, 5);
      Check("the first core is always left", WorstCores(a, b, 8, 0xFF) == 1); set(0, 330); set(1, 130); set(4, 40); Check("two cores with device work", WorstCores(a, b, 8, 0xFF) == 3);
      set(2, 60); Check("three are the most of eight", WorstCores(a, b, 8, 0xFF) == 7); set(3, 70); Check("then only the worst", WorstCores(a, b, 8, 0xFF) == 3 || WorstCores(a, b, 8, 0xFF) == 0xB); }
    std::vector<Core> plain, smt; for (int i = 0; i < 16; ++i) { plain.push_back({ (DWORD)i, i, i }); smt.push_back({ (DWORD)i, i, i / 2 }); }
    Check("frame threads leave the interrupted core", FrameCores(0xFF, 1, plain) == 0xFE && FrameCores(0xFF, 9, plain) == 0xF6);
    Check("and its second half", FrameCores(0xFFFF, 1, smt) == 0xFFFC && FrameCores(0xFFFF, 0x10, smt) == 0xFFCF);
    Check("unless too few are left", FrameCores(0x3F, 1, smt) == 0x3E && FrameCores(0xF, 1, plain) == 0xF && FrameCores(0x3F, 0x3F, plain) == 0x3E);
    Check("nothing to leave", FrameCores(0xFF00, 1, plain) == 0xFF00);
    Check("raise a normal thread", MayChange(0, 1, 1)); Check("lower ours again", MayChange(1, 0, 1)); Check("leave others", !MayChange(15, 1, 1) && !MayChange(-2, 1, 1) && !MayChange(1, 1, 1));
    Check("workers untouched by default", !MayChange(0, 0, 0) && !MayChange(1, 0, 0));
    Check("renderer threads", RendererName(L"dxvk-cs") && RendererName(L"dxvk-submit") && !RendererName(L"dxvk-shader-p") && !RendererName(nullptr));
    Still s; View v{ 1, 2, 3, 0, 65530, 0 }; s.Seconds(v, 10); v.x += 1; v.yaw = 20; Check("idle sway counts as still", s.Seconds(v, 11) == 1);
    v.yaw = 400; Check("turning does not", s.Seconds(v, 12) == 0); v.z += 4; Check("moving does not", s.Seconds(v, 13) == 0);
    for (int i = 0; i < 100; ++i) { v.x += 1; s.Seconds(v, 14 + i * .001); } Check("slow walking does not", s.Seconds(v, 14.1) < .01);
    Check("search: too early", !SearchNow(50, 60, 5)); Check("search: still", SearchNow(55, 60, 2.1)); Check("search: only a short stop", !SearchNow(55, 60, 1.5)); Check("search: due anyway", !SearchNow(61, 60, 5)); Check("search: switched off in the game", !SearchNow(50, 0, 5));
    const unsigned long long much = 1500ull << 20; Check("search later: moving", SearchLater(59.9f, 60, .2, 0, much)); Check("search later: not yet due", !SearchLater(58, 60, .2, 0, much)); Check("search later: not when still", !SearchLater(59.9f, 60, 3, 0, much));
    Check("search later: not for ever", !SearchLater(59.9f, 60, .2, 121, much)); Check("search later: not without memory", !SearchLater(59.9f, 60, .2, 0, 600ull << 20)); Check("search later: switched off in the game", !SearchLater(59.9f, 0, .2, 0, much));
    // The game asks for a search itself: a part of the level has left and the script waits for that before it loads the next one.
    Check("asked by the game", Asked(61, 60) && !Asked(60, 60) && !Asked(61, 0)); Check("a request never waits", !SearchLater(61, 60, 0, 0, much) && !SearchLater(61.2f, 60, .5, 10, much) && !SearchNow(61, 60, 5));
    { auto run = [&](float start, int askAt, bool still, int frames) {
          float since = start, before = -1; double waited = 0; int asked = -1; const float interval = 60, dt = .002f;
          for (int i = 0; i < frames; ++i) {                    // Offer, the game's step with its own check, TakeBack; the request comes after the step, as in the game
              before = -1;
              if (SearchNow(since, interval, still ? 5 : 0)) { before = since; since = interval + kOffer; }
              else if (since > interval * .99f && SearchLater(since, interval, still ? 5 : 0, waited, much)) { waited += since - interval * .98f; since = interval * .98f; }
              since += dt; if (since > interval) { since = 0; if (asked >= 0) return i - asked; }
              if (i == askAt) { since = interval + 1; asked = i; }
              if (before >= 0 && since > before && since < interval + kAsked) since = before + dt;
          }
          return -1; };
      for (float start : { 0.f, 30.f, 53.9f, 58.8f, 59.39f, 59.99f }) for (bool still : { false, true }) Check("a request runs in the very next step", run(start, 100, still, 2000) == 1); }
    // the way Offer uses it: moving all the time at 500 Hz, the search comes after three intervals
    float since = 0; double waited = 0, clock = 0; while (since <= 60 && clock < 1000) { if (SearchLater(since, 60, 0, waited, much)) { waited += since - 60 * .98f; since = 60 * .98f; } since += .002f; clock += .002; } Check("search later: three intervals", std::abs(clock - 180) < 3);
    // The real walk over the threads, on this test itself.
    HMODULE nt = GetModuleHandleA("ntdll.dll"); g_next = (Next_t)GetProcAddress(nt, "NtGetNextThread"); g_info = (Info_t)GetProcAddress(nt, "NtQueryInformationThread");
    HANDLE last = nullptr, h; int n = 0; bool me = false;
    while (g_next && g_next(GetCurrentProcess(), last, THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION, 0, 0, &h) >= 0) { if (last) CloseHandle(last); last = h; ++n; me |= GetThreadId(h) == GetCurrentThreadId(); uintptr_t at = 0; Check("start address", g_info(h, 9, &at, sizeof at, nullptr) >= 0 && at); }
    Check("finds its own thread", n >= 1 && me);
    DWORD_PTR cores = 0, all; GetProcessAffinityMask(GetCurrentProcess(), &cores, &all); int raised = CountCores(cores) >= kMinCores ? 1 : 0;
    g_first = 1; g_gameThread = GetCurrentThreadId(); Arrange(true); Check("game thread raised", GetThreadPriority(GetCurrentThread()) == raised);
    Arrange(false); Check("and lowered in the background", GetThreadPriority(GetCurrentThread()) == 0);
    SetThreadPriority(GetCurrentThread(), 2); Arrange(true); Check("a priority set by others stays", GetThreadPriority(GetCurrentThread()) == 2); SetThreadPriority(GetCurrentThread(), 0);
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); for (int i = 0; i < 100; ++i) Arrange(false); QueryPerformanceCounter(&b);
    printf("one look at %d threads: %.0f us\n", n, (b.QuadPart - a.QuadPart) * 1e4 / f.QuadPart);
    printf("smooth: %d failures\n", fails); return fails != 0;
}
