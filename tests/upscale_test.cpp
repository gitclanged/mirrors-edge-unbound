// Offline proof of the FSR 4 / DLSS / XeSS bridge fault safety (tools/upscale/protocol.h).
// No graphics card: the renderer queue, the helper queue, the shared timeline
// semaphore, the completion latch and the watcher thread are simulated step by
// step, and the helper is killed, hung, failed or started late at every step.
// The rule under test: a picture shows the helper's output only if the helper
// finished that very picture from that picture's inputs; otherwise it falls
// back. And every picture is shown: nothing waits forever.
#include "../tools/upscale/protocol.h"
#include <cstdio>
#include <cstring>
#include <deque>

using namespace ub::upscale;

int fails;
void Check(const char* what, bool ok) {
    if (!ok) {
        ++fails;
        std::printf("FAIL %s\n", what);
    }
}

namespace {

enum class Fault { None, Die, DieGpuGoesOn, Hang, FailFlag, Count };
const char* kFaultName[] = {"none", "die", "die, queued GPU work goes on", "hang", "failure flag"};

struct Op {
    enum Kind { Wait, InitPending, WriteInputs, Signal, Latch, Present, Local, Read, Write1, Write2, Commit } kind;
    uint64_t value = 0;
    uint32_t slot = 0, epoch = 0;
};

struct Sim {
    // Settings of one run.
    uint32_t frames = 12;
    Fault fault = Fault::None;
    uint64_t faultAt = ~0ull;
    uint64_t readyAt = 0;
    uint32_t seed = 1;
    bool trustTimeline = false; // control: the first prototype, no latch
    uint32_t wrong = 0;
    bool injected = false;

    // Shared between the processes.
    uint64_t sem = 0;
    uint64_t lateSignals = 0;
    std::atomic<uint32_t> latch[kRingSize]{};
    uint32_t inputsEpoch = 0;
    struct { uint32_t epoch = 0; bool complete = false, inputsGood = false; } out;
    bool readsGood = true;
    uint64_t ringSeq[kRingSize]{};
    bool helperReady = false;
    uint32_t helperFailed = 0;

    // Helper process.
    bool helperCpu = true, helperGpu = true, hung = false;
    uint64_t helperNext = 0, completed = 0;
    std::deque<Op> helperQ;

    // Renderer.
    Coordinator coord;
    uint32_t hostFrame = 0;
    std::deque<Op> hostQ;
    uint32_t decision = 0;
    uint32_t presented = 0, finished = 0, fallback = 0, local = 0, bridgeAfterFault = 0;

    // Watcher thread.
    StallWatch stall;
    bool faulted = false, draining = false;
    uint64_t drainTarget = 0;

    uint64_t now = 0;

    void signal(uint64_t v) {
        if (v > sem) sem = v;
        else ++lateSignals; // A second signal of the same value is a protocol violation.
    }

    uint32_t framesOnGpu() const {
        uint32_t n = 0;
        for (const Op& o : hostQ) n += o.kind == Op::Present || o.kind == Op::Local;
        return n;
    }

    bool hostCpuStep() {
        // DXVK's own frame latency limit, unchanged by the bridge.
        if (hostFrame >= frames || framesOnGpu() >= 3) return false;
        const bool watcherKnew = faulted;
        const BeginFrameDecision d = coord.beginFrame(helperReady, helperFailed != 0, completed);
        if (d.route == FrameRoute::Bridge) {
            bridgeAfterFault += watcherKnew;
            hostQ.push_back({Op::Wait, d.waitBeforePre});
            hostQ.push_back({Op::InitPending, 0, d.slot, d.epoch});
            hostQ.push_back({Op::WriteInputs, 0, d.slot, d.epoch});
            hostQ.push_back({Op::Signal, d.signalAfterPre});
            ringSeq[d.slot] = d.bridgeIndex + 1; // published before the submit
            hostQ.push_back({Op::Wait, d.waitBeforePost});
            hostQ.push_back({Op::Latch, 0, d.slot, d.epoch});
            hostQ.push_back({Op::Present, 0, d.slot, d.epoch});
        } else {
            hostQ.push_back({Op::Local});
        }
        ++hostFrame;
        return true;
    }

    bool hostGpuStep() {
        if (hostQ.empty()) return false;
        const Op o = hostQ.front();
        switch (o.kind) {
        case Op::Wait:
            if (sem < o.value) return false;
            break;
        case Op::InitPending: GpuLatchOps::initPending(latch[o.slot], o.epoch); break;
        case Op::WriteInputs: inputsEpoch = o.epoch; break;
        case Op::Signal: signal(o.value); break;
        case Op::Latch:
            decision = trustTimeline ? LatchFinished(o.epoch) : GpuLatchOps::rendererLatch(latch[o.slot], o.epoch);
            break;
        case Op::Present:
            if (GpuLatchOps::shouldShowHelperOutput(decision, o.epoch)) {
                const bool right = out.epoch == o.epoch && out.complete && out.inputsGood;
                wrong += !right;
                if (!trustTimeline) {
                    Check("a finished picture shows output of that very picture", out.epoch == o.epoch);
                    Check("a finished picture shows a complete output", out.complete);
                    Check("a finished picture was made from its own inputs", out.inputsGood);
                }
                ++finished;
            } else {
                ++fallback;
            }
            ++presented;
            break;
        case Op::Local:
            ++local;
            ++presented;
            break;
        default: break;
        }
        hostQ.pop_front();
        return true;
    }

    bool helperCpuStep() {
        if (!helperCpu || hung) return false;
        if (!helperReady) {
            if (now < readyAt) return false;
            helperReady = true;
            return true;
        }
        if (!helperQ.empty()) return false;
        if (helperNext != completed) {
            // The only even signal comes from the live helper after its fence.
            signal(2 * ++completed);
            return true;
        }
        const uint64_t k = helperNext;
        const uint32_t slot = static_cast<uint32_t>(k & (kRingSize - 1));
        if (ringSeq[slot] != k + 1) return false;
        const uint32_t epoch = FrameEpoch(k);
        helperQ.push_back({Op::Wait, 2 * k + 1});
        helperQ.push_back({Op::Read, 0, slot, epoch});
        helperQ.push_back({Op::Write1, 0, slot, epoch});
        helperQ.push_back({Op::Read, 0, slot, epoch});
        helperQ.push_back({Op::Write2, 0, slot, epoch});
        helperQ.push_back({Op::Commit, 0, slot, epoch});
        ++helperNext;
        return true;
    }

    bool helperGpuStep() {
        if (!helperGpu || hung || helperQ.empty()) return false;
        const Op o = helperQ.front();
        switch (o.kind) {
        case Op::Wait:
            if (sem < o.value) return false;
            readsGood = true;
            break;
        case Op::Read: readsGood = readsGood && inputsEpoch == o.epoch; break;
        case Op::Write1:
            out.epoch = o.epoch;
            out.complete = false;
            break;
        case Op::Write2:
            out.complete = true;
            out.inputsGood = readsGood;
            break;
        case Op::Commit: GpuLatchOps::helperTryCommit(latch[o.slot], o.epoch); break;
        default: break;
        }
        helperQ.pop_front();
        return true;
    }

    bool watcherStep() {
        if (draining) {
            uint64_t value = 0;
            switch (Coordinator::nextDrainStep(sem, drainTarget, value)) {
            case DrainAction::Complete: draining = false; return true;
            case DrainAction::SignalEven: signal(value); return true;
            case DrainAction::WaitForOdd: return false;
            }
        }
        if (faulted) return false;
        const bool exited = !helperCpu;
        const bool isHung = stall.hung(now, sem);
        const bool late = !helperReady && now > kStartTimeoutMs;
        if (!exited && !isHung && !late && helperFailed == 0 && !coord.isFaulted()) return false;
        coord.triggerFault(drainTarget);
        faulted = draining = true;
        if (isHung || late) {
            // Terminate first, so a helper that wakes up can not submit again.
            // Its queued GPU work may still finish: the worst case.
            helperCpu = false;
            hung = false;
        }
        return true;
    }

    void inject() {
        switch (fault) {
        case Fault::Die: helperCpu = helperGpu = false; break;
        case Fault::DieGpuGoesOn: helperCpu = false; break;
        case Fault::Hang: hung = true; break;
        case Fault::FailFlag:
            helperFailed = kErrDispatch;
            helperCpu = false;
            break;
        default: break;
        }
    }

    // Returns false on a deadlock.
    bool run() {
        uint32_t rng = seed * 2654435761u + 1u;
        for (now = 0; now < 50000; ++now) {
            if (presented == frames && !draining) return true;
            if (now == faultAt) {
                injected = true;
                inject();
            }
            // Each actor acts once per millisecond, in a shuffled order.
            int order[5] = {0, 1, 2, 3, 4};
            for (int i = 4; i > 0; --i) {
                rng = rng * 1664525u + 1013904223u;
                const int j = static_cast<int>((rng >> 16) % static_cast<uint32_t>(i + 1));
                const int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
            for (int a : order) {
                switch (a) {
                case 0: hostCpuStep(); break;
                case 1: hostGpuStep(); break;
                case 2: helperCpuStep(); break;
                case 3: helperGpuStep(); break;
                case 4: watcherStep(); break;
                }
            }
        }
        return false;
    }
};

void CutPoints() {
    // Kill the process at each boundary of a single submission. Stale
    // data from a prior picture makes the negative control meaningful.
    for (int cut = 0; cut <= 7; ++cut) {
        Sim s;
        s.frames = 1;
        s.helperReady = true;
        s.out = {FrameEpoch(9), true, true};
        s.hostCpuStep();
        while (s.hostGpuStep()) {}
        Check("the queue blocks at the first odd value", s.sem == 1 && !s.presented);
        s.helperCpuStep();
        for (int step=0; step<cut && step<6; ++step)
            Check("helper work before death", s.helperGpuStep());
        if (cut == 7) s.helperCpuStep();
        s.fault = Fault::Die;
        s.faultAt = 0;
        Check("death at every step drains", s.run() && !s.wrong && !s.lateSignals);
        Check("only a completed dispatch may win", cut >= 6 ? s.finished == 1 : s.fallback == 1);
    }
}

void Units() {
    std::atomic<uint32_t> cell{0};
    GpuLatchOps::initPending(cell, 5);
    Check("commit before the renderer's latch wins", GpuLatchOps::helperTryCommit(cell, 5));
    Check("then the picture is shown", GpuLatchOps::shouldShowHelperOutput(GpuLatchOps::rendererLatch(cell, 5), 5));
    GpuLatchOps::initPending(cell, 6);
    Check("renderer's latch first means fallback",
          !GpuLatchOps::shouldShowHelperOutput(GpuLatchOps::rendererLatch(cell, 6), 6));
    Check("a late commit is locked out", !GpuLatchOps::helperTryCommit(cell, 6));
    Check("a commit for another picture is refused", (GpuLatchOps::initPending(cell, 7), !GpuLatchOps::helperTryCommit(cell, 8)));
    cell.store(LatchFinished(FrameEpoch(3)));
    Check("a FINISHED left from an older lap never counts",
          !GpuLatchOps::shouldShowHelperOutput(GpuLatchOps::rendererLatch(cell, FrameEpoch(3 + kRingSize)),
                                               FrameEpoch(3 + kRingSize)));
    Check("zeroed latch never counts", !GpuLatchOps::shouldShowHelperOutput(0, 0));
    Check("epochs are never zero", FrameEpoch(0) == 1 && FrameEpoch(0x3FFFFFFDull) != 0 && FrameEpoch(0x3FFFFFFEull) == 1);

    Coordinator full;
    for (unsigned i = 0; i < kRingSize; ++i)
        Check("ring has space", full.beginFrame(true,false,0).route == FrameRoute::Bridge);
    Check("never lap a slow reader", full.beginFrame(true,false,0).route == FrameRoute::PermFallback);
    uint64_t target = 0;
    Check("ring fault preserves drain target", !full.triggerFault(target) && target == 2*kRingSize);

    // Size changes require a new set of images, timeline and latch, even
    // when the new pass starts again at epoch 1 while the old pass drains.
    UbUpscaleShared a{};
    a.renderWidth=1280; a.renderHeight=720; a.upscaleWidth=1920; a.upscaleHeight=1080;
    UbUpscaleRingSlot frame{};
    frame.renderWidth=1280; frame.renderHeight=720; frame.upscaleWidth=1920; frame.upscaleHeight=1080;
    Check("correct size", SamePictureSize(frame,a));
    for (auto v : {&frame.renderWidth,&frame.renderHeight,&frame.upscaleWidth,&frame.upscaleHeight}) {
        ++*v;
        Check("reject a changed picture size", !SamePictureSize(frame,a));
        --*v;
    }
    Coordinator before, after;
    auto old = before.beginFrame(true,false,0);
    std::atomic<uint32_t> prior{LatchPending(old.epoch)};
    before.triggerFault(target);
    Check("new size waits locally", after.beginFrame(false,false,0).route == FrameRoute::LateStart);
    auto fresh = after.beginFrame(true,false,0);
    std::atomic<uint32_t> current{LatchPending(fresh.epoch)};
    Check("new size resets history", fresh.forceReset && !after.isFaulted());
    GpuLatchOps::helperTryCommit(prior,old.epoch);
    Check("commit from old size cannot authorize the new one",
        !GpuLatchOps::shouldShowHelperOutput(GpuLatchOps::rendererLatch(current,fresh.epoch),fresh.epoch));

    uint64_t v = 0;
    Check("drain done at target", Coordinator::nextDrainStep(8, 8, v) == DrainAction::Complete);
    Check("drain signals odd to even", Coordinator::nextDrainStep(5, 8, v) == DrainAction::SignalEven && v == 6);
    Check("drain waits for the renderer on even", Coordinator::nextDrainStep(6, 8, v) == DrainAction::WaitForOdd);

    StallWatch w;
    Check("stall: first look", !w.hung(0, 3));
    Check("stall: within limit", !w.hung(kStallTimeoutMs, 3));
    Check("stall: past limit", w.hung(kStallTimeoutMs + 1, 3));
    StallWatch even;
    even.hung(0, 4);
    Check("stall: the renderer's turn is never a hang", !even.hung(100000, 4));
    StallWatch first;
    first.hung(0, 1);
    Check("stall: first picture gets longer", !first.hung(kStallTimeoutMs + 1, 1) && first.hung(kFirstPictureTimeoutMs + 1, 1));

    uint32_t mask = 99;
    Check("probe answer", ProbeAnswer(ProbeExitCode(kMethodBitFsr4 | kMethodBitXess), mask) &&
                              mask == (kMethodBitFsr4 | kMethodBitXess));
    Check("probe: no method is an answer too", ProbeAnswer(ProbeExitCode(0), mask) && mask == 0);
    Check("probe: malformed method mask is no answer", !ProbeAnswer(kProbeExitTag|1u,mask));
    Check("probe: crash is no answer", !ProbeAnswer(0xC0000005u, mask));
    Check("probe: plain error is no answer", !ProbeAnswer(kErrDll, mask));
    const uint8_t luid[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    wchar_t hex[17];
    LuidToHex(luid, hex);
    uint8_t back[8]{};
    Check("LUID round trip", HexToLuid(hex, back) && std::memcmp(luid, back, 8) == 0);
    Check("LUID refuses short text", !HexToLuid(L"0123", back));
    Check("quality ratios", QualityScale(0) == 10000 && QualityScale(1) == 6667 && QualityScale(3) == 5000 &&
                                ScaledDimension(2560, QualityScale(1)) == 1707);
}

} // namespace

int main() {
    uint64_t game[] = {0xfffffff0ull, 0xfffffff8ull, 0x100000030ull, 0x100000040ull, 0x10000004full};
    GpuStamps stamps{{1, 3, 32, 38}, 32, 41};
    uint64_t delta[8]{};
    Check("timings across a 32-bit clock wrap", GpuIntervals(game, stamps, 41, 64, delta) &&
          delta[0]==8 && delta[1]==9 && delta[2]==2 && delta[3]==29 && delta[4]==6 &&
          delta[5]==10 && delta[6]==16 && delta[7]==15);
    Check("ignore stale or unsupported timing data", !GpuIntervals(game, stamps, 42, 64, delta)
          && !GpuIntervals(game, stamps, 41, 0, delta));
    stamps.tick[3] = 49;
    Check("reject inconsistent cross-queue clocks", !GpuIntervals(game, stamps, 41, 64, delta));
    Units();
    CutPoints();

    Sim healthy;
    Check("healthy run finishes", healthy.run());
    // The renderer may begin picture 0 in the same millisecond the helper
    // becomes ready; that one picture is smoothed locally.
    Check("healthy run: every picture from the helper",
          healthy.finished + healthy.local == healthy.frames && healthy.local <= 1 && !healthy.fallback);
    Check("healthy run: no watcher recovery", !healthy.faulted && !healthy.lateSignals);
    const uint64_t span = healthy.now;

    Sim wrapped;
    wrapped.frames = 4 * kRingSize;
    Check("four ring laps, all pictures current", wrapped.run() && !wrapped.wrong &&
        wrapped.finished + wrapped.local == wrapped.frames && wrapped.finished >= wrapped.frames-1);
    Sim delayed;
    delayed.frames = 24;
    delayed.readyAt = 7;
    Check("late start switches from local to helper", delayed.run() && delayed.local && delayed.finished &&
          !delayed.fallback && !delayed.wrong);
    Sim timeout;
    timeout.readyAt = 1000000;
    timeout.now = kStartTimeoutMs + 1;
    timeout.watcherStep();
    Check("startup timeout is final", timeout.faulted &&
        timeout.coord.beginFrame(true,false,0).route == FrameRoute::PermFallback);
    Sim late;
    late.readyAt = 1000000;
    Check("helper never ready: finishes", late.run());
    Check("helper never ready: all local, no fault", late.local == late.frames && !late.faulted);

    uint32_t runs = 0, deadlocks = 0, shownWrong = 0, bridgedAfterFault = 0, fallbacks = 0, lateCount = 0;
    for (int f = 1; f < static_cast<int>(Fault::Count); ++f) {
        for (uint64_t readyAt : {0ull, 5ull, 12ull}) {
            for (uint32_t seed = 1; seed <= 8; ++seed) {
                Sim schedule;
                schedule.seed = seed;
                schedule.readyAt = readyAt;
                Check("reference schedule", schedule.run() && !schedule.wrong && !schedule.fallback);
                for (uint64_t at = 0; at < schedule.now; ++at) {
                    Sim s;
                    s.fault = static_cast<Fault>(f);
                    s.faultAt = at;
                    s.readyAt = readyAt;
                    s.seed = seed;
                    const int before = fails;
                    const bool done = s.run();
                    Check("fault injected before the last present", s.injected);
                    Check("every queued picture presented", s.presented == s.frames);
                    ++runs;
                    deadlocks += !done;
                    shownWrong += (fails != before || s.wrong != 0);
                    bridgedAfterFault += s.bridgeAfterFault;
                    fallbacks += s.fallback;
                    lateCount += s.lateSignals != 0;
                    if (!done || fails != before || s.presented != s.frames) {
                        if (fails - before < 5)
                            std::printf("  fault '%s' at %llu, ready at %llu, seed %u: done=%d shown=%u\n",
                                        kFaultName[f], static_cast<unsigned long long>(at),
                                        static_cast<unsigned long long>(readyAt), seed, done, s.presented);
                    }
                }
            }
        }
    }
    // Control: without the latch (the first prototype, which showed one wrong
    // picture when the helper was killed) the same sweep must find wrong pictures,
    // or this test could not see the bug it guards against.
    uint32_t controlWrong = 0;
    for (uint64_t at = 0; at <= span; ++at) {
        for (uint32_t seed = 1; seed <= 8; ++seed) {
            Sim s;
            s.trustTimeline = true;
            s.fault = Fault::Die;
            s.faultAt = at;
            s.seed = seed;
            s.run();
            controlWrong += s.wrong;
        }
    }
    std::printf("control without latch: %u wrong pictures\n", controlWrong);
    Check("control: the sweep finds the prototype's wrong picture", controlWrong > 0);

    Check("every faulted run shows every picture", deadlocks == 0 && !shownWrong && fallbacks);
    Check("no duplicate signals even when queued work continues", !lateCount);
    Check("no bridge picture is started after the watcher saw the fault", bridgedAfterFault == 0);
    std::printf("8 explicit death boundaries, %u faulted runs, %u deadlocks, %u with a wrong picture, %u fallback pictures, "
                "%u runs with a dead helper's late GPU signal, healthy span %llu ms\n",
                runs, deadlocks, shownWrong, fallbacks, lateCount, static_cast<unsigned long long>(span));
    if (fails) std::printf("%d checks failed\n", fails);
    return fails ? 1 : 0;
}
