// No pad, window or audio device. Never actually wait on an unarmed timer.
#define NOMINMAX
#include <windows.h>
#include <cstdio>
static bool armed;
static DWORD waitResult;
static int waitCount;
static DWORD Wait(DWORD count, const HANDLE* handles, BOOL all, DWORD) {
    ++waitCount;
    if (count != 2 || handles[0] != (HANDLE)1 || handles[1] != (HANDLE)2 || all) return WAIT_FAILED;
    return waitResult;
}
#define SetWaitableTimer(...) armed
#define WaitForMultipleObjects Wait
#include "../src/input/pad_sound.h"
#undef WaitForMultipleObjects
#undef SetWaitableTimer
int main() {
    auto slot = [] { return ub::dualsense::WaitForSlot((HANDLE)1, (HANDLE)2, .01); };
    waitResult = WAIT_OBJECT_0 + 1;
    if (slot() || waitCount) return 1;
    armed = true;
    if (!slot() || waitCount != 1) return 2;
    waitResult = WAIT_OBJECT_0;
    if (slot()) return 3;
    waitResult = WAIT_FAILED;
    if (slot()) return 4;
    puts("Failed timer arm skips wait, playback can resume and stop");
    return 0;
}
