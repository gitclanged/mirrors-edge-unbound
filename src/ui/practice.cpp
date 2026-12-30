// Optional on-screen practice tools. Only the game thread follows Unreal pointers.
// The render thread sees a small copy of the readout, never a player or world.
#include "offline.h"
#include "../input/shortcuts.h"
#include "../render/device_method.h"
#include "../core/step_hooks.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include "overlay_style.h"
#include <cwchar>
#include <cstring>
#pragma comment(lib, "gdi32.lib")

namespace {
using ub::At;
using ub::Global;
using Byte = unsigned char;
constexpr uintptr_t kAverageSpeed = 0x12BA620;
struct Vec { float x, y, z; };
struct Rot { int pitch, yaw, roll; };
float Horizontal(Vec v) { return std::sqrt(v.x * v.x + v.y * v.y); }
float Kmh(float units) { return units * .036f; } // 100 units per metre
enum Move {
    Walk = 1, Fall = 2, RightWall = 4, LeftWall = 5, Board = 7, Jump = 11, Boost = 12,
    Land = 20, Side = 33, Coil = 61, Kick = 62, Roll = 91
};
bool OnWall(int m) { return m == RightWall || m == LeftWall; }
const char* MoveName(int m) {
    static constexpr const char* names[] = {
        "Idle","Running","Falling","Grab","Wall run R","Wall run L","Wall climb","Springboard","Speed vault","Vault",
        "Pull up","Jump","Wall jump","Grab jump","Into grab","Crouch","Slide","Attack","Disarm","Barge",
        "Landing","Climb","Into climb","Wall kick","Turn","Air turn","Prone","Into zip line","Zip line","Balance",
        "Ledge walk","Transfer","Air kick","Side jump","Wall dodge","Stumble","Disarmed","Step up","Slope slide","Interact",
        "Wall run","Stop","Walk","Run","Turn","Turn","Exit cover","Vertigo","Slide kick","Climb dodge",
        "Climb turn","Dodge left","Dodge right","Vault kick","Melee","Hard stumble","Roll","Flip","Backflip","Backflip",
        "Swing","Coil","Wall run kick","Low attack","Short jump","Medium jump","Long jump","Jump to grab","Heave","Dodge",
        "Finisher","Barge","Free fall","Swing jump","Animation","Enter cover","Cover","Stumble","Soft landing","Headbutt",
        "Melee","Step up","Air attack","Counter","Block","Air barge","Rush","Rush end","Wall hit","Fence hit",
        "Ledge","Skill roll","Retreat","Cutscene"
    };
    return unsigned(m) < _countof(names) ? names[m] : "Unknown";
}

// Input.PressedKeys is already filtered by the game. Follow the current action
// bindings, including remaps, and sample stick values from the same PlayerInput.
enum Key : unsigned {
    Up = 1, Left = 2, Down = 4, Right = 8, Leap = 16, Duck = 32, Attack = 64, Turn = 128,
    Save = 256, Load = 512, Prev = 1024, Next = 2048, Slow = 4096
};
constexpr unsigned Actions = 255;
struct Name { int index, number; };
struct Binding { Name key; wchar_t* command; int count, capacity; unsigned modifiers; };
template<class T> struct Array {
    T* data; int count, capacity;
    bool Valid(int limit) const { return data && count >= 0 && count <= capacity && count <= limit; }
};
struct Buttons : ub::Shortcuts {
    unsigned Shortcut(const wchar_t* name) const {
        unsigned mask = 0;
        for (int i = 0; i < 5; ++i) {
            const char* key = hot[i];
            if (!*key || !strcmp(key,"0")) continue;
            int j = 0;
            while (key[j] && name[j] && towlower(name[j]) == tolower((unsigned char)key[j])) ++j;
            if (!key[j] && !name[j]) mask |= Save << i;
        }
        return mask;
    }
    static unsigned Action(const wchar_t* command) {
        const wchar_t* actions[] = { L"GBA_MoveForward", L"GBA_StrafeLeft", L"GBA_MoveBackward", L"GBA_StrafeRight",
                                    L"GBA_Jump", L"GBA_Crouch", L"GBA_Fire", L"GBA_LookBehind" };
        const size_t len = wcscspn(command,L" |\t");
        for (int i = 0; i < 8; ++i)
            if (len == wcslen(actions[i]) && !_wcsnicmp(command, actions[i], len)) return 1u << i;
        return 0;
    }
    unsigned Held(void* input) const {
        unsigned mask = 0;
        auto keys = At<Array<Name>>(input,0x84);
        auto bindings = At<Array<Binding>>(input,0x6C);
        if (!keys.Valid(128) || !bindings.Valid(4096)) return 0;
        for (int i = 0; i < keys.count; ++i) {
            Name k = keys.data[i];
            if (k.number || k.index <= 0 || k.index >= Global<int>(0x204E7DC)) continue;
            char* entry = Global<char**>(0x204E7D8)[k.index];
            if (entry) mask |= Shortcut((wchar_t*)(entry + 0x10));
            for (int j = bindings.count; j--;) {
                auto& b = bindings.data[j];
                if (b.key.index != k.index || b.key.number || (b.modifiers & 7)) continue;
                if (b.command && b.count > 1 && b.count <= b.capacity && b.count <= 1024 && !b.command[b.count-1])
                    mask |= Action(b.command);
                break;
            }
        }
        return mask;
    }
};
struct Input { unsigned held; float x,y; };
float Stick(float axis) { return std::isfinite(axis) ? std::clamp(axis,-1.f,1.f) : 0; }
unsigned Direction(float x, float y) {
    return (x < -.3f ? Left : x > .3f ? Right : 0u) | (y < -.3f ? Down : y > .3f ? Up : 0u);
}

// A trial result requires a real transition. A window describes timing only,
// never a promise that the wall, ledge, weapon or landing was suitable.
struct Step {
    int move, physics;
    float speed, vertical, drop, rollHeight;
    bool canCoil, lowStep, touched;
    float rollAge;
    float approach, nearest, farthest; // seconds from the first springboard step
};
constexpr double Never = -1e6;
struct Coach {
    char text[64]{};
    double expires{}, sideAt = Never, leapAt = Never, duckAt = Never, second = Never, kickPress = Never;
    double wallEnd = Never, coilEnd = Never, kickEnd = Never, landing = Never;
    bool kickPending{}, rollPending{}, inTime{};
    void Report(double now, const char* trick, double error = 0) {
        inTime = error == 0;
        auto ms = int(std::round(std::abs(error) * 1000));
        if (error != 0) sprintf_s(text,"%s: %d ms too %s",trick, std::max(ms,1),error < 0 ? "early" : "late");
        else sprintf_s(text,"%s: in time",trick);
        expires = now + 2.4;
    }
    void Observe(double t, double real, Step before, Step s, unsigned pressed, unsigned held, bool landed) {
        if (real > expires) text[0] = 0;
        const bool jump = (pressed & Leap) != 0, duck = (pressed & Duck) != 0;
        const bool strafe = (pressed & (Left|Right)) != 0;
        if (strafe) sideAt = t;
        if (duck) { duckAt = t; rollPending = before.physics == 2 || s.physics == 2; }
        if (landed) {
            landing = (s.rollHeight > 0 && s.drop >= s.rollHeight) || s.move == Roll ? t : Never;
            if (s.move == Roll) Report(real,"Roll");
            else if (landing == t && rollPending && t - duckAt < 1) {
                if (s.rollAge >= .2f && t-duckAt < .2) { inTime = false; strcpy_s(text,"Roll: crouch on cooldown"); expires = real + 2.4; }
                else Report(real,"Roll", t-duckAt >= .2 ? std::min(-.0001,duckAt - t + .2) : 0);
            }
            second = wallEnd = kickEnd = coilEnd = Never;
            rollPending = kickPending = false;
        }
        if (s.move == Kick && before.move != Kick) { kickPress = kickEnd = Never; kickPending = true; }
        if (before.move == Kick && s.move != Kick && kickPending) {
            kickPending = false;
            if (!landed && (s.move == Walk || s.move == Fall || s.move == Jump)) {
                kickEnd = real;
                if (real - kickPress < .35) Report(real,"Kick jump",kickPress - real);
            }
        }
        if (!OnWall(before.move) && OnWall(s.move) && t - second < .18 && second > leapAt)
            Report(real,"Wall boost", second - t);
        if (OnWall(before.move) && !OnWall(s.move)) wallEnd = t;
        if (before.canCoil && !s.canCoil && !landed && s.move != Coil) coilEnd = t;
        if (!before.canCoil && s.canCoil) coilEnd = Never;
        if (s.move != before.move) {
            if (s.move == Side) Report(real,"Side jump");
            if (s.move == Boost || s.move == 34) Report(real,"Wall boost");
            if (s.move == Board) Report(real,"Springboard");
            if (s.move == Coil) { Report(real,"Coil"); rollPending = false; }
            if (s.canCoil && before.physics == 1 && !duck && t - duckAt < .15) Report(real,"Coil",duckAt - t);
        }
        if (jump) {
            if (s.move == Side || s.move == Boost || s.move == 34 || s.move == Board) {
                leapAt = t;
            } else if (kickPending) {
                kickPress = real; // measure against the observed animation exit, either wall
            } else if (real - kickEnd < .3) {
                Report(real,"Kick jump",s.move == Jump ? 0 : std::max(0.,real - kickEnd - ub::kStockDt));
                kickEnd = Never;
            } else if (before.move == Walk && before.lowStep) {
                double offset = std::clamp(before.approach,before.nearest,before.farthest) - before.approach;
                Report(real,"First step",offset);
            } else if (before.move == Walk && (held & (Left|Right)) && t - sideAt < .3) {
                Report(real,"Side jump",t - sideAt);
                leapAt = t;
            } else if (t - wallEnd < .2 && !OnWall(before.move)) {
                Report(real,"Wall boost", t - wallEnd);
            } else if (before.physics == 2 && !OnWall(before.move)) {
                second = t;
            } else {
                leapAt = t;
                second = Never;
            }
        } else if (strafe && s.move == Jump && t - leapAt < .18) {
            Report(real,"Side jump",leapAt - t);
        }
        if (duck && !landed && s.move != Coil) {
            if (t - landing < .18) Report(real,"Roll",t - landing);
            else if (t - coilEnd < .3) Report(real,"Coil",t - coilEnd);
        }
    }
};

struct Types {
    void *pc{}, *pawn{}, *input{}, *pad{}, *story{}, *trial{}, *race{}, *setMove{};
    ub::OfflineBoards boards;
    bool writable{}, fixed{};
    bool Resolve() {
        pc = ub::FindObject("Class","TdGame.TdPlayerController");
        pawn = ub::FindObject("Class","TdGame.TdPlayerPawn");
        input = ub::FindObject("Class","TdGame.TdPlayerInput");
        pad = ub::FindObject("Class","TdGame.TdPlayerInputConsole");
        auto info = ub::FindObject("Class","Engine.WorldInfo");
        auto move = ub::FindObject("Class","TdGame.TdMove");
        auto board = ub::FindObject("Class","TdGame.TdMove_SpringBoard");
        if (!pc || !pawn || !input || !info || !move || !board ||
            ub::FieldOffset(pc,"Pawn") != 0x1C0 || ub::FieldOffset(pc,"PlayerInput") != 0x420 ||
            ub::FieldOffset(input,"PressedKeys") != 0x84 || ub::FieldOffset(input,"Bindings") != 0x6C ||
            ub::FieldOffset(input,"RawJoyUp") != 0x134 || ub::FieldOffset(input,"RawJoyRight") != 0x138 ||
            ub::FieldOffset(pawn,"MovementState") != 0x4FE || ub::FieldOffset(pawn,"Moves") != 0x5FC ||
            ub::FieldOffset(pawn,"Health") != 0x2B8 || ub::FieldOffset(pawn,"Controller") != 0x1CC ||
            ub::FieldOffset(pawn,"Location") != 0xE8 || ub::FieldOffset(pawn,"Velocity") != 0x100 ||
            ub::FieldOffset(pawn,"Rotation") != 0xF4 || ub::FieldOffset(pawn,"Physics") != 0x68 ||
            ub::FieldOffset(pawn,"MoveLedgeLocation") != 0x648 || ub::FieldOffset(pawn,"EnterFallingHeight") != 0x72C ||
            ub::FieldOffset(move,"MoveActiveTime") != 0x88 || ub::FieldOffset(board,"CheckDistanceTime") != 0x1A8 ||
            ub::FieldOffset(info,"Game") != 0xCC4 || ub::FieldOffset(info,"DeltaSeconds") != 0xC40) return false;
        story = ub::FindObject("Class","TdGame.TdSPStoryGame");
        trial = ub::FindObject("Class","TdGame.TdSPTimeTrialGame");
        race = ub::FindObject("Class","TdGame.TdSPLevelRace");
        setMove = ub::FindObject("Function","TdGame.TdPawn.SetMove");
        writable = story && boards.Resolve() && setMove &&
            ub::FieldOffset(info,"TimeDilation") == 0xC2C &&
            ub::FieldOffset(pawn,"LastJumpLocation") == 0x8E8 && ub::FieldOffset(pawn,"Acceleration") == 0x10C &&
            ub::FieldOffset(setMove,"NewMove") == 0 && At<WORD>(setMove,0x94) == 0 &&
            At<WORD>(setMove,0xA2) <= 32 && At<WORD>(setMove,0xA2) >= 4 &&
            !memcmp((void*)0xEEDBF0,"\x6A\x00\x6A\x00\x6A\x00\x8D\x44\x24\x10\x50\x51",12) &&
            !memcmp((void*)0xEEF970,"\x83\xEC\x58\x0F\x57\xC0\xF3\x0F\x10\x0D\x98\x4A\xA9\x01",14);
        if (!writable) ub::Log("SKIP Practice controls: unrecognised story, online or movement layout");
        return true;
    }
} types;

// A wall kick can enter Walking for one input poll over empty space. Only
// the actual Landed event resets the peak and closes a roll opportunity.
void* player;
struct Contact {
    bool touched{};
    float drop{};
} contact;
void Landed(ub::ScriptCall& c) {
    if (player && c.self == player) contact = {true,c.field<float>(0x72C) - c.field<Vec>(0xE8).z};
    c.original();
}

bool EveryFrame() {
    // Original 62 redirects this world call, including on a live menu change.
    return !types.fixed && !memcmp((void*)0xECD737,"\xE8\xF4\xE0\xC8\xFF",5);
}
void* Info() {
    auto w = Global<void*>(0x1FFBCA4);
    auto level = w ? At<void*>(w,0x50) : nullptr;
    auto actors = level && At<int>(level,0x40) > 0 ? At<void**>(level,0x3C) : nullptr;
    return actors ? actors[0] : nullptr;
}
bool Is(void* obj, void* cls) { return obj && cls && ub::ClassOf(obj) == cls; }
struct Player {
    void *info, *game, *pc, *pawn, *input;
    bool Live() const {
        return (Is(game,types.story) || Is(game,types.trial) || Is(game,types.race)) &&
            Is(pc,types.pc) && Is(pawn,types.pawn) && (Is(input,types.input) || Is(input,types.pad)) &&
            At<void*>(pawn,0x1CC) == pc && At<void*>(pawn,0x9C) == info && At<void*>(pc,0x9C) == info &&
            !(At<unsigned>(pawn,0x3C) & 0x40) && !(At<unsigned>(pawn,0x1E4) & 0x80000) &&
            At<int>(pawn,0x2B8) > 0 && !At<void*>(info,0xC54);
    }
    bool Playing() const {
        // Moves such as side jumps lock movement briefly. They must not
        // cancel practice speed. Cinematics and scripted camera takes do.
        // bFrozen can remain set on an otherwise playable respawn.
        return !(At<unsigned>(pc,0x2EC) & 0x1C000) && !At<void*>(pc,0x570) &&
            At<Byte>(pawn,0x4FE) != 93 && !(At<unsigned>(info,0x1D0) & 4);
    }
    bool Free() const {
        return Playing() && !At<Byte>(pc,0x2FD) && !At<Byte>(pc,0x2FE) && !At<Byte>(pc,0x575);
    }
    bool Offline() const {
        // A speed run (TdSPLevelRace) *derives* from story. Never use IsA here.
        return types.writable && Is(game,types.story) && At<void*>(game,0x9C) == info &&
            At<void*>(pc,0x478) == At<void*>(game,0x308) && types.boards.Offline(game);
    }
    void* MoveAt(int n) const {
        auto m = At<Array<void*>>(pawn,0x5FC);
        return m.Valid(256) && n >= 0 && n < m.count ? m.data[n] : nullptr;
    }
    Step Read(bool timing) const {
        auto v = At<Vec>(pawn,0x100);
        Step s{};
        s.move = At<Byte>(pawn,0x4FE);
        s.physics = At<Byte>(pawn,0x68);
        s.speed = Horizontal(v);
        s.vertical = v.z;
        s.touched = contact.touched;
        if (!timing) return s;
        auto loc = At<Vec>(pawn,0xE8);
        s.drop = contact.touched ? contact.drop : At<float>(pawn,0x72C) - loc.z;
        s.rollAge = At<float>(info,0xC34) - At<float>(pawn,0x718);
        if (auto land = MoveAt(Land)) s.rollHeight = At<float>(land,0x164);
        unsigned flags = At<unsigned>(pawn,0x41C);
        bool eligible = s.move == Jump || s.move == Boost || s.move == Board || s.move == 13 ||
                        (s.move == 14 && v.z >= 0) || s.move == 73 || s.move == 50;
        if (s.physics == 2 && eligible && !(flags & 0x800000)) {
            float yaw = At<Rot>(pawn,0xF4).yaw * (6.28318531f / 65536);
            if (auto coil = MoveAt(Coil)) s.canCoil = v.x * cosf(yaw) + v.y * sinf(yaw) >= At<float>(coil,0x194);
        }
        // Only the first step has a time gate. Never claim a valid second obstacle.
        if (s.move == Walk && (flags & 0x800)) {
            auto board = MoveAt(Board), cylinder = At<void*>(pawn,0x368);
            if (!board || !cylinder || ub::VT(pawn,0x480) != kAverageSpeed) return s;
            auto edge = At<Vec>(pawn,0x648);
            if (fabsf(edge.z - loc.z + At<float>(cylinder,0x1BC) - At<float>(board,0x1A0)) >= 20) return s;
            using Speed = float(__thiscall*)(void*,float);
            float speed = floorf(((Speed)kAverageSpeed)(pawn,.25f));
            if (!(speed > 0)) return s;
            s.approach = Horizontal({edge.x-loc.x, edge.y-loc.y, 0}) / speed;
            s.nearest = 20 / speed;
            s.farthest = At<float>(board,0x1A8);
            s.lowStep = s.farthest >= s.nearest;
        }
        return s;
    }
};
Player Current() {
    auto info = Info(), engine = Global<void*>(0x1FF8B20);
    if (!info || !engine || At<int>(engine,0x2C0) != 1) return {};
    auto players = At<void**>(engine,0x2BC);
    auto pc = players && *players ? At<void*>(*players,0x40) : nullptr;
    if (!Is(pc,types.pc)) return {};
    return {info,At<void*>(info,0xCC4),pc,At<void*>(pc,0x1C0),At<void*>(pc,0x420)};
}

// Save values, never actor pointers. The new pawn after death belongs to the
// same chapter, but the roof may no longer be streamed in at its checkpoint.
struct Area {
    int map{}, count{}, visible[192]{};
    bool Read(void* info) {
        auto outer = Global<void*>(0x1FFBCA4);
        if (!outer) return false;
        while (At<void*>(outer,0x28)) outer = At<void*>(outer,0x28);
        map = At<int>(outer,0x2C);
        auto levels = At<Array<void*>>(info,0xBEC);
        if (!map || !levels.Valid(1024)) return false;
        count = 0;
        for (int i = 0; i < levels.count; ++i) if (auto l = levels.data[i]) {
            unsigned f = At<unsigned>(l,0x60);
            if ((f & 0x406) || ((f & 0x180) && !At<void*>(l,0x44)) || ((f & 0x100) && !(f & 1))) return false;
            if (!(f & 1)) continue;
            if (!At<void*>(l,0x44) || count >= int(_countof(visible))) return false;
            visible[count++] = At<int>(l,0x3C);
        }
        return count > 0;
    }
    bool Includes(const Area& a) const {
        if (!map || a.map != map) return false;
        for (int i = 0; i < a.count; ++i)
            if (std::find(visible,visible + count,a.visible[i]) == visible + count) return false;
        return true;
    }
};

bool Ordinary(int m, int physics) {
    return (m == Walk && physics == 1) || ((m == Jump || m == Fall) && physics == 2);
}
bool CanMove(const Player& p) {
    auto a = p.pawn;
    Byte move = At<Byte>(a,0x4FE);
    auto m = p.MoveAt(move);
    return p.Free() && Ordinary(move,At<Byte>(a,0x68)) && m &&
        (At<unsigned>(a,0x41C) & 0xC11004) == 0x1000 && !(At<unsigned>(m,0x4C) & 0x24744) &&
        (At<unsigned>(a,0x40) & 0x80000000) && !(At<unsigned>(a,0x1E0) & 8) &&
        !At<void*>(p.pc,0x548) && !At<void*>(p.pc,0x56C) && !(At<unsigned>(p.pc,0x52C) & 0x80) &&
        ub::VT(a,0xF4) == 0xB8E5D0; // Actor.ProcessEvent, the wrapper around Object.ProcessEvent
}
struct Spot {
    Area area;
    Vec position, velocity, acceleration, jumpOrigin;
    Rot body, view;
    float fallHeight, elapsed;
    int health;
    Byte move;
    void Capture(const Player& p, const Area& here) {
        area = here;
        auto a = p.pawn;
        position = At<Vec>(a,0xE8);
        body = At<Rot>(a,0xF4);
        view = At<Rot>(p.pc,0xF4);
        velocity = At<Vec>(a,0x100);
        acceleration = At<Vec>(a,0x10C);
        jumpOrigin = At<Vec>(a,0x8E8);
        fallHeight = At<float>(a,0x72C);
        health = At<int>(a,0x2B8);
        move = At<Byte>(a,0x4FE);
        elapsed = At<float>(p.MoveAt(move),0x88);
    }
    const char* Restore(const Player& p, const Area& here) const {
        if (!move) return "Empty spot";
        if (!here.Includes(area)) return "Return to the saved area";
        auto a = p.pawn;
        if (!p.MoveAt(move) || (move == Jump && (At<unsigned>(a,0x41C) & 0x800)))
            return "Move clear of the ledge";
        // Actor.SetLocation calls the normal collision and encroachment tests.
        using Place = int(__thiscall*)(void*,Vec);
        using Face = int(__thiscall*)(void*,Rot);
        if (!((Place)0xEEDBF0)(a,position)) return "Spot blocked";
        // Touch events can take control or change moves. Never force past one.
        if (!p.Live() || !CanMove(p) || !p.Offline()) return "Move interrupted";
        if (!((Face)0xEEF970)(a,body)) return "View blocked";
        At<Rot>(p.pc,0xF4) = view;
        if (At<Byte>(a,0x4FE) != move) {
            // TdPawn.SetMove stops the previous animation and chooses physics.
            // Both optional bools are false. Do not assign MovementState directly.
            using Event = void(__thiscall*)(void*,void*,void*,void*);
            alignas(8) Byte args[32] = {move};
            ((Event)ub::VT(a,0xF4))(a,types.setMove,args,nullptr);
        }
        if (At<Byte>(a,0x4FE) != move || !CanMove(p)) return "Move interrupted";
        At<Vec>(a,0x100) = velocity;
        At<Vec>(a,0x10C) = acceleration;
        At<Vec>(a,0x8E8) = jumpOrigin;
        At<float>(a,0x72C) = fallHeight;
        At<float>(p.MoveAt(move),0x88) = elapsed;
        At<int>(a,0x2B8) = health;
        return "Loaded";
    }
};
struct Practice {
    Spot spots[8]{};
    int selected{}, slow{};
    char message[48]{};
    double until{};
    const char* Command(const Player& p, unsigned key) {
        if (!p.Offline()) return "Offline story only";
        if (key == Slow ? !p.Playing() : !p.Free()) return "Wait for control";
        if (key & (key-1)) return "One shortcut at a time";
        if (key == Prev || key == Next) {
            selected = (selected + (key == Next ? 1 : 7)) % 8;
            return spots[selected].move ? "Spot selected" : "Empty spot";
        }
        if (key == Slow) {
            slow = (slow+1) % 3;
            return slow ? "Slow motion" : "Normal speed";
        }
        if (!CanMove(p)) return "Finish the move first";
        Area here{};
        if (!here.Read(p.info)) return "Wait for the level";
        Spot& spot = spots[selected];
        if (key == Load) return spot.Restore(p,here);
        if (key != Save) return "Unknown shortcut";
        auto base = At<void*>(p.pawn,0x74);
        if (base && !(At<unsigned>(base,0x3C) & 0x408)) return "Leave the moving platform";
        spot.Capture(p,here);
        return "Saved";
    }
} practice;
struct Dilation {
    void* info{};
    float applied{};
    void Begin(const Player& p, int slow) {
        if (!slow || !p.Live() || !p.Playing() || !p.Offline() || (At<unsigned>(p.pc,0x52C) & 0x80) ||
            At<float>(p.info,0xC2C) != 1.f) return;
        info = p.info;
        At<float>(info,0xC2C) = applied = slow == 1 ? .5f : .25f;
    }
    void End(void* current) {
        // Restore only our own temporary value, in this same world. Respect
        // Reaction Time and scripted changes made by the engine during the tick.
        if (info && current == info && At<float>(info,0xC2C) == applied) At<float>(info,0xC2C) = 1.f;
        info = nullptr;
    }
} dilation;


// The trace is 3 s of simulation, independent of both display refresh and slow
// motion. Input intervals are undilated, so they reflect the runner's hands.
constexpr int Samples = 90;
struct Trace {
    float samples[Samples]{}, peak{};
    int next{};
    double fraction{};
    void Push(float speed, double dt, bool landed) {
        peak = landed ? speed : std::max(peak,speed);
        fraction += std::min(dt,3.) * (Samples / 3.);
        while (fraction >= 1.) {
            samples[next] = speed;
            next = (next + 1) % Samples;
            fraction -= 1.;
        }
    }
};
struct Options { bool speed, keys, timing; bool operator==(const Options&) const = default; } options;
struct Display {
    Options show;
    float speed, up, peak;
    float graph[Samples];
    int move, slot, slow, gap, first, last, stickX, stickY;
    unsigned held;
    bool readOnly, inTime;
    char advice[64], message[48];
    bool operator==(const Display&) const = default;
};
struct Exchange {
    std::atomic_flag busy{};
    std::atomic<bool> visible{};
    Display data{};
    bool pending{};
    bool Put(const Display& screen) {
        if (busy.test_and_set(std::memory_order_acquire)) return false;
        if (!visible.load(std::memory_order_relaxed) || !(data == screen)) {
            data = screen;
            pending = true;
        }
        busy.clear(std::memory_order_release);
        visible.store(true,std::memory_order_release);
        return true;
    }
    bool Take(Display& screen) {
        if (busy.test_and_set(std::memory_order_acquire)) return false;
        bool changed = pending;
        if (changed) screen = data;
        pending = false;
        busy.clear(std::memory_order_release);
        return changed;
    }
    void Hide() { visible.store(false,std::memory_order_release); }
} exchange;

constexpr const char* KeyTitles[] = {"Forward","Left","Back","Right","Jump","Crouch","Attack","Turn"};
struct History {
    Step previous{};
    Trace trace{};
    Coach coach{};
    double clock{}, real{}, lastAt = Never, sent = Never;
    int first = -1, last = -1, gap{};
    unsigned held{};
    bool dirty = true;
    void Update(Step s, Input in, double dt, double seconds) {
        clock += dt;
        real += seconds;
        unsigned press = in.held & ~held & Actions;
        dirty |= held != in.held || s.move != previous.move;
        held = in.held;
        for (int i = 0; i < 8; ++i) if (press & (1u << i)) {
            first = last;
            last = i;
            gap = int(std::round(std::min(99.,real - lastAt) * 1000));
            lastAt = real;
        }
        if (options.speed) trace.Push(s.speed,dt,s.touched);
        if (options.timing) coach.Observe(clock,real,previous,s,press,held,s.touched);
        previous = s;
    }
    void Publish(Input in, bool readOnly) {
        if (!dirty && real - sent < 1. / 30) return;
        Display d{};
        d.show = options;
        d.speed = Kmh(previous.speed);
        d.up = Kmh(previous.vertical);
        d.peak = Kmh(trace.peak);
        for (int i = 0; i < Samples; ++i) d.graph[i] = Kmh(trace.samples[(trace.next+i)%Samples]);
        d.move = previous.move;
        d.held = held & Actions;
        d.gap = gap; d.first = first; d.last = last;
        d.stickX = int(std::round(Stick(in.x)*100));
        d.stickY = int(std::round(Stick(in.y)*100));
        d.readOnly = readOnly;
        d.slot = practice.selected+1;
        d.slow = practice.slow;
        strcpy_s(d.advice,coach.text);
        d.inTime = coach.inTime;
        if (real < practice.until) strcpy_s(d.message,practice.message);
        if (exchange.Put(d)) { dirty = false; sent = real; }
    }
} history;

namespace style = panel::game;
enum Color { Paper, Label, Accent, Tint, Rule, Plot, Highlight, Warn, Success, Colors };
constexpr unsigned gamePalette[] = {style::Blue,style::Steel,style::Red,style::Fill,style::Rule,style::Plot,
                                    style::Strip,style::Navy,0xFF006356};
struct Canvas {
    style::Font regular, big, title, labels;
    int w{}, h{};
    uint64_t paper{}, shade[Colors][256]{};
    int Px(int n) const { return (n*w + 180)/360; }
    bool Make(int width, const style::Book& book, D3DFORMAT format) {
        paper = panel::Pack(format,style::Paper);
        w = width;
        h = Px(288);
        for (int c = 0; c < Colors; ++c) for (int i = 0; i <= 255; ++i)
            shade[c][i] = panel::Pack(format,style::Blend(style::Paper,gamePalette[c],i));
        return regular.Make(Px(20),book) && big.Make(Px(40),book) &&
               title.Make(Px(27),book,style::Headline,"PRACTICE") && labels.Make(Px(20),book,style::Regular);
    }
    template<class Pixel>
    int Compose(const Display& d, void* pixels, int pitch) const {
        auto row = [&](int y) { return (Pixel*)((Byte*)pixels + y*pitch); };
        for (int i = 0; i < h; ++i) std::fill_n(row(i),w,Pixel(paper));
        auto box = [&](int x,int y,int right,int bottom,Color c) {
            int end = Px(bottom), l = Px(x), r = Px(right);
            for (int j = Px(y); j < end; ++j) std::fill(row(j)+l,row(j)+r,Pixel(shade[c][255]));
        };
        auto text = [&](int x,int y,const char* str,Color color = Paper,int align = 0,bool large = false,bool heading = false) {
            auto& f = large ? big : heading ? title : color == Label ? labels : regular;
            int left = Px(x), top = Px(y);
            if (align) left -= f.Width(str)/align; // 1 right, 2 centred
            f.Print(left,top,str,[&](int px,int py,BYTE ink) {
                if (unsigned(px) < unsigned(w)) row(py)[px] = Pixel(shade[color][ink]);
            });
        };
        box(0,0,360,34,Highlight);
        text(14,4,"PRACTICE",Paper,0,false,true);
        char buf[96];
        if (d.readOnly) strcpy_s(buf,"Read only");
        else sprintf_s(buf,"Spot %d / 8     %d%%",d.slot,100 >> d.slow);
        text(346,7,buf,Label,1);
        int y = 39;
        if (d.show.speed) {
            sprintf_s(buf,"%.1f",d.speed);
            text(14,y-3,buf,Accent,0,true);
            text(24 + big.Width(buf)*360/w,y+12,"km/h",Label);
            sprintf_s(buf,"Up  %+.1f",d.up);
            text(346,y,buf,Paper,1);
            sprintf_s(buf,"Peak  %.1f",d.peak);
            text(346,y+21,buf,Paper,1);
            y += 48;
            box(14,y,346,y+32,Plot);
            float ceiling = std::max(36.f,*std::max_element(d.graph,d.graph+Samples));
            for (int i = 0; i < Samples; ++i) {
                int x = 14 + i*332/Samples, r = 14 + (i+1)*332/Samples;
                int v = int(30*std::clamp(d.graph[i]/ceiling,0.f,1.f));
                box(x,y+32-v,r,y+32,Tint);
                box(x,y+30-v,r,y+32-v,Paper);
            }
            text(14,y+37,d.move == Walk && d.speed < .1f ? "Standing" : MoveName(d.move));
            text(346,y+37,"Last 3 s",Label,1);
            y += 64;
        }
        if (d.show.keys) {
            box(14,y,346,y+1,Rule);
            for (int i = 0; i < 4; ++i) {
                int x = 52 + i*85;
                bool on = (d.held & (Leap << i)) != 0;
                text(x,y+6,KeyTitles[4+i],on ? Accent : Label,2);
                box(x-38,y+29,x+38,y+32,on ? Accent : Rule);
            }
            box(14,y+39,54,y+79,Plot);
            box(33,y+39,35,y+79,Rule);
            box(14,y+58,54,y+60,Rule);
            int sx = 34+d.stickX*16/100, sy = y+59-d.stickY*16/100;
            box(sx-3,sy-3,sx+4,sy+4,Accent);
            // Four direction lights. Movement is independent of physical key labels.
            for (int i = 0; i < 7; ++i) {
                box(98-i,y+41+i,99+i,y+42+i,d.held & Up ? Accent : Rule);
                box(98-i,y+71-i,99+i,y+72-i,d.held & Down ? Accent : Rule);
                box(78+i,y+56-i,79+i,y+57+i,d.held & Left ? Accent : Rule);
                box(118-i,y+56-i,119-i,y+57+i,d.held & Right ? Accent : Rule);
            }
            if (d.last >= 0) {
                if (d.first >= 0) sprintf_s(buf,"%s > %s",KeyTitles[d.first],KeyTitles[d.last]);
                else strcpy_s(buf,KeyTitles[d.last]);
                text(346,y+38,buf,Paper,1);
                if (d.first >= 0) {
                    sprintf_s(buf,"%d ms",d.gap);
                    text(346,y+59,buf,Accent,1);
                }
            }
            y += 84;
        }
        if (d.show.timing || *d.message) {
            box(14,y,346,y+1,Rule);
            Color timing = d.inTime ? Success : Accent;
            text(14,y+6,*d.message ? d.message : *d.advice ? d.advice : "Move timing", *d.message ? Warn : *d.advice ? timing : Label);
            y += 29;
        }
        return Px(y+8);
    }
};


// Upload only changes. Between changes the GPU copies a small cached surface.
// No render state, held backbuffer, extra scene or GPU readback.
bool WatchReset(IDirect3DDevice9* d);
struct Overlay {
    Canvas canvas;
    Display display{};
    IDirect3DDevice9* device{};
    IDirect3DSurface9 *source{}, *cached{};
    D3DSURFACE_DESC desc{};
    int rows{};
    bool failed{};
    void Release() {
        if (source) source->Release();
        if (cached) cached->Release();
        source = cached = nullptr;
        device = nullptr;
        rows = 0;
    }
    void Draw(IDirect3DDevice9* d, IDirect3DSurface9* target) {
        D3DSURFACE_DESC q{};
        if (FAILED(target->GetDesc(&q))) return;
        bool change = exchange.Take(display);
        if (device != d || desc.Width != q.Width || desc.Height != q.Height || desc.Format != q.Format) {
            Release();
            device = d; desc = q; failed = false;
            int w = std::clamp(int(q.Height)/4,270,630);
            if (int(q.Width) < w+32 || q.Height < 320 || !panel::PixelSize(q.Format) || !WatchReset(d) ||
                !canvas.Make(w,style::Typeface(),q.Format) || FAILED(d->CreateOffscreenPlainSurface(w,canvas.h,q.Format,D3DPOOL_SYSTEMMEM,&source,nullptr)) ||
                FAILED(d->CreateRenderTarget(w,canvas.h,q.Format,D3DMULTISAMPLE_NONE,0,FALSE,&cached,nullptr))) {
                ub::Log("Practice: panel unavailable for %ux%u format %d",q.Width,q.Height,q.Format);
                Release();
                device = d;
                return;
            }
            change = true;
        }
        if (!source) return;
        if (change || !rows) {
            D3DLOCKED_RECT lock{};
            if (FAILED(source->LockRect(&lock,nullptr,0))) return;
            rows = panel::PixelSize(q.Format) == 8 ? canvas.Compose<uint64_t>(display,lock.pBits,lock.Pitch)
                                                  : canvas.Compose<unsigned>(display,lock.pBits,lock.Pitch);
            RECT update{0,0,canvas.w,rows};
            if (FAILED(source->UnlockRect()) || FAILED(d->UpdateSurface(source,&update,cached,nullptr))) {
                if (!failed) ub::Log("Practice: panel upload failed");
                failed = true;
                rows = 0;
                return;
            }
        }
        RECT src{0,0,canvas.w,rows};
        // Clear of the counter above, time trial progress bar on the left
        // and the game's own speed and hints below.
        int right = int(q.Width) - canvas.Px(22), top = int(q.Height)*3/10;
        RECT dest{right-canvas.w,top,right,top+rows};
        HRESULT result = d->StretchRect(cached,&src,target,&dest,D3DTEXF_NONE);
        if (FAILED(result) && !failed) ub::Log("Practice: panel copy failed %08lX",result);
        failed = FAILED(result);
    }
} overlay;
using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*);
ub::DeviceMethod<ResetFn,16> reset;
HRESULT WINAPI Reset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* params) {
    if (overlay.device == d) overlay.Release();
    auto previous = reset.Previous(d);
    return previous ? previous(d,params) : D3DERR_INVALIDCALL;
}
bool WatchReset(IDirect3DDevice9* d) {
    return reset.Install(d,Reset,"Practice reset");
}
decltype(ub::Shared().wantsCounter) wants;
decltype(ub::Shared().drawCounter) counter;
bool WantsPanel() {
    return exchange.visible.load(std::memory_order_acquire) || (wants && wants());
}
void Draw(IDirect3DDevice9* device, IDirect3DSurface9* picture) {
    if (counter) counter(device,picture);
    if (exchange.visible.load(std::memory_order_acquire)) overlay.Draw(device,picture);
}
Buttons buttons;
bool active, resolved;
bool Early() {
    auto& shared = ub::Shared();
    wants = shared.wantsCounter;
    counter = shared.drawCounter;
    shared.wantsCounter = WantsPanel;
    shared.drawCounter = Draw;
    return true;
}
void Pre(float) {
    contact = {};
    if (practice.slow && EveryFrame()) dilation.Begin(Current(),practice.slow);
}
void Hide() {
    practice.slow = 0;
    practice.until = 0;
    player = nullptr;
    exchange.Hide();
}
void Post(float dt) {
    if (dilation.info) dilation.End(Info());
    if (!active || !EveryFrame()) { Hide(); return; }
    auto p = Current();
    if (!p.Live()) { Hide(); return; }
    auto in = Input{buttons.Held(p.input),Stick(At<float>(p.input,0x138)),Stick(At<float>(p.input,0x134))};
    in.held |= Direction(in.x,in.y);
    if (player != p.pawn) {
        history = {};
        history.held = in.held;
        practice.until = 0;
        practice.slow = 0;
        player = p.pawn;
#ifndef UB_RELEASE
        ub::Log("Practice: player ready, offline story %d, controller %p, move %d, height %.1f",
                p.Offline(),p.pc,At<Byte>(player,0x4FE),At<void*>(player,0x368) ? 2*At<float>(At<void*>(player,0x368),0x1BC) : 0);
#endif
    }
    unsigned command = in.held & ~history.held & ~Actions;
    if (command) {
        const char* message = practice.Command(p,command);
        if (!strcmp(message,"Loaded")) {
            history = {};
            history.held = in.held;
        }
        strcpy_s(practice.message,message);
        practice.until = history.real + 2;
#ifndef UB_RELEASE
        auto x = At<Vec>(player,0xE8), v = At<Vec>(player,0x100);
        ub::Log("Practice: %s, slot %d, %d%%, pos %.2f %.2f %.2f, speed %.2f %.2f %.2f, move %d, health %d",
            message,practice.selected+1,100 >> practice.slow,x.x,x.y,x.z,v.x,v.y,v.z,At<Byte>(player,0x4FE),At<int>(player,0x2B8));
#endif
    }
    if (practice.slow && (!p.Playing() || !p.Offline())) practice.slow = 0;
    float worldDt = At<float>(p.info,0xC40);
    if (!(worldDt > 0) || !(dt > 0)) return;
    history.Update(p.Read(options.timing),in,worldDt,dt);
    if (history.dirty || history.real-history.sent >= 1./30) history.Publish(in,!p.Offline());
}
void Ready();
UB_MODULE(practiceTools, "Practice", Early, Ready, nullptr, nullptr);
void Enable(bool value) {
    if (value && !resolved) {
        resolved = types.Resolve() && ub::HookScript("TdGame.TdPlayerPawn.Landed",Landed);
        if (!resolved) { ub::Log("SKIP Practice: unexpected player layout"); return; }
    }
    active = value;
    if (value) style::Enable();
    practiceTools_module.preTick = value ? Pre : nullptr;
    practiceTools_module.postTick = value ? Post : nullptr;
    if (!value) {
        if (dilation.info) dilation.End(Info());
        Hide();
    }
}
void Ready() {
    buttons.Read(true);
    char rate[16];
    ub::CfgStr("Rate","EngineRate","0",rate,sizeof rate);
    types.fixed = !ub::steps::Find("Engine62") && !strcmp(rate,"62");
    options = {ub::CfgBool("Practice","Speedometer",false),ub::CfgBool("Practice","Keys",false),ub::CfgBool("Practice","Timing",false)};
    ub::RegisterMenuSetting("Practice","Enabled",[](const char* v){ Enable(*v == '1'); });
    ub::RegisterMenuSetting("Practice","Speedometer",[](const char* v){ options.speed = *v == '1'; history.trace = {}; history.dirty = true; });
    ub::RegisterMenuSetting("Practice","Keys",[](const char* v){ options.keys = *v == '1'; history.dirty = true; });
    ub::RegisterMenuSetting("Practice","Timing",[](const char* v){ options.timing = *v == '1'; history.coach = {}; history.dirty = true; });
    Enable(ub::CfgBool("Practice","Enabled",false));
}
} // namespace
