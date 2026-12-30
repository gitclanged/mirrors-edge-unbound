// link: user32.lib gdi32.lib shell32.lib
// Standalone speedrun splits tests. No game is started.
#include "../src/ui/splits.h"
#include "../src/ui/splits_file.h"
#include "../src/ui/livesplit.h"
#include "../src/ui/splits_panel.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace {
using namespace ub::splits;

int g_checks = 0;
void Check(bool ok, const char* label) {
    ++g_checks;
    if (!ok) {
        std::printf("FAILED: %s\n", label);
        std::exit(1);
    }
}

constexpr int64_t Sec(double s) { return static_cast<int64_t>(s * 1000000.0 + (s >= 0 ? 0.5 : -0.5)); }

void TestFormatting() {
    Check(Format(0) == "0.000", "format zero");
    Check(Format(-5000) == "0.000", "format negative clamped");
    Check(Format(83456000) == "1:23.456", "format 1:23.456");
    Check(Format(83456500) == "1:23.457", "format rounds half ms up");
    Check(Format(59999600) == "1:00.000", "format rollover 59.9996s -> 1:00.000");
    Check(Format(3599999600LL) == "1:00:00.000", "format rollover to 1 hour");
    Check(Format(3723456000LL) == "1:02:03.456", "format hours");

    Check(FormatDelta(0) == "+0.00", "delta zero");
    Check(FormatDelta(-1) == "+0.00", "delta -1 us never -0.00");
    Check(FormatDelta(-4999) == "+0.00", "delta -4.999 ms never -0.00");
    Check(FormatDelta(-5000) == "-0.01", "delta -5.000 ms rounds to -0.01");
    Check(FormatDelta(420000) == "+0.42", "delta +0.42");
    Check(FormatDelta(-1070000) == "-1.07", "delta -1.07");
    Check(FormatDelta(59996000) == "+1:00.00", "delta rollover to 1 minute");
    Check(FormatDelta(-3723450000LL) == "-1:02:03.45", "delta negative hours");
}

void TestDiscoveryAndRules() {
    Route route;
    route.key = "chapter 3";
    route.title = "Chapter 3 - Heat";

    Tracker tr(route);
    tr.Configure(kModeEveryFrame, "1.0.0", "ExactClock=1", "2026-12-29");

    // Attempt 1: discover checkpoints, pause for loading, ignore repeated/out-of-order and death.
    tr.Start(1000000);
    Check(tr.IsRunning() && route.attempts == 1, "started first attempt");
    Check(tr.Split(0, "Plaza", 11000000), "discover split 0");
    Check(!tr.Split(0, "Plaza", 12000000), "repeated split ignored in discovery");
    tr.OnDeath();
    Check(tr.IsRunning() && tr.CurrentSegment() == 1, "death does not reset");

    tr.PauseLoading(15000000);
    Check(tr.IsLoading(), "paused for loading");
    tr.PauseLoading(16000000); // second pause ignored
    tr.ResumeLoading(18000000); // 3s of loading
    Check(!tr.IsLoading(), "resumed from loading");

    Check(tr.Split(1, "Cranes", 28000000), "discover split 1");
    Check(!tr.Split(0, "Plaza", 29000000), "out of order split ignored in discovery");
    Check(tr.Finish(43000000, "Finish"), "finish seals discovered route");
    Check(tr.IsRouteSealed() && route.segments.size() == 3, "three segments discovered");
    Check(route.runs.size() == 1 && route.runs[0].finished, "first finished run stored");
    // Real times: 10s, 27s, 42s. Game times (3s load removed after split 0): 10s, 24s, 39s.
    Check(route.runs[0].times[0].us == Sec(10) && route.runs[0].times[0].gameUs == Sec(10), "split 0 times");
    Check(route.runs[0].times[1].us == Sec(27) && route.runs[0].times[1].gameUs == Sec(24), "split 1 load removed");
    Check(route.runs[0].times[2].us == Sec(42) && route.runs[0].times[2].gameUs == Sec(39), "finish load removed");

    // Attempt 2: skip middle checkpoint (Cranes). Fast finish (36s), so it becomes new PB,
    // but skipped segment 1 has no time and segment 2 after skip is NOT a single segment!
    tr.Start(Sec(100));
    Check(tr.Split(0, "Plaza", Sec(109)), "run 2 split 0 (9s, gold)");
    Check(!tr.Split(0, "Plaza", Sec(109.5)), "repeated split ignored");
    Check(tr.Finish(Sec(136)), "run 2 finish skipping segment 1");
    Check(route.runs.size() == 2, "two runs stored");
    const Run& r2 = route.runs[1];
    Check(r2.times[0].reached && !r2.times[1].reached && r2.times[2].reached, "middle split marked skipped");
    Check(!SingleSegmentUs(r2.times, 1).has_value(), "skipped segment has no duration");
    Check(!SingleSegmentUs(r2.times, 2).has_value(), "segment after skip has no single duration");

    const Run* pb = Best(route, kModeEveryFrame);
    Check(pb == &route.runs[1], "skipped-checkpoint faster finish is still PB");
    auto bestSegs = BestSegments(route, kModeEveryFrame);
    // Run 1 segments (game): 10s, 14s, 15s. Run 2 valid single segments: seg 0 = 9s; seg 1 & 2 invalid!
    // Even though run 2 reached Finish in 36 - 9 = 27s for (seg1+seg2), seg 2 best stays 15s from run 1!
    Check(bestSegs[0] == Sec(9), "best seg 0 from run 2");
    Check(bestSegs[1] == Sec(14), "best seg 1 from run 1, skip excluded");
    Check(bestSegs[2] == Sec(15), "best seg 2 from run 1, post-skip excluded");
    Check(SumOfBest(route, kModeEveryFrame) == Sec(38), "sum of best 9 + 14 + 15 = 38s");

    // Attempt 3: faster full run without skips (11s, 24s, 37s -> segs 11, 13, 13), reset test after.
    // Wait: 37s is slower than 36s PB, let's make it 35s (11s, 23s, 35s -> segs 11, 12, 12) so PB has all splits!
    tr.Start(Sec(200));
    Check(tr.Split(1, "Cranes", Sec(222)), "skip seg 0 directly to seg 1");
    Check(!tr.Split(0, "Plaza", Sec(223)), "out of order seg 0 after seg 1 ignored");
    tr.Reset(); // unfinished run with seg 0 skipped and seg 1 at 22s -> neither seg 0 nor seg 1 is single!
    Check(route.runs.size() == 3 && !route.runs[2].finished, "unfinished run stored on reset");
    bestSegs = BestSegments(route, kModeEveryFrame);
    Check(bestSegs[1] == Sec(14), "seg 1 after skipped seg 0 did not pollute best segments");

    // Attempt 4: clean PB (10.5s, 23.0s, 35.0s -> segs 10.5, 12.5, 12.0).
    tr.Start(Sec(300));
    Check(tr.Split(0, "Plaza", Sec(310.5)), "run 4 seg 0");
    Check(tr.Split(1, "Cranes", Sec(323.0)), "run 4 seg 1 (12.5s gold)");
    Check(tr.Finish(Sec(335.0)), "run 4 finish (12.0s gold, 35.0s PB)");
    pb = Best(route, kModeEveryFrame);
    Check(pb == &route.runs.back(), "run 4 is new PB");
    // Best segs now: 9.0s (run 2), 12.5s (run 4), 12.0s (run 4) -> SoB = 33.5s.
    Check(SumOfBest(route, kModeEveryFrame) == Sec(33.5), "updated sum of best");
    // Possible save on PB (segs 10.5, 12.5, 12.0 vs best 9.0, 12.5, 12.0): seg 0 = 1.5s, seg 1 = 0, seg 2 = 0.
    Check(PossibleSave(route, kModeEveryFrame, 0) == Sec(1.5), "possible time save on seg 0");
    Check(PossibleSave(route, kModeEveryFrame, 1) == 0, "zero possible save on gold seg 1");

    // Attempt 5: live delta & split delta while running.
    tr.Start(Sec(400));
    tr.Now(Sec(408.5)); // 8.5s < bestSeg[0] (9.0s) and < pb[0] (10.5s) -> no live delta yet
    Check(!Delta(route, kModeEveryFrame, tr.CurrentRun().times, 0, tr.Elapsed()).has_value(),
          "no live delta while ahead of best segment");
    tr.Now(Sec(409.5)); // 9.5s > bestSeg[0] (9.0s) -> live delta vs PB (9.5 - 10.5 = -1.0s)
    auto live = Delta(route, kModeEveryFrame, tr.CurrentRun().times, 0, tr.Elapsed());
    Check(live.has_value() && *live == -Sec(1.0), "live delta appears once slower than best segment");
    tr.Split(0, "Plaza", Sec(411.0)); // +0.5s behind PB
    auto splitD = Delta(route, kModeEveryFrame, tr.CurrentRun().times, 0);
    Check(splitD.has_value() && *splitD == Sec(0.5), "split delta +0.5s");
    tr.Reset();

    // Mode separation: "62" never compares against "every frame".
    Check(Best(route, kMode62) == nullptr, "no PB in 62 mode yet");
    Check(!SumOfBest(route, kMode62).has_value(), "no SoB in 62 mode yet");
    tr.SetMode(kMode62);
    tr.Start(Sec(500));
    tr.Split(0, "Plaza", Sec(512));
    tr.Split(1, "Cranes", Sec(526));
    tr.Finish(Sec(540));
    Check(Best(route, kMode62)->times[2].gameUs == Sec(40), "62 mode has own 40s PB");
    Check(Best(route, kModeEveryFrame)->times[2].gameUs == Sec(35), "every frame PB unchanged at 35s");

    // Cap at 50 runs.
    for (int i = 0; i < 60; ++i) {
        tr.Start(Sec(1000 + i * 100));
        tr.Split(0, "Plaza", Sec(1015 + i * 100));
        tr.Split(1, "Cranes", Sec(1030 + i * 100));
        tr.Finish(Sec(1045 + i * 100));
    }
    Check(route.runs.size() >= kMaxRuns && route.runs.size() <= kMaxRuns + 16, "route history bounded");
}

void TestRepair1Trimming() {
    namespace fs = std::filesystem;
    const fs::path file = fs::path("build") / "tests" / "splits_tmp" / "trim_test.splits";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);

    Route route;
    route.key = "chapter 1";
    route.title = "Chapter 1";
    route.segments = {"Roof", "Office", "Elevator", "Finish"};
    route.complete = true;

    // One great finished PB (10s, 20s, 30s, 40s), plus an unfinished gold on seg 2 (8s on Elevator),
    // plus a run with best RealTime PB (e.g. 0s load vs 5s load).
    Tracker tr(route);
    tr.Configure(kModeEveryFrame, "1.0.0", "", "2026-12-29");
    tr.Start(0);
    tr.PauseLoading(Sec(1));
    tr.ResumeLoading(Sec(6)); // 5s load -> real=45s, game=40s
    tr.Split(0, "Roof", Sec(15));      // real 15, game 10
    tr.Split(1, "Office", Sec(25));    // real 25, game 20
    tr.Split(2, "Elevator", Sec(35));  // real 35, game 30
    tr.Finish(Sec(45));                // real 45, game 40

    // Real-time PB run (no loading: real=42s < 45s, game=42s > 40s)
    tr.Start(0);
    tr.Split(0, "Roof", Sec(10.5));
    tr.Split(1, "Office", Sec(21.0));
    tr.Split(2, "Elevator", Sec(31.5));
    tr.Finish(Sec(42.0));

    // Unfinished run holding gold on segment 1 (Office: 9.0s)
    tr.Start(0);
    tr.Split(0, "Roof", Sec(12.0));
    tr.Split(1, "Office", Sec(21.0)); // 21 - 12 = 9.0s gold!
    tr.Reset();

    // 500 bad resets in the same mode, plus 80 resets in 62 mode after one good 62 run.
    tr.SetMode(kMode62);
    tr.Start(0);
    tr.Split(0, "Roof", Sec(11));
    tr.Split(1, "Office", Sec(22));
    tr.Split(2, "Elevator", Sec(33));
    tr.Finish(Sec(44));

    tr.SetMode(kModeEveryFrame);
    for (int i = 0; i < 500; ++i) {
        tr.Start(0);
        tr.Split(0, "Roof", Sec(20 + (i % 10)));
        tr.Reset();
    }

    Check(Best(route, kModeEveryFrame, Clock::Game) != nullptr &&
          Best(route, kModeEveryFrame, Clock::Game)->times[3].gameUs == Sec(40), "game PB survives 500 resets");
    Check(Best(route, kModeEveryFrame, Clock::Real) != nullptr &&
          Best(route, kModeEveryFrame, Clock::Real)->times[3].us == Sec(42), "real PB survives 500 resets");
    Check(Best(route, kMode62, Clock::Game) != nullptr &&
          Best(route, kMode62, Clock::Game)->times[3].gameUs == Sec(44), "62 mode PB survives 500 resets");
    auto bs = BestSegments(route, kModeEveryFrame, Clock::Game);
    Check(bs[0] == Sec(10) && bs[1] == Sec(9) && bs[2] == Sec(10) && bs[3] == Sec(10),
          "best segments survive 500 resets");
    Check(SumOfBest(route, kModeEveryFrame, Clock::Game) == Sec(39), "SoB survives 500 resets");

    std::string err;
    Check(SaveRouteFile(file, route, kModeEveryFrame, &err), "save trimmed route");
    Check(fs::file_size(file, ec) < 16384, "saved file stays small");

    Route loaded;
    Check(LoadRouteFile(file, loaded, nullptr, &err), "load trimmed route");
    Check(loaded.runs.size() <= kMaxRuns, "loaded file kept at most 50 runs for mode");
    Check(Best(loaded, kModeEveryFrame, Clock::Game)->times[3].gameUs == Sec(40), "loaded game PB unchanged");
    Check(Best(loaded, kModeEveryFrame, Clock::Real)->times[3].us == Sec(42), "loaded real PB unchanged");
    Check(SumOfBest(loaded, kModeEveryFrame, Clock::Game) == Sec(39), "loaded SoB unchanged");
}

void TestRepair2HalfLearnedRoute() {
    namespace fs = std::filesystem;
    const fs::path file = fs::path("build") / "tests" / "splits_tmp" / "half_learned.splits";
    std::error_code ec;
    fs::remove(file, ec);

    // Session 1: learn two checkpoints then quit/reset before finishing, save to file.
    {
        Route s1;
        s1.key = "chapter 2";
        s1.title = "Chapter 2";
        Tracker tr1(s1);
        tr1.Configure(kModeEveryFrame, "1.0.0", "", "2026-12-29");
        tr1.Start(0);
        Check(tr1.Split(0, "Storm Drain", Sec(10)), "s1 split 0");
        Check(tr1.Split(1, "Sluice Gate", Sec(22)), "s1 split 1");
        tr1.Reset(); // ended halfway
        std::string err;
        Check(SaveRouteFile(file, s1, kModeEveryFrame, &err), "save half-learned route");
    }

    // Session 2: load half-learned file; must continue learning CP3 and Finish without overwriting Sluice Gate!
    {
        Route s2;
        std::string err;
        Check(LoadRouteFile(file, s2, nullptr, &err), "load half-learned route");
        Check(s2.segments.size() == 2, "two segments loaded in session 2");

        Tracker tr2(s2);
        tr2.Configure(kModeEveryFrame, "1.0.0", "", "2026-12-29");
        tr2.Start(0);
        Check(tr2.Split(0, "Storm Drain", Sec(9.5)), "s2 split 0");
        Check(tr2.Split(1, "Sluice Gate", Sec(21.0)), "s2 split 1");
        Check(tr2.Split(2, "Pump Hall", Sec(33.0)), "s2 continues learning split 2");
        Check(tr2.Finish(Sec(45.0), "Finish"), "s2 finish completes route");
        Check(s2.segments.size() == 4 && s2.segments[1] == "Sluice Gate" &&
              s2.segments[2] == "Pump Hall" && s2.segments[3] == "Finish",
              "last known checkpoint not overwritten by finish");
        Check(SaveRouteFile(file, s2, kModeEveryFrame, &err), "save completed route");
    }

    // Session 3: load completed file; a new checkpoint name between known ones is ignored safely.
    {
        Route s3;
        std::string err;
        Check(LoadRouteFile(file, s3, nullptr, &err), "load completed route in session 3");
        Tracker tr3(s3);
        tr3.Configure(kModeEveryFrame, "1.0.0", "", "2026-12-29");
        tr3.Start(0);
        Check(tr3.Split(0, "Storm Drain", Sec(10.0)), "s3 split 0");
        Check(!tr3.Split(1, "Hidden Alcove", Sec(15.0)), "unknown intermediate checkpoint ignored");
        Check(!tr3.Split(-1, "Hidden Alcove", Sec(16.0)), "unknown named checkpoint ignored");
        Check(tr3.CurrentSegment() == 1 && s3.segments.size() == 4, "cursor and segments unchanged");
        Check(tr3.Split(2, "Sluice Gate", Sec(21.5)), "next known checkpoint matches by name");
        Check(tr3.Split(3, "Pump Hall", Sec(34.0)), "pump hall matches");
        Check(tr3.Finish(Sec(46.0), "Finish"), "s3 finish");
    }

    // Old files without a "complete" line: complete iff at least one finished run exists.
    {
        Route legacyIncomplete, legacyComplete;
        std::string err;
        const char* oldHalf = "unbound-splits 1\nkey\tk\ntitle\tt\nmode\tevery frame\nattempts\t1\n"
                              "segment\tA\nrun\t0\td\tv\ts\t1000000:1000000\n";
        const char* oldFull = "unbound-splits 1\nkey\tk\ntitle\tt\nmode\tevery frame\nattempts\t1\n"
                              "segment\tA\nrun\t1\td\tv\ts\t1000000:1000000\n";
        Check(ParseRouteText(oldHalf, legacyIncomplete, nullptr, &err) && !legacyIncomplete.complete,
              "legacy file without finished run is incomplete");
        Check(ParseRouteText(oldFull, legacyComplete, nullptr, &err) && legacyComplete.complete,
              "legacy file with finished run is complete");
    }
}

void TestRepair3LockedFile() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path("build") / "tests" / "splits_tmp";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path file = dir / "locked_route.splits";
    fs::remove(file, ec);
    fs::remove(dir / "locked_route.splits.bad", ec);
    fs::remove(dir / "locked_route.splits.pending", ec);

    Route initial;
    initial.key = "chapter 4";
    initial.title = "Chapter 4";
    initial.segments = {"Subway", "Finish"};
    initial.complete = true;
    initial.attempts = 3;
    initial.AddRun(Run{"2026-12-29", kModeEveryFrame, "1.0.0", "", true,
                       {{true, Sec(12), Sec(12)}, {true, Sec(25), Sec(25)}}});
    std::string err;
    Check(SaveRouteFile(file, initial, kModeEveryFrame, &err), "write initial file before lock");

    // Open without sharing (dwShareMode = 0) to simulate another process locking the file.
    HANDLE lockHandle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(lockHandle != INVALID_HANDLE_VALUE, "locked file exclusively");

    // 1) Load while locked: must NOT create .bad, must report LoadStatus::Locked, and empty save refused.
    Route failedLoad;
    LoadStatus st = LoadStatus::Ok;
    err.clear();
    Check(!LoadRouteFile(file, failedLoad, nullptr, &err, &st), "load fails while locked");
    Check(st == LoadStatus::Locked, "load status is LoadStatus::Locked");
    Check(!fs::exists(dir / "locked_route.splits.bad"), "locked file is NOT moved to .bad on load");
    Check(err.find("lock") != std::string::npos || err.find("Lock") != std::string::npos,
          "load error reports that file is locked");
    Check(!SaveRouteFile(file, failedLoad, kModeEveryFrame, &err),
          "empty history refused over existing file");

    // 2) Writer retries 5 times over ~2 s while locked, then writes .pending beside it (never .bad).
    Route updated = initial;
    updated.attempts = 9;
    updated.AddRun(Run{"2026-12-29", kModeEveryFrame, "1.0.0", "", true,
                       {{true, Sec(11), Sec(11)}, {true, Sec(23), Sec(23)}}});
    {
        auto t0 = std::chrono::steady_clock::now();
        AsyncRouteWriter writer;
        writer.Enqueue(file, updated, kModeEveryFrame);
        writer.Flush();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        Check(ms >= 1500, "writer retried across ~2 seconds before falling back to .pending");
        writer.Stop();
    }
    Check(!fs::exists(dir / "locked_route.splits.bad"), "locked file is NOT moved to .bad by writer");
    Check(fs::exists(dir / "locked_route.splits.pending"), "writer saved new content to .pending");

    // Release the lock; next start (LoadRouteFile) must adopt .pending and promote it!
    CloseHandle(lockHandle);

    Route nextStart;
    Check(LoadRouteFile(file, nextStart, nullptr, &err), "next start loads from .pending");
    Check(nextStart.attempts == 9 && Best(nextStart, kModeEveryFrame)->times[1].gameUs == Sec(23),
          "next start adopted updated PB and attempts from .pending");
    Check(!fs::exists(dir / "locked_route.splits.pending"), ".pending promoted and cleaned up");
}

void TestRepair4BoundedStop() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path("build") / "tests" / "splits_tmp";
    const fs::path file = dir / "stop_bound.splits";
    std::error_code ec;
    fs::create_directories(dir, ec);

    Route r;
    r.key = "stop";
    r.title = "Stop";
    r.segments = {"Finish"};
    r.complete = true;
    r.attempts = 1;
    std::string err;
    Check(SaveRouteFile(file, r, kModeEveryFrame, &err), "seed stop test file");

    // Lock the file so AsyncRouteWriter enters its 2-second retry loop, then verify Stop(500)
    // returns well under 500 ms instead of waiting 2 s or forever, and destructor neither locks nor waits.
    HANDLE lockH = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Check(lockH != INVALID_HANDLE_VALUE, "lock file for Stop(500) test");
    {
        AsyncRouteWriter writer;
        r.attempts = 2;
        writer.Enqueue(file, r, kModeEveryFrame);
        Sleep(50); // let worker enter retry wait
        auto t0 = std::chrono::steady_clock::now();
        bool clean = writer.Stop(500);
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        Check(clean && elapsedMs <= 500, "AsyncRouteWriter::Stop(500) finishes within 500 ms");
    }
    CloseHandle(lockH);

    // LiveSplitClient::Stop(200) against a pipe server with tiny 0-byte buffer that never reads.
    wchar_t stalledPipe[128];
    swprintf_s(stalledPipe, L"\\\\.\\pipe\\UnboundStalledPipe_%lu", GetCurrentProcessId());
    HANDLE server = CreateNamedPipeW(stalledPipe, PIPE_ACCESS_INBOUND,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,
                                     1, 0, 0, 100, nullptr);
    Check(server != INVALID_HANDLE_VALUE, "create non-reading pipe server");
    {
        LiveSplitClient client(stalledPipe);
        client.StartTimer();
        for (int i = 0; i < 40; ++i) client.SetGameTime(i * 10000);
        Sleep(30);
        auto t0 = std::chrono::steady_clock::now();
        client.Stop(200);
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        Check(elapsedMs < 350, "LiveSplitClient::Stop(200) bounded within limit");
    }
    CloseHandle(server);
}

void TestRepair5SpscNoLostCommands() {
    wchar_t pipeName[128];
    swprintf_s(pipeName, L"\\\\.\\pipe\\UnboundSpscTest_%lu", GetCurrentProcessId());

    HANDLE server = CreateNamedPipeW(pipeName, PIPE_ACCESS_INBOUND,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                     1, 8192, 8192, 1000, nullptr);
    Check(server != INVALID_HANDLE_VALUE, "create SPSC test pipe server");

    std::atomic<bool> startReading{false};
    std::string received;
    std::thread reader([&]() {
        if (ConnectNamedPipe(server, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            while (!startReading.load(std::memory_order_acquire)) Sleep(1);
            char buf[512];
            DWORD n = 0;
            while (ReadFile(server, buf, sizeof buf, &n, nullptr) && n > 0) {
                received.append(buf, n);
            }
        }
    });

    {
        LiveSplitClient client(pipeName);
        Check(client.StartTimer(), "SPSC enqueue StartTimer");
        // Flood SetGameTime before consumer drains the ring: SPSC ring drops excess SetGameTime
        // while reserving capacity so Split, Reset and StartTimer are never dropped.
        int droppedSetGameTime = 0;
        for (int i = 0; i < 200; ++i) {
            if (!client.SetGameTime(1000000 + i * 1000)) ++droppedSetGameTime;
        }
        Check(droppedSetGameTime > 0, "full SPSC queue drops excess setgametime");
        Check(client.Split(), "full queue never drops split 1");
        Check(client.SkipSplit(), "full queue never drops skipsplit");
        Check(client.Reset(), "full queue never drops reset");
        Check(client.StartTimer(), "full queue never drops starttimer");
        Check(client.InitGameTime(), "full queue never drops initgametime");
        Check(client.Split(), "full queue never drops split 2");

        startReading.store(true, std::memory_order_release);
        client.FlushForTest(2000);
        client.Stop(200);
    }

    startReading.store(true, std::memory_order_release);
    reader.join();
    CloseHandle(server);

    // Count exact full lines in received stream: 2 starttimer, 2 split, 1 skipsplit, 1 reset, 1 initgametime.
    auto countLine = [&](std::string_view exactLine) {
        int c = 0;
        size_t start = 0;
        while (start < received.size()) {
            size_t end = received.find("\r\n", start);
            if (end == std::string::npos) break;
            if (std::string_view(received).substr(start, end - start) == exactLine) ++c;
            start = end + 2;
        }
        return c;
    };
    Check(countLine("starttimer") == 2, "both starttimer commands delivered");
    Check(countLine("split") == 2, "both split commands delivered");
    Check(countLine("skipsplit") == 1, "skipsplit delivered");
    Check(countLine("reset") == 1, "reset delivered");
    Check(countLine("initgametime") == 1, "initgametime delivered");
}

void TestFilesAndLss() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path("build") / "tests" / "splits_tmp";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    Route orig;
    orig.key = "trial TT_EdgeA01\t&\n\"special\"";
    orig.title = "Playground <One> & 'Two' \\\t\nUTF-8 \xC3\xA9";
    orig.attempts = 17;
    orig.segments = {"Start\tRoof", "Zip & <Drop>", "Finish \"Line\""};

    Run r1{"2026-12-29", kModeEveryFrame, "1.0.0", "ExactClock=1\tFOV=90", true,
           {{true, Sec(10.5), Sec(10.5)}, {false, 0, 0}, {true, Sec(35.25), Sec(33.25)}}};
    Run r2{"2026-12-29", kModeEveryFrame, "1.0.0", "ExactClock=1\tFOV=90", false,
           {{true, Sec(9.8), Sec(9.8)}, {true, Sec(21.1), Sec(20.1)}, {false, 0, 0}}};
    Run rOther{"2026-12-29", kMode62, "1.0.0", "EngineRate=62", true,
               {{true, Sec(8), Sec(8)}, {true, Sec(16), Sec(16)}, {true, Sec(24), Sec(24)}}};
    orig.AddRun(r1);
    orig.AddRun(r2);
    orig.AddRun(rOther);

    const fs::path file = RouteFilePath(dir, orig.key, kModeEveryFrame);
    std::string err;
    Check(SaveRouteFile(file, orig, kModeEveryFrame, &err), "save route plain text");

    Route loaded;
    std::string loadedMode;
    Check(LoadRouteFile(file, loaded, &loadedMode, &err), "load route plain text");
    Check(loadedMode == kModeEveryFrame, "loaded mode matches");
    Check(loaded.key == orig.key && loaded.title == orig.title && loaded.attempts == 17, "metadata round trip");
    Check(loaded.segments == orig.segments, "special-char segment names round trip");
    Check(loaded.runs.size() == 2 && loaded.runs[0] == r1 && loaded.runs[1] == r2, "mode-filtered runs round trip");

    // Async writer on low-priority thread.
    {
        AsyncRouteWriter writer;
        orig.attempts = 42;
        writer.Enqueue(file, orig, kModeEveryFrame);
        orig.attempts = 43; // coalesced update
        writer.Enqueue(file, orig, kModeEveryFrame);
        writer.Flush();
        writer.Stop();
    }
    Route asyncLoaded;
    Check(LoadRouteFile(file, asyncLoaded, nullptr, &err) && asyncLoaded.attempts == 43, "async writer flushed");

    // 0-byte and damaged files: kept beside as .bad (and .bad.1, never overwriting .bad silently).
    const fs::path badTarget = dir / "damaged.splits";
    { std::ofstream f(badTarget, std::ios::binary); } // 0 bytes
    Route dummy;
    Check(!LoadRouteFile(badTarget, dummy, nullptr, &err) && !err.empty(), "0-byte file rejected");
    Check(fs::exists(dir / "damaged.splits.bad"), "0-byte file preserved as .bad");

    { std::ofstream f(badTarget, std::ios::binary); f << "corrupted garbage\n"; }
    Check(SaveRouteFile(badTarget, orig, kModeEveryFrame, &err), "save succeeds after preserving second bad file");
    Check(fs::exists(dir / "damaged.splits.bad") && fs::exists(dir / "damaged.splits.bad.1"),
          "existing .bad never overwritten silently");
    std::string firstBad;
    {
        std::ifstream f(dir / "damaged.splits.bad", std::ios::binary);
        firstBad.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }
    Check(firstBad.empty(), "first .bad still holds original 0-byte file");

    // Huge / negative numbers in text format rejected safely.
    std::string hugeText = "unbound-splits 1\nkey\tk\ntitle\tt\nmode\t62\nattempts\t99999999999999999999999\n";
    Check(!ParseRouteText(hugeText, dummy, nullptr, &err), "huge attempts rejected");
    std::string hugeTime = "unbound-splits 1\nkey\tk\ntitle\tt\nmode\t62\nattempts\t1\nsegment\tA\n"
                           "run\t1\td\tv\ts\t9999999999999999999999:100\n";
    Check(!ParseRouteText(hugeTime, dummy, nullptr, &err), "huge microsecond time rejected");

    // LiveSplit .lss round trip (including XML escaping, skipped PB split, and faster BestSegmentTime).
    const std::string xml = ExportLss(orig, kModeEveryFrame);
    Route lssRoute;
    lssRoute.key = orig.key;
    Check(ImportLss(xml, lssRoute, kModeEveryFrame, &err), "import exported LSS");
    Check(lssRoute.complete, "LSS import marks route complete");
    Check(lssRoute.title == orig.title && lssRoute.attempts == 43, "LSS title and attempts round trip");
    Check(lssRoute.segments == orig.segments, "LSS escaped segment names round trip");
    const Run* lssPb = Best(lssRoute, kModeEveryFrame);
    Check(lssPb != nullptr && lssPb->times[0].reached && !lssPb->times[1].reached && lssPb->times[2].reached,
          "LSS PB with skipped middle split preserved");
    Check(lssPb->times[2].gameUs == Sec(33.25) && lssPb->times[2].us == Sec(35.25), "LSS PB real & game times");
    auto lssBest = BestSegments(lssRoute, kModeEveryFrame);
    Check(lssBest[0] == Sec(9.8) && lssBest[1] == Sec(10.3), "LSS gold segments preserved across PB skip");

    // Unknown elements, comments, CDATA, numeric entities and days.HH:MM:SS tolerated.
    const char* extraXml =
        "<?xml version='1.0'?><!-- comment --><Run version='1.8.0'><Unknown><Deep a='1'/></Unknown>"
        "<GameName><![CDATA[Mirror's Edge]]></GameName><CategoryName>Any&#37;</CategoryName>"
        "<AttemptCount>5</AttemptCount><Segments><Segment><Name>A &amp; B</Name>"
        "<Icon>ignored</Icon><SplitTimes><SplitTime name='Other'><RealTime>00:00:01.000</RealTime></SplitTime>"
        "<SplitTime name='Personal Best'><RealTime>1.02:03:04.5000000</RealTime><GameTime>00:01:02.125</GameTime></SplitTime>"
        "</SplitTimes><BestSegmentTime><GameTime>00:01:00.000</GameTime></BestSegmentTime></Segment></Segments></Run>";
    Route extraRoute;
    Check(ImportLss(extraXml, extraRoute, kMode62, &err), "tolerant LSS with unknown tags, CDATA, days");
    Check(extraRoute.title == "Any%" && extraRoute.segments.size() == 1 && extraRoute.segments[0] == "A & B",
          "CDATA and numeric entity decoded");
    Check(Best(extraRoute, kMode62)->times[0].gameUs == Sec(62.125), "LSS game time parsed");

    // Hostile .lss inputs: empty, >4 MB, depth >32, >4096 segments, DTD entity bomb, mismatched tags, bad time.
    Check(!ImportLss("", dummy, kModeEveryFrame, &err), "hostile empty LSS");
    std::string over4Mb(kMaxFileBytes + 10, ' ');
    Check(!ImportLss(over4Mb, dummy, kModeEveryFrame, &err), "hostile >4 MB LSS");

    std::string deepXml = "<Run>";
    for (int i = 0; i < 35; ++i) deepXml += "<a>";
    for (int i = 0; i < 35; ++i) deepXml += "</a>";
    deepXml += "</Run>";
    Check(!ImportLss(deepXml, dummy, kModeEveryFrame, &err), "hostile depth >32 LSS");

    std::string manySegs = "<Run><Segments>";
    for (int i = 0; i < 4100; ++i) manySegs += "<Segment/>";
    manySegs += "</Segments></Run>";
    Check(!ImportLss(manySegs, dummy, kModeEveryFrame, &err), "hostile >4096 segments LSS");

    Check(!ImportLss("<!DOCTYPE lolz [<!ENTITY lol \"lol\">]><Run/>", dummy, kModeEveryFrame, &err),
          "hostile DTD entity bomb rejected");
    Check(!ImportLss("<Run><Segments></Run>", dummy, kModeEveryFrame, &err), "hostile mismatched closing tag");
    Check(!ImportLss("<Run><!-- unclosed", dummy, kModeEveryFrame, &err), "hostile unclosed comment");
    Check(!ImportLss("<Run><Segments><Segment><BestSegmentTime><GameTime>-00:01:00</GameTime>"
                     "</BestSegmentTime></Segment></Segments></Run>", dummy, kModeEveryFrame, &err),
          "hostile negative time in LSS");
}

void TestImportedClocksAndXml() {
    const auto mode = kModeEveryFrame;
    const char* sparse =
        "<Run><Segments><Segment><Name>\r\n  First \t</Name></Segment>"
        "<Segment><Name>Second</Name><BestSegmentTime><RealTime>3000.00:00:00</RealTime>"
        "</BestSegmentTime></Segment><Segment><Name>Last</Name>"
        "<SplitTimes><SplitTime name='Personal Best'><RealTime>3650.00:00:00.9999995</RealTime>"
        "</SplitTime></SplitTimes><BestSegmentTime><RealTime>3000.00:00:00</RealTime>"
        "</BestSegmentTime></Segment></Segments></Run>";
    Route input, restored;
    Check(ImportLss(sparse, input, mode), "import sparse, real-only history");
    Check(input.segments[0] == "First", "trim XML indentation from segment names");
    const auto checkSparse = [&](const Route& route) {
        const auto best = BestSegments(route, mode, Clock::Real);
        Check(!best[0] && !SumOfBest(best), "later gold cannot invent a first segment");
        Check(best[1] == Sec(3000.0*86400) && best[2] == best[1], "independent large durations retained");
        const Run* pb = Best(route, mode, Clock::Real);
        Check(pb && pb->times[2].us == kMaxTimeUs, "rounded cumulative PB saturates");
        Check(!Best(route, mode) && !BestSegments(route, mode)[1], "missing game clock stays absent");
        Check(ExportLss(route, mode).find("<GameTime>") == std::string::npos, "no invented game clock on export");
    };
    checkSparse(input);
    Check(ParseRouteText(SerializeRouteText(input, mode), restored), "large imported values can be reloaded");
    checkSparse(restored);
    Check(input.runs == restored.runs, "sparse history preserved exactly on disk");
    input.runs.back().times.back().us = kMaxTimeUs + 1;
    Check(ParseRouteText(SerializeRouteText(input, mode), restored) &&
          Best(restored,mode,Clock::Real)->times.back().us == kMaxTimeUs, "serialized cumulative time bounded");

    const char* mixed =
        "<Run><Segments><Segment><Name>A</Name><SplitTimes><SplitTime name='Personal Best'>"
        "<RealTime>10</RealTime></SplitTime></SplitTimes></Segment>"
        "<Segment><Name>B</Name><SplitTimes><SplitTime name='Personal Best'>"
        "<RealTime>11</RealTime><GameTime>8</GameTime></SplitTime></SplitTimes>"
        "<BestSegmentTime><GameTime>4</GameTime></BestSegmentTime></Segment></Segments></Run>";
    Check(ImportLss(mixed, input, mode) && ParseRouteText(SerializeRouteText(input,mode), restored),
          "mixed clocks round trip");
    Tracker tracker(restored);
    auto view = BuildSplitsView(restored, tracker, mode);
    Check(!strcmp(view.body.rows[0].time, "--") && !strcmp(view.body.rows[1].time, "8.000"),
          "panel respects missing clock on one split");
    Check(!BestSegments(restored,mode)[0] && BestSegments(restored,mode)[1] == Sec(4) &&
          BestSegments(restored,mode,Clock::Real)[1] == Sec(1), "best segment clocks stay independent");

    for (const char* bad : {"&#xD800;", "&#57343;", "&#xFFFE;", "&#65535;", "&#1;",
                            "\x01", "\xed\xa0\x80", "\xef\xbf\xbf"}) {
        const std::string xml = std::string("<Run><Segments><Segment><Name>") + bad +
            "</Name></Segment></Segments></Run>";
        Check(!ImportLss(xml,input,mode), "reject forbidden XML character or invalid UTF-8");
    }
    for (const char* bad : {"bad\x01", "\xed\xa0\x80", "\xef\xbf\xbe"}) {
        restored.segments[0] = bad;
        Check(ExportLss(restored, mode).empty(), "invalid XML name refused on export");
    }
}

void TestFileProtection() {
    namespace fs = std::filesystem;
    const auto dir = fs::absolute("build") / ("splits-files-" + std::to_string(GetCurrentProcessId()));
    Check(fs::create_directory(dir), "new file protection scratch directory");
    const auto mode = kModeEveryFrame;
    const auto file = RouteFilePath(dir, "TT_EdgeA01_p", mode);
    Check(file == dir / "TT_EdgeA01_p__every_frame.splits", "unchanged keys retain their filename");
    const auto dotted = RouteFilePath(dir, "TT.EdgeA01.p", mode);
    Check(dotted != file && dotted != RouteFilePath(dir,"TT EdgeA01 p",mode), "cleaned keys disambiguated");
    const std::string prefix(96, 'x');
    Check(RouteFilePath(dir,prefix+"a",mode) != RouteFilePath(dir,prefix+"b",mode), "full raw key hashed");

    Route route, loaded;
    route.key = "TT_EdgeA01_p";
    route.attempts = 10;
    route.segments = {"One"};
    const auto pending = detail::PendingFilePath(file);
    const auto bad = fs::path(file.wstring()+L".bad");
    auto write = [](const auto& path, const std::string& data) {
        std::ofstream f(path,std::ios::binary);
        f << data;
        Check(f.good(), "write test history");
    };
    write(file,"\xef\xbb\xbf" + SerializeRouteText(route,mode));
    Check(LoadRouteFile(file,loaded) && loaded.attempts==10 && !fs::exists(bad), "UTF-8 BOM accepted");
    route.attempts = 9;
    write(pending,SerializeRouteText(route,mode));
    Check(LoadRouteFile(file,loaded) && loaded.attempts==10, "stale pending ignored");
    fs::remove(pending);
    Check(LoadRouteFile(file,loaded) && loaded.attempts==10, "primary unchanged by stale pending");
    route.attempts = 10;
    route.title = "latest";
    write(pending,SerializeRouteText(route,mode));
    Check(LoadRouteFile(file,loaded) && loaded.title=="latest" && !fs::exists(pending), "equal attempts can promote");
    const std::string future = "\xef\xbb\xbfunbound-splits 42\r\nfuture data";
    write(file,future);
    write(pending,SerializeRouteText(route,mode));
    LoadStatus status{};
    Check(!LoadRouteFile(file,loaded,nullptr,nullptr,&status) && status==LoadStatus::Locked,
          "future primary is read-only even with a pending update");
    Check(!SaveRouteFile(file,route,mode) && !fs::exists(bad) && fs::file_size(file)==future.size(),
          "newer format never replaced or moved aside");
    write(file,SerializeRouteText(route,mode));
    write(pending,future);
    Check(!LoadRouteFile(file,loaded,nullptr,nullptr,&status) && status==LoadStatus::Locked &&
          !SaveRouteFile(file,route,mode) && fs::exists(pending), "preserve newer pending history");
    fs::remove(pending);

    auto writer = CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                              nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    Check(writer!=INVALID_HANDLE_VALUE, "open shared writer");
    Check(!LoadRouteFile(file,loaded,nullptr,nullptr,&status) && status==LoadStatus::Locked &&
          fs::exists(file) && !fs::exists(bad), "empty file with active writer left in place");
    CloseHandle(writer);
    const auto lss = dir / "keep.lss";
    Check(SaveLssFile(lss,route,mode), "write nonempty route");
    Check(!SaveLssFile(lss,Route{},mode) && LoadLssFile(lss,loaded,mode) && loaded.segments==route.segments,
          "empty LSS cannot replace history");
    route.title="bad\x01";
    Check(!SaveLssFile(lss,route,mode) && LoadLssFile(lss,loaded,mode) && loaded.title=="latest",
          "invalid XML cannot replace history");
    fs::remove_all(dir);
}

void TestTrackerRepairs() {
    Route mixed;
    Tracker guard(mixed);
    guard.Configure(kModeEveryFrame);
    guard.Start(0);
    guard.Split(-1,"First",1000);
    guard.SetMode(kMode62);
    Check(!guard.Finish(2000) && mixed.runs.empty(), "SetMode discards mixed PB and golds");
    guard.Start(0);
    guard.Split(-1,"First",1000);
    guard.Configure(kModeEveryFrame);
    Check(!guard.Finish(2000) && mixed.runs.empty(), "Configure cannot bypass mode guard");

    Route route;
    Tracker tr(route);
    tr.Configure(kModeEveryFrame);
    tr.Start(0);
    tr.Split(-1,"First",1000);
    tr.Split(-1,"Abandoned",2000);
    tr.Reset();
    tr.Start(0);
    tr.SetMode(kModeEveryFrame);
    tr.Split(-1,"First",2000);
    Check(tr.Finish(6000) && route.segments==std::vector<std::string>{"First","Finish"} &&
          BestSegments(route,kModeEveryFrame)[1]==4000, "early finish removes abandoned tail and old golds");
    Route duplicate;
    Tracker final(duplicate);
    final.Start(0);
    final.Split(-1,"Finish",1234);
    Check(final.Finish(1234) && duplicate.segments.size()==1 && final.CurrentRun().times.size()==1,
          "final split followed by finish is a single segment");

    // A fixed PB independent of discovery and mode handling above.
    route = {};
    route.complete = true;
    route.segments = {"First","Finish"};
    route.AddRun(Run{"",kModeEveryFrame,"","",true,{{true,2000,2000},{true,6000,6000}}});
    for (int diff : {-5000, -4999, 499, 4999, 5000}) {
        Route previous = route;
        tr.Start(0);
        tr.Split(-1,"First",1000);
        tr.Finish(6000+diff);
        auto view=BuildSplitsView(previous,tr,kModeEveryFrame);
        auto tone=diff <= -5000 ? DeltaTone::Gain : diff >= 5000 ? DeltaTone::Loss : DeltaTone::Neutral;
        Check(view.body.rows[1].tone==tone, "delta colour follows rounded hundredths");
        if (diff==499) Check(view.timerTone==DeltaTone::Neutral, "millisecond tie is neutral");
        route=std::move(previous);
    }
    tr.Start(0);
    tr.Now(2300);
    auto live=BuildSplitsView(route,tr,kModeEveryFrame);
    Check(live.body.rows[0].tone==DeltaTone::Neutral && live.timerTone==DeltaTone::Neutral,
          "live rounded zero remains neutral");
    char cut[4];
    CopyTruncated(cut,sizeof cut,"ab\xc3\xa9");
    Check(!strcmp(cut,"ab"), "UTF-8 truncation removes a partial character");
    CopyTruncated(cut,sizeof cut,"a\xc3\xa9!");
    Check(!strcmp(cut,"a\xc3\xa9"), "UTF-8 truncation keeps a complete character");
    SplitsBodyView a,b;
    a.rowCount=-1;
    Check(a==b, "negative row count clamps to zero");
    a.rowCount=kMaxPanelRows+1;
    b.rowCount=kMaxPanelRows;
    Check(a==b, "oversized row count clamps to array size");
}

void TestDisabledClient() {
    // Run before starting any other workers in this process. A LiveSplit
    // worker would retain its thread and event handles until Stop().
    LiveSplitClient client;
    DWORD before{}, after{};
    Check(GetProcessHandleCount(GetCurrentProcess(), &before), "read initial handle count");
    client.SetEnabled(false);
    Check(GetProcessHandleCount(GetCurrentProcess(), &after) && after == before,
          "turning off an idle client creates no worker handles");
    Check(client.Stop(), "stop disabled client");
}

void TestLiveSplitPipe() {
    wchar_t pipeName[128];
    swprintf_s(pipeName, L"\\\\.\\pipe\\UnboundLiveSplitTest_%lu", GetCurrentProcessId());

    // Rejects network/non-pipe names.
    {
        LiveSplitClient rejectTest;
        Check(!rejectTest.SetPipeName(L"\\\\192.168.1.1\\pipe\\LiveSplit"), "remote pipe rejected");
        Check(!rejectTest.SetPipeName(L"127.0.0.1:16834"), "TCP address rejected");
        Check(rejectTest.SetPipeName(pipeName), "local stand-in named pipe accepted");
    }

    // Quiet and non-blocking when no pipe server exists, even across >64 queued commands.
    {
        LiveSplitClient absent(pipeName);
        absent.StartTimer();
        for (int i = 0; i < 100; ++i) absent.Split();
        absent.FlushForTest();
        Check(!absent.IsConnected(), "quiet when LiveSplit pipe is absent");
        absent.Stop();
    }

    // A split or pause alone must not open the pipe.
    HANDLE server = CreateNamedPipeW(pipeName, PIPE_ACCESS_INBOUND,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                     1, 4096, 4096, 1000, nullptr);
    Check(server != INVALID_HANDLE_VALUE, "created stand-in named pipe server");

    std::string received;
    std::atomic<bool> serverConnected{false};
    std::thread reader([&]() {
        if (ConnectNamedPipe(server, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            serverConnected.store(true, std::memory_order_release);
            char buf[512];
            DWORD n = 0;
            while (ReadFile(server, buf, sizeof buf, &n, nullptr) && n > 0) {
                received.append(buf, n);
            }
        }
    });

    {
        LiveSplitClient client(pipeName);
        client.Split();
        client.PauseGameTime();
        client.FlushForTest();
        Sleep(20);
        Check(!serverConnected.load(std::memory_order_acquire) && !client.IsConnected(),
              "pipe not opened before run starts");

        // Starting a run opens the pipe and streams all 8 commands.
        client.StartTimer();
        client.InitGameTime();
        client.SetGameTime(1250000);  // coalesced with next if still queued, or sent
        client.PauseGameTime();
        client.UnpauseGameTime();
        client.Split();
        client.SkipSplit();
        client.SetGameTime(83456000); // 00:01:23.456000
        client.Reset();
        client.FlushForTest();
        Check(client.IsConnected(), "connected to stand-in pipe after StartTimer");
        client.Stop();
    }

    reader.join();
    CloseHandle(server);

    Check(received.find("starttimer\r\n") == 0, "first line on pipe is starttimer");
    Check(received.find("initgametime\r\n") != std::string::npos, "received initgametime");
    Check(received.find("pausegametime\r\n") != std::string::npos, "received pausegametime");
    Check(received.find("unpausegametime\r\n") != std::string::npos, "received unpausegametime");
    Check(received.find("split\r\n") != std::string::npos, "received split");
    Check(received.find("skipsplit\r\n") != std::string::npos, "received skipsplit");
    Check(received.find("setgametime 00:01:23.456000\r\n") != std::string::npos, "received setgametime");
    Check(received.find("reset\r\n") != std::string::npos, "received reset");
}

bool WriteBmp24(const std::filesystem::path& path, int w, int h, const uint8_t* bgra, int pitch) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    const int rowBytes = (w * 3 + 3) & ~3;
    const uint32_t imgSize = static_cast<uint32_t>(rowBytes * h);
    const uint32_t fileSize = 54u + imgSize;

    uint8_t hdr[54]{};
    hdr[0] = 'B'; hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileSize, 4);
    const uint32_t dataOff = 54;
    std::memcpy(hdr + 10, &dataOff, 4);
    const uint32_t biSize = 40;
    std::memcpy(hdr + 14, &biSize, 4);
    std::memcpy(hdr + 18, &w, 4);
    std::memcpy(hdr + 22, &h, 4); // positive height = standard bottom-up BMP
    const uint16_t planes = 1, bpp = 24;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &imgSize, 4);

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(hdr), sizeof hdr);
    std::vector<uint8_t> row(static_cast<size_t>(rowBytes), 0);
    for (int y = h - 1; y >= 0; --y) {
        const uint8_t* src = bgra + y * pitch;
        for (int x = 0; x < w; ++x) {
            row[static_cast<size_t>(x * 3 + 0)] = src[x * 4 + 0];
            row[static_cast<size_t>(x * 3 + 1)] = src[x * 4 + 1];
            row[static_cast<size_t>(x * 3 + 2)] = src[x * 4 + 2];
        }
        out.write(reinterpret_cast<const char*>(row.data()), rowBytes);
    }
    return static_cast<bool>(out);
}

void TestPanelAndProof() {
    // Invent a 9-segment chapter route so the 7-row window scrolls around the active segment.
    Route route;
    route.key = "chapter 3";
    route.title = "CHAPTER 3 - HEAT";
    route.segments = {
        "Rooftop Start", "Canal Drop", "Pump Room", "Storm Drain",
        "Crane Climb", "Glass Atrium", "Server Hall", "Vent Shaft", "Helipad"
    };
    route.complete = true;

    // PB run: 15s per segment (135s total)
    Run pb{"2026-12-28", kModeEveryFrame, "1.0.0", "", true, {}};
    for (int i = 0; i < 9; ++i) pb.times.push_back({true, Sec((i + 1) * 15.0), Sec((i + 1) * 15.0)});
    route.AddRun(pb);

    // Gold carrier run with slightly faster individual segments (14.2s each -> SoB 2:07.800, save 0.8s/seg)
    Run gold{"2026-12-28", kModeEveryFrame, "1.0.0", "", false, {}};
    for (int i = 0; i < 8; ++i) gold.times.push_back({true, Sec((i + 1) * 14.2), Sec((i + 1) * 14.2)});
    gold.times.push_back({false, 0, 0});
    route.AddRun(gold);

    Tracker tr(route);
    tr.Configure(kModeEveryFrame, "1.0.0", "", "2026-12-29");
    tr.Start(0);
    tr.Split(0, "Rooftop Start", Sec(14.50)); // -0.50
    tr.Split(1, "Canal Drop",    Sec(28.93)); // -1.07
    tr.Split(2, "Pump Room",     Sec(45.42)); // +0.42
    tr.Split(3, "Storm Drain",   Sec(58.93)); // -1.07
    // Active segment is index 4 ("Crane Climb"), elapsed 1:23.456 (24.526s on seg 4 > 14.2s gold -> live +8.46)
    tr.Now(Sec(83.456));

    const SplitsView view = BuildSplitsView(route, tr, kModeEveryFrame);
    Check(view.body.rowCount == 7, "9-segment route windowed to 7 visible rows");
    // Centered around active index 4 -> rows show segments 1..7 ("Canal Drop" .. "Vent Shaft")
    Check(std::strcmp(view.body.rows[0].name, "Canal Drop") == 0, "window starts 3 rows before active");
    Check(view.body.rows[3].active && std::strcmp(view.body.rows[3].name, "Crane Climb") == 0,
          "active segment centered at row 3");

    panel::game::Book fallback{};
    for (int lines : {1080, 2160}) {
        SplitsPanel sp;
        Check(sp.Make(lines, fallback, D3DFMT_A8R8G8B8), "make splits panel");
        const int pitch = sp.Width() * 4 + 16;
        std::vector<uint8_t> buf(static_cast<size_t>((sp.Height() + 1) * pitch), 0x5A);

        RECT dirty{};
        Check(sp.Compose(view, 1000000, buf.data(), pitch, &dirty) == RedrawResult::Full,
              "initial compose is Full");
        Check(dirty.left == 0 && dirty.top == 0 && dirty.right == sp.Width() && dirty.bottom == sp.Height(),
              "full dirty rect");

        // Unchanged view does nothing.
        Check(sp.Compose(view, 1050000, buf.data(), pitch, &dirty) == RedrawResult::None,
              "unchanged view skips redraw");

        // Changed timer within <16.666 ms (60 Hz cap) skips redraw.
        SplitsView next = view;
        std::strcpy(next.timer, "1:23.460");
        Check(sp.Compose(next, 1005000, buf.data(), pitch, &dirty) == RedrawResult::None,
              "timer redraw capped at 60 per second");

        // Poison a pixel outside TimerRect to verify TimerOnly never touches outside digits' area.
        const uint8_t savedTopByte = buf[0];
        buf[0] = 0xAB;
        Check(sp.Compose(next, 1020000, buf.data(), pitch, &dirty) == RedrawResult::TimerOnly,
              "timer redraw fires after 1/60 s");
        RECT trRect = sp.TimerRect();
        Check(dirty.left == trRect.left && dirty.top == trRect.top &&
              dirty.right == trRect.right && dirty.bottom == trRect.bottom,
              "dirty rect equals digits area");
        Check(buf[0] == 0xAB, "TimerOnly leaves pixels outside digits area untouched");
        buf[0] = savedTopByte;

        // Re-render original 1:23.456 cleanly for the proof BMP and check green & red ink presence.
        sp.Invalidate();
        sp.Compose(view, 2000000, buf.data(), pitch, &dirty);

        bool sawGreen = false, sawRed = false, guardIntact = true;
        for (int y = 0; y < sp.Height(); ++y) {
            for (int x = 0; x < sp.Width(); ++x) {
                const uint8_t* p = buf.data() + y * pitch + x * 4; // BGRA in little-endian ARGB
                if (p[1] > p[2] + 40 && p[2] < 80) sawGreen = true;
                if (p[2] > p[1] + 80 && p[0] < 80) sawRed = true;
            }
            for (int g = sp.Width() * 4; g < pitch; ++g) {
                if (buf[static_cast<size_t>(y * pitch + g)] != 0x5A) guardIntact = false;
            }
        }
        Check(sawGreen && sawRed, "panel renders both practice-green gains and red losses");
        Check(guardIntact, "driver pitch padding untouched");

        const auto bmpPath = std::filesystem::path("build") / "proof" /
                             (lines == 1080 ? "splits_1080.bmp" : "splits_2160.bmp");
        Check(WriteBmp24(bmpPath, sp.Width(), sp.Height(), buf.data(), pitch), "wrote proof BMP");

        // Benchmark full composition vs timer-only partial composition in microseconds.
        constexpr int kFullIters = 400;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kFullIters; ++i) {
            sp.Invalidate();
            sp.Compose(view, 3000000 + i * 20000, buf.data(), pitch);
        }
        auto t1 = std::chrono::steady_clock::now();
        const double fullUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / kFullIters;

        constexpr int kTimerIters = 2000;
        auto t2 = std::chrono::steady_clock::now();
        for (int i = 0; i < kTimerIters; ++i) {
            next.timer[7] = static_cast<char>('0' + (i % 10));
            sp.Compose(next, 20000000LL + static_cast<int64_t>(i) * 20000LL, buf.data(), pitch);
        }
        auto t3 = std::chrono::steady_clock::now();
        const double timerUs = std::chrono::duration<double, std::micro>(t3 - t2).count() / kTimerIters;

        std::printf("splits_panel %dp (%dx%d): full %.2f us, timer-only %.2f us\n",
                    lines, sp.Width(), sp.Height(), fullUs, timerUs);
    }

    // Also verify FP16 and 10-bit HDR surface formats compose cleanly.
    for (D3DFORMAT fmt : {D3DFMT_A16B16G16R16F, D3DFMT_A2R10G10B10}) {
        SplitsPanel hdrPanel;
        Check(hdrPanel.Make(1080, fallback, fmt), "HDR format supported");
        const int pitch = hdrPanel.Width() * panel::PixelSize(fmt);
        std::vector<uint8_t> hdrBuf(static_cast<size_t>(hdrPanel.Height() * pitch), 0);
        Check(hdrPanel.Compose(view, 1000000, hdrBuf.data(), pitch) == RedrawResult::Full,
              "HDR full compose");
    }
}

} // namespace

int main() {
    TestDisabledClient();
    TestFormatting();
    TestDiscoveryAndRules();
    TestRepair1Trimming();
    TestRepair2HalfLearnedRoute();
    TestRepair3LockedFile();
    TestRepair4BoundedStop();
    TestRepair5SpscNoLostCommands();
    TestFilesAndLss();
    TestImportedClocksAndXml();
    TestFileProtection();
    TestTrackerRepairs();
    TestLiveSplitPipe();
    TestPanelAndProof();
    std::printf("splits_test: %d checks passed\n", g_checks);
    return 0;
}
