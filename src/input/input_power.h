#pragma once
#include <windows.h>
#include <dbt.h>

namespace ub {
// Message-only windows need explicit registration. Keep the suspend edge even
// if resume is dispatched by the same PeekMessage call. Window thread only.
struct InputPower {
    using Subscribe = HANDLE(WINAPI*)(HANDLE, DWORD);
    using Unsubscribe = BOOL(WINAPI*)(HANDLE);
    HANDLE registration{};
    Unsubscribe remove{};
    bool suspended{}, pending{};

    void Register(HWND window) {
        HMODULE user = GetModuleHandleW(L"user32.dll");
        auto add = reinterpret_cast<Subscribe>(GetProcAddress(user, "RegisterSuspendResumeNotification"));
        remove = reinterpret_cast<Unsubscribe>(GetProcAddress(user, "UnregisterSuspendResumeNotification"));
        if (window && add && remove) registration = add(window, DEVICE_NOTIFY_WINDOW_HANDLE);
    }
    void Unregister() {
        if (registration) remove(registration);
        *this = {};
    }
    void Message(WPARAM kind) {
        if (kind == PBT_APMSUSPEND) pending = suspended = true;
        if (kind == PBT_APMRESUMEAUTOMATIC || kind == PBT_APMRESUMESUSPEND ||
            kind == PBT_APMRESUMECRITICAL) suspended = false;
    }
    bool TakeSuspend() {
        bool had = pending;
        pending = false;
        return had;
    }
};
}
