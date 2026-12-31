// Sound for a wireless DualSense. Windows has no audio device for it, so the samples go out in HID reports.
// The thread lives only while there is something to play. It encodes by the clock and never touches the device.
#pragma once
#include "dualsense_io.h"
#include "pad_opus.h"

namespace ub::dualsense {
// Fills one slot that starts at `time`: 480 samples at kBtSoundRate, 32 left/right frames at kBtHapticsRate.
// Returns false when there was nothing to play.
using FillPadSound = bool (*)(float* mono, int8_t* haptics, double time);

inline bool WaitForSlot(HANDLE stop, HANDLE timer, double wait) {
    LARGE_INTEGER due{};
    due.QuadPart = -LONGLONG(std::max(wait, 0.) * 1e7);
    // A failed arm leaves a one-shot timer silent. Let playback stop and retry on the next sound.
    if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) return false;
    const HANDLE waits[] = { stop, timer };
    return WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
}

class PadSound {
    io::ControllerIo* pad{};
    FillPadSound fill{};
    const BtSoundLayout* layout{};
    HANDLE thread{}, stop{};
    std::atomic<unsigned> late{};

    void Run() {
        PadOpus codec;
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        pad->Hurry(true);
        const double period = layout->slots * kBtSlotSec;
        const int tail = int(.3 / period); // silence that empties the pad's buffer and bridges short pauses
        double next = io::SteadyNowSec();
        for (int quiet = 0; timer && codec.Open() && quiet < tail;) {
            BtSound sound{ layout };
            InputReport input{};
            sound.headphones = pad->LatestInput(input) && input.headphones;
            bool any = false;
            for (int i = 0; i < layout->slots; ++i) {
                float mono[kBtSoundFrames]{};
                any |= fill(mono, sound.haptics + i * kBtHapticsPcmBytes, next + i * kBtSlotSec);
                if (layout->speaker) codec.Encode(mono, sound.opus + i * kBtOpusBytes);
            }
            quiet = any ? 0 : quiet + 1;
            if (!pad->QueueSound(sound) && !pad->IsConnected()) break;
            next += period;
            double wait = next - io::SteadyNowSec();
            if (wait < -period / 2) ++late;
            if (wait < -3 * period) next -= wait, wait = 0; // long stall: go on from now instead of catching up
            if (!WaitForSlot(stop, timer, wait)) break;
        }
        pad->Hurry(false);
        if (timer) CloseHandle(timer);
    }

public:
    PadSound() = default;
    ~PadSound() { Stop(); }
    PadSound(const PadSound&) = delete;
    PadSound& operator=(const PadSound&) = delete;

    bool Playing() const { return thread && WaitForSingleObject(thread, 0) == WAIT_TIMEOUT; }
    unsigned TakeLate() { return late.exchange(0); }

    // Play and Stop belong to one thread. Play does nothing while the sound already runs.
    bool Play(io::ControllerIo& target, FillPadSound source, const BtSoundLayout& format = kBtSound39) {
        if (Playing()) return true;
        Stop();
        pad = &target;
        fill = source;
        layout = &format;
        stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stop) thread = CreateThread(nullptr, 0, [](void* self) -> DWORD {
            static_cast<PadSound*>(self)->Run();
            return 0;
        }, this, 0, nullptr);
        return thread != nullptr;
    }
    void Stop() {
        if (stop) SetEvent(stop);
        if (thread) {
            WaitForSingleObject(thread, INFINITE); // at most one block to encode
            CloseHandle(thread);
        }
        if (stop) CloseHandle(stop);
        thread = stop = nullptr;
    }
};
} // namespace ub::dualsense
