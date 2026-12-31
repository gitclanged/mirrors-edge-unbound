// link: user32.lib
#include "../src/input/quick_keys.cpp"
#include <cassert>
#include <initializer_list>
namespace ub {
void* FindObject(const char*,const char*) { return nullptr; }
int FieldOffset(void*,const char*) { return -1; }
bool IsA(const void*,const void*) { return true; }
bool HookScript(const char*,ScriptHandler) { return false; }
static unsigned during;
void ScriptCall::original() { assert(!done); done = true; during = field<unsigned>(0x1E4); }
}
static void ConsoleChecks() {
    assert(!strcmp(names[Console],"Console"));
    assert(!keys[Console]);
    for (auto mode : {Other,TimeTrial,Speedrun}) {
        Play p;
        p.mode = mode;
        assert(!developer.Offline(p));
    }
    auto allowed = [](const wchar_t* line) {
        int size = int(wcslen(line))+1;
        return StoryCommand({line,size,size});
    };
    for (auto line : {L"SwitchMesh",L"freeflightcamera",L"Stat FPS",L"Camera 1st",L"FOV 30",L"fov 120"})
        assert(allowed(line));
    for (auto line : {L"",L"FOV 29",L"FOV 121",L"FOV 1e2",L"FOV -90",L"FOV 90|quit",
                      L"SwitchMesh\nquit",L"Stat FPS;quit",L"Stat FPS|exec file",L"setbind K suicide",
                      L"open 127.0.0.1",L"start Edge_p?Game=TdGame.TdSPLevelRace",L"exec file"})
        assert(!allowed(line));
    assert(!StoryCommand({nullptr,2,2}));
    assert(!StoryCommand({L"Suicide\0|quit",14,14}));
    assert(!StoryCommand({L"Suicide",8,7}));

    // A menu's StartGame call also uses ConsoleCommand. Only interactive
    // submissions should get blocked outside an active offline session.
    alignas(8) unsigned char console[0x200]{};
    ub::Frame sender{};
    struct { ub::Frame f; ub::Frame* caller; } frame{{},&sender};
    sender.object = console;
    ub::ScriptCall call{console,frame.f,nullptr,false};
    Command(call);
    assert(!call.done);
    sender.object = &frame;
    Command(call);
    assert(call.done);
    keys[Console] = 7;
    Name down[] = {{7,0}};
    assert(Pressed({down,1,1}) == Console);
    keys[Console] = 0;
}
int main() {
    Ready();
    assert(!quickKeys_module.postTick);
    ConsoleChecks();
    ub::Shortcuts taken;
    taken.Read();
    for (auto name : {"F5","f6","F7","F8","F9"}) assert(taken.Reserved(name));
    strcpy_s(taken.hot[0],"K");
    assert(taken.Reserved("F5") && taken.Reserved("k") && !taken.Reserved("f11"));
    assert(taken.ReservedForPhoto("K") && !taken.ReservedForPhoto("F11"));
    hold.Update(Level,true,1.);
    tilt = 30;
    Suspend(nullptr);
    assert(!tilt && hold.Update(Level,true,5.) == None && hold.Update(Level,true,6.) == None);
    assert(hold.Update(None,true,7.) == None && hold.Update(Checkpoint,true,8.) == Checkpoint);
    ub::inPhoto = true;
    keys[Mouse5] = 1;
    assert(Mouse(nullptr,WM_XBUTTONDOWN,MAKEWPARAM(0,XBUTTON2),0,1,0) && !thumb);
    assert(!Mouse(nullptr,WM_MOUSEHWHEEL,MAKEWPARAM(0,120),0,1,0) && !tilt);
    keys[Mouse5] = 0;
    ub::inPhoto = false;
    assert(taken.Reserved("K",1) && !taken.Reserved("K",0) && !taken.Reserved("F1"));
    Hold h;
    assert(h.Update(Hud,true,0) == Hud);
    assert(h.Update(Hud,true,1) == None);
    h.Update(None,true,2);
    assert(h.Update(Hud,false,3) == None);
    assert(h.Update(Hud,true,4) == None);
    assert(h.Update(Multiple,true,5) == None);
    assert(h.Update(Checkpoint,true,6) == None);
    h.Update(None,true,7);
    assert(h.Update(Checkpoint,true,8) == Checkpoint);
    for (int key : {int(Level),int(Trial)}) {
        for (int rate : {30,62,144,1000,2400}) {
            h = {};
            int count = 0;
            for (int i = 0; i < rate; ++i) {
                double now = double(i)/rate;
                if (h.Update(key,true,now) == key) {
                    assert(now >= .4 && now < .4+1./rate);
                    ++count;
                }
            }
            assert(count == 1);
        }
        h = {};
        assert(h.Update(key,true,0) == None);
        assert(h.Update(key,true,.399) == None);
        assert(h.Update(key,false,.4) == None);
        assert(h.Update(key,true,.9) == None);
    }
    keys[Checkpoint] = 4; keys[Trial] = 7;
    Name down[] = {{4,1},{7,0},{4,0}};
    assert(Pressed({down,2,3}) == Trial);
    assert(Pressed({down,3,3}) == Multiple);
    assert(Pressed({down,3,2}) == None);
    Bind b{{7,0},{L"Jump",5,5},0};
    assert(Bound({&b,1,1},7) && !Bound({&b,1,1},4));
    alignas(8) unsigned char hud[0x200]{};
    ub::Frame f{};
    for (bool hide : {false,true}) for (unsigned flags : {0x12u,0x10u}) {
        hidden = hide;
        ub::ScriptCall call{hud,f,nullptr,false};
        call.field<unsigned>(0x1E4) = flags;
        Draw(call);
        assert(call.done && ub::during == (hide ? flags & ~2u : flags));
        assert(call.field<unsigned>(0x1E4) == flags);
    }
}
