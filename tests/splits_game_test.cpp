// link: user32.lib gdi32.lib shell32.lib
// Exercise the actual bridge with deterministic script messages, no running game.
#include "../src/ui/splits.cpp"
#include <cassert>
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool IsA(const void*,const void*) { return false; }
bool HookScript(const char*,ScriptHandler) { return false; }
void ScriptCall::original() {}
}

namespace {
Event StartAt(int64_t now, int chapter = -1, bool fixed = false) {
    Event e{Kind::Start,now};
    e.chapter = chapter;
    e.fixed = fixed;
    if (chapter < 0) {
        e.game = 0;
        strcpy_s(e.text,"TT_EdgeA01_p");
    }
    return e;
}
void TogglePanel() {
    Worker w;
    w.wake = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    assert(w.wake);
    auto& s = w.session;
    assert(!s.pipe.IsEnabled());
    auto drain = [&] {
        while (w.read.load() != w.write.load()) s.Handle(w.queue[w.read++ % Worker::capacity]);
        assert(!w.overflow);
    };
    auto panel = [&](bool on,int64_t now=0,int64_t game=-1) {
        worker = &w;
        Event opt{Kind::Options,now,game};
        opt.panel = panelOn = on;
        capture.Options(w,opt);
        drain();
    };
    capture.Record(StartAt(1000000,0,true));
    capture.Record({Kind::Checkpoint,2000000,-1,"Roof"});
    capture.Record({Kind::Loading,3000000});
    assert(!capture.active && !w.write && capture.count==3);
    panel(true,5000000);
    assert(s.show && s.local.timer->Elapsed()==2000000 && s.whole.timer->Elapsed()==2000000);
    assert(s.local.timer->CurrentRun().times[0].gameUs==1000000);
    assert(s.local.timer->CurrentRun().mode==kMode62);
    unsigned revision = s.revision;
    panel(false);
    capture.Record({Kind::Resume,6000000});
    capture.Record({Kind::Checkpoint,8000000,-1,"Door"});
    panel(true,10000000);
    assert(s.revision!=revision && s.revision==w.bitmap.requestedRevision);
    assert(s.local.timer->Elapsed()==6000000 && s.local.timer->Elapsed(Clock::Real)==9000000);
    assert(s.local.timer->CurrentRun().times[1].gameUs==4000000);
    assert(s.local.timer->GetRoute().attempts==1 && !s.sending);
    panel(false);
    capture.Record({Kind::Finish,11000000});
    drain();
    assert(!s.local.timer && !s.whole.timer);

    capture.Record(StartAt(12000000));
    capture.Record({Kind::Checkpoint,14000000,1550000,"Gate"});
    panel(false);
    assert(!capture.active && !s.local.timer && capture.count==2);
    panel(true,16000000,3123456);
    assert(s.local.timer->Elapsed()==3123456 && s.local.timer->CurrentRun().times[0].gameUs==1550000);
    capture.Record({Kind::Finish,18000000,4789123});
    drain();
    assert(s.local.timer->IsFinished() && s.local.timer->Elapsed()==4789123);
    panel(false);
    capture.Leave();
    auto race = StartAt(20000000,2);
    race.race = true;
    capture.Record(race);
    Event join{Kind::Options,23000000,1432567};
    join.panel = panelOn = true;
    join.send = true;
    capture.Options(w,join);
    drain();
    assert(s.local.timer->Elapsed()==1432567 && !s.whole.timer);
    assert(!s.sending && s.pipe.IsEnabled() && s.pipe.SetPipeName(L"\\\\.\\pipe\\unused-cold-join"));
    panel(false);
    capture.Leave();
    capture.Record(StartAt(0));
    for (unsigned i=0; i<std::size(capture.prefix); ++i)
        capture.Record({Kind::Checkpoint,i,0,"Gate"});
    panel(true,30000000,1000000);
    assert(!s.local.timer && !capture.active);
    panel(false);
    worker = nullptr;
    CloseHandle(w.wake);
}
void Trials(Session& s) {
    for (int i = 0; i < 2; ++i) {
        const int64_t base = 40000000LL*i;
        s.Handle(StartAt(base));
        assert(!strcmp(s.View().body.title,"TT EdgeA01"));
        s.Handle({Kind::Checkpoint,base+5000000,Seconds(13.75f-8.625f),"Gate_1"});
        s.Handle({Kind::Death,base+6000000});
        s.Handle({Kind::Checkpoint,base+7000000,6000000,"Gate_1"});
        s.Handle({Kind::Finish,base+10000000,Seconds((i ? 20.125f : 21.25f)-10.f)});
        auto& route = s.local.timer->GetRoute();
        assert(route.complete && route.segments.size()==2 && route.attempts==i+1);
        auto pb = Best(route,kModeEveryFrame);
        assert(pb && pb->times[0].gameUs==5125000 && pb->times[0].us==5000000);
        if (i) {
            auto v = s.View();
            assert(!strcmp(v.timer,"10.125") && v.timerTone==DeltaTone::Gain);
            assert(!strcmp(v.body.rows[1].delta,"-1.13"));
        }
    }
    s.Handle(StartAt(90000000,-1,true));
    assert(!Best(s.local.timer->GetRoute(),kMode62));
    s.Handle({Kind::Checkpoint,94000000,4000000,"Gate_1"});
    s.Handle(StartAt(100000000,-1,true));
    s.Handle({Kind::Leave});
    s.history.writer.Flush();
    Route route;
    for (auto mode : {kMode62,kModeEveryFrame}) {
        assert(LoadRouteFile(RouteFilePath(s.history.folder,"TT_EdgeA01_p",mode),route));
        assert(route.attempts==2);
        assert(route.runs.size()==(!strcmp(mode,kMode62) ? 1u : 2u));
        assert(route.runs[0].finished==!!strcmp(mode,kMode62));
    }
}
void Console(Session& s) {
    Ready();
    Worker w;
    w.wake = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    assert(w.wake && ub::consoleOpened);
    worker = &w;
    enabled = true;
    source.game = &s;
    source.running = true;
    source.race = true;
    ub::consoleOpened(&s);
    source.race = false;
    source.trial = true;
    ub::consoleOpened(&s);
    source.trial = false;
    ub::consoleOpened(&w);
    assert(source.running && !w.write.load());
    s.Handle(StartAt(0,0));
    s.Handle({Kind::Checkpoint,1000000,-1,"Office"});
    ub::consoleOpened(&s);
    assert(!source.running && source.game == &s && w.write.load() == 1);
    assert(w.queue[0].kind == Kind::Discard);
    s.Handle(w.queue[0]);
    s.Handle({Kind::Finish,2000000});
    assert(!s.local.timer && !s.whole.timer);
    assert(s.history.routes.at(s.local.path).runs.empty());
    assert(s.history.routes.at(s.whole.path).runs.empty());
    source = {};
    enabled = false;
    worker = nullptr;
    CloseHandle(w.wake);
}
void Chapters(Session& s) {
    for (int chapter=0; chapter<int(std::size(chapters)); ++chapter) {
        int64_t t = 30000000LL*chapter;
        s.Handle(StartAt(t,chapter));
        s.Handle({Kind::Death,t+2000000});
        s.Handle({Kind::Loading,t+3000000});
        s.Handle({Kind::Time,t+4000000});
        assert(s.local.timer->Elapsed()==3000000);
        s.Handle({Kind::Resume,t+6000000});
        s.Handle({Kind::Checkpoint,t+7000000,-1,"Office"});
        s.Handle({Kind::Finish,t+10000000});
        if (!chapter) {
            s.history.writer.Flush();
            Route snapshot;
            assert(LoadRouteFile(RouteFilePath(s.history.folder,"full_game",kModeEveryFrame),snapshot));
            assert(snapshot.runs.size()==1 && !snapshot.runs[0].finished);
            assert(snapshot.runs[0].times[0].gameUs==7000000);
        }
        auto& run = s.local.timer->CurrentRun();
        assert(run.times[0].gameUs==4000000 && run.times[1].gameUs==7000000);
    }
    auto& full = s.whole.timer->CurrentRun();
    assert(full.finished && full.times.size()==10);
    assert(s.whole.timer->GetRoute().runs.size()==1);
    assert(full.times.back().us==280000000 && full.times.back().gameUs==70000000);
    s.Handle(StartAt(310000000,0));
    s.Handle({Kind::Finish,311000000});
    s.Handle(StartAt(312000000,2));
    assert(!s.whole.timer);
    s.Handle({Kind::Leave});
    auto race = StartAt(320000000,0);
    race.race=true;
    race.game=0;
    s.Handle(race);
    assert(!s.whole.timer);
    s.Handle({Kind::Finish,330000000,8456123});
    assert(s.local.timer->Elapsed()==8456123);
}
void Locked(Session& s) {
    auto file = RouteFilePath(s.history.folder,"locked",kModeEveryFrame);
    Route original;
    original.key="locked";
    original.attempts=27;
    assert(SaveRouteFile(file,original,kModeEveryFrame));
    auto lock = CreateFileW(file.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    assert(lock!=INVALID_HANDLE_VALUE);
    Event e = StartAt(0);
    strcpy_s(e.text,"locked");
    s.Handle(e);
    assert(s.local.path.empty());
    CloseHandle(lock);
    s.Handle({Kind::Finish,5000000,4900000});
    s.Handle({Kind::Leave});
    s.history.writer.Flush();
    Route after;
    assert(LoadRouteFile(file,after) && after.attempts==27 && after.runs.empty());
    s.Handle(e);
    assert(s.local.timer->GetRoute().attempts==28);
    s.Handle({Kind::Leave});
}
void LabelsAndFutureFile(Session& s) {
    auto e = StartAt(0);
    strcpy_s(e.text,"TT_Labels_p");
    s.Handle(e);
    int n=0;
    for (int id : {5,6,7,3,1,2,4,9,8}) {
        Event gate{Kind::Checkpoint,++n*1000000LL,n*1000000LL};
        sprintf_s(gate.text,"TdTimerCheckpoint_%d",id);
        s.Handle(gate);
        auto v=s.View();
        assert(std::string(v.body.rows[v.body.rowCount-1].name)=="Checkpoint "+std::to_string(n));
        assert(s.local.timer->GetRoute().segments.back()==gate.text);
    }
    s.Handle({Kind::Finish,10000000,10000000});
    auto v=s.View();
    assert(!strcmp(v.body.rows[0].name,"Checkpoint 4") && !strcmp(v.body.rows[6].name,"Finish"));
    s.Handle(StartAt(0,1,true));
    s.Handle({Kind::Checkpoint,1000000,-1,"After_Intro"});
    assert(!strcmp(s.View().body.rows[0].name,"After Intro"));
    assert(s.local.timer->GetRoute().segments[0]=="After_Intro");
    s.Handle({Kind::Leave});

    strcpy_s(e.text,"TT_Future_p");
    auto file=RouteFilePath(s.history.folder,e.text,kModeEveryFrame);
    std::string future="unbound-splits 2\nextra field\n";
    assert(detail::AtomicWriteText(file,future,nullptr));
    s.Handle(e);
    assert(s.local.path.empty() && s.local.timer->IsRunning());
    s.Handle({Kind::Finish,1000000,1000000});
    s.history.writer.Flush();
    std::string data;
    assert(detail::ReadClassified(file,data,nullptr)==detail::ReadKind::Ok && data==future);
    s.Handle({Kind::Leave});
}
void LiveCells() {
    SplitsPanel p;
    panel::game::Book book{};
    assert(p.Make(1440,book,D3DFMT_A16B16G16R16F));
    panel::game::Font title, mode, value;
    assert(title.Make(p.Px(24),book,panel::game::Headline));
    assert(mode.Make(p.Px(17),book,panel::game::Regular));
    assert(value.Make(p.Px(17),book,panel::game::Bold));
    assert(title.Width("TT EdgeA01")+mode.Width("Every frame")+2*p.Px(14)+p.Px(10)<=p.Width());
    int pitch = p.Width()*8;
    std::vector<BYTE> pixels(pitch*p.Height());
    SplitsView v{};
    v.running=true;
    v.body.rowCount=1;
    v.body.rows[0].active=true;
    // Updating the live difference must not erase digits in a long split.
    strcpy_s(v.body.rows[0].time,"87600:00:00.000");
    RECT main{},delta{};
    assert(p.Compose(v,0,pixels.data(),pitch,&main,&delta)==RedrawResult::Full);
    strcpy_s(v.timer,"10.123");
    strcpy_s(v.body.rows[0].delta,"+0.12");
    assert(p.Compose(v,16666,pixels.data(),pitch,&main,&delta)==RedrawResult::None);
    assert(p.Compose(v,16667,pixels.data(),pitch,&main,&delta)==RedrawResult::TimerOnly);
    assert(main.top==p.TimerRect().top && delta.left>0 && delta.bottom<main.top);
    assert(delta.right + p.Px(5) + value.Width(v.body.rows[0].time) <= p.Width()-p.Px(14));
    auto result = pixels;
    p.Invalidate();
    assert(p.Compose(v,20000,pixels.data(),pitch)==RedrawResult::Full && pixels==result);

    // External callers can supply a full buffer without a terminator.
    v.body.rowCount=kMaxPanelRows+3;
    memset(v.timer,'1',sizeof v.timer);
    memset(v.body.rows[0].delta,'9',sizeof v.body.rows[0].delta);
    p.Invalidate();
    assert(p.Compose(v,40000,pixels.data(),pitch)==RedrawResult::Full);
    v.timer[sizeof v.timer-1]=0;
    v.body.rows[0].delta[sizeof v.body.rows[0].delta-1]=0;
    v.body.rowCount=kMaxPanelRows;
    assert(p.Compose(v,60000,pixels.data(),pitch)==RedrawResult::None);
}
void LocalPipe() {
    wchar_t name[96];
    swprintf_s(name,L"\\\\.\\pipe\\ub-splits-bridge-%lu",GetCurrentProcessId());
    HANDLE server = CreateNamedPipeW(name,PIPE_ACCESS_INBOUND,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,1,4096,4096,0,nullptr);
    assert(server!=INVALID_HANDLE_VALUE);
    Session s;
    s.pipe.SetEnabled(false);
    assert(s.pipe.SetPipeName(name)); // Off alone must leave the client unstarted.
    Event options{Kind::Options};
    options.send=true;
    s.Handle(options);
    assert(!s.show);
    s.Handle(StartAt(0,1));
    assert(!s.pipe.SetPipeName(name));
    s.Handle({Kind::Checkpoint,1000000,-1,"Office"});
    s.Handle({Kind::Loading,2000000});
    s.Handle({Kind::Resume,4000000});
    s.Handle({Kind::Finish,5500000});
    s.pipe.FlushForTest();
    char buf[4096]{};
    DWORD n{};
    assert(ReadFile(server,buf,sizeof buf-1,&n,nullptr));
    assert(strstr(buf,"reset\r\nstarttimer\r\ninitgametime\r\n")==buf);
    assert(strstr(buf,"setgametime 00:00:01.000000\r\nsplit\r\n"));
    assert(strstr(buf,"pausegametime\r\n") && strstr(buf,"unpausegametime\r\n"));
    assert(strstr(buf,"setgametime 00:00:03.500000\r\nsplit\r\n"));
    assert(s.pipe.Stop(200));
    CloseHandle(server);
    server=CreateNamedPipeW(name,PIPE_ACCESS_INBOUND,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,1,4096,4096,0,nullptr);
    assert(server!=INVALID_HANDLE_VALUE && s.pipe.SetPipeName(name));
    assert(s.pipe.Reset());
    s.pipe.FlushForTest();
    assert(ReadFile(server,buf,sizeof buf-1,&n,nullptr) && std::string_view(buf,n)=="reset\r\n");
    assert(s.pipe.Stop(200));
    CloseHandle(server);
}
}
int main() {
    TogglePanel();
    Session s;
    auto folder = std::filesystem::absolute("build")/("ub-splits-game-"+std::to_string(GetCurrentProcessId()));
    assert(std::filesystem::create_directory(folder));
    s.history.folder=folder;
    s.pipe.SetEnabled(false);
    Trials(s);
    Console(s);
    Chapters(s);
    Locked(s);
    LabelsAndFutureFile(s);
    LiveCells();
    LocalPipe();
    assert(s.history.writer.Stop(500));
    assert(s.pipe.Stop(200));
    std::filesystem::remove_all(folder);
    puts("Splits game bridge passed");
}
