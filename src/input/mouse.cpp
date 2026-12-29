// Mouse: every count arrives, once, whatever the report rate and the frame rate.
//
// Stock game: a DirectInput mouse with room for 1023 values (64 ms at 8000 reports a second, the rest is lost), read with two system
// calls per value on the game thread. Then "smoothing" multiplies the movement by this frame's length over the average frame length,
// so sensitivity follows the frame rate. Last, the turn is cut to whole units every tick: a tenth of a slow turn is lost at 1000 Hz.
//
// Here: the game gets its mouse from us. A thread of its own reads raw input in batches and adds it up. The game takes the sum right
// before it uses it. See turn.cpp for smoothing and fractional rotation.
#include "../core/core.h"
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>

namespace {
constexpr GUID kSysMouse = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
volatile LONG g_x, g_y, g_wheel;
void Clear() { InterlockedExchange(&g_x, 0); InterlockedExchange(&g_y, 0); InterlockedExchange(&g_wheel, 0); }

void Take(const RAWMOUSE& m) {
    static LONG lastX = -1, lastY = -1;
    if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {                    // remote desktop, tablets
        bool all = (m.usFlags & MOUSE_VIRTUAL_DESKTOP) != 0;
        LONG x = MulDiv(m.lLastX, GetSystemMetrics(all ? SM_CXVIRTUALSCREEN : SM_CXSCREEN), 65535), y = MulDiv(m.lLastY, GetSystemMetrics(all ? SM_CYVIRTUALSCREEN : SM_CYSCREEN), 65535);
        if (lastX >= 0) { InterlockedExchangeAdd(&g_x, x - lastX); InterlockedExchangeAdd(&g_y, y - lastY); }
        lastX = x; lastY = y;
    } else {
        if (m.lLastX) InterlockedExchangeAdd(&g_x, m.lLastX);
        if (m.lLastY) InterlockedExchangeAdd(&g_y, m.lLastY);
        lastX = lastY = -1;
    }
    if (m.usButtonFlags & RI_MOUSE_WHEEL) InterlockedExchangeAdd(&g_wheel, (SHORT)m.usButtonData);
}

DWORD WINAPI Reader(LPVOID ready) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HWND w = CreateWindowExA(0, "Message", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    RAWINPUTDEVICE d{ 1, 2, RIDEV_INPUTSINK, w };
    bool ok = w && RegisterRawInputDevices(&d, 1, sizeof d);
    BOOL wow = FALSE; IsWow64Process(GetCurrentProcess(), &wow);
    const size_t head = wow ? 24 : sizeof(RAWINPUTHEADER);    // on 64-bit Windows the batch comes with the 64-bit header
    *(volatile LONG*)ready = ok ? 1 : -1;
    if (!ok) return 0;
    alignas(8) static BYTE buf[48 * 256];
    unsigned count = 0, best = 0; double since = ub::Now();
    for (;;) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, INFINITE, QS_RAWINPUT);
        for (;;) {
            UINT size = sizeof buf, n = GetRawInputBuffer((RAWINPUT*)buf, &size, sizeof(RAWINPUTHEADER));
            if (n == 0 || n == (UINT)-1) break;
            BYTE* p = buf;
            for (UINT i = 0; i < n; ++i) {
                auto* h = (RAWINPUTHEADER*)p;
                if (h->dwType == RIM_TYPEMOUSE) { Take(*(RAWMOUSE*)(p + head)); ++count; }
                p += (h->dwSize + 7) & ~7u;
            }
        }
        MSG m; while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) if (m.message != WM_INPUT) DispatchMessageA(&m);   // marks the queue as seen
        else { RAWINPUT one; UINT s = sizeof one; if (GetRawInputData((HRAWINPUT)m.lParam, RID_INPUT, &one, &s, sizeof(RAWINPUTHEADER)) != (UINT)-1 && one.header.dwType == RIM_TYPEMOUSE) { Take(one.data.mouse); ++count; } DefWindowProcA(m.hwnd, m.message, m.wParam, m.lParam); }
        double now = ub::Now();
        if (now - since >= 1) {
            if (count > best * 5 / 4 && now - since < 1.5) { best = count; ub::Log("mouse: %u reports a second", (unsigned)(count / (now - since))); }
            count = 0; since = now;
        }
    }
}

bool InFront() {
    static HWND last; static bool mine;
    HWND h = GetForegroundWindow();
    if (h != last) { DWORD pid = 0; GetWindowThreadProcessId(h, &pid); mine = h && pid == GetCurrentProcessId(); last = h; if (mine) Clear(); }
    return mine;
}

// Only what the game calls does anything: Poll and GetDeviceData with one entry at a time.
struct Mouse final : IDirectInputDevice8W {
    LONG refs = 1, x = 0, y = 0, notches = 0, rest = 0; bool open = false; double readAt = 0; DWORD seq = 0;
    STDMETHODIMP QueryInterface(REFIID, void** o) override { *o = this; AddRef(); return S_OK; }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override { return InterlockedDecrement(&refs); }      // lives as long as the game
    STDMETHODIMP GetCapabilities(LPDIDEVCAPS c) override { if (!c) return E_POINTER; c->dwFlags = DIDC_ATTACHED; c->dwDevType = DI8DEVTYPE_MOUSE; c->dwAxes = 3; c->dwButtons = 5; c->dwPOVs = 0; return DI_OK; }
    STDMETHODIMP EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKW, LPVOID, DWORD) override { return DI_OK; }
    STDMETHODIMP GetProperty(REFGUID, LPDIPROPHEADER) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP SetProperty(REFGUID, LPCDIPROPHEADER) override { return DI_OK; }
    STDMETHODIMP Acquire() override { return InFront() ? DI_OK : DIERR_OTHERAPPHASPRIO; }
    STDMETHODIMP Unacquire() override { open = false; return DI_OK; }
    STDMETHODIMP GetDeviceState(DWORD n, LPVOID p) override { if (p) memset(p, 0, n); return DI_OK; }
    STDMETHODIMP GetDeviceData(DWORD size, LPDIDEVICEOBJECTDATA out, LPDWORD n, DWORD) override {
        if (!n || size < sizeof *out) return E_INVALIDARG;
        if (!InFront()) { *n = 0; return DIERR_NOTACQUIRED; }
        if (!out) { Clear(); open = false; *n = 0; return DI_OK; }
        if (!open) {
            double now = ub::Now(); if (now - readAt > 0.5) Clear();                        // a loading screen, not a slow frame
            readAt = now; open = true;
            x = InterlockedExchange(&g_x, 0); y = InterlockedExchange(&g_y, 0);
            rest += InterlockedExchange(&g_wheel, 0); notches = rest / WHEEL_DELTA; rest -= notches * WHEEL_DELTA;
            if (ub::Shared().mouseTaken) ub::Shared().mouseTaken(x);
        }
        DWORD room = *n, k = 0; BYTE* p = (BYTE*)out;
        auto put = [&](DWORD ofs, LONG v) { auto* e = (LPDIDEVICEOBJECTDATA)(p + size * k++); e->dwOfs = ofs; e->dwData = (DWORD)v; e->dwTimeStamp = GetTickCount(); e->dwSequence = ++seq; e->uAppData = 0; };
        if (k < room && x) { put(DIMOFS_X, x); x = 0; }
        if (k < room && y) { put(DIMOFS_Y, y); y = 0; }
        while (k < room && notches) { LONG s = notches > 0 ? 1 : -1; put(DIMOFS_Z, s * WHEEL_DELTA); notches -= s; }
        if (!k) open = false;
        *n = k; return DI_OK;
    }
    STDMETHODIMP SetDataFormat(LPCDIDATAFORMAT) override { return DI_OK; }
    STDMETHODIMP SetEventNotification(HANDLE) override { return DI_OK; }
    STDMETHODIMP SetCooperativeLevel(HWND, DWORD) override { return DI_OK; }
    STDMETHODIMP GetObjectInfo(LPDIDEVICEOBJECTINSTANCEW, DWORD, DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP GetDeviceInfo(LPDIDEVICEINSTANCEW) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP RunControlPanel(HWND, DWORD) override { return DI_OK; }
    STDMETHODIMP Initialize(HINSTANCE, DWORD, REFGUID) override { return DI_OK; }
    STDMETHODIMP CreateEffect(REFGUID, LPCDIEFFECT, LPDIRECTINPUTEFFECT*, LPUNKNOWN) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP EnumEffects(LPDIENUMEFFECTSCALLBACKW, LPVOID, DWORD) override { return DI_OK; }
    STDMETHODIMP GetEffectInfo(LPDIEFFECTINFOW, REFGUID) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP GetForceFeedbackState(LPDWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP SendForceFeedbackCommand(DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD) override { return DI_OK; }
    STDMETHODIMP Escape(LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP Poll() override { return InFront() ? DI_OK : DIERR_INPUTLOST; }
    STDMETHODIMP SendDeviceData(DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD, DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP EnumEffectsInFile(LPCWSTR, LPDIENUMEFFECTSINFILECALLBACK, LPVOID, DWORD) override { return DI_OK; }
    STDMETHODIMP WriteEffectToFile(LPCWSTR, DWORD, LPDIFILEEFFECT, DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP BuildActionMap(LPDIACTIONFORMATW, LPCWSTR, DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP SetActionMap(LPDIACTIONFORMATW, LPCWSTR, DWORD) override { return DIERR_UNSUPPORTED; }
    STDMETHODIMP GetImageInfo(LPDIDEVICEIMAGEINFOHEADERW) override { return DIERR_UNSUPPORTED; }
} g_mouse;

using Create_t = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(void*, REFGUID, void**, LPUNKNOWN);
Create_t oCreate; CreateDevice_t oCreateDevice; void* g_game;
HRESULT STDMETHODCALLTYPE CreateDevice(void* self, REFGUID id, void** out, LPUNKNOWN outer) {
    if (self == g_game && out && IsEqualGUID(id, kSysMouse)) {
        volatile LONG state = 0;
        if (HANDLE t = CreateThread(nullptr, 0, Reader, (void*)&state, 0, nullptr)) { CloseHandle(t); while (!state) Sleep(0); }
        if (state == 1) { ub::Log("mouse: raw input"); *out = &g_mouse; return DI_OK; }
        ub::Log("SKIP raw mouse input: Windows refused (%lu)", GetLastError());
    }
    return oCreateDevice(self, id, out, outer);
}
HRESULT WINAPI Create(HINSTANCE inst, DWORD version, REFIID iid, LPVOID* out, LPUNKNOWN outer) {
    HRESULT r = oCreate(inst, version, iid, out, outer);
    if (SUCCEEDED(r) && out && *out && !oCreateDevice) { g_game = *out; ub::HookSlot(*(uintptr_t*)*out, 12, 0, (void*)CreateDevice, (void**)&oCreateDevice, "mouse device"); }
    return r;
}

bool Early() { return !ub::CfgBool("Input", "RawMouse", true) || ub::HookImport("DINPUT8.dll", "DirectInput8Create", (void*)Create, (void**)&oCreate); }
} // namespace
UB_MODULE(mouse, "Mouse", Early, nullptr, nullptr, nullptr);
