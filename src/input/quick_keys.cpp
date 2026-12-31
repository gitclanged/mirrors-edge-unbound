// Optional, game-thread only. Use the same PressedKeys as PlayerInput.
// Never manufacture a pause scene or change a save, timer or player state.
#include "../core/script.h"
#include "../ui/offline.h"
#include "shortcuts.h"
#include <commctrl.h>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#pragma comment(lib,"comctl32.lib")

namespace {
using ub::At;
using ub::Global;
using Name = ub::viewport::FName;
template<class T> struct Array {
    T* data; int n, max;
    bool Valid(int limit) const { return n >= 0 && n <= max && n <= limit && (!n || data); }
};
struct String { const wchar_t* data; int n, max; };
struct Bind { Name key; String command; unsigned modifiers; };
enum Action { Checkpoint, Level, Trial, Hud, Console, Mouse5, TiltLeft, TiltRight, Count, None = -1, Multiple = -2 };
constexpr auto& names = ub::Shortcuts::quick;
static_assert(_countof(names) == Count);
int keys[Count];
enum Mode { Other, Story, TimeTrial, Speedrun };

struct Hold {
    int last = None;
    double since{};
    bool armed{};
    int Update(int key, bool playing, double now) {
        if (last == Multiple && key != None) return None;
        if (key != last) {
            last = key;
            armed = playing && key >= 0;
            since = now;
        }
        if (!playing) armed = false;
        if (!armed || ((key == Level || key == Trial) && now - since < .4)) return None;
        armed = false;
        return key;
    }
} hold;

struct Types {
    void *pc, *pawn, *input, *story, *trial, *race, *running, *hud, *trialHud, *store, *hudScene;
    void *canLoad, *checkpoint, *start, *restart, *blink;
    static void* Function(const char* path, int bytes) {
        auto f = ub::FindObject("Function",path);
        if (f && At<uintptr_t>(f,0xAC) == 0x1148D50 && !At<WORD>(f,0x94) &&
            At<WORD>(f,0xA2) == bytes && (At<unsigned>(f,0x90) & 2)) return f;
        ub::Log("SKIP QuickKeys: incompatible %s (size %d)",path,f ? At<WORD>(f,0xA2) : -1);
        return nullptr;
    }
    bool ResolveInput() {
        pc = ub::FindObject("Class","TdGame.TdPlayerController");
        input = ub::FindObject("Class","TdGame.TdPlayerInput");
        hudScene = ub::FindObject("Class","TdGame.TdUIScene_HUD");
        auto world = ub::FindObject("Class","Engine.WorldInfo");
        auto ui = ub::FindObject("Class","TdGame.TdUIInteraction");
        auto scenes = ub::FindObject("Class","TdGame.TdGameUISceneClient");
        return pc && input && hudScene && ub::FieldOffset(pc,"PlayerInput") == 0x420 &&
            ub::FieldOffset(pc,"WorldInfo") == 0x9C && ub::FieldOffset(world,"Pauser") == 0xC54 &&
            ub::FieldOffset(scenes,"ActiveScenes") == 0xF8 && ub::FieldOffset(ui,"BlockUIInputSemaphore") == 0x1A8;
    }
    bool Resolve() {
        pawn = ub::FindObject("Class","TdGame.TdPlayerPawn");
        story = ub::FindObject("Class","TdGame.TdSPStoryGame");
        trial = ub::FindObject("Class","TdGame.TdSPTimeTrialGame");
        race = ub::FindObject("Class","TdGame.TdSPLevelRace");
        running = ub::FindObject("State","TdGame.TdSPTimeTrialGame.RaceInProgress");
        hud = ub::FindObject("Class","TdGame.TdSPHUD");
        trialHud = ub::FindObject("Class","TdGame.TdTimeTrialHUD");
        store = ub::FindObject("Class","TdGame.UIDataStore_TdGameData");
        auto world = ub::FindObject("Class","Engine.WorldInfo");
        canLoad = Function("TdGame.TdPlayerController.CanLoadFromLastCheckpoint",4);
        checkpoint = Function("TdGame.TdSPGame.RestartFromLastCheckpoint",0);
        start = Function("TdGame.UIDataStore_TdGameData.StartGame",56);
        restart = Function("TdGame.TdSPLevelRace.RestartRace",0);
        blink = Function("TdGame.TdTimeTrialHUD.TriggerRestartRaceblink",0);
        return pc && pawn && input && story && trial && race && running && hud && trialHud && store &&
            canLoad && checkpoint && start && restart && blink &&
            ub::FieldOffset(pc,"Pawn") == 0x1C0 &&
            ub::FieldOffset(pc,"myHUD") == 0x338 && ub::FieldOffset(pc,"bCinematicMode") == 0x2EC &&
            ub::FieldOffset(pawn,"Health") == 0x2B8 && ub::FieldOffset(pawn,"MovementState") == 0x4FE &&
            ub::FieldOffset(input,"PressedKeys") == 0x84 && ub::FieldOffset(input,"Bindings") == 0x6C &&
            ub::FieldOffset(world,"Game") == 0xCC4 &&
            ub::FieldOffset(world,"StreamingLevels") == 0xBEC && ub::FieldOffset(hud,"bShowHUD") == 0x1E4 &&
            ub::FieldOffset(story,"TdGameData") == 0x368 && ub::FieldOffset(story,"bShouldSaveCheckpointProgress") == 0x380 &&
            ub::FieldOffset(start,"LevelName") == 0 && ub::FieldOffset(start,"GameMode") == 24 &&
            ub::FieldOffset(start,"bShouldSaveCheckpointProgress") == 48 &&
            ub::FieldOffset(start,"bAllowSPLevelAchievements") == 52 &&
            ub::Same(0xB8E5D0,"\x56\x8B\xF1\x8B\x0D\xA4\xBC\xFF\x01",9,"actor event") &&
            ub::Same(0x114AB80,"\x55\x8B\xEC\x6A\xFF\x68\x58\xD6\x9C\x01",10,"game data event");
    }
} types;
bool hidden;
void* player;
void* reaction;
void Draw(ub::ScriptCall& c) {
    // Keep PostRender, fade callbacks and the independent subtitle/UI passes.
    auto& flags = c.field<unsigned>(0x1E4);
    if (!hidden || !(flags & 2) || !ub::IsA(c.self,types.hud)) return c.original();
    flags &= ~2u;
    c.original();
    flags |= 2;
}

bool Menu(void* viewport, bool typing = false) {
    auto console = At<void*>(viewport,0x60);
    auto state = console ? At<void*>(console,0x18) : nullptr;
    // Includes chat (Typing). The neutral state node is the console class.
    if (!typing && state && At<void*>(state,0x1C) != ub::ClassOf(console)) return true;
    auto ui = At<void*>(viewport,0x5C);
    auto client = ui ? At<void*>(ui,0x78) : nullptr;
    if (!client || At<int>(ui,0x1A8)) return true;
    auto scenes = At<Array<void*>>(client,0xF8);
    if (!scenes.Valid(64)) return true;
    for (int i = 0; i < scenes.n; ++i)
        if (auto s = scenes.data[i]; s && !ub::IsA(s,types.hudScene) && At<BYTE>(s,0x1EC)) return true;
    return false;
}
bool Streaming(void* world) {
    auto levels = At<Array<void*>>(world,0xBEC);
    if (!levels.Valid(1024)) return true;
    for (int i = 0; i < levels.n; ++i) if (auto l = levels.data[i]) {
        unsigned f = At<unsigned>(l,0x60);
        if ((f & 0x180) && ((f & 7) != 1 || !At<void*>(l,0x44))) return true;
    }
    return false;
}
bool InFront() {
    HWND w = GetForegroundWindow();
    return w && w == GetActiveWindow();
}
struct Play {
    void *view{}, *pc{}, *input{}, *pawn{}, *world{}, *game{}, *hud{};
    Mode mode{};
    bool Local() {
        auto e = Global<void*>(0x1FF8B20);
        if (!e || At<int>(e,0x2C0) != 1 || !(view = At<void*>(e,0x2C8))) return false;
        auto users = At<void**>(e,0x2BC);
        pc = users && *users ? At<void*>(*users,0x40) : nullptr;
        if (!pc || ub::ClassOf(pc) != types.pc) return false;
        input = At<void*>(pc,0x420);
        world = At<void*>(pc,0x9C);
        return world && ub::IsA(input,types.input);
    }
    bool Live() {
        if (!Local()) return false;
        pawn = At<void*>(pc,0x1C0);
        game = At<void*>(world,0xCC4);
        hud = At<void*>(pc,0x338);
        auto cls = game ? ub::ClassOf(game) : nullptr;
        mode = cls == types.story ? Story : cls == types.trial ? TimeTrial : cls == types.race ? Speedrun : Other;
        return mode != Other && ub::IsA(hud,types.hud) &&
            pawn && ub::ClassOf(pawn) == types.pawn && At<void*>(pawn,0x1CC) == pc &&
            At<int>(pawn,0x2B8) > 0 && !(At<unsigned>(pawn,0x3C) & 0x40) && !(At<unsigned>(pawn,0x1E4) & 0x80000);
    }
    bool Allowed(bool checkFocus = true, bool typing = false) const {
        if ((At<unsigned>(pc,0x2EC) & 0x9C200) || At<void*>(pc,0x570) || At<BYTE>(pawn,0x4FE) == 93 ||
            At<BYTE>(pc,0x2FD) || At<BYTE>(pc,0x2FE) || At<BYTE>(pc,0x575) || At<void*>(world,0xC54) ||
            At<int>(hud,0x4CC) || (At<unsigned>(world,0x1D0) & 0x2100) || Menu(view,typing)) return false;
        if (mode == TimeTrial) {
            auto state = At<void*>(game,0x18);
            if (!state || At<void*>(state,0x1C) != types.running) return false;
        }
        if (mode == Speedrun && ((At<unsigned>(game,0x3C8) & 1) || At<void*>(game,0x3D0))) return false;
        if (!checkFocus) return true; // Output thread checks focus independently before sending.
        return InFront();
    }
};

// Even offline, arbitrary commands could bind a second key, change class
// defaults or start a race. Only pass single commands local to this run.
bool StoryCommand(String s) {
    if (!s.data || s.n < 2 || s.n > 32 || s.n > s.max || s.data[s.n-1]) return false;
    for (int i = 0; i < s.n-1; ++i)
        if (s.data[i] < 32 || s.data[i] > 126) return false;
    for (auto cmd : {L"FreeFlightCamera",L"SwitchMesh",L"Camera 1st",L"Camera 3rd",L"ListWeapons",
                     L"Suicide",L"Stat FPS",L"Stat Unit",L"Stat Game",L"Stat Levels",L"Stat None"})
        if (!_wcsicmp(s.data,cmd)) return true;
    if (_wcsnicmp(s.data,L"FOV ",4)) return false;
    int angle = 0;
    if (s.n > 8) return false;
    for (int i = 4; i < s.n-1; ++i) {
        if (s.data[i] < L'0' || s.data[i] > L'9') return false;
        angle = angle * 10 + s.data[i] - L'0';
    }
    return angle >= 30 && angle <= 120;
}

int Index(const char* key);
struct DeveloperConsole {
    ub::OfflineBoards boards;
    void *cls, *begin, *inputKey, *active, *world;
    int target, escape;

    bool Offline(const Play& p) const {
        // Level races inherit from story. Play::Live uses exact classes.
        if (p.mode != Story || At<void*>(p.game,0x9C) != p.world ||
            At<void*>(p.pc,0x478) != At<void*>(p.game,0x308) || !boards.Offline(p.game)) return false;
        auto current = Global<void*>(0x1FFBCA4);
        auto level = current ? At<void*>(current,0x50) : nullptr;
        auto actors = level && At<int>(level,0x40) > 0 ? At<void**>(level,0x3C) : nullptr;
        auto console = At<void*>(p.view,0x60);
        return actors && *actors == p.world && console && !At<void*>(console,target);
    }
    using Event = void(__thiscall*)(void*,void*,void*,void*);
    void Type() {
        String empty{};
        ((Event)ub::VT(active,0xF4))(active,begin,&empty,nullptr);
    }
    void Open(const Play& p) {
        auto console = At<void*>(p.view,0x60);
        if (!console || ub::ClassOf(console) != cls || ub::VT(console,0xF4) != 0x114AB80 ||
            !Offline(p) || Streaming(p.world)) return;
        active = console;
        world = p.world;
        if (ub::consoleOpened) ub::consoleOpened(p.game);
        Type();
    }
    bool Allowed(const Play& p) const {
        return active && p.world == world && At<void*>(p.view,0x60) == active &&
            Offline(p) && p.Allowed(true,true) && !Streaming(p.world);
    }
    void Check(const Play& p, bool live) {
        // The viewport survives travel. Discard a pending line on lost
        // control, even if the player never presses Enter.
        auto engine = Global<void*>(0x1FF8B20);
        auto view = engine ? At<void*>(engine,0x2C8) : nullptr;
        if (view && At<void*>(view,0x60) == active && ub::ClassOf(active) == cls &&
            ub::VT(active,0xF4) == 0x114AB80) {
            auto state = At<void*>(active,0x18);
            if (state && At<void*>(state,0x1C) != cls) {
                if (live && Allowed(p)) return;
                Type(); // Empty the line and return from Open to Typing.
                struct Key { int id; Name key; int event; int rest[5]; };
                // Press clears the console's character capture before release closes it.
                Key args{0,{escape,0},0,{}};
                ((Event)ub::VT(active,0xF4))(active,inputKey,&args,nullptr);
                args.event = 1;
                ((Event)ub::VT(active,0xF4))(active,inputKey,&args,nullptr);
            }
        }
        active = nullptr;
    }
    bool Resolve(ub::ScriptHandler handler) {
        cls = ub::FindObject("Class","TdGame.TdConsole");
        auto view = ub::FindObject("Class","Engine.GameViewportClient");
        begin = Types::Function("Engine.Console.StartTyping",12);
        inputKey = ub::FindObject("Function","Engine.Console.Typing.InputKey");
        constexpr char path[] = "Engine.Console.ConsoleCommand";
        auto command = Types::Function(path,12);
        escape = Index("Escape");
        return cls && view && begin && inputKey && command && escape && boards.Resolve() &&
            ub::FieldOffset(view,"ViewportConsole") == 0x60 && ub::FieldOffset(types.pc,"OnlineSub") == 0x478 &&
            (target = ub::FieldOffset(cls,"ConsoleTargetPlayer")) >= 0 &&
            ub::FieldOffset(begin,"Text") == 0 && ub::FieldOffset(command,"Command") == 0 &&
            At<uintptr_t>(inputKey,0xAC) == 0x1148D50 && !At<WORD>(inputKey,0x94) &&
            At<WORD>(inputKey,0xA2) <= 36 && At<WORD>(inputKey,0xA2) >= 16 &&
            ub::FieldOffset(inputKey,"Key") == 4 && ub::FieldOffset(inputKey,"Event") == 12 &&
            ub::Same(0x114A8EF,"\x89\x7D\xDC\x89\x45\xE0",6,"console caller frame") &&
            ub::HookScript(path,handler);
    }
} developer;

void Command(ub::ScriptCall& c) {
    // Both console states submit on Enter. Menus also call ConsoleCommand
    // (including StartGame) from a different object. Leave those calls alone.
    auto caller = At<ub::Frame*>(&c.f,0x14);
    if (caller && caller->object != c.self) return c.original();
    Play p;
    if (developer.active == c.self && p.Live() && developer.Allowed(p) && StoryCommand(c.local<String>(0)))
        c.original();
    else ub::Log("QuickKeys: blocked console command");
}

bool Bound(Array<Bind> binds, int key) {
    if (!binds.Valid(4096)) return true;
    for (int i = 0; i < binds.n; ++i) {
        auto& b = binds.data[i];
        if (b.key.index == key && !b.key.number && b.command.n > 1) return true;
    }
    return false;
}
int Pressed(Array<Name> down) {
    int key = None;
    if (down.Valid(128)) for (int i = 0; i < down.n; ++i) {
        auto k = down.data[i];
        if (k.number || !k.index) continue;
        for (int j = 0; j < Mouse5; ++j) if (k.index == keys[j]) {
            if (key != None) return Multiple;
            key = j;
        }
    }
    return key;
}
int Call(void* obj, void* fn) {
    if (ub::VT(obj,0xF4) != 0xB8E5D0) return 0;
    int result = 0;
    using Event = void(__thiscall*)(void*,void*,void*,void*);
    ((Event)ub::VT(obj,0xF4))(obj,fn,&result,nullptr);
    return result;
}
void Chapter(const Play& p) {
    // No full restart entry in SPPause. Use Load Level's StartGame with
    // an empty checkpoint, retaining this run's two permissions.
    auto store = At<void*>(p.game,0x368);
    if (!store || ub::ClassOf(store) != types.store || ub::VT(store,0xF4) != 0x114AB80) return;
    auto package = Global<void*>(0x1FFBCA4);
    if (!package) return;
    while (At<void*>(package,0x28)) package = At<void*>(package,0x28);
    char map[96];
    ub::ObjectPath(package,map,sizeof map);
    int n = int(strlen(map));
    if (n < 3 || _stricmp(map+n-2,"_p")) return;
    wchar_t level[96];
    for (int i = 0; i <= n; ++i) {
        if (map[i] && !isalnum((unsigned char)map[i]) && map[i] != '_') return;
        level[i] = map[i];
    }
    constexpr wchar_t story[] = L"TdGame.TdSPStoryGame";
    unsigned flags = At<unsigned>(p.game,0x380);
    struct Args { String name, checkpoint, mode, url; unsigned save, achievements; };
    Args args{{level,n+1,n+1},{},{story,_countof(story),_countof(story)},{},flags & 1,(flags >> 1) & 1};
    using Event = void(__thiscall*)(void*,void*,Args*,void*);
    ((Event)ub::VT(store,0xF4))(store,types.start,&args,nullptr);
}
void Act(const Play& p, int key) {
    if (key == Hud) hidden = !hidden;
    else if (key == Console) developer.Open(p);
    else if (p.mode == Story && !Streaming(p.world) && Call(p.pc,types.canLoad)) {
        if (key == Checkpoint) Call(p.game,types.checkpoint);
        else if (key == Level) Chapter(p);
        else return;
    } else if (key == Trial && p.mode == TimeTrial && ub::IsA(p.hud,types.trialHud)) Call(p.hud,types.blink);
    else if (key == Trial && p.mode == Speedrun) Call(p.game,types.restart);
    else return;
#ifndef UB_RELEASE
    ub::Log("QuickKeys: %s, mode %d, hidden %d",names[key],p.mode,hidden);
#endif
}
// The touchpad shares the quick-key safety checks and checkpoint path.
// The game already has an unbound exec action for reaction time.
void* ControllerPlay(int action, bool checkFocus) {
    Play p;
    if ((ub::Shared().blockInput && !ub::Shared().padPlays) || ub::inPhoto || !p.Live() || !p.Allowed(checkFocus || action != 0)) return nullptr;
    if (action == 1) Act(p,Checkpoint);
    if (action == 2 && reaction) Call(p.pc,reaction);
    return p.pawn;
}

// Stick input also works outside a live run. The game handles cutscenes.
void* ControllerLook() {
    Play p;
    if (ub::Blocked(1) || ub::inPhoto || !p.Local() || At<void*>(p.world,0xC54) ||
        (At<unsigned>(p.world,0x1D0) & 0x2100) || Menu(p.view) || !InFront()) return nullptr;
    return p.input;
}

void Post(float) {
    Play p;
    bool live = p.Live();
    if (developer.active) developer.Check(p,live);
    if (!live || player != p.pawn) {
        player = live ? p.pawn : nullptr;
        hidden = false;
        hold = {};
        if (live) hold.last = Pressed(At<Array<Name>>(p.input,0x84));
        return;
    }
    int key = Pressed(At<Array<Name>>(p.input,0x84));
    if (key == None) { hold = {}; return; }
    if (hold.Update(key,p.Allowed(),ub::Now()) != None && !Bound(At<Array<Bind>>(p.input,0x6C),keys[key]))
        Act(p,key);
}
// WinDrv already receives XBUTTON2. The game's profile only offers the first
// thumb button. Translate configured messages at the window, once, without
// registering another raw device or touching the mouse movement thread.
bool thumb;
int tilt;
void Send(void* view, int key, bool down) {
    auto send = ub::Shared().originalKey;
    if (!send) send = (ub::viewport::InputKey_t)0xB38A30;
    send((char*)view+0x3C,nullptr,At<void*>(view,0x44),0,{keys[key],0},down ? 0 : 1,1,0);
}
void Suspend(void* view) {
    // Wait for a fresh press after resuming, even if a restart was half held.
    hold = {Multiple};
    tilt = 0;
    if (thumb) { thumb = false; Send(view,Mouse5,false); }
}
LRESULT CALLBACK Mouse(HWND w, UINT msg, WPARAM a, LPARAM b, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(w,Mouse,id);
    if (msg == WM_KILLFOCUS) { thumb = false; tilt = 0; }
    bool button = keys[Mouse5] && (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP ||
                                  msg == WM_XBUTTONDBLCLK) && HIWORD(a) == XBUTTON2;
    if (button || msg == WM_MOUSEHWHEEL) {
        if (ub::inPhoto.load()) return button ? TRUE : 0;
        Play p;
        bool live = p.Live() && At<void*>(p.view,0x44) && !ub::Shared().blockInput;
        if (button && msg == WM_XBUTTONUP && thumb) {
            thumb = false;
            if (live) Send(p.view,Mouse5,false);
            return TRUE;
        }
        if (live && p.Allowed()) {
            if (button && msg != WM_XBUTTONUP) {
                if (!thumb) Send(p.view,Mouse5,true);
                thumb = true;
                return TRUE;
            }
            if (!button) {
                int delta = (short)HIWORD(a);
                int key = delta < 0 ? TiltLeft : TiltRight;
                if (keys[key]) {
                    tilt += delta;
                    if (abs(tilt) >= WHEEL_DELTA) {
                        tilt %= WHEEL_DELTA;
                        Send(p.view,key,true);
                        Send(p.view,key,false);
                    }
                    return 0;
                }
            }
        }
    }
    return DefSubclassProc(w,msg,a,b);
}
int Index(const char* key) {
    wchar_t text[64];
    if (!*key || !strcmp(key,"0") || swprintf_s(text,L"%hs",key) < 0) return 0;
    auto entries = Global<char**>(0x204E7D8);
    for (int i = 1; i < Global<int>(0x204E7DC); ++i)
        if (entries[i] && !_wcsicmp(text,(wchar_t*)(entries[i]+0x10))) return i;
    return 0;
}
void Ready();
UB_MODULE(quickKeys, "QuickKeys", nullptr, Ready, nullptr, nullptr);
void Ready() {
    ub::Shortcuts reserved;
    reserved.Read();
    bool any = false;
    for (int i = 0; i < Count; ++i) {
        char value[32];
        ub::CfgStr("Keys",names[i],"0",value,sizeof value);
        if (!*value || !strcmp(value,"0")) continue;
        int key = Index(value);
        if (reserved.Reserved(value)) key = 0;
        if (i < Mouse5) {
            for (int j = 0; j < i; ++j) if (keys[j] == key) key = 0;
        } else {
            char bindable[48];
            sprintf_s(bindable,"TDBND_%s",value);
            for (int j = 0; j < Mouse5; ++j) if (keys[j] == key) key = 0;
            if (!Index(bindable) || !_stricmp(value,"MouseX") || !_stricmp(value,"MouseY")) key = 0;
        }
        if (!key) ub::Log("SKIP QuickKeys: invalid or reserved %s=%s",names[i],value);
        else { keys[i] = key; any = true; }
    }
    const bool controller = ub::Want("Controller.Pad") != nullptr;
    const bool look = controller || ub::Want("GameSir.Read");
    if (!any && !look) return;
    if (!types.ResolveInput()) { ub::Log("SKIP QuickKeys: unrecognised input layout"); return; }
    if (look) ub::controllerLook = ControllerLook;
    if (!any && !controller) return;
    if (!types.Resolve()) { ub::Log("SKIP QuickKeys: unrecognised player or action layout"); return; }
    if (controller) {
        reaction = Types::Function("TdGame.TdPlayerController.AttemptReactionTime",0);
        ub::controllerPlay = ControllerPlay;
    }
    if (!any) return;
    ub::suspendQuickKeys = Suspend;
    if (keys[Hud] && !ub::HookScript("TdGame.TdHUD.PostRender",Draw)) keys[Hud] = 0;
    if (keys[Console] && !developer.Resolve(Command)) {
        ub::Log("SKIP QuickKeys: incompatible console or offline checks");
        keys[Console] = 0;
    }
    if (keys[Checkpoint] || keys[Level] || keys[Trial] || keys[Hud] || keys[Console]) quickKeys_module.postTick = Post;
    if (keys[Mouse5] || keys[TiltLeft] || keys[TiltRight]) {
        HWND window = GetActiveWindow();
        if ((!ub::Shared().originalKey && !ub::Same(0xB38A30,"\x51\x53\x8B\x5C\x24\x24\x55",7,"mouse key")) ||
            !window || !SetWindowSubclass(window,Mouse,1,0)) ub::Log("SKIP QuickKeys mouse: viewport unavailable");
    }
    ub::Log("QuickKeys: ready");
}
}
