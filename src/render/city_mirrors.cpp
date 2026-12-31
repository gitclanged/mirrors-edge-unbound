// GlassReflections=3: the glass of all buildings mirrors the city around it.
//
// The renderer (our DXVK) traces one ray for each piece of glass on the screen through the static city, see city_api.h. This file gives it the city and
// the camera, and city_shader.cpp puts its picture into the game's own glass. The city is prepared out of the installed game on the player's PC, one file
// per map (city_file.h, tools/city). Level parts come and go with the game's own streaming.
//
// No game or render tick waits for file I/O, preparation or the card:
//   game thread    says which map it is and which level parts are visible
//   render thread  decides what to load, hands over what has been read, a little per picture, and draws
//   reader         reads the pieces it is told to, four at a time
//   preparation    supervises city.exe and reports progress to the menu
//
// Without such a renderer, without a file for this map, or while it loads, nothing is drawn here and the glass is that of value 2. The same with a file
// that is not exactly what the tool has written: the reader looks at every piece before anybody else does.
#include "../core/core.h"
#include "../core/paths.h"
#include "city_status.h"
#include "city_shader.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using ub::At;
using ub::Global;
using ub::Log;
using namespace ub::city;

std::atomic<bool> wantedOn;
int tell;                                                                   // [Harness] CityTimes
ub::paths::Path folder;                                                   // a full path without a backslash at the end, or empty: no city

// ---------------------------------------------------------------- game thread: which city
struct Name { char s[48]; };
struct Wish {
    void* scene = nullptr;              // of the world it belongs to: a picture of any other world shows no city
    Name map{};
    std::vector<Name> parts;
    std::vector<Name> drawn;            // of those the ones the game can draw already: their level is there
};
SRWLOCK wishLock = SRWLOCK_INIT;
std::shared_ptr<const Wish> wish;                                           // under wishLock; never changed once it is there
std::atomic<unsigned> wishSerial;

void Text(const void* fname, Name& out) {                                   // lower case; empty when there is none
    const int index = At<int>(fname, 0), number = At<int>(fname, 4);
    out = {};
    if (index <= 0 || index >= Global<int>(0x204E7DC)) return;
    const char* entry = Global<char**>(0x204E7D8)[index];
    if (!entry) return;
    const auto text = (const wchar_t*)(entry + 0x10);
    size_t n = 0;
    for (; n < sizeof out.s - 1 && text[n]; ++n) out.s[n] = text[n] < 128 ? char(tolower(char(text[n]))) : '?';
    if (number > 0) _snprintf_s(out.s + n, sizeof out.s - n, _TRUNCATE, "_%d", number - 1);
}

void Think() {
    static struct Seen { void* scene; const void* package; int name; unsigned hash, on; } last{};
    Seen now{};
    void* info = nullptr;
    now.on = wantedOn.load(std::memory_order_relaxed);
    if (now.on) {
        auto world = Global<char*>(0x1FFBCA4);
        auto level = world ? At<void*>(world, 0x50) : nullptr;
        auto actors = level && At<int>(level, 0x40) > 0 ? At<void**>(level, 0x3C) : nullptr;
        info = actors ? *actors : nullptr;
        if (info && At<void*>(world, 0x40)) {
            now.scene = At<void*>(world, 0x40);
            now.package = world;
            while (auto outer = At<const void*>(now.package, 0x28)) now.package = outer;
            now.name = At<int>(now.package, 0x2C);                          // an address can come back with another map
        } else info = nullptr;
    }
    auto list = info ? At<void**>(info, 0xBEC) : nullptr;
    const int count = info ? At<int>(info, 0xBF0) : 0;
    // on the screen, or about to be: bIsVisible, bShouldBeVisible
    auto shown = [&](int i) { return list[i] && At<unsigned>(list[i], 0x60) & 0x101; };
    // and its level is loaded (LoadedLevel): the game may be adding its objects to the scene already
    auto drawn = [&](int i) { return shown(i) && At<void*>(list[i], 0x44); };
    now.hash = 2166136261u;
    if (list) for (int i = 0; i < count; ++i) now.hash = (now.hash ^ (shown(i) ? At<int>(list[i], 0x3C) * 2 + drawn(i) : 0)) * 16777619u;
    if (!memcmp(&now, &last, sizeof now)) return;
    const auto made = std::make_shared<Wish>();
    Wish& w = *made;
    if (now.package) {
        w.scene = now.scene;
        Text((const char*)now.package + 0x2C, w.map);
        w.parts.push_back(w.map);                                           // the map that is always there holds things too
        w.drawn.push_back(w.map);
        if (list) for (int i = 0; i < count; ++i) if (list[i]) {
            Name n;
            Text((const char*)list[i] + 0x3C, n);
            if (shown(i) && n.s[0]) w.parts.push_back(n);
            if (drawn(i) && n.s[0]) w.drawn.push_back(n);
            if (tell > 1) Log("city: the game's part %d %s flags %X, level %p", i, n.s, At<unsigned>(list[i], 0x60), At<void*>(list[i], 0x44));
        }
        const size_t n = strlen(w.map.s);
        if (n > 2 && !strcmp(w.map.s + n - 2, "_p")) w.map.s[n - 2] = 0;    // the files leave out the ending of a map
    }
    std::shared_ptr<const Wish> next = made;
    AcquireSRWLockExclusive(&wishLock);
    std::swap(wish, next);
    ReleaseSRWLockExclusive(&wishLock);
    wishSerial.fetch_add(1, std::memory_order_release);
    last = now;
}
void Tick(float) { try { Think(); } catch (...) { static ub::MemoryWarning low; low("city map"); } }                        // no memory left: the same again in the next picture

// ---------------------------------------------------------------- the tool that prepares the city, once, on the player's PC
std::atomic<bool> preparing, prepared;                                      // at work; just through, the render thread takes it back
// The worker only holds this lock to take a request or publish a result.
SRWLOCK taskLock = SRWLOCK_INIT;
struct TaskLock {
    TaskLock() { AcquireSRWLockExclusive(&taskLock); }
    ~TaskLock() { ReleaseSRWLockExclusive(&taskLock); }
};
struct Task { Name first; bool all; unsigned serial; };
Task task{};
std::atomic<unsigned> generation{};
bool workerRunning;

struct Handle {
    HANDLE h = nullptr;
    ~Handle() { close(); }
    void close() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); h = nullptr; }
};

// Only replace one of our own logs. A log that cannot be opened must not stop preparation.
HANDLE PrepareLog() {
    ub::paths::Path path;
    if (_snwprintf_s(path, _TRUNCATE, L"%ls\\prepare.log", folder) < 0) return nullptr;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return nullptr;
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    DWORD written;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(f, &info) || info.nNumberOfLinks != 1 || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        (existed && !HasLogTag(f)) || !SetFilePointerEx(f, {}, nullptr, FILE_BEGIN) || !SetEndOfFile(f) ||
        !WriteFile(f, kLogTag, sizeof kLogTag - 1, &written, nullptr)) {
        CloseHandle(f);
        return nullptr;
    }
    return f;
}

void ProgressLine(const char* line, unsigned serial) {
    unsigned done, total;
    if (*line == '@' && sscanf_s(line, "@ %u of %u", &done, &total) == 2 && done < total && total <= UINT16_MAX) {
        {
            TaskLock lock;
            if (serial != generation) return;
            ub::Shared().cityProgress = Progress{ Progress::Preparing, uint16_t(done + 1), uint16_t(total) };
        }
        Log("GlassReflections: preparing map %u of %u, %s", done + 1, total, line);
    }
}
Progress::Phase Result(DWORD code) {
    switch (code) {
    case 0: return Progress::Ready;
    case 2: return Progress::Disk;
    case 4: return Progress::Busy;
    default: return Progress::Failed;
    }
}

// The helper's cores: up to eight the game does not use. Where the game has them all, only the first, which the frame's threads avoid already (smooth.cpp).
// On the game's own eight cores its eight threads halved the frame rate even at idle priority, with pauses of 30 to 60 ms: a thread the picture waits
// for stood behind one of them for a whole time slice of Windows. On one of these cores nothing of that is left, the maps only take longer.
DWORD_PTR HelperCores(DWORD_PTR ours, DWORD_PTR all) {
    DWORD_PTR spare = all & ~ours, use = 0;
    if (!spare) return all & (~all + 1);
    for (unsigned i = 0; spare && i < 8; ++i) { use |= spare & (~spare + 1); spare &= spare - 1; }
    return use;
}

// Read data only. The helper is 64-bit, while the game is 32-bit.
// An old helper would treat a newer map as stale and write over it.
struct ToolVersion {
    DWORD signature = UB_CITY_SIGNATURE;
    WORD pack = UB_CITY_PACK_VERSION, revision = UB_CITY_REVISION;
};
static_assert(sizeof(ToolVersion) == 8);
bool MatchesTool(const wchar_t* path) {
    HMODULE file = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
    if (!file) return false;
    const auto item = FindResourceW(file, MAKEINTRESOURCEW(UB_CITY_RESOURCE), MAKEINTRESOURCEW(10)); // RCDATA
    const ToolVersion expected;
    const auto data = item && SizeofResource(file, item) == sizeof expected ? LoadResource(file, item) : nullptr;
    const void* bytes = data ? LockResource(data) : nullptr;
    const bool ok = bytes && !memcmp(bytes, &expected, sizeof expected);
    FreeLibrary(file);
    return ok;
}

// All process, pipe and log I/O is here, never in a game or render tick. Create the
// process already in the kill-on-close job, even if the game exits during launch.
// said: its last line that is no progress. Empty when every map was up to date.
Progress::Phase RunTool(const Task& run, char (&said)[256], bool& mismatch) {
    ub::paths::Path exe, cooked, path;
    wchar_t line[4 * ub::paths::capacity];
    if (!ub::paths::Beside(exe, ub::Self(), L"city.exe") ||
        !ub::paths::Beside(cooked, nullptr, L"TdGame\\CookedPC", 2) || wcslen(folder) < 4) return Progress::Failed;
    // Keep the checked file in place through CreateProcess.
    Handle checked{ CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr) };
    if (checked.h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? Progress::Missing : Progress::Failed;
    if (!MatchesTool(exe)) {
        mismatch = true;
        return Progress::Failed;
    }
    DWORD n = 0;
    memcpy(path, folder, sizeof path);
    for (wchar_t* c = path + 3; ; ++c) {
        const wchar_t was = *c;
        if (was && was != L'\\') continue;
        *c = 0; CreateDirectoryW(path, nullptr); *c = was;
        if (!was) break;
    }
    if (_snwprintf_s(line, _TRUNCATE, L"\"%ls\" \"%ls\" \"%ls\" all %hs_p%ls",
                     exe, cooked, path, run.first.s, run.all ? L"" : L" current") < 0)
        return Progress::Failed;

    Handle job{ CreateJobObjectW(nullptr, nullptr) }, read, write;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.h || !SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits) ||
        !CreatePipe(&read.h, &write.h, nullptr, 0) || !SetHandleInformation(write.h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
        return Progress::Failed;

    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = write.h;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    std::vector<char> storage(size);
    auto attrs = start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attrs, 2, 0, &size)) return Progress::Failed;
    PROCESS_INFORMATION p{};
    const bool started = UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job.h, sizeof job.h, nullptr, nullptr) &&
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &write.h, sizeof write.h, nullptr, nullptr) &&
        CreateProcessW(exe, line, nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS | CREATE_SUSPENDED,
                       nullptr, wcslen(path) < MAX_PATH ? path : nullptr, &start.StartupInfo, &p);
    const DWORD error = GetLastError();
    checked.close();
    DeleteProcThreadAttributeList(attrs);
    if (!started) {
        Log("GlassReflections: city.exe did not start, error %lu", error);
        return error == ERROR_FILE_NOT_FOUND ? Progress::Missing : Progress::Failed;
    }
    Handle process{ p.hProcess }, thread{ p.hThread }, log{ PrepareLog() };
    write.close();
    DWORD_PTR ours = 0, all = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &ours, &all)) {
#ifndef UB_RELEASE
        if (static const bool none = GetEnvironmentVariableW(L"UNBOUND_Harness_CityNoSpare", nullptr, 0) > 0; none) all = ours;             // as on a PC with only as many cores as the game uses
#endif
        SetProcessAffinityMask(process.h, HelperCores(ours, all));
    }
    if (run.serial != generation) return Progress::Idle;                   // job closes while still suspended
    if (ResumeThread(thread.h) == DWORD(-1)) return Progress::Failed;
    Log("GlassReflections: preparing %s, %s first, city.exe PID %lu", run.all ? "all maps" : "preview only", run.first.s, p.dwProcessId);
    char bytes[4096], row[256];
    unsigned used = 0;
    bool exited = false;
    constexpr DWORD exitWaitMs = 5000; // only after cancellation or a closed pipe, never while packing
    for (;;) {
        if (run.serial != generation) {
            if (!TerminateJobObject(job.h, ERROR_CANCELLED)) {
                Log("GlassReflections: cannot terminate city.exe job, error %lu, closing it", GetLastError());
                job.close(); // kill-on-close before waiting, so a new run can take the file lock
            }
            if (WaitForSingleObject(process.h, exitWaitMs) != WAIT_OBJECT_0)
                Log("GlassReflections: could not confirm city.exe PID %lu stopped", p.dwProcessId);
            else Log("GlassReflections: cancelled city.exe PID %lu", p.dwProcessId);
            return Progress::Idle;
        }
        DWORD available;
        if (!PeekNamedPipe(read.h, nullptr, 0, nullptr, &available, nullptr)) break;
        if (!available) {
            if (exited) break; // a duplicate pipe handle may still be open
            DWORD wait = WaitForSingleObject(process.h, 40);
            if (wait == WAIT_FAILED) return Progress::Failed;
            exited = wait == WAIT_OBJECT_0; // drain even the last lines of a short run
            continue;
        }
        if (!ReadFile(read.h, bytes, sizeof bytes, &n, nullptr) || !n) break;
        DWORD written;
        if (log.h) WriteFile(log.h, bytes, n, &written, nullptr);
        for (DWORD i = 0; i < n; ++i) {
            if (bytes[i] == '\n') {
                row[used] = 0;
                if (used && *row != '@') strncpy_s(said, row, _TRUNCATE);
                ProgressLine(row, run.serial);
                used = 0;
            }
            else if (bytes[i] != '\r' && used < sizeof row - 1) row[used++] = bytes[i];
        }
    }
    DWORD code;
    if (WaitForSingleObject(process.h, exitWaitMs) != WAIT_OBJECT_0 || !GetExitCodeProcess(process.h, &code)) {
        Log("GlassReflections: no exit code for city.exe PID %lu, closing the job", p.dwProcessId);
        return Progress::Failed;
    }
    if (code) Log("GlassReflections: city.exe returned %lu: %s. All it said is in prepare.log beside the maps (%%LOCALAPPDATA%%\\Unbound\\city or CityFolder)", code, said);
    return Result(code);
}
DWORD WINAPI Worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        Task run;
        {
            TaskLock lock;
            if (!preparing) { workerRunning = false; return 0; }
            run = task;
        }
        Progress status{ Progress::Failed };
        char said[256]{};
        bool mismatch = false;
        try { status.phase = RunTool(run, said, mismatch); } catch (...) {}
        if (!run.all && status.phase == Progress::Ready) status.phase = Progress::Current;
        {
            TaskLock lock;
            if (run.serial != generation) continue;
            if (*said) prepared = true;                                    // the render thread looks at the file again only when there can be a new one
            // A Save during a preview must not throw away work on the current map.
            if (status.phase == Progress::Current && task.all) continue;
            ub::Shared().cityProgress = status;
            preparing = false;
        }
        wchar_t message[96];
        if (mismatch) {
            static std::atomic<bool> warned;
            if (!warned.exchange(true))
                Log("GlassReflections: city.exe does not match this DLL (pack %u, revision %u). Keeping the existing maps. Repair Unbound.",
                    unsigned(UB_CITY_PACK_VERSION), unsigned(UB_CITY_REVISION));
        } else Log("GlassReflections: %ls", status.Text(message));
    }
}
void Cancel(Progress::Phase next) {
    TaskLock lock;
    ++generation;
    preparing = false;
    ub::Shared().cityProgress = Progress{next};
}
// Called on a change of wish, and only after the device passed QueryInterface and GetVersion.
void Prepare(const Name& map) {
    if (!map.s[0] || !strcmp(map.s, "tdmainmenu")) return;
    {
        TaskLock lock;
        if (!wantedOn) return;
        const bool all = ub::Shared().citySaved;
        const auto phase = ub::Shared().cityProgress.load().phase;
        if (phase == Progress::Ready) return;
        const bool again = (phase == Progress::Disk || phase == Progress::Busy) && strcmp(task.first.s, map.s);   // the next map tries it once more
        if (phase != Progress::Idle && !again && (task.all || !strcmp(task.first.s, map.s))) {
            if (!all || task.all) return;
            if (preparing) { task.all = true; return; }
        }
        task = {map, all, ++generation};
        ub::Shared().cityProgress = Progress{ Progress::Starting };
        preparing = true;
        if (workerRunning) return;
        workerRunning = true;
    }
    Handle worker{ CreateThread(nullptr, 256 << 10, Worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr) };
    if (!worker.h) {
        {
            TaskLock lock;
            workerRunning = false;
            if (preparing) ub::Shared().cityProgress = Progress{ Progress::Failed };
            preparing = false;
        }
        Log("GlassReflections: cannot start city preparation");
    }
}

// ---------------------------------------------------------------- reader
struct Slot {
    enum State { Free, Ordered, Full, Failed };
    std::atomic<int> state{ Free };
    char* data = nullptr;
    uint64_t at = 0;
    uint32_t bytes = 0;
    // what it is: textures [first, first + count), or elements of one stream of a level part
    bool texture = false;
    uint32_t part = 0, stream = 0, first = 0, count = 0, done = 0;
};
constexpr unsigned kSlots = 4;

// Shared by the render thread and the reader. The render thread lets go of it when the map changes; the reader when it is through.
struct File {
    ub::paths::Path path{};
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::vector<char> head;
    Tables t;                                                               // in `head`
    std::atomic<int> opened{ 0 };                                           // 1 yes, -1 no
    const char* why = "";                                                   // it is no good, written before `opened` is -1 or a slot has failed
    std::atomic<bool> given{ false };                                       // nobody wants it any more
    Slot slots[kSlots];
    char* memory = nullptr;
    ~File() { Close(); }
    void Close() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (memory) VirtualFree(memory, 0, MEM_RELEASE);
        handle = INVALID_HANDLE_VALUE;
        memory = nullptr;
    }

    bool Read(uint64_t at, void* to, uint32_t bytes) {
        OVERLAPPED o{};
        o.Offset = DWORD(at);
        o.OffsetHigh = DWORD(at >> 32);
        DWORD got = 0;
        return ReadFile(handle, to, bytes, &got, &o) && got == bytes;
    }
    // Somebody has put another file in its place since it was opened.
    bool Replaced() const {
        PackId mine;
        return mine.Read(handle) && !mine.At(path);
    }
    // Null, or what is wrong with it. All tables are looked at here, before anything in them is used.
    const char* Open() {
        handle = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? "is not there" : "cannot be opened";
        FileHead h;
        LARGE_INTEGER size;
        if (!GetFileSizeEx(handle, &size) || !Read(0, &h, sizeof h)) return "cannot be read";
        if (auto wrong = Wrong(h, uint64_t(size.QuadPart))) return wrong;
        head.resize(h.head);
        if (!Read(0, head.data(), h.head)) return "cannot be read";
        if (memcmp(head.data(), &h, sizeof h) || !t.Look(head.data())) return "is damaged";
        const uint32_t room = uint32_t(Aligned(std::max(h.largest, kBlock), 4096));
        memory = (char*)VirtualAlloc(nullptr, size_t(room) * kSlots, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!memory) return "finds no memory";
        for (unsigned i = 0; i < kSlots; ++i) slots[i].data = memory + size_t(room) * i;
        return nullptr;
    }
    // The same for a piece. A file that has changed since it was written goes: the tool makes it anew when the game starts the next time.
    const char* Fetch(const Slot& s) {
        bool same = true, inside = true;
        if (!Read(s.at, s.data, s.bytes)) {
            switch (GetLastError()) {                                       // these go by. Any other error: what lies on the disk is damaged, and would be the next time
            case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: case ERROR_NO_SYSTEM_RESOURCES: case ERROR_WORKING_SET_QUOTA: case ERROR_PAGEFILE_QUOTA: case ERROR_COMMITMENT_LIMIT: case ERROR_NOT_ENOUGH_QUOTA:
            case ERROR_INVALID_USER_BUFFER: case ERROR_OPERATION_ABORTED: case ERROR_LOCK_VIOLATION: return "cannot be read";
            }
            same = false;
        } else if (s.texture) {
            for (uint32_t i = s.first; i < s.first + s.count; ++i) same &= t.Same(i, s.data + size_t(t.textures[i].at - s.at));
        } else {
            same = t.Same(t.parts[s.part], s.stream, s.first, s.count, s.data);
            inside = t.Inside(t.parts[s.part], s.stream, s.first, s.count, s.data);
        }
        if (!same) {
            // The pathname may already name the next pack. Request deletion on this file object only.
            HANDLE damaged = ReOpenFile(handle, DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, 0);
            FILE_DISPOSITION_INFO remove{ TRUE };
            // After a POSIX replacement ReOpenFile can return the new pack.
            // Check the handle that would receive the delete request.
            PackId inspected{}, reopened{};
            const bool sameFile = inspected.Read(handle) && reopened.Read(damaged) &&
                                  !memcmp(&inspected, &reopened, sizeof inspected);
            if (!sameFile || !SetFileInformationByHandle(damaged, FileDispositionInfo, &remove, sizeof remove))
                if (!MarkDamaged(path, handle)) Log("GlassReflections: damaged pack kept, cannot request rebuild");
            if (damaged != INVALID_HANDLE_VALUE) CloseHandle(damaged);
        }
        return same && inside ? nullptr : "is damaged";
    }
};

SRWLOCK orderLock = SRWLOCK_INIT;
CONDITION_VARIABLE orderCame = CONDITION_VARIABLE_INIT;
std::shared_ptr<File> order;                                                // under orderLock
bool orderNew;

DWORD WINAPI Reader(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        std::shared_ptr<File> f;
        AcquireSRWLockExclusive(&orderLock);
        while (!orderNew) SleepConditionVariableSRW(&orderCame, &orderLock, INFINITE, 0);
        orderNew = false;
        f = std::move(order);                                              // nobody else keeps it: what is given up goes at once
        ReleaseSRWLockExclusive(&orderLock);
        if (!f || f->given) continue;
        if (!f->opened) {
            const char* why;
            try { why = f->Open(); } catch (...) { why = "finds no memory"; }
            if (why) f->why = why, f->Close();
            f->opened.store(why ? -1 : 1, std::memory_order_release);
        }
        for (bool any = f->opened > 0; any && !f->given;) {
            any = false;
            for (auto& s : f->slots) if (s.state.load(std::memory_order_acquire) == Slot::Ordered) {
                const char* why = f->Fetch(s);
                if (why) f->why = why;
                s.state.store(why ? Slot::Failed : Slot::Full, std::memory_order_release);
                any = !why;
                if (why) break;                                             // nobody asks for more of it
            }
        }
    }
}
void Wake(const std::shared_ptr<File>& f) {
    static HANDLE thread;
    if (!thread && !(thread = CreateThread(nullptr, 256 << 10, Reader, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr))) throw std::bad_alloc();   // the next map tries again
    AcquireSRWLockExclusive(&orderLock);
    order = f;
    orderNew = true;
    ReleaseSRWLockExclusive(&orderLock);
    WakeConditionVariable(&orderCame);
}

// ---------------------------------------------------------------- render thread
struct PartState {
    uint32_t id = 0;                                                        // of the renderer, 0 none
    uint32_t stream = 0, element = 0, open = 0;                             // what is ordered next, blocks still on their way
    bool wanted = false, finished = false, drawn = false;                   // drawn: the game may have its objects on the screen
    double left = 0;                                                        // when it was last wanted
};
struct Shown {
    IDirect3DDevice9* device = nullptr;
    IUbCity* city = nullptr;                                                // belongs to the device and ends with it
    std::atomic<bool> refused{false};
    Name refusedMap{};
    unsigned checked = 0;
    std::shared_ptr<File> file;
    Name map{};
    void* scene = nullptr;
    unsigned serial = 0;
    bool begun = false;
    uint32_t texturesOrdered = 0, texturesDone = 0;
    std::vector<PartState> parts;
    ub::RenderTarget target;
    double last = 0;
    void* asked = nullptr;                                                  // the main view that has not drawn its base pass yet
    const void* renderer = nullptr;                                         // of the main view whose glass gets the picture now
    double started = 0, readyAt = 0, again = 0;                             // again: when to look for the file once more, 0 never
    bool joining = false;                                                   // a part is finished, the renderer may not show it yet
    double heldSince = 0;                                                   // no picture since then: a part on the screen is not in it
    const char* heldFor = "";
} g;
float fadeStart = 40, fadeEnd = 80;
int lines;                                                                  // of rays; 0: half of the picture's

IDirect3DDevice9* Device() {
    auto rhi = Global<void*>(0x1FF8AF0);
    return rhi ? At<IDirect3DDevice9*>(rhi, 0x10) : nullptr;
}
void Leave() {                                                              // the city of this map, not the renderer
    ub::cityReady = false;
    if (g.file) g.file->given = true;
    g.file.reset();
    g.map = {};
    g.again = 0;
    g.parts.clear();
    g.begun = false;
    g.readyAt = 0;                                                          // the next one is not shown either before all of it is there
    g.texturesOrdered = g.texturesDone = 0;
    g.joining = false;
    g.heldSince = 0;
}
void ClearCity() {
    if (!tell) return g.city->Clear();
    UbCityTimes t{};
    g.city->GetTimes(&t, FALSE);
    const double start = ub::Now();
    g.city->Clear();
    Log("city: Clear at %.7f took %.3f ms, joining %u, %u parts", start, (ub::Now() - start) * 1000, unsigned(t.joining), t.parts);
}
void Stop() {
    Leave();
    if (g.city) ClearCity();
    Drop();
    g.target.Release();
    g.scene = nullptr;
    g.serial = wishSerial.load(std::memory_order_relaxed) - 1;              // look again when it is switched on
}
void Refuse(const char* why, HRESULT hr) {
    Log("GlassReflections: all buildings not possible, %s %08lX. Using Mirror", why, (unsigned long)hr);
    Cancel(Progress::Refused);
    g.refusedMap = g.map;
    g.checked = g.serial;
    if (!g.map.s[0]) {                                                      // QueryInterface can fail before Follow
        g.checked = wishSerial.load(std::memory_order_acquire);
        AcquireSRWLockShared(&wishLock);
        if (wish) g.refusedMap = wish->map;
        ReleaseSRWLockShared(&wishLock);
    }
    Stop();
    g.refused = true;
}
bool Refused() {
    if (!g.refused) return false;
    const unsigned serial = wishSerial.load(std::memory_order_acquire);
    if (serial == g.checked) return true;
    g.checked = serial;
    AcquireSRWLockShared(&wishLock);
    const bool changed = wish && wish->map.s[0] && strcmp(wish->map.s, g.refusedMap.s);
    ReleaseSRWLockShared(&wishLock);
    if (changed) {
        g.refused = false;                                                 // streaming and a world disappearing do not count
        Cancel(Progress::Idle);
    }
    return !changed;
}
// No city for this map: Mirror stays on. soon: the tool is still at work, look again.
void Without(const char* why, bool soon) {
    const Name map = g.map;
    const bool had = g.begun;
    if (!g.again) Log("GlassReflections: no prepared city for %s%s, its file %s. Using Mirror", map.s, soon ? " yet" : "", why);
    Leave();
    if (had) ClearCity();
    g.map = map;                                                            // not asked again before the map changes
    g.again = soon ? ub::Now() + 1 : 0;
}

void Look() {                                                               // for the file of this map
    g.file = std::make_shared<File>();
    _snwprintf_s(g.file->path, _TRUNCATE, L"%ls\\%hs.pack", folder, g.map.s);
    Wake(g.file);
}
void Follow() {                                                             // the game thread has a new wish
    const unsigned serial = wishSerial.load(std::memory_order_acquire);
    if (serial == g.serial) return;
    g.serial = serial;
    AcquireSRWLockShared(&wishLock);
    const auto wished = wish;                                               // nothing is copied under the lock, that needs memory
    ReleaseSRWLockShared(&wishLock);
    if (!wished) return;
    const Wish& w = *wished;
    Prepare(w.map);
    g.scene = w.scene;
    if (strcmp(w.map.s, g.map.s)) {
        const bool had = g.begun;
        Leave();
        if (had) ClearCity();
        g.map = w.map;
        if (!w.map.s[0]) return;
        g.started = ub::Now();
        Look();
    }
    if (g.parts.empty()) return;                                            // filled when the file is open, see Open()
    for (auto& p : g.parts) p.wanted = p.drawn = false;
    for (auto& n : w.parts) {
        bool known = false;
        for (size_t i = 0; i < g.parts.size(); ++i) if (!strncmp(n.s, g.file->t.parts[i].name, sizeof n.s)) g.parts[i].wanted = known = true;
        if (tell && !known) Log("city: part %s is not in the file", n.s);
    }
    for (auto& n : w.drawn)
        for (size_t i = 0; i < g.parts.size(); ++i) if (!strncmp(n.s, g.file->t.parts[i].name, sizeof n.s)) g.parts[i].drawn = true;
}

bool Open() {                                                               // the file is there: textures and materials get their places
    auto& t = g.file->t;
    auto& h = *t.h;
    g.begun = true;
    g.again = 0;
    HRESULT hr = g.city->Begin(t.classes, h.classes, t.materials, h.materials, &h.environment);
    if (SUCCEEDED(hr)) {
        uint32_t all[UbCityStreamCount]{};
        for (uint32_t i = 0; i < h.parts; ++i) for (unsigned k = 0; k < UbCityStreamCount; ++k) all[k] += t.parts[i].counts[k];
        hr = g.city->Reserve(all);
    }
    if (FAILED(hr)) { Refuse("the renderer refused the city", hr); return false; }
    g.parts.assign(h.parts, {});
    --g.serial;                                                             // now it can be said which parts are wanted
    Follow();
    return true;
}

// All of a level part is there or on its way.
bool AllOrdered(PartState& p, const FilePart& q) {
    while (p.stream < UbCityStreamCount && p.element >= q.counts[p.stream]) { ++p.stream; p.element = 0; }
    return p.stream == UbCityStreamCount;
}
// The next piece nobody has ordered yet. Textures first: without them no part can be shown.
bool Order(Slot& s) {
    auto& f = g.file->t;
    auto& h = *f.h;
    s.done = 0;
    if (g.texturesOrdered < h.textures) {
        const FileTexture& t = f.textures[g.texturesOrdered];
        uint32_t n = 1, bytes = t.bytes;
        const uint32_t room = std::max(h.largest, kBlock);
        while (g.texturesOrdered + n < h.textures) {
            const FileTexture& u = f.textures[g.texturesOrdered + n];
            if (u.at < t.at || u.at + u.bytes - t.at > room) break;
            bytes = uint32_t(u.at + u.bytes - t.at);
            ++n;
        }
        s.texture = true;
        s.first = g.texturesOrdered;
        s.count = n;
        s.at = t.at;
        s.bytes = bytes;
        g.texturesOrdered += n;
        return true;
    }
    for (uint32_t i = 0; i < g.parts.size(); ++i) {
        PartState& p = g.parts[i];
        const FilePart& q = f.parts[i];
        if (!p.wanted || p.finished) continue;
        if (!p.id) {
            UbCityPart part{};
            memcpy(part.counts, q.counts, sizeof part.counts);
            part.top = q.top;
            part.chunkCount = q.chunks;
            part.chunks = f.chunks + q.firstChunk;
            memcpy(part.lo, q.lo, 12);
            memcpy(part.hi, q.hi, 12);
            const HRESULT hr = g.city->AddPart(&part, &p.id);
            if (FAILED(hr)) { Refuse("no room for a level part", hr); return false; }
            p.stream = p.element = p.open = 0;
        }
        if (AllOrdered(p, q)) continue;
        s.texture = false;
        s.part = i;
        s.stream = p.stream;
        s.first = p.element;
        s.count = std::min(q.counts[p.stream] - p.element, kBlock / kStride[p.stream]);
        s.at = q.at[p.stream] + uint64_t(p.element) * kStride[p.stream];
        s.bytes = s.count * kStride[p.stream];
        p.element += s.count;
        ++p.open;
        return true;
    }
    return false;
}

// Hands over what has been read. True: this block is through.
bool Give(Slot& s, double end) {
    auto& f = g.file->t;
    if (s.texture) {
        while (s.done < s.count) {
            const FileTexture& t = f.textures[s.first + s.done];
            const HRESULT hr = g.city->SetTexture(t.kind, t.layer, t.mip, s.data + (t.at - s.at), t.bytes);
            if (FAILED(hr)) { Refuse("a texture was refused", hr); return false; }
            ++s.done;
            ++g.texturesDone;
            if (ub::Now() > end) break;
        }
        return s.done == s.count;
    }
    PartState& p = g.parts[s.part];
    const uint32_t stride = kStride[s.stream], piece = 65536 / stride;
    while (s.done < s.count) {
        const uint32_t n = std::min(piece, s.count - s.done);
        const HRESULT hr = g.city->WritePart(p.id, s.stream, s.first + s.done, n, s.data + size_t(s.done) * stride);
        if (FAILED(hr)) { Refuse("a level part was refused", hr); return false; }
        s.done += n;
        if (ub::Now() > end) break;
    }
    if (s.done < s.count) return false;
    if (!--p.open && AllOrdered(p, f.parts[s.part])) {
        const HRESULT hr = g.city->FinishPart(p.id);
        if (FAILED(hr)) { Refuse("a level part was refused", hr); return false; }
        p.finished = true;
        g.joining = true;
        if (tell) Log("city: part %s there after %.3f s", f.parts[s.part].name, ub::Now() - g.started);
    }
    return true;
}

// Loads for a share of the time a picture takes, so that no picture comes late because of it, at any rate.
void Load(double now) {
    const double before = g.last ? std::min(now - g.last, .025) : .001, end = now + before * .12;
    g.last = now;
    if (!g.file && g.again && now > g.again) Look();
    if (prepared.load(std::memory_order_relaxed) && g.map.s[0] && (!g.file || g.file->opened > 0)) {  // every file is new now, also the one in use
        prepared = false;
        if (!g.file) Look();
        else if (g.file->Replaced()) {
            const Name map = g.map;
            if (g.begun) ClearCity();
            Leave();
            g.map = map;
            g.started = now;
            --g.serial;                                                     // the parts are looked up again
            Look();
        }
    }
    if (!g.file) return;
    if (!g.begun) {
        const int opened = g.file->opened.load(std::memory_order_acquire);
        if (opened < 0) Without(g.file->why, preparing.load(std::memory_order_relaxed));
        if (opened <= 0 || !Open() || !g.begun) return;
    }
    bool ordered = false;
    // in the order in which they were read, so that the places in a file and in a part grow
    for (auto& s : g.file->slots) {
        const int state = s.state.load(std::memory_order_acquire);
        if (state == Slot::Failed) return Without(g.file->why, false);      // the tool is through with this map
        if (state == Slot::Full && ub::Now() < end) {
            const bool through = Give(s, end);
            if (!g.file) return;                                            // refused
            if (through) s.state.store(Slot::Free, std::memory_order_relaxed);
        }
        if (s.state.load(std::memory_order_relaxed) == Slot::Free) {
            const bool more = Order(s);
            if (!g.file) return;
            if (more) { s.state.store(Slot::Ordered, std::memory_order_release); ordered = true; }
        }
    }
    if (ordered) Wake(g.file);
    // What the game has taken away goes a little later: after a restart the same parts come back at once.
    for (size_t i = 0; i < g.parts.size(); ++i) {
        PartState& p = g.parts[i];
        if (p.wanted) p.left = now;
        else if (p.id && !p.open && now - p.left > 2) {
            g.city->RemovePart(p.id);
            if (tell) Log("city: part %s away", g.file->t.parts[i].name);
            p = {};
        }
    }
}

bool Camera(const void* view, UbCityView& out) {
    const float* v = &At<float>(view, 0x50);                                // world to view, row vectors: x right, y up, z forward
    const float* p = &At<float>(view, 0x90);
    if (!(p[0] > 0 && p[5] > 0 && p[15] == 0 && p[11] == 1)) return false;
    out = {};
    for (int i = 0; i < 3; ++i) {
        out.eye[i] = At<float>(view, 0x1D0 + 4 * i);
        out.right[i] = v[4 * i] / p[0];
        out.up[i] = v[4 * i + 1] / p[5];
        out.forward[i] = v[4 * i + 2] - out.right[i] * p[8] - out.up[i] * p[9];
        if (!std::isfinite(out.eye[i] + out.right[i] + out.up[i] + out.forward[i])) return false;
    }
    return true;
}

void Draw(void* renderer, IDirect3DDevice9* d) {
    auto view = At<void*>(renderer, 0x44);
    if (!g.begun || g.texturesDone < g.file->t.h->textures || !g.scene || At<void*>(renderer, 0) != g.scene || At<int>(renderer, 0x48) != 1 || !view ||
        (At<unsigned>(renderer, 0x18) & 0x1000) == 0) return;               // without light nothing ends our glass
    const int w = At<int>(view, 0x3C), h = At<int>(view, 0x40);
    UbCityView v;
    if (w < 64 || h < 64 || !Camera(view, v)) return;
    // The scene can be drawn smaller than its surfaces (dynamic resolution): one target for all sizes
    const UINT tw = std::max(Global<UINT>(0x1FFCC1C), UINT(w)), th = std::max(Global<UINT>(0x1FFCC20), UINT(h));
    if (!g.target.Ensure(d, tw, th, D3DFMT_A16B16G16R16F)) return;
    v.raysHeight = lines ? std::min(UINT(lines), th) : (th + 1) / 2;
    v.raysWidth = (tw * v.raysHeight + th / 2) / th;
    v.fadeStart = fadeStart;
    v.fadeEnd = fadeEnd;
    v.pane[0] = UB_PANE_TILT;
    v.pane[1] = UB_PANE_BOW;
    v.pane[2] = UB_PANE_WAVE;
    v.pane[3] = 1.f / UB_PANE_CM;
    const HRESULT hr = g.city->Render(&v, g.target.tex);
    if (FAILED(hr)) return Refuse("the renderer could not draw it", hr);
    if (hr != D3D_OK) { ub::cityReady = false; return; }
    // The picture goes into every lit surface that reads a cube, by its place on the screen; only the city's own walls keep the glass behind them
    // out of it. A level part the game draws but the city does not have yet has no walls in the picture, and its doors and metal show the glass
    // of the city behind them like a portal. So no picture while such a part is on its way, or finished but not yet in the renderer's tree.
    uint32_t wanted = 0, there = 0, finished = 0;
    const char* missing = nullptr;
    for (size_t i = 0; i < g.parts.size(); ++i) {
        const PartState& p = g.parts[i];
        wanted += p.wanted, there += p.wanted && p.finished, finished += p.finished;
        if (p.drawn && !p.finished && !missing) missing = g.file->t.parts[i].name;
    }
    if (!missing && (g.joining || !g.readyAt)) {
        UbCityTimes t{};
        g.city->GetTimes(&t, FALSE);
        if (t.joining || t.parts < finished) missing = "(the renderer's tree)";
        else g.joining = false;
    }
    if (g.readyAt) {                                                        // said once it is over: how long the glass went without the city
        if (missing && !g.heldSince) g.heldSince = ub::Now(), g.heldFor = missing;
        if (!missing && g.heldSince) {
            Log("GlassReflections: no city in the glass for %.3f s, waiting for part %s", ub::Now() - g.heldSince, g.heldFor);
            g.heldSince = 0;
        }
    }
    if (missing) return;
    if (!g.readyAt) {                                                       // the first time not before everything is there that should be
        if (there < wanted) return;
        UbCityTimes t{};
        g.city->GetTimes(&t, FALSE);
        g.readyAt = ub::Now();
        Log("GlassReflections: all buildings of %s after %.2f s, %u parts, %ux%u rays, %.0f MiB video memory", g.map.s, g.readyAt - g.started, t.parts, v.raysWidth, v.raysHeight, t.videoMemory / 1048576.);
    }
    g.renderer = renderer;
}

// In front of the main view and of the pictures it asks for (ub::beforeCaptures). What has been read is handed over here. The picture itself comes in
// front of the base pass, behind the depth pass and its tests of what is hidden: the game waits for the answers of those tests in the next picture
// (waits.cpp), and with the rays in front of them they came too late in every second one. Long and short pictures took turns because of that.
void MainView(void* renderer) {
    g.renderer = nullptr;
    g.asked = nullptr;
    if (!wantedOn.load(std::memory_order_relaxed)) g.refused.store(false, std::memory_order_relaxed);
    auto d = Device();
    if (d && wantedOn.load(std::memory_order_relaxed) && !Refused()) try {     // the renderer asks for memory as well, in every call
        if (d != g.device || !g.city) {
            g.city = nullptr;
            Leave();
            g.device = d;
            g.serial = wishSerial.load(std::memory_order_relaxed) - 1;
            const HRESULT hr = d->QueryInterface(__uuidof(IUbCity), (void**)&g.city);
            if (FAILED(hr) || !g.city || g.city->GetVersion() != UbCityVersion) {
                if (SUCCEEDED(hr) && g.city) g.city->Release();
                g.city = nullptr;
                Refuse("this renderer has no city pass", hr);
            } else g.city->Release();                                       // it lives as long as the device, which must not live longer because of us
        }
        if (g.city) {
            Follow();
            Load(ub::Now());
            if (g.city && !g.refused) g.asked = renderer;
        }
    } catch (...) {
        if (g.city) Without("finds no memory", false);
        else Refuse("no memory", E_OUTOFMEMORY);                            // not asked again in every picture
    }
    else if (g.file || g.map.s[0]) Stop();
    if (tell && g.begun) {
        static double next;
        if (const double now = ub::Now(); now > next) {
            next = now + 2;
            UbCityTimes t{};
            g.city->GetTimes(&t);
            const auto& c = Seen();
            Log("city: card %.3f = %.3f + %.3f + %.3f ms, record %.4f, call %.4f, top %.0f ms%s, %u parts, %.0f MiB | programs %u of %u, full %u, failed %u, %.1f ms", t.whole, t.draw, t.rays, t.enlarge,
                t.record, t.call, t.joinMs, t.joining ? " (joining)" : "", t.parts, t.videoMemory / 1048576., c.glass, c.looked, c.full, c.failed, c.seconds * 1000);
        }
    }
}

void Before(void* renderer, unsigned) {
    if (renderer == ub::enlargedMirrorRenderer) return;
    if (g.asked && renderer == g.asked) {                                   // the world is drawn in two parts sometimes, the city is there for both
        g.asked = nullptr;
        try { Draw(renderer, g.device); } catch (...) { Without("finds no memory", false); }
    }
    if (!g.renderer || renderer != g.renderer) return;
    auto view = At<void*>(renderer, 0x44);
    const LONG x = At<int>(view, 0x34), y = At<int>(view, 0x38);
    const RECT r{ x, y, x + At<int>(view, 0x3C), y + At<int>(view, 0x40) };
    ub::cityShown = Begin(g.device, g.target.tex, r);
    if (ub::cityShown && !ub::cityReady.load(std::memory_order_relaxed)) ub::cityReady = true;
}
unsigned __fastcall Lights(void* renderer, void*, unsigned group, unsigned lit) {
    const unsigned result = ((unsigned(__thiscall*)(void*, unsigned, unsigned))0x103F540)(renderer, group, lit);
    if (group == 1 && ub::cityShown && renderer == g.renderer) {
        End();
        ub::cityShown = false;
        g.renderer = nullptr;
    }
    return result;
}

void Reset() {
    Drop();
    ub::cityReady = false;
    ub::cityShown = false;
    g.renderer = nullptr;
    g.asked = nullptr;
    g.target.Release();
}
bool installed;
void Apply(const char* value) {
    const bool on = !strcmp(value, "3");
    if (on != wantedOn.load()) Log("GlassReflections: all buildings %s", on ? "on" : "off");
    wantedOn = on && installed;
    if (wantedOn) {
        g.refused = false;
        if (!preparing && ub::Shared().cityProgress.load().phase != Progress::Ready) Cancel(Progress::Idle);
        wishSerial.fetch_add(1, std::memory_order_release);                // also reconsider after a successful Save
    } else {
        ub::cityReady = false;
        if (ub::Shared().cityProgress.load().phase != Progress::Ready) Cancel(Progress::Idle);
    }
}
bool Early() {
    if (!ub::CfgBool("Modules", "GraphicsEffects", true)) return false;
    installed = ub::RegisterBasePass({ Before, nullptr }) &&
        ub::PatchCall(0x00CE70FE, 0x0103F540, (void*)Lights, "city: end of the lights");
    if (installed) ub::beforeCaptures = MainView, ub::RegisterEffect({ nullptr, nullptr, nullptr, nullptr, Reset });
    return installed;
}
// CityFolder as the player wrote it: UTF-8 or the code page of Windows, from the folder of the DLL when it is not a full path. Some room stays for the
// names in it, and a whole drive is no folder for this. False: not possible, `folder` stays empty.
bool Place(const char* given) {
    using namespace ub::paths;
    Path text, full;
    if (!Wide(text, given) || !*text) return false;
    if (text[1] == L':' && text[2] != L'\\' && text[2] != L'/') return false;
    if (text[1] != L':' && text[0] != L'\\' && text[0] != L'/') {
        if (!Beside(full, ub::Self(), text)) return false;
    } else if (!Full(full, text)) return false;
    size_t n = wcslen(full);
    while (n && full[n-1] == L'\\') full[--n] = 0;
    if (n < 4 || n + 54 >= capacity || full[n-1] == L':') return false;
    for (const auto* p = full; *p;) {
        const size_t len = wcscspn(p, L"\\");
        if (len > 255) return false;
        p += len;
        if (*p) ++p;
    }
    memcpy(folder, full, (n + 1) * sizeof(wchar_t));
    return true;
}
void Ready() {
    char given[3 * ub::paths::capacity];
    ub::paths::Path base, local;
    folder[0] = 0;
    ub::CfgStr("Graphics", "CityFolder", "", given, sizeof given);
    if (given[0]) { if (!Place(given)) Log("GlassReflections: CityFolder %s is not possible. Give the full path of a folder, not of a whole drive", given); }
    else {
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, _countof(base));
        if (!n || n >= _countof(base) || _snwprintf_s(local, _TRUNCATE, L"%ls\\Unbound\\city", base) < 0 ||
            !ub::paths::Full(folder, local) || wcslen(folder) + 54 >= _countof(folder)) {
            folder[0] = 0;
            Log("GlassReflections: cannot locate the city cache, using Mirror");
        }
    }
    lines = std::max(0, ub::CfgInt("Graphics", "CityLines", 0));
    tell = ub::CfgInt("Harness", "CityTimes", 0);
    wantedOn = installed && ub::CfgInt("Graphics", "GlassReflections", 1) == 3;
    char saved[32];
    ub::Shared().citySaved = wantedOn.load() && ub::ReadSetting("Graphics", "GlassReflections", "", saved, sizeof saved) &&
        !strcmp(saved, "3");
    // The menu row is the one of glass_reflections.cpp; it tells both of us.
    ub::RegisterMenuSetting("Graphics", "CityMirrors", Apply);
}
} // namespace
UB_MODULE(cityMirrors, "CityMirrors", Early, Ready, nullptr, Tick);
