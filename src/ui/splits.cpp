// Game thread observes script events and fields. The worker owns all route
// history, files and rasterisation. Only the render thread touches D3D.
#include "../core/script.h"
#include "../core/version.h"
#include "../input/shortcuts.h"
#include "../render/device_method.h"
#include "splits_file.h"
#include "splits_panel.h"
#include "livesplit.h"
#include <map>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"gdi32.lib")

namespace {
using namespace ub::splits;
using ub::At;
using ub::Global;

struct Chapter { const char *map, *start, *title; };
constexpr Chapter chapters[] = {
    {"edge_p","Edge_Start","Prologue"}, {"escape_p","Start","Flight"},
    {"stormdrain_p","Canals","Jacknife"}, {"cranes_p","SP03_Start","Heat"},
    {"subway_p","Start_Point_subway","Ropeburn"}, {"mall_p","LevelStart","New Eden"},
    {"factory_p","Start_point","Pirandello Kruger"}, {"boat_p","Start","The Boat"},
    {"convoy_p","Kates_convoy","Kate"}, {"scraper_p","Scraper_Start","The Shard"}
};
enum class Kind { Start, Time, Checkpoint, Death, Loading, Resume, Finish, Leave, Discard, Options };
struct Event {
    Kind kind{};
    int64_t now{}, game = -1;
    char text[96]{};
    int chapter = -1;
    bool fixed{}, race{}, send{}, panel{};
    char settings[128]{};
    unsigned revision{};
};

int64_t NowUs() { return int64_t(ub::Now()*1000000.0); }
int64_t Seconds(float seconds) {
    return seconds >= 0 && seconds <= 86400 ? int64_t(double(seconds)*1000000 + .5) : -1;
}

struct History {
    AsyncRouteWriter writer;
    std::filesystem::path folder;
    // Reuse the in-memory route on fast restarts, even before disk catches up.
    std::map<std::filesystem::path,Route> routes;

    struct Attempt {
        std::filesystem::path path;
        Route temporary;
        std::optional<Tracker> timer;
    };
    void Start(Attempt& a, const Event& e, std::string key, const char* title, bool whole = false) {
        a.timer.reset();
        a.path.clear();
        a.temporary = {};
        const char* mode = e.fixed ? kMode62 : kModeEveryFrame;
        Route* route = &a.temporary;
        if (!folder.empty()) {
            auto path = RouteFilePath(folder,key,mode);
            auto found = routes.find(path);
            if (found == routes.end()) {
                LoadStatus status{};
                Route loaded;
                std::string savedMode;
                bool ok = LoadRouteFile(path,loaded,&savedMode,nullptr,&status);
                if (status == LoadStatus::Locked || (ok && (savedMode != mode || loaded.key != key))) {
                    ub::Log("Splits: %s locked or different route, memory only for this run",key.c_str());
                } else {
                    found = routes.emplace(path,std::move(loaded)).first;
                }
            }
            if (found != routes.end()) {
                route = &found->second;
                a.path = path;
            }
        }
        route->key = key;
        route->title = title;
        if (whole && route->segments.empty()) {
            for (auto& c : chapters) route->segments.emplace_back(c.title);
            route->complete = true;
        }
        SYSTEMTIME date{};
        GetLocalTime(&date);
        char stamp[32];
        sprintf_s(stamp,"%04u-%02u-%02uT%02u:%02u:%02u",date.wYear,date.wMonth,date.wDay,
                  date.wHour,date.wMinute,date.wSecond);
        a.timer.emplace(*route);
        a.timer->Configure(mode,UB_VERSION,e.settings,stamp);
        a.timer->Start(e.now);
#ifndef UB_RELEASE
        ub::Log("Splits: start %s (%s), attempt %d, PB %s",key.c_str(),mode,route->attempts,
                Best(*route,mode) ? "yes" : "no");
#endif
    }
    void Save(const Attempt& a) {
        if (a.path.empty()) return;
        auto& run = a.timer->CurrentRun();
        if (a.timer->IsRunning()) {
            // Keep a recoverable full-game split through travel, even when
            // the player closes the game during a loading movie. Do not
            // append a partial copy to the live route at every chapter.
            auto snapshot = a.timer->GetRoute();
            snapshot.AddRun(run);
            writer.Enqueue(a.path,snapshot,run.mode);
        } else writer.Enqueue(a.path,a.timer->GetRoute(),run.mode);
    }
    void Cancel(Attempt& a) {
        if (a.timer && a.timer->IsRunning()) {
            auto mode = a.timer->CurrentRun().mode;
            a.timer->Reset();
            if (!a.path.empty()) writer.Enqueue(a.path,a.timer->GetRoute(),mode);
        }
        a.timer.reset();
    }
};

struct Session {
    History history;
    History::Attempt local, whole;
    LiveSplitClient pipe;
    int chapter = -1;
    bool sending{}, show{};
    unsigned revision{};
    SplitsView finished{};

    // A cold join replays the start before it applies the new switches.
    Session() { pipe.SetEnabled(false); }

    void Leave(bool continuing = false) {
        if (sending && local.timer && local.timer->IsRunning()) pipe.Reset();
        sending = false;
        history.Cancel(local);
        if (!continuing) history.Cancel(whole);
    }
    void Start(const Event& e) {
        // Only a continuous story run from the prologue can set a full-game PB.
        const bool story = e.chapter >= 0 && !e.race;
        const bool next = story && whole.timer && whole.timer->IsRunning() &&
            local.timer && local.timer->IsFinished() && e.chapter == chapter+1 &&
            whole.timer->CurrentRun().mode == (e.fixed ? kMode62 : kModeEveryFrame);
        Leave(next);
        chapter = e.chapter;
        if (story && !chapter) history.Start(whole,e,"full_game","Full game",true);
        if (next) whole.timer->ResumeLoading(e.now);
        std::string key = chapter < 0 ? e.text : chapters[chapter].map;
        std::string title = chapter < 0 ? key : chapters[chapter].title;
        if (chapter < 0 && key.size() > 5 && !_strnicmp(key.c_str(),"TT_",3) &&
            !_stricmp(key.c_str()+key.size()-2,"_p"))
            title = "TT " + key.substr(3,key.size()-5);
        if (e.race) key += "_race";
        history.Start(local,e,key,title.c_str());
        sending = pipe.IsEnabled();
        if (sending) pipe.BeginRun();
    }
    SplitsView View() const {
        auto& t = *local.timer;
        auto view = t.IsFinished() ? finished : BuildSplitsView(t.GetRoute(),t,t.CurrentRun().mode);
        // Object numbers are unrelated to route order. Keep raw names for
        // matching and saving, and number the visible rows from the route.
        for (int i = 0; i < view.body.rowCount; ++i) {
            auto& name = view.body.rows[i].name;
            constexpr std::string_view prefix = "TdTimerCheckpoint_";
            if (chapter < 0 && std::string_view(name).starts_with(prefix)) {
                CopyTruncated(name,sizeof name,"Checkpoint " + std::to_string(view.firstSegment+i+1));
            } else if (chapter >= 0) {
                std::replace(std::begin(name),std::end(name),'_',' ');
            }
        }
        if (view.body.rowCount == 0) {
            view.body.rowCount = 1;
            strcpy_s(view.body.rows[0].name,"Learning route");
            view.body.rows[0].active = true;
        }
        return view;
    }
    void Handle(const Event& e) {
        if (e.kind == Kind::Options) {
            show = e.panel;
            revision = e.revision;
            if (!e.send && sending) { pipe.Reset(); sending = false; }
            if (pipe.IsEnabled() != e.send) pipe.SetEnabled(e.send);
            if (!e.now) return;
        }
        if (e.kind == Kind::Leave) return Leave();
        if (e.kind == Kind::Discard) {
            // A normal Leave keeps partial times as best segment candidates.
            if (sending) pipe.Reset();
            sending = false;
            local.timer.reset();
            whole.timer.reset();
            return;
        }
        if (e.kind == Kind::Start) Start(e);
        if (!local.timer || !local.timer->IsRunning()) return;
        Tracker& t = *local.timer;
        t.SetGameTime(e.game);
        t.Now(e.now);
        auto* all = whole.timer ? &*whole.timer : nullptr;
        if (e.kind == Kind::Loading) {
            t.PauseLoading(e.now);
            if (all) all->PauseLoading(e.now);
            if (sending) pipe.PauseGameTime();
        }
        if (e.kind == Kind::Resume) {
            t.ResumeLoading(e.now);
            if (all) all->ResumeLoading(e.now);
            if (sending) pipe.UnpauseGameTime();
        }
        if (e.kind == Kind::Death) t.OnDeath();
        if (sending) pipe.SetGameTime(t.Elapsed());
        const size_t before = t.CurrentSegment();
        if (e.kind == Kind::Checkpoint) {
            if (!t.Split(-1,e.text,e.now)) return;
        } else if (e.kind == Kind::Finish) {
            // Compare the finish with the PB that existed at the start.
            auto previous = t.GetRoute();
            t.Finish(e.now);
            previous.segments = t.GetRoute().segments;
            finished = BuildSplitsView(previous,t,t.CurrentRun().mode);
            history.Save(local);
            if (all) {
                if (chapter == int(std::size(chapters))-1) {
                    all->Finish(e.now);
                } else {
                    all->Split(chapter,chapters[chapter].title,e.now);
                    all->PauseLoading(e.now);
                }
                history.Save(whole);
            }
        } else return;
        if (sending) {
            for (size_t i = before+1; i < t.CurrentSegment(); ++i) pipe.SkipSplit();
            pipe.Split();
        }
#ifndef UB_RELEASE
        ub::Log("Splits: %s %s, game %lld us real %lld us",t.IsFinished() ? "finish" : "checkpoint",
                e.text,t.Elapsed(),t.Elapsed(Clock::Real));
#endif
    }
};

// Single producer per direction. Never wait for the worker in a frame.
// A pending bitmap belongs to the renderer until it finishes the upload.
struct Layout {
    unsigned generation{};
    WORD height{}, format{};
    bool operator==(const Layout&) const = default;
};
struct Bitmap {
    std::atomic<Layout> request{};
    std::atomic<unsigned> requestedRevision{};
    unsigned revision{};
    std::atomic<const panel::game::Book*> book{};
    std::atomic<bool> pending{}, visible{};
    Layout layout{};
    SplitsPanel sheet;
    std::vector<BYTE> pixels;
    RECT dirty{}, delta{};
    int pitch{};

    bool Paint(const Session& session) {
        visible.store(session.show && session.local.timer.has_value());
        if (!visible.load()) return true;
        if (pending.load()) return false;
        auto wanted = request.load();
        if (!wanted.height) return true;
        if (layout != wanted) {
            if (!sheet.Make(wanted.height,*book.load(),D3DFORMAT(wanted.format))) return true;
            pitch = sheet.Width()*panel::PixelSize(sheet.Format());
            pixels.resize(size_t(pitch)*sheet.Height());
            sheet.Invalidate();
            layout = wanted;
        }
        if (revision != session.revision) {
            revision = session.revision;
            sheet.Invalidate();
        }
        if (sheet.Compose(session.View(),NowUs(),pixels.data(),pitch,&dirty,&delta) != RedrawResult::None)
            pending.store(true);
        return true;
    }
};

struct Worker {
    Session session;
    Bitmap bitmap;
    HANDLE wake{}, thread{};
    static constexpr unsigned capacity = 256;
    Event queue[capacity]{};
    std::atomic<unsigned> read{}, write{};
    std::atomic<bool> stop{}, overflow{};
    // Publish the whole prefix together. The worker must never paint a
    // partially replayed run or send old gates to a newly enabled pipe.
    void Push(const Event& e, const Event* prefix = nullptr, unsigned count = 0) {
        unsigned w = write.load(std::memory_order_relaxed);
        unsigned used = w - read.load(std::memory_order_acquire);
        if (e.kind == Kind::Time && used >= capacity/2) return;
        if (used + count >= capacity) { overflow.store(true); return; }
        for (unsigned i = 0; i < count; ++i) queue[w++%capacity] = prefix[i];
        queue[w%capacity] = e;
        write.store(w+1,std::memory_order_release);
        SetEvent(wake);
    }
    void Run() {
        session.history.folder = SplitsFolder();
        if (session.history.folder.empty()) ub::Log("Splits: no documents folder, memory only");
        bool paint = false;
        for (;;) {
            unsigned r = read.load(std::memory_order_relaxed);
            while (r != write.load(std::memory_order_acquire)) {
                session.Handle(queue[r%capacity]);
                read.store(++r,std::memory_order_release);
                paint = true;
            }
            if (overflow.exchange(false)) {
                ub::Log("Splits: event overflow, abandoning attempt");
                session.Leave();
            }
            if (stop.load() && r == write.load()) {
                session.Leave();
                return;
            }
            if (paint || bitmap.layout != bitmap.request.load()) paint = !bitmap.Paint(session);
            WaitForSingleObject(wake,paint ? 16 : INFINITE);
        }
    }
    bool Begin() {
        wake = CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if (!wake) return false;
        thread = CreateThread(nullptr,0,[](void* param) -> DWORD {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            try { static_cast<Worker*>(param)->Run(); }
            catch (const std::exception& ex) { ub::Log("Splits: worker stopped, %s",ex.what()); }
            return 0;
        },this,0,nullptr);
        if (!thread) CloseHandle(wake);
        return thread != nullptr;
    }
    void Close() {
        stop.store(true);
        SetEvent(wake);
        bool drained = WaitForSingleObject(thread,500) == WAIT_OBJECT_0;
        CloseHandle(thread);
        // Windows may still be inside a redirected Documents lookup. Keep
        // storage alive through process exit, including after a timeout.
        if (!drained) ub::Log("Splits: background work did not drain on exit");
        bool saved = session.history.writer.Stop(500);
        bool sent = session.pipe.Stop(200);
        ub::Log("Splits: close worker %d writer %d pipe %d",drained,saved,sent);
    }
};

using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*);
ub::DeviceMethod<ResetFn,16> reset;
HRESULT WINAPI Reset(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*);
struct Overlay {
    IDirect3DDevice9* device{};
    IDirect3DSurface9 *source{}, *cached{};
    D3DSURFACE_DESC desc{};
    Layout layout{};
    unsigned revision{};
    int width{}, height{};
    bool ready{}, failed{};
    void Release() {
        if (source) source->Release();
        if (cached) cached->Release();
        source = cached = nullptr;
        device = nullptr;
        ready = failed = false;
    }
    bool Upload(const Bitmap& b, RECT area) {
        if (area.right <= area.left) return true;
        D3DLOCKED_RECT lock{};
        if (FAILED(source->LockRect(&lock,&area,0))) return false;
        const int bytes = panel::PixelSize(desc.Format);
        const BYTE* p = b.pixels.data()+area.top*b.pitch+area.left*bytes;
        for (int i = 0; i < area.bottom-area.top; ++i)
            memcpy(static_cast<BYTE*>(lock.pBits)+i*lock.Pitch,p+i*b.pitch,(area.right-area.left)*bytes);
        POINT dest{area.left,area.top};
        return SUCCEEDED(source->UnlockRect()) && SUCCEEDED(device->UpdateSurface(source,&area,cached,&dest));
    }
    void Draw(IDirect3DDevice9* d, IDirect3DSurface9* picture, Worker& worker) {
        Bitmap& b = worker.bitmap;
        D3DSURFACE_DESC q{};
        if (FAILED(picture->GetDesc(&q))) return;
        if (d != device || desc.Width != q.Width || desc.Height != q.Height || desc.Format != q.Format) {
            Release();
            desc = q;
            device = d;
            width = SplitsPanel::WidthForPicture(q.Height);
            height = (326*width+180)/360;
            if (int(q.Width) < 2*width+64 || int(q.Height)*6/10 < height || !panel::PixelSize(q.Format) ||
                !reset.Install(d,Reset,"Splits reset") ||
                FAILED(d->CreateOffscreenPlainSurface(width,height,q.Format,D3DPOOL_SYSTEMMEM,&source,nullptr)) ||
                FAILED(d->CreateRenderTarget(width,height,q.Format,D3DMULTISAMPLE_NONE,0,FALSE,&cached,nullptr))) {
                ub::Log("Splits: panel unavailable for %ux%u format %d",q.Width,q.Height,q.Format);
                Release();
                device = d;
                return;
            }
            layout = {layout.generation+1,WORD(q.Height),WORD(q.Format)};
            b.book.store(&panel::game::Typeface());
            b.request.store(layout);
            SetEvent(worker.wake);
        }
        if (!source) return;
        // A bitmap can still be awaiting upload when the panel is hidden.
        if (revision != b.requestedRevision.load()) ready = false;
        if (b.pending.load()) {
            if (b.layout == layout && b.revision == b.requestedRevision.load()) {
                revision = b.revision;
                ready = Upload(b,ready ? b.dirty : RECT{0,0,width,height}) && Upload(b,b.delta);
                if (!ready && !failed) ub::Log("Splits: upload failed");
                failed = !ready;
            }
            b.pending.store(false);
        }
        if (!ready || revision != b.requestedRevision.load()) return;
        // The trial progress bar is on the left, the clock and counter above.
        int right = int(q.Width)-width/16, top = int(q.Height)*3/10;
        RECT dest{right-width,top,right,top+height};
        HRESULT hr = d->StretchRect(cached,nullptr,picture,&dest,D3DTEXF_NONE);
        if (FAILED(hr) && !failed) ub::Log("Splits: panel copy failed %08lX",hr);
        failed = FAILED(hr);
    }
} overlay;
HRESULT WINAPI Reset(IDirect3DDevice9* d,D3DPRESENT_PARAMETERS* params) {
    if (overlay.device == d) overlay.Release();
    auto prev = reset.Previous(d);
    return prev ? prev(d,params) : D3DERR_INVALIDCALL;
}
decltype(ub::Shared().wantsCounter) wants;
decltype(ub::Shared().drawCounter) draw;
std::atomic<Worker*> display;
bool Wants() {
    auto w = display.load();
    return (w && w->bitmap.visible.load()) || (wants && wants());
}
void Draw(IDirect3DDevice9* d, IDirect3DSurface9* picture) {
    if (draw) draw(d,picture);
    auto w = display.load();
    if (w && w->bitmap.visible.load()) overlay.Draw(d,picture,*w);
}
bool Early() {
    auto& shared = ub::Shared();
    wants = shared.wantsCounter;
    draw = shared.drawCounter;
    shared.wantsCounter = Wants;
    shared.drawCounter = Draw;
    return true;
}

// All access to script objects stays on the game thread. Resolve properties
// once. Never retain a checkpoint, controller or level across travel.
struct Fields {
    void *trial{}, *story{}, *race{}, *pawn{}, *pc{}, *store{}, *manager{}, *gate{};
    int start{}, end{}, data{}, clock{}, checkpoints{}, active{}, gateArg{}, runningPawn{};
    bool (*original62)(){};
    bool Resolve() {
        trial = ub::FindObject("Class","TdGame.TdSPTimeTrialGame");
        story = ub::FindObject("Class","TdGame.TdSPStoryGame");
        race = ub::FindObject("Class","TdGame.TdSPLevelRace");
        pawn = ub::FindObject("Class","TdGame.TdPlayerPawn");
        pc = ub::FindObject("Class","TdGame.TdPlayerController");
        store = ub::FindObject("Class","TdGame.UIDataStore_TdGameData");
        manager = ub::FindObject("Class","TdGame.TdCheckpointManager");
        gate = ub::FindObject("Class","TdGame.TdPlaceableCheckpoint");
        auto world = ub::FindObject("Class","Engine.WorldInfo");
        auto fn = ub::FindObject("Function","TdGame.TdSPTimeTrialGame.RaceInProgress.ProcessCheckpointCompleted");
        gateArg = ub::FieldOffset(fn,"Checkpoint");
        start = ub::FieldOffset(trial,"RaceStartTimeStamp");
        end = ub::FieldOffset(trial,"RaceEndTimeStamp");
        runningPawn = ub::FieldOffset(trial,"RacingPawn");
        data = ub::FieldOffset(story,"TdGameData");
        clock = ub::FieldOffset(store,"TimeAttackClock");
        checkpoints = ub::FieldOffset(store,"CheckpointManager");
        active = ub::FieldOffset(manager,"ActiveCheckpoint");
        return trial && story && race && pawn && pc && gate && store && manager &&
            start >= 0 && end >= 0 && runningPawn >= 0 && gateArg == 0 && data >= 0 &&
            clock >= 0 && checkpoints >= 0 && active >= 0 &&
            ub::FieldOffset(world,"Game") == 0xCC4 && ub::FieldOffset(world,"TimeSeconds") == 0xC34 &&
            ub::FieldOffset(world,"NetMode") == 0xC9C && ub::FieldOffset(story,"WorldInfo") == 0x9C &&
            ub::FieldOffset(pc,"Pawn") == 0x1C0 && ub::FieldOffset(pc,"bIgnoreMoveInput") == 0x2FD &&
            ub::FieldOffset(pc,"bCinematicMode") == 0x2EC;
    }
    bool Fixed() const { return original62 && original62(); }
} fields;

void* CurrentGame() {
    auto w = Global<void*>(0x1FFBCA4);
    auto level = w ? At<void*>(w,0x50) : nullptr;
    auto actors = level && At<int>(level,0x40) > 0 ? At<void**>(level,0x3C) : nullptr;
    auto info = actors ? actors[0] : nullptr;
    return info && !At<BYTE>(info,0xC9C) ? At<void*>(info,0xCC4) : nullptr;
}
bool Is(void* obj, void* cls) { return obj && ub::ClassOf(obj) == cls; }
bool Playable() {
    auto engine = Global<void*>(0x1FF8B20);
    auto players = engine && At<int>(engine,0x2C0) == 1 ? At<void**>(engine,0x2BC) : nullptr;
    auto pc = players && *players ? At<void*>(*players,0x40) : nullptr;
    return Is(pc,fields.pc) && !At<BYTE>(pc,0x2FD) && !(At<unsigned>(pc,0x2EC) & 0x4000) &&
           Is(At<void*>(pc,0x1C0),fields.pawn);
}
void MapName(char (&map)[96]) {
    auto package = Global<void*>(0x1FFBCA4);
    while (package && At<void*>(package,0x28)) package = At<void*>(package,0x28);
    ub::ObjectPath(package,map,sizeof map);
}
struct String { const wchar_t* data; int size, capacity; };
bool Checkpoint(void* manager, char (&name)[96]) {
    if (!Is(manager,fields.manager)) return false;
    const auto& s = At<String>(manager,fields.active);
    if (s.size <= 1 || s.size > s.capacity || s.size > int(sizeof name) || !s.data) return false;
    for (int i = 0; i < s.size-1; ++i) {
        if (s.data[i] < 32 || s.data[i] > 126) return false;
        name[i] = char(s.data[i]);
    }
    name[s.size-1] = 0;
    return true;
}
Worker* worker;
bool enabled, panelOn, pipeOn;
// Observe genuine starts even with both switches off. Keep only this
// attempt in memory, without starting a worker or touching Documents.
struct Capture {
    Event prefix[Worker::capacity/2]{};
    unsigned count{};
    Worker* active{};

    void Leave() {
        if (active) active->Push({Kind::Leave});
        active = nullptr;
        count = 0;
    }
    void Record(const Event& e) {
        if (e.kind == Kind::Start) {
            count = 0;
            if (worker && (panelOn || pipeOn)) active = worker;
            else Leave();
        }
        if (e.kind == Kind::Finish && !panelOn && !pipeOn) return Leave();
        if (active) return active->Push(e);
        if (!count && e.kind != Kind::Start) return;
        if (e.kind == Kind::Death || e.kind == Kind::Time) return;
        // Losing a load boundary would invent a time. Wait for a new start.
        if (count == std::size(prefix)) { count = 0; return; }
        prefix[count++] = e;
    }
    void Options(Worker& w, Event e) {
        if (e.panel) ++w.bitmap.requestedRevision;
        e.revision = w.bitmap.requestedRevision.load();
        if (!count || (!e.panel && !e.send)) return w.Push(e);
        active = &w;
        w.Push(e,prefix,count);
        count = 0;
    }
} capture;
struct Source {
    void* game{};
    int chapter = -1;
    bool trial{}, race{}, pending{}, running{}, loading{}, fixed{}, finished{};
    int64_t tick{};

    int64_t Elapsed(bool finish = false) const {
        if (trial) {
            auto info = At<void*>(game,0x9C);
            if (!info) return -1;
            // Match the VM's single float subtraction, including any drift
            // already present in TimeSeconds. The HUD prints centiseconds.
            float stamp = finish ? At<float>(game,fields.end) : At<float>(info,0xC34);
            return Seconds(stamp - At<float>(game,fields.start));
        }
        if (!race) return -1;
        auto data = At<void*>(game,fields.data);
        return Is(data,fields.store) ? Seconds(At<float>(data,fields.clock)) : -1;
    }
    void Leave() {
        capture.Leave();
        auto current = game;
        *this = {};
        game = current; // don't restart the same chapter after a mode change
    }
    void Send(Kind kind, const char* label = "") {
        if (!running) return;
        if (fixed != fields.Fixed()) return Leave();
        Event e{kind,NowUs(),Elapsed(kind == Kind::Finish)};
        if ((trial || race) && e.game < 0) return Leave();
        CopyTruncated(e.text,sizeof e.text,label);
        capture.Record(e);
        if (kind == Kind::Finish) { running = false; finished = true; }
#ifndef UB_RELEASE
        if (kind == Kind::Loading || kind == Kind::Resume || kind == Kind::Death)
            ub::Log("Splits: %s",kind == Kind::Death ? "death" : kind == Kind::Loading ? "loading" : "resume");
#endif
    }
    void Start() {
        Event e{Kind::Start,NowUs(),Elapsed()};
        if ((trial || race) && e.game < 0) return;
        if (trial) MapName(e.text);
        e.chapter = chapter;
        e.race = race;
        e.fixed = fixed = fields.Fixed();
        sprintf_s(e.settings,"%s EngineRate=%d ExactClock=%d Limit=%d StockWindows=%d",
                  trial ? "trial" : race ? "race" : "story",fixed ? 62 : 0,
                  ub::CfgBool("Rate","ExactClock",true),ub::CfgInt("Rate","Limit",0),
                  ub::CfgBool("Rate","StockWindows",true));
        tick = e.now;
        running = true;
        pending = finished = loading = false;
        capture.Record(e);
    }
    void World(void* current) {
        bool completed = finished;
        *this = {};
        game = current;
        race = Is(game,fields.race);
        trial = Is(game,fields.trial);
        if (race || Is(game,fields.story)) {
            char map[96]{};
            MapName(map);
            for (int i = 0; i < int(std::size(chapters)); ++i)
                if (!_stricmp(map,chapters[i].map)) { chapter = i; pending = true; break; }
        }
        if (!completed || !pending) capture.Leave();
    }
    void Post() {
        void* current = CurrentGame();
        if (!current && finished) return; // between worlds, not a quit to menu
        if (current != game) World(current);
        if (pending && Playable()) {
            auto data = At<void*>(game,fields.data);
            if (!Is(data,fields.store)) return;
            char start[96]{};
            if (Checkpoint(At<void*>(data,fields.checkpoints),start) &&
                _stricmp(start,chapters[chapter].start)) {
                // Starting from a later save must never beat a complete route.
                pending = false;
                capture.Leave();
                if (panelOn || pipeOn) ub::Log("Splits: waiting for chapter start (loaded %s)",start);
                return;
            }
            Start();
        }
        if (!running) return;
        if (fixed != fields.Fixed()) return Leave();
        if (!capture.active || (!panelOn && !pipeOn)) return;
        auto now = NowUs();
        if (now-tick >= kTimerRedrawIntervalUs) {
            tick = now;
            Send(Kind::Time);
        }
    }
} source;

using Call = ub::ScriptCall;
void Init(Call& c) {
    if (enabled) source.World(c.self); // a restart can reuse the game's address
    c.original();
}
void TrialBegin(Call& c) {
    c.original();
    if (!enabled || !Is(c.self,fields.trial)) return;
    source.World(c.self);
    if (Is(c.field<void*>(fields.runningPawn),fields.pawn)) source.Start();
}
void TrialGate(Call& c) {
    if (enabled && source.running && c.self == source.game) {
        auto gate = c.local<void*>(fields.gateArg);
        if (ub::IsA(gate,fields.gate)) {
            char path[256];
            ub::ObjectPath(gate,path,sizeof path);
            auto name = strrchr(path,'.');
            source.Send(Kind::Checkpoint,name ? name+1 : path);
        }
    }
    c.original();
}
void TrialFinish(Call& c) {
    c.original();
    if (enabled && c.self == source.game) source.Send(Kind::Finish);
}
void TrialEnd(Call& c) {
    if (enabled && c.self == source.game && source.running) source.Leave();
    c.original();
}
void StoryGate(Call& c) {
    c.original();
    if (!enabled || !source.running || source.trial) return;
    char label[96]{};
    if (Checkpoint(c.self,label) && _stricmp(label,chapters[source.chapter].start))
        source.Send(Kind::Checkpoint,label);
}
void StoryFinish(Call& c) {
    if (enabled && c.self == source.game) source.Send(Kind::Finish);
    c.original();
}
void Death(Call& c) {
    if (enabled && c.self == source.game) source.Send(Kind::Death);
    c.original();
}
void Loading(Call& c) {
    if (enabled && c.self == source.game && source.running && !source.loading) {
        source.loading = true;
        source.Send(Kind::Loading);
    }
    c.original();
}
void Resume(Call& c) {
    c.original();
    if (enabled && c.self == source.game && source.loading) {
        source.loading = false;
        source.Send(Kind::Resume);
    }
}
// The main loop has returned on the game thread. This checked call precedes
// engine teardown and also runs for menu Quit (no final tick is guaranteed).
void __fastcall Close(void* self, void*) {
    enabled = false;
    display.store(nullptr);
    if (worker) worker->Close();
    ((void(__thiscall*)(void*))0x4036D0)(self);
}
bool Install() {
    return fields.Resolve() &&
        ub::PatchCall(0x4015CB,0x4036D0,(void*)Close,"Splits close") &&
        ub::HookScript("TdGame.TdSPGame.InitGame",Init) &&
        ub::HookScript("TdGame.TdSPGame.OnPlayerDead",Death) &&
        ub::HookScript("TdGame.TdSPLevelRace.OnPlayerDead",Death) &&
        ub::HookScript("TdGame.TdSPStoryGame.ResetLevel",Loading) &&
        ub::HookScript("TdGame.TdSPStoryGame.OnScriptLevelsReloaded",Resume) &&
        ub::HookScript("TdGame.TdCheckpointManager.SetNewCheckpoint",StoryGate) &&
        ub::HookScript("TdGame.TdSPGame.OnLevelCompleted",StoryFinish) &&
        ub::HookScript("TdGame.TdSPLevelRace.OnLevelCompleted",StoryFinish) &&
        ub::HookScript("TdGame.TdSPTimeTrialGame.RaceInProgress.BeginState",TrialBegin) &&
        ub::HookScript("TdGame.TdSPTimeTrialGame.RaceInProgress.ProcessCheckpointCompleted",TrialGate) &&
        ub::HookScript("TdGame.TdSPTimeTrialGame.RaceInProgress.RaceCompleted",TrialFinish) &&
        ub::HookScript("TdGame.TdSPTimeTrialGame.RaceInProgress.EndState",TrialEnd);
}
void Ready();
void Post(float) { source.Post(); }
UB_MODULE(splits, "Splits", Early, Ready, nullptr, nullptr);
void Apply() {
    const bool want = panelOn || pipeOn;
    if (want && !worker) {
        try {
            auto w = std::make_unique<Worker>();
            if (!w->Begin()) return ub::Log("SKIP Splits: worker unavailable");
            worker = w.release(); // process lifetime, never join during DLL detach
        } catch (const std::exception&) { return ub::Log("SKIP Splits: allocation failed"); }
    }
    if (!worker) return;
    if (panelOn) panel::game::Enable();
    Event e{Kind::Options};
    e.panel = panelOn;
    e.send = pipeOn;
    if (want && source.running) {
        if (source.game != CurrentGame() || source.fixed != fields.Fixed()) source.Leave();
        else {
            e.now = NowUs();
            e.game = source.Elapsed();
            if ((source.trial || source.race) && e.game < 0) source.Leave();
        }
    }
    capture.Options(*worker,e);
    display.store(panelOn ? worker : nullptr);
}
void Ready() {
    ub::consoleOpened = [](void* game) {
        if (!enabled || game != source.game || source.race || source.trial ||
            !(source.pending || source.running)) return;
        worker->Push({Kind::Discard});
        source = {};
        source.game = game; // wait for the next real chapter start
    };
    fields.original62 = (bool(*)())ub::Want("Original62");
    if (!Install()) return ub::Log("SKIP Splits: incompatible fields or hooks");
    enabled = true;
    splits_module.postTick = Post;
    panelOn = ub::CfgBool("Splits","Panel",false);
    pipeOn = ub::CfgBool("Splits","LiveSplit",false);
    ub::RegisterMenuSetting("Splits","Panel",[](const char* v){ panelOn = *v == '1'; Apply(); });
    ub::RegisterMenuSetting("Splits","LiveSplit",[](const char* v){ pipeOn = *v == '1'; Apply(); });
    Apply();
}
} // namespace
