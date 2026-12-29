// Time-dependent engine and presentation code. Inline call sites keep the
// original movement, collision, animation, VM and sound dispatch in place.
#include "../core/script.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float h = (float)ub::kStockDt;
unsigned tick;
double elapsed;
void EngineFrame(float dt) { ++tick; if (dt > 0) elapsed += dt; }

// Bounded game-thread state. A collision starts a fresh history, never reads
// another object's state. Two candidates avoid aliasing regular object strides.
template<class T, unsigned N> struct Cache {
    struct Entry { void* owner; unsigned used; T value; };
    Entry slots[N][2];
    T& get(void* owner) {
        unsigned key = ((uintptr_t)owner >> 2) * 2654435769u;
        auto& pair = slots[((key >> 16) ^ key) % N];
        Entry& e = pair[0].owner == owner ? pair[0] : pair[1].owner == owner ? pair[1] :
                   tick - pair[0].used >= tick - pair[1].used ? pair[0] : pair[1];
        if (e.owner != owner) { e.owner = owner; e.value = {}; }
        e.used = tick;
        return e.value;
    }
};

// W10. Differentiate resolved displacement over the preceding stock interval.
// Trim only the oldest segment at the time boundary. Never replay MoveActor,
// move a passenger, or apply velocity as a second translation.
struct Vec {
    float x, y, z;
    bool operator==(const Vec&) const = default;
    Vec operator*(float s) const { return {x*s, y*s, z*s}; }
};
struct Motion {
    struct Sample { Vec start; double dt; };
    Sample samples[128];
    unsigned first, count, last;
    double span;
    Vec end;
    void* track;
    void* instance;
    float position;
    Vec velocity(Vec from, Vec to, float dt) {
        constexpr unsigned size = _countof(samples);
        // Under strong time dilation many more updates can fit in h.
        // Coalesce tiny adjacent segments, retaining every displacement.
        unsigned prev = (first + count + size - 1) % size;
        if (count && samples[prev].dt + dt <= h / (size/2 - 1)) {
            samples[prev].dt += dt;
        } else {
            if (count == size) {
                span -= samples[first].dt;
                first = (first + 1) % size;
                --count;
            }
            samples[(first + count++) % size] = {from, dt};
        }
        span += dt;
        end = to;
        while (count > 1 && span - samples[first].dt >= h) {
            span -= samples[first].dt;
            first = (first + 1) % size;
            --count;
        }
        const Sample& a = samples[first];
        Vec b = count > 1 ? samples[(first + 1) % size].start : to;
        double seconds = std::min(span, (double)h);
        double trim = (span - seconds) / a.dt;
        auto rate = [=](double x, double y, double z) { return (float)(((z-x) - (y-x)*trim) / seconds); };
        return {rate(a.start.x,b.x,to.x), rate(a.start.y,b.y,to.y), rate(a.start.z,b.z,to.z)};
    }
};
Cache<Motion, 128> motions;
using MoveFn = int(__fastcall*)(void*, void*, void*, void*, float, float);
MoveFn move;
int __fastcall MoveBase(void* self, void* edx, void* track, void* instance, float position, float dt) {
    Vec from = ub::At<Vec>(self, 0xE8);
    int moved = move(self, edx, track, instance, position, dt);
    Vec to = ub::At<Vec>(self, 0xE8);
    Motion& m = motions.get(self);
    if (m.track != track || m.instance != instance || m.last + 1 != tick || m.end != from ||
        position == m.position || !(dt > 0) || std::abs(position - m.position) > 8 * dt) {
        m.count = 0;
        m.span = 0;
    }
    m.last = tick;
    m.track = track;
    m.instance = instance;
    m.position = position;
    Vec& v = ub::At<Vec>(self, 0x100);
    if (!(dt > 0)) v = {};
    else {
        Vec measured = m.velocity(from, to, dt);
        if (dt < h && m.span > dt) v = measured;
    }
    return moved;
}

// W11. The reference speed includes truncation. A rate of 300 really
// turns by four units per stock tick. Accumulate the fraction for each axis.
struct Axis {
    int rate;
    double fraction;
    int step(int units, float dt) {
        if (units != rate) { rate = units; fraction = 0; }
        int stock = (int)(units * h);
        double total = fraction + stock * ((double)dt / h);
        int whole = (int)total;
        fraction = total - whole;
        return whole;
    }
};
struct Rotation { Axis axis[3]; };
Cache<Rotation, 2048> turns;
void __cdecl TurnSteps(void* actor, float dt, int* out) {
    auto& rotation = turns.get(actor);
    for (int i = 0; i < 3; ++i)
        out[i] = rotation.axis[i].step(ub::At<int>(actor, 0x178 + 4*i), dt);
}
// EFB653, following the three multiplies. EDI = actor, XMM0 = dt.
// Pitch/yaw/roll in EAX/ECX/EDX. The turn-to-target branch reloads roll.
__declspec(naked) void TurnSite() {
    __asm {
        sub esp, 12
        push esp
        push eax
        movss [esp], xmm0
        push edi
        call TurnSteps
        add esp, 12
        pop eax
        pop ecx
        pop edx
        mov [esp + 14h], edx
        ret
    }
}

// W8. Unlike ordinary Delay and Actor timers, DelaySwitch spends an extra
// update emitting each output. Include that reference interval in its period.
// The engine owns the output links and processes one impulse per update.
float SwitchPeriod(float duration) {
    return (float)((std::ceil((double)duration / h) + 1) * h);
}
using SwitchFn = int(__fastcall*)(void*, void*, float);
SwitchFn updateSwitch;
int __fastcall DelaySwitch(void* self, void* edx, float dt) {
    float& left = ub::At<float>(self, 0xF8);
    float before = left;
    int done = updateSwitch(self, edx, dt);
    if (!done && before <= 0 && left > 0 && dt > 0 && dt != h) {
        // The original just reset the timer. Carry lateness from the prior
        // countdown and charge the time spent emitting this impulse.
        left = SwitchPeriod(left) + before - dt;
    }
    return done;
}

// A countdown that consumes the whole final stock tick. Preserve the
// sampled value at stock boundaries and return excess time for the next
// phase. Remember the original duration across fractional steps.
struct Phase {
    double age;
    float start, wrote;
    double advance(float& remaining, double dt) {
        if (remaining != wrote) { age = 0; start = remaining; }
        age += dt;
        double end = std::ceil((double)start / h) * h;
        if (age >= end) {
            remaining = (float)(start - end);
            wrote = remaining;
            return age - end;
        }
        remaining = wrote = (float)(start - std::min(age, end - h));
        return 0;
    }
};

// W18. Preserve the original delay, exponential and constant-decrement
// branches, including the last negative sample. Anchor the crossover to
// the start of recovery so subdividing time cannot move it each update.
struct Recovery {
    double time;
    float start, wrote, factor, minimum;
    Phase delay;
    float advance(float value, float k, float floor, float dt) {
        if (value != wrote || factor != k || minimum != floor) {
            time = 0;
            start = value;
            factor = k;
            minimum = floor;
        }
        time += dt;
        double n = time / h, a = k * (double)h;
        if (a >= 1) return wrote = value - std::max(k * value * dt, floor * dt / h);
        double exponential = 0;
        if (a > 0 && a * start > floor) {
            exponential = floor > 0 ? std::min(n, std::ceil(std::log(floor/(start*a)) / std::log1p(-a))) : n;
        }
        double x = start * std::pow(1-a, exponential);
        double linear = n - exponential;
        if (floor > 0 && linear >= x / floor) linear = std::ceil(x / floor);
        return wrote = (float)(x - floor * linear);
    }
};
Cache<Recovery, 64> recovery;
using ControlFn = void(__fastcall*)(void*, void*, float, void*);
ControlFn originalRecoil;
void __fastcall Recoil(void* self, void* edx, float dt, void* mesh) {
    if (dt == h) {
        recovery.get(self) = {};
        return originalRecoil(self, edx, dt, mesh);
    }
    ((ControlFn)0xD132A0)(self, edx, dt, mesh); // stock SkelControlBase
    float& delay = ub::At<float>(self, 0xFC);
    float& value = ub::At<float>(self, 0x94);
    if (!(dt > 0) || !(value > 0 || delay > 0)) return;
    Recovery& state = recovery.get(self);
    if (delay > 0) {
        state.wrote = 0;
        dt = (float)state.delay.advance(delay, dt);
    }
    if (value > 0 && dt > 0)
        value = state.advance(value, ub::At<float>(self, 0xEC), ub::At<float>(self, 0xF0), dt);
}

// W5 and W28. Publish floats but keep fractions across long lifetimes.
// External resets (including a new sound) restart accumulation.
struct Clock {
    double sum;
    float wrote;
    float advance(float current, double dt) {
        if (current != wrote) sum = current;
        sum += dt;
        return wrote = (float)sum;
    }
};
Cache<Clock, 2048> lives, sounds;
float __cdecl Life(void* actor, float dt) {
    return lives.get(actor).advance(ub::At<float>(actor, 0xA0), -dt);
}
float __cdecl Playback(void* component, float dt) {
    return sounds.get(component).advance(ub::At<float>(component, 0x104), dt);
}
// Both sites are between calls. Only the scalar result in XMM0 is live.
__declspec(naked) void LifeSite() {
    __asm {
        push [esp + 10h]
        push esi
        call Life
        add esp, 4
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 4
        ret
    }
}
__declspec(naked) void PlaybackSite() {
    __asm {
        push [ebp + 14h]
        push esi
        call Playback
        add esp, 4
        fstp dword ptr [esp]
        movss xmm0, [esp]
        add esp, 4
        ret
    }
}

struct Grace {
    void* wave;
    unsigned stamp;
    double qualified;
    bool keep(void* sound, unsigned serial, unsigned last, double now) {
        if (wave != sound || stamp != last || serial == last) {
            wave = sound;
            stamp = last;
            qualified = now;
        }
        return now - qualified <= 60.0 * h + 1e-7;
    }
};
Cache<Grace, 256> sources;
unsigned __cdecl Expiry(void* source, unsigned serial) {
    unsigned last = ub::At<unsigned>(source, 0x24);
    bool keep = sources.get(source).keep(ub::At<void*>(source, 8), serial, last, elapsed);
    return keep ? serial : serial - 1;
}
// After the current-update membership test, substitute the expiry serial.
// ECX = source, EBX = device counter. Leave the wave stop flag check intact.
__declspec(naked) void GraceSite() {
    __asm {
        push ecx
        push ebx
        push ecx
        call Expiry
        add esp, 8
        pop ecx
        ret
    }
}

// W17. Preserve the game RNG stream (one call), scale the probability of
// each sign with elapsed time. Long hitches can show at most one impulse.
double KickChance(float dt) { return std::clamp(.2 * dt / h, 0.0, 1.0); }
int BalanceRoll(int roll, float dt) {
    if (dt == h) return roll;
    return (roll >> 1) + .5 < KickChance(dt) * 16384 ? 1 + (roll & 1) : 0;
}
// Stock damps only on a miss. Compensate for its changed probability so
// E[next] = old * (1 - .8 * .5 * h)^(dt/h), including the stock multiply.
double MissScale(float dt) {
    double p = KickChance(dt);
    if (dt == h || dt <= 0 || p > .8) return 1;
    return (std::pow(1 - .4*h, dt/h) - p) / ((1-p) * (1 - .5*dt));
}
int __cdecl Balance(void* self, int roll, float dt) {
    int result = BalanceRoll(roll, dt);
    if (!result) ub::At<float>(self, 0x10C) *= (float)MissScale(dt);
    return result;
}
__declspec(naked) void BalanceSite() {
    __asm {
        mov eax, 1A8B7C8h
        call dword ptr [eax]
        push [esp + 14h]
        push eax
        push esi
        call Balance
        add esp, 12
        ret
    }
}

// W21/W22. Preserve pre-owner dt in a free local in the aligned particle
// tick frame. Fixed templates ignore owner dilation, as they did at 62 Hz.
// Keep the TEST flags live through the MULSS at D5CC8B.
const float stockHz = 62;
__declspec(naked) void ParticleTime() {
    __asm {
        movss xmm1, [ebp + 8]
        movss [esp + 14h], xmm1
        mulss xmm0, xmm1
        ret
    }
}
__declspec(naked) void FixedTime() {
    __asm {
        movss xmm0, [esp + 14h]
        cmp dword ptr [esp + 14h], 0
        jle stockParticle
        mulss xmm0, stockHz
        mulss xmm0, [eax + 44h]
        ret
    stockParticle:
        movss xmm0, [eax + 44h]
        ret
    }
}
// Only the movement classification uses this threshold. Preserve spawn
// count, distance carry and the dt used to convert count to rate.
__declspec(naked) void MovementThreshold() {
    __asm {
        mulss xmm0, [esi + 58h]
        movss xmm1, [esp + 38h]
        mulss xmm1, stockHz
        mulss xmm0, xmm1
        ret
    }
}

// W3. A repeated float timestamp is possible even when the double time
// advances. Keep the engine's neutral scale on invalid view intervals.
// The render thread cannot substitute the current game tick's dt here.
const float zero = 0;
const float viewRate = 30;
__declspec(naked) void HistoryScale() {
    __asm {
        comiss xmm1, zero
        jbe noHistory
        mulss xmm1, viewRate
        divss xmm0, xmm1
    noHistory:
        ret
    }
}
__declspec(naked) void BaseReciprocal() {
    __asm {
        cmp dword ptr [ebp + 14h], 0
        jle noMove
        divss xmm3, [ebp + 14h]
        ret
    noMove:
        xorps xmm3, xmm3
        ret
    }
}
__declspec(naked) void ParticleReciprocal() {
    __asm {
        cmp dword ptr [ebp + 8], 0
        jle stationary
        divss xmm3, [ebp + 8]
        ret
    stationary:
        xorps xmm3, xmm3
        ret
    }
}

// W24. The camera samples before subtracting dt and can hold that sample
// indefinitely. Match the last stock sample, even when a step spans the end.
float __cdecl CameraRatio(float left, float duration, float dt) {
    if (!(duration > 0)) return 0;
    if (dt == h) return left / duration;
    double last = duration - (std::ceil((double)duration / h) - 1) * h;
    double sample = left <= dt ? last : (double)left - dt + h;
    return (float)(std::clamp(sample, last, (double)duration) / duration);
}
// ESI = fade action, XMM2 = remaining, XMM0 = 1. Preserve the original
// countdown, hold/clear flag, completion result and target array cleanup.
__declspec(naked) void CameraSite() {
    __asm {
        push [esp + 0Ch]
        push [esi + 0E8h]
        push eax
        movss [esp], xmm2
        call CameraRatio
        fstp dword ptr [esp]
        movss xmm2, [esp]
        mov eax, 3F800000h
        movd xmm0, eax
        add esp, 12
        ret
    }
}

// W25. Both HUD paths sample the selected phase before decrementing it.
// Pass zero for that decrement and run the original material update once.
// Advance only active phases, including any leftover time from a transition.
struct HudPhases {
    Phase phases[3];
    void advance(float* const left[3], const float lengths[3], double dt) {
        for (int i = 0; i < 3 && dt > 0; ++i) {
            if (*left[i] > 0 && lengths[i] > 0) dt = phases[i].advance(*left[i], dt);
        }
    }
};
Cache<HudPhases, 64> normalHud, heavyHud;
void AdvanceHud(void* self, HudPhases& state, unsigned timers, unsigned config, float dt) {
    float* left[] = { &ub::At<float>(self, timers), &ub::At<float>(self, timers + 8), &ub::At<float>(self, timers + 12) };
    state.advance(left, &ub::At<float>(self, config), dt);
}
void(__fastcall* hudUpdate)(void*, void*, float);
float(__fastcall* heavyUpdate)(void*, void*, float);
void __fastcall HudUpdate(void* self, void* edx, float dt) {
    if (dt == h) { normalHud.get(self) = {}; return hudUpdate(self, edx, dt); }
    hudUpdate(self, edx, 0);
    AdvanceHud(self, normalHud.get(self), 0x78, 0x58, dt);
}
float __fastcall HeavyUpdate(void* self, void* edx, float dt) {
    if (dt == h) { heavyHud.get(self) = {}; return heavyUpdate(self, edx, dt); }
    float value = heavyUpdate(self, edx, 0);
    AdvanceHud(self, heavyHud.get(self), 0x98, 0xD0, dt);
    return value;
}

// W26. DrawTrackProgress truncates the increment to an int, then clamps
// each checkpoint itself. Supply a delta that yields the desired whole step.
struct Fade {
    double carry;
    int step(float range, float duration, float dt) {
        int stock = (int)((h / duration) * range);
        double total = carry + stock * ((double)dt / h);
        int whole = (int)total;
        carry = total - whole;
        return whole;
    }
};
Cache<Fade, 4> fades;
int renderDt, lowAlpha, highAlpha, fadeTime;
void Progress(ub::ScriptCall& c) {
    float& delta = c.field<float>(renderDt);
    float saved = delta, range = c.field<float>(highAlpha) - c.field<float>(lowAlpha);
    float duration = c.field<float>(fadeTime);
    if (duration > 0 && range > 0 && saved > 0) {
        int step = fades.get(c.self).step(range, duration, saved);
        if (saved != h) delta = (step + .5f) * duration / range;
    }
    c.original();
    delta = saved;
}

// Normal(.1 * target + .9 * old) depends only on the ratio. Rescale the
// old vector so its normalized weight is .9^(dt/h) in the original script.
float DirectionScale(float dt) {
    return (float)((1.0/9) / std::expm1(-std::log(.9) * (dt / h)));
}
int deltaParam, direction, emitter, streakFade;
void Streak(ub::ScriptCall& c) {
    float& dt = c.local<float>(deltaParam);
    float saved = dt, duration = c.field<float>(streakFade);
    Vec& old = c.field<Vec>(direction);
    Vec before = old;
    bool active = c.field<void*>(emitter) != nullptr;
    if (saved > 0 && saved != h) {
        if (active) old = before * DirectionScale(saved);
        if (duration > 0)
            dt = duration <= h ? duration : duration * (float)-std::expm1(std::log1p(-h / duration) * (saved / h));
    }
    c.original();
    if (active && !c.field<void*>(emitter)) old = before;
    dt = saved;
}
void EngineReady() {
    void* hud = ub::FindObject("Class", "TdGame.TdTimeTrialHUD");
    renderDt = ub::FieldOffset(hud, "RealTimeRenderDelta");
    lowAlpha = ub::FieldOffset(hud, "ProgressBarAlpha");
    highAlpha = ub::FieldOffset(hud, "ProgressBarCompletedAlpha");
    fadeTime = ub::FieldOffset(hud, "ProgressBarFadeTime");
    if (renderDt >= 0 && lowAlpha >= 0 && highAlpha >= 0 && fadeTime >= 0)
        ub::HookScript("TdGame.TdTimeTrialHUD.DrawTrackProgress", Progress);
    else ub::Log("SKIP track progress: missing HUD fields");

    void* manager = ub::FindObject("Class", "TdGame.TdHudEffectManager");
    const char* update = "TdGame.TdHudEffectManager.UpdateStreakEffect";
    deltaParam = ub::FieldOffset(ub::FindObject("Function", update), "Delta");
    direction = ub::FieldOffset(manager, "StreakEffectDirection");
    emitter = ub::FieldOffset(manager, "StreakEffectEmitter");
    streakFade = ub::FieldOffset(manager, "StreakEffectFadeTime");
    if (deltaParam >= 0 && direction >= 0 && emitter >= 0 && streakFade >= 0)
        ub::HookScript(update, Streak);
    else ub::Log("SKIP sprint streaks: missing effect fields");
}

bool CallAt(uintptr_t at, void* fn, const char* expect, size_t len, const char* what) {
    uint8_t bytes[16];
    memset(bytes, 0x90, sizeof bytes);
    bytes[0] = 0xE8;
    uintptr_t offset = (uintptr_t)fn - (at + 5);
    memcpy(bytes + 1, &offset, sizeof offset);
    return ub::PatchBytes(at, bytes, expect, len, what);
}
bool InstallEngine() {
    CallAt(0xCE2B11, (void*)HistoryScale, "\xF3\x0F\x59\x0D\xF8\x7F\xAF\x01\xF3\x0F\x5E\xC1", 12, "view history");
    CallAt(0xCE3596, (void*)HistoryScale, "\xF3\x0F\x59\x0D\xF8\x7F\xAF\x01\xF3\x0F\x5E\xC1", 12, "alternate view history");
    CallAt(0xB563E8, (void*)LifeSite, "\xF3\x0F\x5C\x44\x24\x0C", 6, "actor lifespan");
    ub::HookFn(0xE1ECD0, (void*)DelaySwitch, (void**)&updateSwitch, "\x6A\xFF\x68\x98\x9D\x99\x01", 7, "Kismet DelaySwitch");
    CallAt(0xF046AE, (void*)BaseReciprocal, "\xF3\x0F\x5E\x5D\x14", 5, "zero movement interval");
    ub::HookFn(0xF04130, (void*)MoveBase, (void**)&move, "\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\xC4\x01\x00\x00", 12, "Matinee base velocity");
    CallAt(0xEFB653, (void*)TurnSite, "\xF3\x0F\x2C\x44\x24\x14", 6, "RotationRate");
    CallAt(0x12135F3, (void*)BalanceSite, "\xFF\x15\xC8\xB7\xA8\x01", 6, "balance impulse");
    ub::HookFn(0x1222B60, (void*)Recoil, (void**)&originalRecoil,
        "\x8B\x44\x24\x08\xD9\x44\x24\x04\x56\x50\x51\xD9\x1C\x24\x8B\xF1\xE8\x2B\x07\xAF\xFF", 21, "recoil recovery");
    if (CallAt(0xD5CC8B, (void*)ParticleTime, "\xF3\x0F\x59\x45\x08", 5, "particle interval")) {
        CallAt(0xD5CD0F, (void*)FixedTime, "\xF3\x0F\x10\x40\x44", 5, "fixed particle time");
    }
    CallAt(0xD5D051, (void*)ParticleReciprocal, "\xF3\x0F\x5E\x5D\x08", 5, "particle velocity interval");
    CallAt(0xD893BF, (void*)MovementThreshold, "\xF3\x0F\x59\x46\x58", 5, "particle movement tolerance");
    CallAt(0xE0BAA3, (void*)CameraSite, "\xF3\x0F\x5E\x96\xE8\x00\x00\x00", 8, "camera fade sample");
    ub::HookFn(0x1262AB0, (void*)HudUpdate, (void**)&hudUpdate, "\x83\xEC\x14\x0F\x57\xC0\x56\x8B\xF1\xF3\x0F\x10\x56\x78", 14, "HUD effect phases");
    ub::HookFn(0x12635F0, (void*)HeavyUpdate, (void**)&heavyUpdate,
        "\x83\xEC\x14\x0F\x57\xC0\x56\x8B\xF1\xF3\x0F\x10\x96\x98\x00\x00\x00", 17, "flashbang phases");
    CallAt(0xB6B408, (void*)GraceSite, "\x8B\x41\x24\x83\xC0\x3C", 6, "sound source grace");
    CallAt(0xB6F5B1, (void*)PlaybackSite, "\xF3\x0F\x58\x45\x14", 5, "audio playback clock");
    return true;
}
} // namespace
UB_MODULE(engine, "EngineRates", InstallEngine, EngineReady, EngineFrame, nullptr);
