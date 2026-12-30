// Direct Wooting analog movement over vendor HID (usage pages FF53 / FF54), read-only overlapped I/O.
// Never opens FF55, never writes to the device, and never stores or logs pressed keys.
#include "../core/script.h"
#include "analog_keys.h"
#include "input_power.h"
#include <dbt.h>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {

using namespace ub::analog_keys;
using ub::At;
using ub::Global;
using FName = ub::viewport::FName;

using PHIDP_PREPARSED_DATA = struct _HIDP_PREPARSED_DATA*;
struct HIDP_CAPS {
    USHORT Usage;
    USHORT UsagePage;
    USHORT InputReportByteLength;
    USHORT OutputReportByteLength;
    USHORT FeatureReportByteLength;
    USHORT Reserved[17];
    USHORT NumberLinkCollectionNodes;
    USHORT NumberInputButtonCaps;
    USHORT NumberInputValueCaps;
    USHORT NumberInputDataIndices;
    USHORT NumberOutputButtonCaps;
    USHORT NumberOutputValueCaps;
    USHORT NumberOutputDataIndices;
    USHORT NumberFeatureButtonCaps;
    USHORT NumberFeatureValueCaps;
    USHORT NumberFeatureDataIndices;
};
constexpr LONG kHidpStatusSuccess = 0x00110000L;
constexpr GUID kGuidDevInterfaceHid = { 0x4D1E55B2, 0xF16F, 0x11CF, { 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30 } };

using HidD_GetPreparsedData_t = BOOLEAN(WINAPI*)(HANDLE, PHIDP_PREPARSED_DATA*);
using HidD_FreePreparsedData_t = BOOLEAN(WINAPI*)(PHIDP_PREPARSED_DATA);
using HidP_GetCaps_t = LONG(WINAPI*)(PHIDP_PREPARSED_DATA, HIDP_CAPS*);

struct HidApi {
    HMODULE mod{};
    HidD_GetPreparsedData_t getPreparsed{};
    HidD_FreePreparsedData_t freePreparsed{};
    HidP_GetCaps_t getCaps{};

    bool Load() {
        if (getPreparsed && freePreparsed && getCaps) return true;
        mod = LoadLibraryW(L"hid.dll");
        if (!mod) return false;
        getPreparsed = reinterpret_cast<HidD_GetPreparsedData_t>(GetProcAddress(mod, "HidD_GetPreparsedData"));
        freePreparsed = reinterpret_cast<HidD_FreePreparsedData_t>(GetProcAddress(mod, "HidD_FreePreparsedData"));
        getCaps = reinterpret_cast<HidP_GetCaps_t>(GetProcAddress(mod, "HidP_GetCaps"));
        return getPreparsed && freePreparsed && getCaps;
    }
} g_hid;

uint16_t g_kbVid[16]{};
int g_kbVids = 0;

SRWLOCK g_boundLock = SRWLOCK_INIT;
BoundUsages g_bound{};

// Four 16-bit raw depths (0..1023) packed into one 64-bit word: dir[0] in bits 0..15, ..., dir[3] in bits 48..63.
// Stored even when unfocused so steady-held keys or releases during Alt-Tab reflect true hardware travel.
std::atomic<uint64_t> g_packedRawDepths{ 0 };
std::atomic<uint8_t> g_digitalFallbackMask{ 0 }; // bit d = digital fallback active (>30 ms without analog depth)
std::atomic<bool> g_deviceActive{ false };
std::atomic<bool> g_stockKeys{ false };
std::atomic<uint32_t> g_connectSeq{ 0 };         // incremented on each HID connect
std::atomic<bool> g_hidListChanged{ false };     // set on WM_DEVICECHANGE / WM_POWERBROADCAST for xinput.cpp & sony.h
std::atomic<bool> g_suspendCleared{ false };     // set on PBT_APMSUSPEND / disconnect so game thread clears held state
std::atomic<bool> g_overlayWasOpen{ false };     // set while blockInput is active so held keys work at once when it closes

// Test hooks (zero cost in production).
std::atomic<bool> g_focusOverrideKnown{ false };
std::atomic<bool> g_focusOverrideValue{ true };
bool (*g_testKeyPhysicallyDown)(uint8_t vk) = nullptr;
unsigned g_fullBindingPasses = 0;
unsigned g_nameTableScans = 0;

HANDLE g_stopEvent = nullptr;
HANDLE g_wakeEvent = nullptr;
HANDLE g_thread = nullptr;

inline uint64_t PackDepths(const Depths& d) {
    uint64_t w = 0;
    for (int i = 0; i < DirCount; ++i) {
        const long q = std::lround(std::clamp(d.dir[i], 0.0f, 1.0f) * 1023.0f);
        w |= uint64_t(uint16_t(std::clamp(q, 0L, 1023L))) << (i * 16);
    }
    return w;
}

inline Depths UnpackDepths(uint64_t w) {
    Depths d{};
    for (int i = 0; i < DirCount; ++i) {
        const uint16_t q = static_cast<uint16_t>((w >> (i * 16)) & 0xFFFFu);
        d.dir[i] = static_cast<float>(q) / 1023.0f;
    }
    return d;
}

bool WindowFocusedAndOpen() {
    if (g_focusOverrideKnown.load(std::memory_order_relaxed))
        return g_focusOverrideValue.load(std::memory_order_relaxed);
    if (Global<int>(0x2020780)) return false; // GIsRequestingExit
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    static std::atomic<HWND> s_lastFg{ nullptr };
    static std::atomic<bool> s_lastMine{ false };
    if (fg != s_lastFg.load(std::memory_order_relaxed)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        const bool mine = pid == GetCurrentProcessId();
        s_lastMine.store(mine, std::memory_order_relaxed);
        s_lastFg.store(fg, std::memory_order_relaxed);
        if (!mine) return false;
    } else if (!s_lastMine.load(std::memory_order_relaxed)) {
        return false;
    }
    return IsWindowVisible(fg) && !IsIconic(fg);
}

bool IsVkPhysicallyDown(uint8_t vk) {
    if (!vk) return false;
    if (g_testKeyPhysicallyDown) return g_testKeyPhysicallyDown(vk);
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// Service queried by xinput.cpp in Poll and GameGetState.
bool QueryAnalogStick(short* outLx, short* outLy) {
    if (!g_deviceActive.load(std::memory_order_acquire) || g_stockKeys.load(std::memory_order_relaxed)) {
        if (outLx) *outLx = 0;
        if (outLy) *outLy = 0;
        return false;
    }
    if (ub::Shared().blockInput || !WindowFocusedAndOpen()) {
        if (ub::Shared().blockInput) g_overlayWasOpen.store(true, std::memory_order_relaxed);
        if (!WindowFocusedAndOpen()) g_packedRawDepths.store(0, std::memory_order_relaxed);
        if (outLx) *outLx = 0;
        if (outLy) *outLy = 0;
        return true;
    }
    const Depths depths = UnpackDepths(g_packedRawDepths.load(std::memory_order_relaxed));
    const uint8_t fbMask = g_digitalFallbackMask.load(std::memory_order_relaxed);
    const bool fb[DirCount] = {
        (fbMask & (1u << 0)) != 0,
        (fbMask & (1u << 1)) != 0,
        (fbMask & (1u << 2)) != 0,
        (fbMask & (1u << 3)) != 0,
    };
    const Vec2 vec = MakeCombinedVector(depths, fb);
    const StickShorts stick = EncodeVectorForStick(vec);
    if (outLx) *outLx = stick.lx;
    if (outLy) *outLy = stick.ly;
    return true;
}

void NotifyDevicesChanged() {
    if (g_wakeEvent) SetEvent(g_wakeEvent);
}

bool TakeHidListChanged() {
    return g_hidListChanged.exchange(false, std::memory_order_acq_rel);
}

struct Candidate {
    std::wstring path;
    int protocol{};
};

Candidate FindBestCandidate() {
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || n == 0) return {};
    std::vector<RAWINPUTDEVICELIST> list(n + 8);
    UINT count = static_cast<UINT>(list.size());
    for (int attempt = 0; attempt < 3; ++attempt) {
        count = static_cast<UINT>(list.size());
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (got != static_cast<UINT>(-1)) {
            count = got;
            break;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || count == 0) return {};
        list.resize(count + 8);
    }

    Candidate best{};
    for (UINT i = 0; i < count; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT infoSize = sizeof(info);
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &infoSize) == static_cast<UINT>(-1)) continue;
        if (info.dwType != RIM_TYPEHID) continue;
        if (info.hid.dwVendorId > 0xFFFF || info.hid.dwProductId > 0xFFFF) continue;

        const uint16_t vid = static_cast<uint16_t>(info.hid.dwVendorId);
        if (!IsAllowedAnalogVendor(vid, g_kbVid, g_kbVids)) continue;

        const int proto = ProtocolForUsagePage(info.hid.usUsagePage);
        if (proto <= best.protocol) continue;

        UINT chars = 0;
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, nullptr, &chars) == static_cast<UINT>(-1) ||
            chars == 0 || chars > 4096) continue;
        std::wstring path(chars + 1, L'\0');
        UINT gotChars = static_cast<UINT>(path.size());
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, path.data(), &gotChars) == static_cast<UINT>(-1)) continue;
        path.resize(wcsnlen(path.c_str(), path.size()));
        if (path.empty()) continue;

        best = { std::move(path), proto };
        if (best.protocol == 2) break;
    }
    return best;
}

struct OpenDevice {
    HANDLE handle = INVALID_HANDLE_VALUE;
    int protocol = 0;
    USHORT reportLen = 0;

    void Close() {
        if (handle != INVALID_HANDLE_VALUE) {
            CancelIo(handle);
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
        protocol = 0;
        reportLen = 0;
    }
};

bool TryOpenCandidate(const Candidate& cand, OpenDevice& dev, DWORD& outErr) {
    dev.Close();
    outErr = 0;
    if (!cand.protocol || cand.path.empty()) return false;
    if (!g_hid.Load()) {
        outErr = GetLastError();
        return false;
    }

    HANDLE h = CreateFileW(cand.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        outErr = GetLastError();
        return false;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    HIDP_CAPS caps{};
    const bool capsOk = g_hid.getPreparsed(h, &preparsed) && preparsed &&
                        g_hid.getCaps(preparsed, &caps) == kHidpStatusSuccess;
    if (preparsed) g_hid.freePreparsed(preparsed);

    if (!capsOk) {
        outErr = GetLastError();
        if (!outErr) outErr = ERROR_INVALID_DATA;
        CloseHandle(h);
        return false;
    }

    const int proto = ProtocolForUsagePage(caps.UsagePage);
    const size_t minBytes = (proto == 2 ? kPayloadBytesV2 : kPayloadBytesV1) + 1;
    if (proto == 0 || caps.UsagePage == kUsagePageConfig ||
        caps.InputReportByteLength < minBytes || caps.InputReportByteLength > 512) {
        outErr = ERROR_BAD_LENGTH;
        CloseHandle(h);
        return false;
    }

    dev.handle = h;
    dev.protocol = proto;
    dev.reportLen = caps.InputReportByteLength;
    return true;
}

void PublishRest(bool active) {
    g_packedRawDepths.store(0, std::memory_order_relaxed);
    if (!active) {
        g_digitalFallbackMask.store(0, std::memory_order_relaxed);
        g_suspendCleared.store(true, std::memory_order_release);
    } else {
        g_connectSeq.fetch_add(1, std::memory_order_acq_rel);
    }
    g_deviceActive.store(active, std::memory_order_release);
}

void OnPowerSuspend() {
    g_packedRawDepths.store(0, std::memory_order_relaxed);
    g_digitalFallbackMask.store(0, std::memory_order_relaxed);
    g_suspendCleared.store(true, std::memory_order_release);
}

void ProcessReportBytes(int protocol, const uint8_t* buf, size_t len) {
    BoundUsages bound;
    AcquireSRWLockShared(&g_boundLock);
    bound = g_bound;
    ReleaseSRWLockShared(&g_boundLock);

    Depths depths{};
    if (!DecodeReport(protocol, buf, len, bound, depths)) return;
    if (!WindowFocusedAndOpen()) {
        g_packedRawDepths.store(0, std::memory_order_relaxed);
        return;
    }
    g_packedRawDepths.store(PackDepths(depths), std::memory_order_relaxed);
}

ub::InputPower power;
LRESULT CALLBACK NotifyWndProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    if (msg == WM_DEVICECHANGE) {
        g_hidListChanged.store(true, std::memory_order_release);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
    } else if (msg == WM_POWERBROADCAST) {
        power.Message(a);
        if (a == PBT_APMSUSPEND) OnPowerSuspend();
        g_hidListChanged.store(true, std::memory_order_release);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
    }
    return DefWindowProcW(w, msg, a, b);
}

DWORD WINAPI ReaderThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = NotifyWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"UbAnalogKeysNotify";
    RegisterClassExW(&wc);
    HWND notifyWnd = CreateWindowExW(0, wc.lpszClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    power.Register(notifyWnd);
    HDEVNOTIFY devNotify = nullptr;
    if (notifyWnd) {
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        filter.dbcc_classguid = kGuidDevInterfaceHid;
        devNotify = RegisterDeviceNotificationW(notifyWnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    }

    HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    OpenDevice dev{};
    OVERLAPPED ov{};
    uint8_t reportBuf[512]{};
    bool ioPending = false;
    bool loggedFail = false;
    ReconnectPolicy retry{};
    ULONGLONG retryDeadlineTick = 0;

    auto drainMessages = [&]() {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    auto disconnect = [&]() {
        if (ioPending && dev.handle != INVALID_HANDLE_VALUE) {
            CancelIo(dev.handle);
            DWORD dummy = 0;
            GetOverlappedResult(dev.handle, &ov, &dummy, TRUE);
        }
        ioPending = false;
        if (ioEvent) ResetEvent(ioEvent);
        const bool wasOpen = dev.handle != INVALID_HANDLE_VALUE;
        dev.Close();
        SecureZeroMemory(reportBuf, sizeof(reportBuf));
        PublishRest(false);
        if (wasOpen) g_hidListChanged.store(true, std::memory_order_release);
    };

    auto armRetryDeadline = [&]() {
        if (retry.WaitTimeoutMs(dev.handle != INVALID_HANDLE_VALUE, power.suspended) != INFINITE)
            retryDeadlineTick = GetTickCount64() + ReconnectPolicy::kRetryIntervalMs;
        else
            retryDeadlineTick = 0;
    };

    while (ioEvent) {
        if (WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) break;

        drainMessages(); // Sent broadcasts can go straight to WndProc, without a queued MSG.
        if (power.TakeSuspend()) {
            disconnect();
            retry.OnDeviceNotification(false, true);
            retryDeadlineTick = 0;
        }
        if (WaitForSingleObject(g_wakeEvent, 0) == WAIT_OBJECT_0) {
            retry.OnDeviceNotification(dev.handle != INVALID_HANDLE_VALUE, power.suspended);
            retryDeadlineTick = 0;
        }

        bool wasRetry = false;
        if (retry.TakeScan(dev.handle != INVALID_HANDLE_VALUE, power.suspended, wasRetry)) {
            retryDeadlineTick = 0;
            bool opened = false;
            const Candidate cand = FindBestCandidate();
            if (cand.protocol) {
                DWORD err = 0;
                if (TryOpenCandidate(cand, dev, err)) {
                    opened = true;
                    loggedFail = false;
                    retry.OnOpenSucceeded(wasRetry);
                    PublishRest(true);
                    g_hidListChanged.store(true, std::memory_order_release);
                    ub::Log("Wooting: analog keys, protocol %d", dev.protocol);
                } else if (!loggedFail) {
                    loggedFail = true;
                    ub::Log("Wooting: analog keys unavailable (%lu)", err);
                }
            } else {
                loggedFail = false;
            }
            if (!opened) {
                retry.OnOpenFailed(wasRetry);
                armRetryDeadline();
            }
        }

        while (dev.handle != INVALID_HANDLE_VALUE && !ioPending) {
            if (WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) break;
            SecureZeroMemory(reportBuf, dev.reportLen);
            ov = {};
            ov.hEvent = ioEvent;
            ResetEvent(ioEvent);
            DWORD got = 0;
            if (ReadFile(dev.handle, reportBuf, dev.reportLen, &got, &ov)) {
                retry.OnReadSucceeded();
                if (got >= 1) ProcessReportBytes(dev.protocol, reportBuf, got);
                SecureZeroMemory(reportBuf, dev.reportLen);
                continue;
            }
            const DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                ioPending = true;
                break;
            }
            disconnect();
            retry.OnReadFailed();
            armRetryDeadline();
            break;
        }

        DWORD waitMs = retry.WaitTimeoutMs(dev.handle != INVALID_HANDLE_VALUE, power.suspended);
        if (waitMs != INFINITE && waitMs != 0 && retryDeadlineTick != 0) {
            const ULONGLONG nowTick = GetTickCount64();
            waitMs = (nowTick >= retryDeadlineTick) ? 0 : static_cast<DWORD>(retryDeadlineTick - nowTick);
        }

        HANDLE waits[3] = { g_stopEvent, g_wakeEvent, ioEvent };
        const DWORD nWaits = ioPending ? 3 : 2;
        const DWORD w = MsgWaitForMultipleObjects(nWaits, waits, FALSE, waitMs, QS_ALLINPUT);
        if (w == WAIT_OBJECT_0) {
            break;
        } else if (w == WAIT_OBJECT_0 + 1) {
            retry.OnDeviceNotification(dev.handle != INVALID_HANDLE_VALUE, power.suspended);
            retryDeadlineTick = 0;
        } else if (ioPending && w == WAIT_OBJECT_0 + 2) {
            ioPending = false;
            DWORD got = 0;
            if (GetOverlappedResult(dev.handle, &ov, &got, FALSE)) {
                retry.OnReadSucceeded();
                if (got >= 1) ProcessReportBytes(dev.protocol, reportBuf, got);
                SecureZeroMemory(reportBuf, dev.reportLen);
            } else {
                disconnect();
                retry.OnReadFailed();
                armRetryDeadline();
            }
        } else if (w == WAIT_OBJECT_0 + nWaits) {
            drainMessages();
        } else if (w == WAIT_TIMEOUT) {
            retryDeadlineTick = 0;
            retry.OnRetryTimeout(dev.handle != INVALID_HANDLE_VALUE, power.suspended);
        } else {
            break;
        }
    }

    disconnect();
    if (ioEvent) CloseHandle(ioEvent);
    power.Unregister();
    if (devNotify) UnregisterDeviceNotification(devNotify);
    if (notifyWnd) DestroyWindow(notifyWnd);
    return 0;
}

// ---- Game-thread movement binding resolution, 30 ms digital fallback, and lost-release recovery

template <class T>
struct TArray {
    T* data;
    int n, max;
    bool Valid(int limit) const { return n >= 0 && n <= max && n <= limit && (!n || data); }
};
struct FString {
    const wchar_t* data;
    int n, max;
    bool Valid() const { return data && n > 1 && n <= max && n <= 1024 && data[n - 1] == L'\0'; }
};
struct KeyBind {
    FName key;
    FString command;
    unsigned modifiers;
};

void* g_pcClass = nullptr;
void* g_inputClass = nullptr;
bool g_layoutOk = false;

// Looked up ONCE against GNames because Unreal key FName indices never change.
bool g_vkNamesResolved = false;
int g_vkToNameIdx[256]{};

struct ManagedKey {
    int nameIdx{};
    Dir dir{};
    uint8_t vks[4]{};
    int vkCount{};
    bool digitalDown{};
};

ManagedKey g_managed[32]{};
int g_managedCount = 0;

// Per-direction 30 ms digital fallback tracking (game thread only).
double g_dirNoAnalogSince[DirCount]{}; // > 0 while a managed digital key is down and analog depth == 0
double g_unplugReleaseUntil = 0.0;     // 100 ms post-unplug guard to release held keys without WM_KEYUP
bool g_wasActiveOnGameThread = false;
bool g_wasFocusedOnGameThread = true;

// Cached change-detection state for bindings & layout (no timer!).
void* g_lastInput = nullptr;
void* g_lastBindData = nullptr;
int g_lastBindCount = -1;
uint32_t g_lastBindHash = 0;
uint32_t g_lastConnectSeq = 0;
HKL g_cachedHkl = nullptr;
bool g_cachedNumLock = false;
HKL g_lastHkl = nullptr;
bool g_lastNumLock = false;
bool g_bindingsValid = false;

uint8_t HidUsageToVk(uint8_t usage, HKL layout, bool numLock) {
    if (usage >= 0x59 && usage <= 0x61) {
        if (numLock) return static_cast<uint8_t>(VK_NUMPAD1 + (usage - 0x59));
    } else if (usage == 0x62) {
        if (numLock) return VK_NUMPAD0;
    } else if (usage == 0x63) {
        if (numLock) return VK_DECIMAL;
    } else if (usage == 0x48) {
        return VK_PAUSE;
    } else if (usage == 0x53) {
        return VK_NUMLOCK;
    }

    const uint16_t sc = HidUsageToScanCode(usage);
    if (!sc) return 0;
    const UINT vk = MapVirtualKeyExW(sc, MAPVK_VSC_TO_VK_EX, layout);
    if (vk > 0 && vk <= 0xFF) return static_cast<uint8_t>(vk);

    switch (sc) {
    case 0xE048: return VK_UP;
    case 0xE050: return VK_DOWN;
    case 0xE04B: return VK_LEFT;
    case 0xE04D: return VK_RIGHT;
    case 0xE047: return VK_HOME;
    case 0xE04F: return VK_END;
    case 0xE049: return VK_PRIOR;
    case 0xE051: return VK_NEXT;
    case 0xE052: return VK_INSERT;
    case 0xE053: return VK_DELETE;
    case 0xE01D: return VK_RCONTROL;
    case 0xE038: return VK_RMENU;
    case 0xE035: return VK_DIVIDE;
    case 0xE01C: return VK_RETURN;
    default: return 0;
    }
}

const wchar_t* NameText(int index) {
    if (index <= 0 || index >= Global<int>(0x204E7DC)) return nullptr;
    char** table = Global<char**>(0x204E7D8);
    if (!table || !table[index]) return nullptr;
    return reinterpret_cast<const wchar_t*>(table[index] + 0x10);
}

// Single pass over GNames once per session to cache FName indices for all ~103 keyboard VKs.
bool EnsureVkNamesResolved() {
    if (g_vkNamesResolved) return true;
    char** table = Global<char**>(0x204E7D8);
    const int count = Global<int>(0x204E7DC);
    if (!table || count <= 1) return false;

    ++g_nameTableScans;
    std::memset(g_vkToNameIdx, 0, sizeof(g_vkToNameIdx));

    // Group VKs by first case-insensitive character so almost every GNames entry rejects on 1 char load.
    struct Want { uint8_t vk; const wchar_t* name; size_t len; };
    Want buckets[32][16]{};
    int bucketLen[32]{};
    for (int vk = 1; vk < 256; ++vk) {
        const wchar_t* uname = VkToUnrealKeyName(static_cast<uint8_t>(vk));
        if (!uname || !*uname) continue;
        const unsigned b = unsigned(towlower(uname[0])) & 31u;
        if (bucketLen[b] < 16) {
            buckets[b][bucketLen[b]++] = { static_cast<uint8_t>(vk), uname, wcslen(uname) };
        }
    }

    int remaining = 0;
    for (int b = 0; b < 32; ++b) remaining += bucketLen[b];

    for (int i = 1; i < count && remaining > 0; ++i) {
        if (!table[i]) continue;
        const wchar_t* entry = reinterpret_cast<const wchar_t*>(table[i] + 0x10);
        const wchar_t c0 = entry[0];
        if (!c0) continue;
        const unsigned b = unsigned(towlower(c0)) & 31u;
        const int bn = bucketLen[b];
        for (int k = 0; k < bn; ++k) {
            const Want& w = buckets[b][k];
            if (!g_vkToNameIdx[w.vk] && !_wcsicmp(entry, w.name)) {
                g_vkToNameIdx[w.vk] = i;
                --remaining;
                break;
            }
        }
    }

    g_vkNamesResolved = true;
    return true;
}

uint32_t HashBindings(const TArray<KeyBind>& binds) {
    uint32_t h = 2166136261u;
    const KeyBind* d = binds.data;
    const int n = binds.n;
    for (int i = 0; i < n; ++i) {
        const uint32_t k = uint32_t(d[i].key.index) ^ ((d[i].modifiers & 7u) << 28);
        const uint32_t c = uint32_t(uintptr_t(d[i].command.data));
        h = ((h << 5) | (h >> 27)) ^ (k * 0x9E3779B1u) ^ c;
    }
    return h;
}

bool IsGamepadKeyName(const wchar_t* name) {
    return name && (!_wcsnicmp(name, L"XboxTypeS_", 10) || !_wcsnicmp(name, L"Gamepad_", 8) || !_wcsnicmp(name, L"SIXAXIS_", 8));
}

int ClassifyDirectMoveToken(const wchar_t* token, size_t len) {
    auto eq = [&](const wchar_t* lit) { return len == wcslen(lit) && !_wcsnicmp(token, lit, len); };
    if (eq(L"GBA_MoveForward") || eq(L"MoveForward")) return Forward;
    if (eq(L"GBA_MoveBackward") || eq(L"MoveBackward")) return Backward;
    if (eq(L"GBA_StrafeLeft") || eq(L"StrafeLeft")) return Left;
    if (eq(L"GBA_StrafeRight") || eq(L"StrafeRight")) return Right;

    if (len > 10 && !_wcsnicmp(token, L"Axis ", 5)) {
        std::wstring sub(token, len);
        if (wcsstr(sub.c_str(), L"DeadZone=") || wcsstr(sub.c_str(), L"deadzone=")) return -1;
        const wchar_t* sp = wcsstr(sub.c_str(), L"Speed=");
        if (!sp) sp = wcsstr(sub.c_str(), L"speed=");
        const double speed = sp ? _wtof(sp + 6) : 1.0;
        if (wcsstr(sub.c_str(), L"aBaseY")) return speed < 0.0 ? Backward : Forward;
        if (wcsstr(sub.c_str(), L"aStrafe")) return speed < 0.0 ? Left : Right;
    }
    return -1;
}

int ClassifyCommand(const TArray<KeyBind>& binds, const wchar_t* cmd, int depth = 0) {
    if (!cmd || depth > 2) return -1;
    int foundDir = -1;
    const wchar_t* p = cmd;
    while (*p) {
        while (*p == L' ' || *p == L'\t' || *p == L'|') ++p;
        if (!*p) break;
        const wchar_t* end = p;
        while (*end && *end != L'|') ++end;
        size_t len = static_cast<size_t>(end - p);
        while (len > 0 && (p[len - 1] == L' ' || p[len - 1] == L'\t')) --len;
        if (len > 0) {
            // Do not claim bindings that include OnRelease or Button clauses beside movement.
            if (!_wcsnicmp(p, L"OnRelease", 9) && (len == 9 || p[9] == L' ' || p[9] == L'\t')) return -1;
            if (!_wcsnicmp(p, L"Button", 6) && (len == 6 || p[6] == L' ' || p[6] == L'\t')) return -1;
            int tokDir = -1;
            bool matchedAlias = false;
            if (depth < 2) {
                for (int j = binds.n; j--; ) {
                    const auto& b = binds.data[j];
                    if (b.key.number || (b.modifiers & 7) || !b.command.Valid()) continue;
                    const wchar_t* kname = NameText(b.key.index);
                    if (kname && wcslen(kname) == len && !_wcsnicmp(kname, p, len)) {
                        matchedAlias = true;
                        tokDir = ClassifyCommand(binds, b.command.data, depth + 1);
                        break;
                    }
                }
            }
            if (!matchedAlias) tokDir = ClassifyDirectMoveToken(p, len);
            if (tokDir < 0 || (foundDir >= 0 && foundDir != tokDir)) return -1;
            foundDir = tokDir;
        }
        p = end;
    }
    return foundDir;
}

void* CurrentPlayerInput() {
    if (!g_layoutOk) return nullptr;
    void* engine = Global<void*>(0x1FF8B20);
    if (!engine || At<int>(engine, 0x2C0) < 1) return nullptr;
    void** players = At<void**>(engine, 0x2BC);
    void* pc = players && players[0] ? At<void*>(players[0], 0x40) : nullptr;
    if (!pc || !ub::IsA(pc, g_pcClass)) return nullptr;
    void* input = At<void*>(pc, 0x420);
    return (input && ub::IsA(input, g_inputClass)) ? input : nullptr;
}

void SampleKeyboardLayout() {
    g_cachedHkl = GetKeyboardLayout(0);
    g_cachedNumLock = (GetKeyState(VK_NUMLOCK) & 1) != 0;
}

void RefreshBindingsIfChanged(void* input) {
    const auto binds = At<TArray<KeyBind>>(input, 0x6C);
    if (!binds.Valid(4096)) return;
    if (!EnsureVkNamesResolved()) return;

    const uint32_t connSeq = g_connectSeq.load(std::memory_order_acquire);
    if (!g_cachedHkl || connSeq != g_lastConnectSeq) SampleKeyboardLayout();
    const uint32_t hash = HashBindings(binds);

    if (g_bindingsValid &&
        input == g_lastInput &&
        binds.data == g_lastBindData &&
        binds.n == g_lastBindCount &&
        hash == g_lastBindHash &&
        g_cachedHkl == g_lastHkl &&
        g_cachedNumLock == g_lastNumLock &&
        connSeq == g_lastConnectSeq) {
        return;
    }

    g_lastInput = input;
    g_lastBindData = binds.data;
    g_lastBindCount = binds.n;
    g_lastBindHash = hash;
    g_lastHkl = g_cachedHkl;
    g_lastNumLock = g_cachedNumLock;
    g_lastConnectSeq = connSeq;
    g_bindingsValid = true;
    ++g_fullBindingPasses;

    struct NameMapEntry {
        int nameIdx;
        uint8_t usages[4];
        int usageCount;
        uint8_t vks[4];
        int vkCount;
    };
    NameMapEntry known[128]{};
    int knownCount = 0;

    for (int u = 0x04; u <= 0xE7; ++u) {
        if (!IsValidHidKeyboardUsage(static_cast<uint8_t>(u))) continue;
        const uint8_t vk = HidUsageToVk(static_cast<uint8_t>(u), g_cachedHkl, g_cachedNumLock);
        const int idx = g_vkToNameIdx[vk];
        if (!idx) continue;

        int slot = -1;
        for (int k = 0; k < knownCount; ++k) {
            if (known[k].nameIdx == idx) { slot = k; break; }
        }
        if (slot < 0 && knownCount < 128) {
            slot = knownCount++;
            known[slot].nameIdx = idx;
        }
        if (slot >= 0) {
            if (known[slot].usageCount < 4)
                known[slot].usages[known[slot].usageCount++] = static_cast<uint8_t>(u);
            bool hasVk = false;
            for (int v = 0; v < known[slot].vkCount; ++v)
                if (known[slot].vks[v] == vk) { hasVk = true; break; }
            if (!hasVk && known[slot].vkCount < 4)
                known[slot].vks[known[slot].vkCount++] = vk;
        }
    }

    BoundUsages nextBound{};
    ManagedKey nextManaged[32]{};
    int nextManagedCount = 0;

    for (int k = 0; k < knownCount; ++k) {
        const int keyIdx = known[k].nameIdx;
        const wchar_t* keyName = NameText(keyIdx);
        if (IsGamepadKeyName(keyName)) continue;

        int dir = -1;
        for (int j = binds.n; j--; ) {
            const auto& b = binds.data[j];
            if (b.key.index != keyIdx || b.key.number || (b.modifiers & 7)) continue;
            if (b.command.Valid()) dir = ClassifyCommand(binds, b.command.data);
            break;
        }
        if (dir >= 0 && dir < DirCount) {
            for (int m = 0; m < known[k].usageCount; ++m)
                nextBound.Add(static_cast<Dir>(dir), known[k].usages[m]);
            if (nextManagedCount < 32) {
                ManagedKey& mk = nextManaged[nextManagedCount++];
                mk.nameIdx = keyIdx;
                mk.dir = static_cast<Dir>(dir);
                mk.vkCount = known[k].vkCount;
                for (int v = 0; v < mk.vkCount; ++v) mk.vks[v] = known[k].vks[v];
                // Preserve held state if still physically down across a binding/connect refresh.
                for (int i = 0; i < g_managedCount; ++i) {
                    if (g_managed[i].nameIdx == keyIdx && g_managed[i].digitalDown) {
                        for (int v = 0; v < mk.vkCount; ++v)
                            if (IsVkPhysicallyDown(mk.vks[v])) { mk.digitalDown = true; break; }
                    }
                }
            }
        }
    }

    g_managedCount = nextManagedCount;
    for (int i = 0; i < nextManagedCount; ++i) g_managed[i] = nextManaged[i];

    AcquireSRWLockExclusive(&g_boundLock);
    g_bound = nextBound;
    ReleaseSRWLockExclusive(&g_boundLock);
}

ManagedKey* FindManagedKey(int nameIndex) {
    for (int i = 0; i < g_managedCount; ++i)
        if (g_managed[i].nameIdx == nameIndex) return &g_managed[i];
    return nullptr;
}

void StripManagedPressedKeys(void* input) {
    if (!input || !g_managedCount) return;
    auto& down = At<TArray<FName>>(input, 0x84);
    if (!down.Valid(128) || down.n == 0) return;
    int write = 0;
    for (int i = 0; i < down.n; ++i) {
        const FName k = down.data[i];
        if (!k.number && FindManagedKey(k.index)) continue;
        if (write != i) down.data[write] = k;
        ++write;
    }
    down.n = write;
}

void RestoreHeldKeys(void* input) {
    if (!input) return;
    auto& down = At<TArray<FName>>(input, 0x84);
    const bool valid = down.Valid(128);
    for (int i = 0; i < g_managedCount; ++i) {
        ManagedKey& mk = g_managed[i];
        mk.digitalDown = false;
        bool held = false, listed = false;
        for (int v = 0; v < mk.vkCount; ++v) held |= IsVkPhysicallyDown(mk.vks[v]);
        if (!valid || !held) continue;
        for (int j = 0; j < down.n; ++j) listed |= !down.data[j].number && down.data[j].index == mk.nameIdx;
        if (!listed && down.data && down.n < down.max) down.data[down.n++] = { mk.nameIdx, 0 };
    }
}

void ReleaseManagedKeysOnUnplug(void* input) {
    for (int i = 0; i < g_managedCount; ++i) g_managed[i].digitalDown = false;
    StripManagedPressedKeys(input);
}

void ReconcilePhysicalDigitalState() {
    for (int i = 0; i < g_managedCount; ++i) {
        ManagedKey& mk = g_managed[i];
        bool phys = false;
        for (int v = 0; v < mk.vkCount; ++v)
            if (IsVkPhysicallyDown(mk.vks[v])) { phys = true; break; }
        mk.digitalDown = phys;
    }
    for (int d = 0; d < DirCount; ++d) g_dirNoAnalogSince[d] = 0.0;
    g_digitalFallbackMask.store(0, std::memory_order_relaxed);
}

void UpdateDigitalFallbackTimers(double now) {
    bool dirDigital[DirCount]{};
    for (int i = 0; i < g_managedCount; ++i) {
        if (g_managed[i].digitalDown) {
            // Verify physical key state whenever a key claims to be held so a lost WM_KEYUP never sticks.
            bool phys = false;
            for (int v = 0; v < g_managed[i].vkCount; ++v)
                if (IsVkPhysicallyDown(g_managed[i].vks[v])) { phys = true; break; }
            if (!phys) g_managed[i].digitalDown = false;
            else dirDigital[g_managed[i].dir] = true;
        }
    }

    const Depths depths = UnpackDepths(g_packedRawDepths.load(std::memory_order_relaxed));
    uint8_t mask = 0;
    for (int d = 0; d < DirCount; ++d) {
        if (!dirDigital[d] || depths.dir[d] > 0.0f) {
            // Either digital key is up, or analog depth is present (only analog counts when both exist).
            g_dirNoAnalogSince[d] = 0.0;
        } else {
            if (g_dirNoAnalogSince[d] <= 0.0) {
                g_dirNoAnalogSince[d] = now;
            } else if (now - g_dirNoAnalogSince[d] > kDigitalFallbackDelaySec) {
                mask |= static_cast<uint8_t>(1u << d);
            }
        }
    }
    g_digitalFallbackMask.store(mask, std::memory_order_relaxed);
}

using InputKeyFn = int(__fastcall*)(void* self, void* edx, int controllerId, FName key, int ev, float amount, int pad);
InputKeyFn oInputKey = nullptr;

int __fastcall HookInputKey(void* self, void* edx, int controllerId, FName key, int ev, float amount, int pad) {
    const int r = oInputKey(self, edx, controllerId, key, ev, amount, pad);
    if (!pad && !key.number && !g_stockKeys.load(std::memory_order_relaxed)) {
        if (g_deviceActive.load(std::memory_order_acquire)) {
            void* activeInput = CurrentPlayerInput();
            if (self && self == activeInput) {
                // Check keyboard layout on key events so layout/NumLock switches are caught without polling every frame.
                SampleKeyboardLayout();
                RefreshBindingsIfChanged(activeInput);
                if (ManagedKey* mk = FindManagedKey(key.index)) {
                    if (ev == 0) mk->digitalDown = true;       // IE_Pressed
                    else if (ev == 1) mk->digitalDown = false; // IE_Released
                    if (ub::Shared().blockInput) {
                        g_overlayWasOpen.store(true, std::memory_order_relaxed);
                    } else {
                        StripManagedPressedKeys(activeInput);
                        UpdateDigitalFallbackTimers(ub::Now());
                    }
                }
            }
        } else if (g_unplugReleaseUntil > 0.0) {
            void* activeInput = CurrentPlayerInput();
            if (self && self == activeInput) {
                if (ub::Now() < g_unplugReleaseUntil) StripManagedPressedKeys(activeInput);
                else g_unplugReleaseUntil = 0.0;
            }
        }
    }
    return r;
}

void StopReaderThread() {
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 500) != WAIT_OBJECT_0) return;
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
    if (g_wakeEvent) { CloseHandle(g_wakeEvent); g_wakeEvent = nullptr; }
    PublishRest(false);
}

void Pre(float) {
    // Fast idle path: nothing at all on the game thread while no analog keyboard is connected.
    if (!g_deviceActive.load(std::memory_order_relaxed) || g_stockKeys.load(std::memory_order_relaxed)) {
        if (g_wasActiveOnGameThread) {
            g_wasActiveOnGameThread = false;
            g_suspendCleared.store(false, std::memory_order_relaxed);
            g_overlayWasOpen.store(false, std::memory_order_relaxed);
            for (int d = 0; d < DirCount; ++d) g_dirNoAnalogSince[d] = 0.0;
            g_digitalFallbackMask.store(0, std::memory_order_relaxed);
            if (g_deviceActive.load(std::memory_order_acquire)) {
                RestoreHeldKeys(CurrentPlayerInput()); // Original 62 takes over a keyboard that is still there
            } else {
                ReleaseManagedKeysOnUnplug(CurrentPlayerInput());
                g_unplugReleaseUntil = ub::Now() + 0.100;
            }
        } else if (g_unplugReleaseUntil > 0.0) {
            StripManagedPressedKeys(CurrentPlayerInput());
            if (ub::Now() >= g_unplugReleaseUntil) g_unplugReleaseUntil = 0.0;
        }
        if (g_thread && Global<int>(0x2020780)) StopReaderThread();
        return;
    }

    g_unplugReleaseUntil = 0.0;
    if (Global<int>(0x2020780)) {
        StopReaderThread();
        return;
    }

    void* input = CurrentPlayerInput();
    if (!input) return;

    RefreshBindingsIfChanged(input);

    const bool focused = WindowFocusedAndOpen();
    const bool suspended = g_suspendCleared.exchange(false, std::memory_order_acq_rel);
    if (!g_wasActiveOnGameThread || suspended || focused != g_wasFocusedOnGameThread) {
        g_wasActiveOnGameThread = true;
        g_wasFocusedOnGameThread = focused;
        if (focused) {
            ReconcilePhysicalDigitalState();
        } else {
            g_packedRawDepths.store(0, std::memory_order_relaxed);
            for (int i = 0; i < g_managedCount; ++i) g_managed[i].digitalDown = false;
            for (int d = 0; d < DirCount; ++d) g_dirNoAnalogSince[d] = 0.0;
            g_digitalFallbackMask.store(0, std::memory_order_relaxed);
        }
    }

    if (ub::Shared().blockInput) {
        g_overlayWasOpen.store(true, std::memory_order_relaxed);
    } else {
        const bool overlayClosed = g_overlayWasOpen.load(std::memory_order_relaxed);
        if (overlayClosed) {
            g_overlayWasOpen.store(false, std::memory_order_relaxed);
            if (focused) {
                const double now = ub::Now();
                for (int i = 0; i < g_managedCount; ++i) {
                    ManagedKey& mk = g_managed[i];
                    bool phys = false;
                    for (int v = 0; v < mk.vkCount; ++v)
                        if (IsVkPhysicallyDown(mk.vks[v])) { phys = true; break; }
                    mk.digitalDown = phys;
                    if (phys) g_dirNoAnalogSince[mk.dir] = now - (kDigitalFallbackDelaySec + 0.001);
                }
                UpdateDigitalFallbackTimers(now);
            }
        }
        StripManagedPressedKeys(input);
        if (focused && !overlayClosed) {
            bool anyDown = false;
            for (int i = 0; i < g_managedCount; ++i) if (g_managed[i].digitalDown) { anyDown = true; break; }
            if (anyDown || g_digitalFallbackMask.load(std::memory_order_relaxed))
                UpdateDigitalFallbackTimers(ub::Now());
        }
    }
}

bool Early() {
    char v[160]{};
    ub::CfgStr("Input", "AnalogKeyboards", "31E3", v, sizeof v);
    g_kbVids = 0;
    for (char* c = strtok(v, ", "); c && g_kbVids < 16; c = strtok(nullptr, ", ")) {
        const unsigned long parsed = strtoul(c, nullptr, 16);
        if (parsed > 0 && parsed <= 0xFFFF) g_kbVid[g_kbVids++] = static_cast<uint16_t>(parsed);
    }
    bool ok = ub::Offer("AnalogKeys.Read", (void*)QueryAnalogStick) &&
              ub::Offer("AnalogKeys.DevicesChanged", (void*)NotifyDevicesChanged) &&
              ub::Offer("AnalogKeys.TakeListChanged", (void*)TakeHidListChanged);
    if (g_kbVids > 0) {
        if (!ub::HookFn(0xC1BED0, (void*)HookInputKey, (void**)&oInputKey, "\x6A\xFF\x68\x18\xDC\x97\x01", 7, "analog key filter")) {
            ub::Log("SKIP AnalogKeys: UInput::InputKey mismatch");
            return false;
        }
    }
    return ok;
}

void Ready() {
    if (g_kbVids <= 0) return;

    g_pcClass = ub::FindObject("Class", "TdGame.TdPlayerController");
    g_inputClass = ub::FindObject("Class", "TdGame.TdPlayerInput");
    g_layoutOk = g_pcClass && g_inputClass &&
                 ub::FieldOffset(g_pcClass, "PlayerInput") == 0x420 &&
                 ub::FieldOffset(g_inputClass, "Bindings") == 0x6C &&
                 ub::FieldOffset(g_inputClass, "PressedKeys") == 0x84;
    if (!g_layoutOk) {
        ub::Log("SKIP AnalogKeys: unexpected PlayerInput layout");
        return;
    }

    SampleKeyboardLayout();
    BoundUsages seed{};
    for (int u = 0x04; u <= 0xE7; ++u) {
        if (!IsValidHidKeyboardUsage(static_cast<uint8_t>(u))) continue;
        const uint8_t vk = HidUsageToVk(static_cast<uint8_t>(u), g_cachedHkl, g_cachedNumLock);
        if (vk == 'W') seed.Add(Forward, static_cast<uint8_t>(u));
        else if (vk == 'S') seed.Add(Backward, static_cast<uint8_t>(u));
        else if (vk == 'A') seed.Add(Left, static_cast<uint8_t>(u));
        else if (vk == 'D') seed.Add(Right, static_cast<uint8_t>(u));
    }
    AcquireSRWLockExclusive(&g_boundLock);
    g_bound = seed;
    ReleaseSRWLockExclusive(&g_boundLock);

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (g_stopEvent && g_wakeEvent) {
        g_thread = CreateThread(nullptr, 0, ReaderThread, nullptr, 0, nullptr);
    }
    if (!g_thread) {
        ub::Log("Wooting: analog keys unavailable (%lu)", GetLastError());
        StopReaderThread();
    }
}

} // namespace

UB_MODULE(analogKeys, "AnalogKeys", Early, Ready, Pre, nullptr);

namespace ub {
// The next Pre restores any held digital keys using the disconnect path.
// Leave the reader connected so a live switch back needs no device scan.
void AnalogWorldMode(bool fixed) { g_stockKeys.store(fixed, std::memory_order_relaxed); }
}
