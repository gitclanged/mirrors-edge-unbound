// Chapter speed runs store their totals in the persistent UI data store.
// Let the script decide whether to count this tick, even when dt is too small
// for a single-precision addition to change the displayed time.
#include "../core/script.h"
#include <cmath>

namespace {
int dataOffset, clockOffset, distanceOffset, controllerOffset, pawnOffset, speedOffset, dtOffset;
bool enabled;
bool (*original62)();
struct Total {
    double sum{};
    float published{};

    void Update(float& field, float before, float increment) {
        // A restart, checkpoint load or another mod can replace a total.
        if (before != published) sum = before;
        sum += increment;
        published = field = float(sum);
    }
};
struct Race {
    void* data{};
    Total time, distance;
} race;

struct Sample {
    void* game;
    void* data{};
    float time{}, distance{}, speed{};
    bool hasPawn{};
};
Sample* pending;

void Gate(ub::ScriptCall& c) {
    c.original();
    // The HUD also asks this question outside Tick.
    if (!pending || pending->game != c.self || !c.result || !*(int*)c.result) return;
    void* data = c.field<void*>(dataOffset);
    if (!data) return;
    pending->data = data;
    pending->time = ub::At<float>(data, clockOffset);
    pending->distance = ub::At<float>(data, distanceOffset);
    void* pc = c.field<void*>(controllerOffset);
    void* pawn = pc ? ub::At<void*>(pc, pawnOffset) : nullptr;
    pending->hasPawn = pawn != nullptr;
    if (pawn) pending->speed = ub::At<float>(pawn, speedOffset);
}

void Tick(ub::ScriptCall& c) {
    if (!enabled || (original62 && original62())) {
        race = {};
        return c.original();
    }
    Sample s{c.self};
    Sample* outer = pending;
    pending = &s;
    c.original();
    pending = outer;
    if (!s.data || s.data != c.field<void*>(dataOffset)) return;

    float dt = c.local<float>(dtOffset);
    float& time = ub::At<float>(s.data, clockOffset);
    float& distance = ub::At<float>(s.data, distanceOffset);
    float metres = s.speed * dt * .01f;
    // Only replace the two additions we observed. Preserve external writes.
    if (!(dt > 0 && std::isfinite(dt)) || time != s.time + dt ||
        (s.hasPawn && distance != s.distance + metres)) {
        race = {};
        return;
    }
    if (race.data != s.data) { race = {}; race.data = s.data; }
    const bool first = !race.time.published;
    race.time.Update(time, s.time, dt);
    if (s.hasPawn) race.distance.Update(distance, s.distance, metres);
    if (first) ub::Log("ExactClock: chapter timing started at %.6f s, %.3f m", s.time, s.distance);
}

bool Set(bool on) {
    static bool tick, gate;
    if (on && !tick) tick = ub::HookScript("TdGame.TdSPLevelRace.Tick", Tick);
    if (on && tick && !gate) gate = ub::HookScript("TdGame.TdSPLevelRace.ShouldIncremetLevelTimer", Gate);
    if (on && !gate) return false;
    if (enabled != on) race = {};
    enabled = on;
    return true;
}
void Ready() {
    original62 = (bool(*)())ub::Want("Original62");
    auto game = ub::FindObject("Class", "TdGame.TdSPLevelRace");
    auto data = ub::FindObject("Class", "TdGame.UIDataStore_TdGameData");
    dataOffset = ub::FieldOffset(game, "TdGameData");
    clockOffset = ub::FieldOffset(data, "TimeAttackClock");
    distanceOffset = ub::FieldOffset(data, "TimeAttackDistance");
    controllerOffset = ub::FieldOffset(game, "RacingController");
    pawnOffset = ub::FieldOffset(ub::FindObject("Class", "TdGame.TdPlayerController"), "myPawn");
    speedOffset = ub::FieldOffset(ub::FindObject("Class", "TdGame.TdPawn"), "VelocityMagnitude");
    dtOffset = ub::FieldOffset(ub::FindObject("Function", "TdGame.TdSPLevelRace.Tick"), "DeltaTime");
    if (dataOffset < 0 || clockOffset < 0 || distanceOffset < 0 || controllerOffset < 0 ||
        pawnOffset < 0 || speedOffset < 0 || dtOffset < 0) return ub::Log("SKIP exact clock: missing race fields");
    if (Set(ub::CfgBool("Rate", "ExactClock", true)))
        ub::RegisterMenuSetting("Rate", "ExactClock", [](const char* v) { Set(*v == '1'); });
}
} // namespace
UB_MODULE(exact_clock, "ExactClock", nullptr, Ready, nullptr, nullptr);
