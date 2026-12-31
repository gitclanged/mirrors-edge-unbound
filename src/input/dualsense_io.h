// Windows HID discovery (WM_DEVICECHANGE, bounded reconnect), shared read/write handle management,
// sleeping overlapped writer thread (at most one state report every 4 ms, bounded write timeout) that also
// sends the wireless sound, so that one thread owns the handle and the report counters,
// overlapped input reader, external conflict detection (Steam Input / HidHide), and clean goodbye.
// Never pairs, unpairs, or modifies Windows devices or system settings.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbt.h>

#include "dualsense.h"
#include "pad_motion.h"
#include "input_power.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#pragma comment(lib, "user32.lib")

namespace ub::dualsense::io {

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
constexpr DWORD kWriteTimeoutMs = 40;
constexpr DWORD kFreshMs = 250, kLostMs = 5000;
constexpr DWORD kRecentOutputMs = 100;
constexpr size_t kMaxHidReportBytes = 600;

using HidD_GetPreparsedData_t = BOOLEAN(WINAPI*)(HANDLE, PHIDP_PREPARSED_DATA*);
using HidD_FreePreparsedData_t = BOOLEAN(WINAPI*)(PHIDP_PREPARSED_DATA);
using HidP_GetCaps_t = LONG(WINAPI*)(PHIDP_PREPARSED_DATA, HIDP_CAPS*);
using HidD_GetFeature_t = BOOLEAN(WINAPI*)(HANDLE, PVOID, ULONG);

struct HidDll {
    HMODULE mod{};
    HidD_GetPreparsedData_t getPreparsed{};
    HidD_FreePreparsedData_t freePreparsed{};
    HidP_GetCaps_t getCaps{};
    HidD_GetFeature_t getFeature{};

    bool Load() {
        if (getPreparsed && freePreparsed && getCaps) return true;
        mod = LoadLibraryW(L"hid.dll");
        if (!mod) return false;
        getPreparsed = reinterpret_cast<HidD_GetPreparsedData_t>(GetProcAddress(mod, "HidD_GetPreparsedData"));
        freePreparsed = reinterpret_cast<HidD_FreePreparsedData_t>(GetProcAddress(mod, "HidD_FreePreparsedData"));
        getCaps = reinterpret_cast<HidP_GetCaps_t>(GetProcAddress(mod, "HidP_GetCaps"));
        getFeature = reinterpret_cast<HidD_GetFeature_t>(GetProcAddress(mod, "HidD_GetFeature"));
        return getPreparsed && freePreparsed && getCaps;
    }
};

inline double SteadyNowSec() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

inline bool HasSubstringInsensitive(const wchar_t* hay, const wchar_t* needle) {
    if (!hay || !needle || !*needle) return false;
    const size_t nLen = std::wcslen(needle);
    for (size_t i = 0; hay[i]; ++i) {
        if (_wcsnicmp(hay + i, needle, nLen) == 0) return true;
    }
    return false;
}

// Read-only check whether the HidHide upper-filter DOS device symlink is registered on this system.
// Never opens HidHide or alters its configuration.
inline bool IsHidHideDriverPresent() {
    wchar_t target[256]{};
    return QueryDosDeviceW(L"HidHide", target, 256) != 0;
}

struct EnumResult {
    std::wstring path;
    uint16_t vid{};
    uint16_t pid{};
    bool sawSteamVirtualPad{};
    bool sawViGEmVirtualPad{};
};

// One sleeping worker per observed path, never one per possible slot.
constexpr int kMaxPads = 16;
constexpr int kEndSlot = kDirectSlot + kMaxPads;
constexpr bool DirectSlot(int slot) { return slot >= kDirectSlot && slot < kEndSlot; }
struct DeviceId { uint64_t serial{}; unsigned session{}; uint16_t product{}; };
using ReadSlot = bool(*)(int, InputReport&, DeviceId&);

// Raw Input order changes on hotplug. Reserve surviving paths before reusing holes.
using PathList = std::array<EnumResult, kMaxPads>;
inline PathList AssignPaths(const PathList& old, const std::vector<EnumResult>& found) {
    PathList next{};
    auto index = [](const PathList& list, const wchar_t* name) {
        for (int i = 0; i < kMaxPads; ++i)
            if (!_wcsicmp(list[i].path.c_str(), name)) return i;
        return -1;
    };
    for (const auto& item : found) {
        const int i = index(old, item.path.c_str());
        if (i >= 0) next[i] = item;
    }
    for (const auto& item : found) {
        if (index(next, item.path.c_str()) >= 0) continue;
        const int i = index(next, L"");
        if (i < 0) break;
        next[i] = item;
    }
    return next;
}

// The same controller can report over both transports. Feature 09 carries
// its six-byte address. Never log it or infer a match from a failed read.
inline uint64_t Serial(HANDLE device, USHORT size, HidD_GetFeature_t feature) {
    BYTE data[kMaxHidReportBytes]{9};
    if (!feature || size < 7 || size > sizeof(data) || !feature(device, data, size) || data[0] != 9) return 0;
    uint64_t value = 0;
    std::memcpy(&value, data+1, 6);
    return value == 0xffffffffffffULL ? 0 : value;
}

// Enumerates Raw Input HID list once (startup, hotplug and bounded reconnect).
// Filters strictly for HID Usage Page 0x01 with Usage 0x04 (Joystick) or 0x05 (Game Pad)
// and Sony DualSense VID/PIDs (054C:0CE6, 054C:0DF2), ignoring 054C Bluetooth headphones.
inline EnumResult FindDualSenseHid(std::vector<EnumResult>* all = nullptr) {
    EnumResult res{};
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || n == 0) return res;
    std::vector<RAWINPUTDEVICELIST> list(n + 8);
    UINT count = static_cast<UINT>(list.size());
    for (int attempt = 0; attempt < 3; ++attempt) {
        count = static_cast<UINT>(list.size());
        const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (got != static_cast<UINT>(-1)) {
            count = got;
            break;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || count == 0) return res;
        if (attempt == 2) return res;
        list.resize(count + 8);
    }

    for (UINT i = 0; i < count; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT infoSize = sizeof(info);
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &infoSize) == static_cast<UINT>(-1)) continue;
        if (info.dwType != RIM_TYPEHID) continue;
        if (!IsGamepadHidUsage(info.hid.usUsagePage, info.hid.usUsage)) continue;
        if (info.hid.dwVendorId > 0xFFFF || info.hid.dwProductId > 0xFFFF) continue;

        const uint16_t vid = static_cast<uint16_t>(info.hid.dwVendorId);
        const uint16_t pid = static_cast<uint16_t>(info.hid.dwProductId);
        if (vid == 0x28DE) {
            res.sawSteamVirtualPad = true;
            continue;
        }
        if (vid == 0x045E && pid == 0x028E) {
            res.sawViGEmVirtualPad = true;
            continue;
        }
        if (!IsDualSenseProduct(vid, pid)) continue;
        if (!all && !res.path.empty()) continue;

        UINT chars = 0;
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, nullptr, &chars) == static_cast<UINT>(-1) ||
            chars == 0 || chars > 4096) continue;
        std::wstring path(chars + 1, L'\0');
        UINT gotChars = static_cast<UINT>(path.size());
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, path.data(), &gotChars) == static_cast<UINT>(-1)) continue;
        path.resize(wcsnlen(path.c_str(), path.size()));
        if (path.empty()) continue;

        if (all) all->push_back({path, vid, pid});
        if (!res.path.empty()) continue;
        res.path = std::move(path);
        res.vid = vid;
        res.pid = pid;
    }
    return res;
}

inline bool DetectBluetoothTransport(const std::wstring& path, const HIDP_CAPS& caps) {
    if (caps.InputReportByteLength > kUsbInputBytes || caps.OutputReportByteLength > 64) return true;
    if (HasSubstringInsensitive(path.c_str(), L"BTHENUM") ||
        HasSubstringInsensitive(path.c_str(), L"00001124-0000-1000-8000-00805f9b34fb")) {
        return true;
    }
    return false;
}

inline bool ValidPadCaps(const HIDP_CAPS& caps) {
    return IsGamepadHidUsage(caps.UsagePage, caps.Usage) &&
           caps.InputReportByteLength >= kUsbInputBytes &&
           caps.InputReportByteLength <= kMaxHidReportBytes &&
           caps.OutputReportByteLength >= kUsbOutputBytes &&
           caps.OutputReportByteLength <= kMaxHidReportBytes;
}

// Bounded overlapped write helper. Always waits for cancellation if timed out so stack buffers stay safe.
inline bool WriteReportBounded(HANDLE h, HANDLE ovEvent, const uint8_t* data, DWORD len, DWORD timeoutMs, DWORD& outErr) {
    outErr = 0;
    if (!h || h == INVALID_HANDLE_VALUE || !ovEvent || !data || len == 0) {
        outErr = ERROR_INVALID_HANDLE;
        return false;
    }
    OVERLAPPED ov{};
    ov.hEvent = ovEvent;
    ResetEvent(ovEvent);

    DWORD written = 0;
    if (WriteFile(h, data, len, &written, &ov)) {
        if (written == len) return true;
        outErr = ERROR_WRITE_FAULT;
        return false;
    }
    const DWORD err = GetLastError();
    if (err != ERROR_IO_PENDING) {
        outErr = err;
        return false;
    }
    const DWORD w = WaitForSingleObject(ovEvent, timeoutMs);
    if (w == WAIT_OBJECT_0) {
        if (GetOverlappedResult(h, &ov, &written, FALSE)) {
            if (written == len) return true;
            outErr = ERROR_WRITE_FAULT;
            return false;
        }
        outErr = GetLastError();
        return false;
    }
    outErr = (w == WAIT_TIMEOUT) ? ERROR_TIMEOUT : GetLastError();
    CancelIoEx(h, &ov);
    GetOverlappedResult(h, &ov, &written, TRUE);
    return false;
}

// Selects Bluetooth write length: tries HIDP_CAPS.OutputReportByteLength (547) first,
// then permanently falls back to the exact protocol size if Windows/driver rejects the padded buffer once.
template <typename WriteFn>
inline bool WriteBtWithFallback(const uint8_t* buf, size_t paddedLen, size_t exactLen,
                                bool& useExactBtLen, DWORD& outErr, WriteFn&& writeFn) {
    const size_t firstLen = useExactBtLen ? exactLen : paddedLen;
    if (writeFn(buf, static_cast<DWORD>(firstLen), outErr)) return true;
    if (!useExactBtLen && firstLen != exactLen &&
        (outErr == ERROR_INVALID_USER_BUFFER || outErr == ERROR_INVALID_PARAMETER)) {
        useExactBtLen = true;
        return writeFn(buf, static_cast<DWORD>(exactLen), outErr);
    }
    return false;
}

// Writes one state report with automatic Windows OutputReportByteLength -> exact-length fallback.
inline bool SendStatePacket(HANDLE h, HANDLE ovEvent, bool bluetooth, USHORT capsOutLen,
                            bool& useExactBtLen, uint8_t seq, const OutputState& state,
                            DWORD timeoutMs, DWORD& outErr) {
    uint8_t buf[600]{};
    if (!bluetooth) {
        const size_t targetLen = std::clamp<size_t>(capsOutLen ? capsOutLen : kUsbOutputBytes, kUsbOutputBytes, sizeof(buf));
        const size_t built = BuildUsbOutput(state, buf, sizeof(buf), targetLen);
        if (!built) { outErr = ERROR_BAD_LENGTH; return false; }
        return WriteReportBounded(h, ovEvent, buf, static_cast<DWORD>(built), timeoutMs, outErr);
    }

    const size_t paddedLen = std::clamp<size_t>(capsOutLen >= kBtOutputBytes ? capsOutLen : kBtOutputBytes,
                                                kBtOutputBytes, sizeof(buf));
    const size_t built = BuildBtOutput(state, seq, buf, sizeof(buf), paddedLen);
    if (!built) { outErr = ERROR_BAD_LENGTH; return false; }
    return WriteBtWithFallback(buf, paddedLen, kBtOutputBytes, useExactBtLen, outErr,
        [&](const uint8_t* p, DWORD n, DWORD& e) { return WriteReportBounded(h, ovEvent, p, n, timeoutMs, e); });
}

using LogCallback = void(*)(const char* line);

// Bluetooth also needs this request to enable extended input. A cable
// failure only leaves the sensors on their nominal scales.
inline bool RequestBtFeature05(HANDLE h, USHORT capsFeatureLen, HidD_GetFeature_t getFeature,
                               bool& loggedFail, LogCallback log, pad::Calibration* calibration = nullptr,
                               bool bluetooth = true) {
    if (calibration) *calibration = {};
    uint8_t stackBuf[kMaxHidReportBytes]{};
    std::vector<uint8_t> heapBuf;
    const size_t bufLen = std::max<size_t>(capsFeatureLen, kBtFeature05Bytes);
    uint8_t* buf = stackBuf;
    if (bufLen > sizeof(stackBuf)) {
        heapBuf.resize(bufLen, 0);
        buf = heapBuf.data();
    }

    auto request = [&](ULONG size) {
        buf[0] = kBtCalibrationFeatureId;
        if (!getFeature(h, buf, size)) return false;
        if (calibration) calibration->Decode(buf, size);
        return true;
    };
    if (getFeature && capsFeatureLen > 0) {
        if (request(capsFeatureLen)) return true;
        std::memset(buf, 0, bufLen);
    }
    if (!bluetooth) return false;
    if (getFeature && request(ULONG(kBtFeature05Bytes))) return true;

    if (!loggedFail) {
        loggedFail = true;
        if (log) log("DualSense: Bluetooth feature report 0x05 failed");
    }
    return false;
}

// Only definitive removal errors invalidate a connection. Queue pressure and
// timeouts leave the reader alone. Never enqueue a history of old effects.
inline bool Gone(DWORD e) {
    return e == ERROR_DEVICE_NOT_CONNECTED || e == ERROR_NO_SUCH_DEVICE ||
           e == ERROR_INVALID_HANDLE || e == ERROR_DEV_NOT_EXIST || e == ERROR_DEVICE_REMOVED;
}

struct Reconnect {
    int left{};
    double next{};
    void Lost(double now) { left = 3; next = now + 1; }
    bool Due(double now) {
        if (!left || now < next) return false;
        --left;
        next = now + 1;
        return true;
    }
    DWORD Wait(double now) const {
        return left ? DWORD(std::clamp(std::ceil((next - now) * 1000), 0., 1000.)) : INFINITE;
    }
};

inline bool RetryWrite(LifecycleMachine& machine, DWORD error) {
    if (Gone(error)) return false;
    machine.hasPendingState = true; // Poll will send desired again or a newer SetDesired.
    return true;
}

// Single producer. Readers always have a published copy, even if the producer
// is preempted halfway through publishing. Atomic words also cover wraparound
// to a buffer being sampled by a preempted reader.
template<class T>
class Latest {
    static_assert(std::is_trivially_copyable_v<T>);
    static constexpr size_t count = (sizeof(T) + 3) / 4;
    std::atomic<uint32_t> words[2][count]{};
    std::atomic<unsigned> index{};
public:
    void Store(const T& value) {
        uint32_t tmp[count]{};
        std::memcpy(tmp, &value, sizeof value);
        const unsigned n = index.load(std::memory_order_relaxed) + 1;
        for (size_t i = 0; i < count; ++i) words[n & 1][i].store(tmp[i], std::memory_order_release);
        index.store(n, std::memory_order_release);
    }
    T Load() const {
        uint32_t tmp[count];
        unsigned n;
        do {
            n = index.load(std::memory_order_acquire);
            for (size_t i = 0; i < count; ++i) tmp[i] = words[n & 1][i].load(std::memory_order_acquire);
        } while (n != index.load(std::memory_order_acquire));
        T result;
        std::memcpy(&result, tmp, sizeof result);
        return result;
    }
};

#ifndef UB_RELEASE
// Byte-level stand-in. Supplying this transport bypasses all HID discovery,
// feature requests and physical writes, including goodbye.
struct TestDevice {
    bool bluetooth;
    bool (*open)();
    DWORD (*read)(HANDLE stop, uint8_t* packet, DWORD& size);
    DWORD (*write)(const uint8_t* packet, DWORD size);
    USHORT inReportLen{};
};
#endif

struct ControllerOptions {
    LogCallback log{};
    void (*cablePath)(int, const wchar_t*){};
    bool multiple{};
#ifndef UB_RELEASE
    const TestDevice* test{};
#endif
    const std::atomic<unsigned>* motion{};
};

struct SoundStats {
    unsigned sent{}, bytes{}, failed{}, dropped{};
    DWORD error{};
    double slowest{}; // seconds
};

// The reader snapshots output at the last valid input, before a long gap can
// drain the queue or the sound stream can stop. Only the discovery worker logs.
struct InputGap {
    DWORD ms{};
    bool open{}, radio{}, haptics{};
    unsigned waiting{}, failed{}, during{};
};

struct GapSummary {
    DWORD start{}, longest{};
    unsigned count{}, closed{};

    void Add(const InputGap& gap, DWORD now, LogCallback log) {
        if (!count) start = now;
        ++count;
        longest = std::max(longest, gap.ms);
        closed += !gap.open;
        char line[192];
        sprintf_s(line, "DualSense: input gap %lu ms handle=%s radio=%d haptics=%d waiting=%u failed_before=%u failed_during=%u",
                  gap.ms, gap.open ? "open" : "closed", gap.radio, gap.haptics, gap.waiting, gap.failed, gap.during);
        log(line);
    }

    DWORD Wait(DWORD now, LogCallback log) {
        if (!count) return INFINITE;
        if (now - start < 60000) return 60000 - (now - start);
        char line[128];
        sprintf_s(line, "DualSense: input gaps in 60 s count=%u longest=%lu ms closed=%u", count, longest, closed);
        log(line);
        *this = {};
        return INFINITE;
    }
};

class ControllerIo {
public:
    ControllerIo() = default;
    ~ControllerIo() { Close(); }
    ControllerIo(const ControllerIo&) = delete;
    ControllerIo& operator=(const ControllerIo&) = delete;

    // Start and Close are serialized by the owner, never called from DllMain.
    bool Start(const ControllerOptions& opts = {}) {
        if (m_thread) return true;
        m_opts = opts;
        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (m_stopEvent && m_wakeEvent)
            m_thread = CreateThread(nullptr, 0, ThreadEntry, this, 0, nullptr);
        if (!m_thread) Close();
        return m_thread != nullptr;
    }

    void Close() {
        if (m_stopEvent) SetEvent(m_stopEvent);
        if (m_thread) {
            WaitForSingleObject(m_thread, INFINITE); // Feature 05 can take seconds.
            CloseHandle(m_thread);
            m_thread = nullptr;
        }
        for (auto& extra : m_extra) delete extra.exchange(nullptr);
        if (m_stopEvent) { CloseHandle(m_stopEvent); m_stopEvent = nullptr; }
        if (m_wakeEvent) { CloseHandle(m_wakeEvent); m_wakeEvent = nullptr; }
    }

    // Signal-only for exit callbacks. The worker owns every handle until it
    // has drained pending IO. Never take a lock or join under the loader lock.
    void ShutdownAtProcessExit() const {
        if (m_stopEvent) SetEvent(m_stopEvent);
        for (auto& extra : m_extra) if (auto* io = extra.load()) io->ShutdownAtProcessExit();
    }

    ControllerIo* ForSlot(int slot) {
        if (!DirectSlot(slot)) return nullptr;
        return slot == kDirectSlot ? this : m_extra[slot-kDirectSlot-1].load();
    }
    DeviceId Id() const {
        const unsigned session = Session();
        return {m_serial.load(), session, ProductId()};
    }

    bool IsConnected() const { return m_connected.load(); }
    bool IsBluetooth() const { return m_bluetooth.load(); }
    uint16_t ProductId() const { return m_pid.load(); }
    unsigned Session() const { return m_session.load(); }

    void SetState(const OutputState& state, bool park = false, unsigned session = 0) {
        AcquireSRWLockExclusive(&m_lock);
        if (IsConnected() && (!session || session == Session())) {
            m_desired = state;
            m_stateDirty = true;
            m_stateWaiting = true;
            if (park) m_soundCount = 0;
        }
        ReleaseSRWLockExclusive(&m_lock);
        if (m_wakeEvent) SetEvent(m_wakeEvent);
    }

    // False: no wireless pad, or it refused the last reports.
    bool TakesSound() const { return IsConnected() && IsBluetooth() && SteadyNowSec() >= m_soundRetry.load(); }

    // After the producer stops, discard any old voice behind a slow write.
    void DiscardSound() {
        AcquireSRWLockExclusive(&m_lock);
        m_soundCount = 0;
        ReleaseSRWLockExclusive(&m_lock);
    }

    // Called for every radio slot. Only the first carries the route marker.
    void MarkRadio(unsigned line) {
        m_nextRadio = true;
        if (line) m_nextLine = line;
    }

    // Never waits. A full queue drops its oldest block.
    bool QueueSound(const BtSound& sound) {
        AcquireSRWLockExclusive(&m_lock);
        const bool ok = TakesSound();
        const unsigned line = std::exchange(m_nextLine, 0u);
        const bool radio = std::exchange(m_nextRadio, false);
        if (ok) {
            if (m_soundCount == kSoundQueue) {
                if (!m_sound[1].radioLine) m_sound[1].radioLine = m_sound[0].radioLine;
                std::move(m_sound + 1, m_sound + kSoundQueue, m_sound);
                --m_soundCount;
                ++m_soundStats.dropped;
            }
            m_sound[m_soundCount] = sound;
            m_sound[m_soundCount].radio = radio;
            m_sound[m_soundCount++].radioLine = line;
        }
        ReleaseSRWLockExclusive(&m_lock);
#ifndef UB_RELEASE
        if (line && m_opts.log) {
            char detail[160];
            sprintf_s(detail, "radio %u: Opus %02X/%02X headphones=%d queued=%d", line,
                      sound.opus[0], sound.opus[kBtOpusBytes], sound.headphones, ok);
            m_opts.log(detail);
        }
#endif
        if (ok) SetEvent(m_wakeEvent);
        return ok;
    }

    // A late report is an audible gap, so the writer goes first while sound plays.
    void Hurry(bool on) const {
        SetThreadPriority(m_thread, on ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_BELOW_NORMAL);
    }

    SoundStats TakeSoundStats() {
        AcquireSRWLockExclusive(&m_lock);
        const SoundStats stats = std::exchange(m_soundStats, {});
        ReleaseSRWLockExclusive(&m_lock);
        return stats;
    }

    // maxAgeMs: the radio's main-mix silence asks for a pad that answered within 50 ms.
    bool LatestInput(InputReport& out, DWORD maxAgeMs = kFreshMs) const {
        if (!IsConnected()) return false;
        const Sample sample = m_input.Load();
        if (sample.session != Session() || GetTickCount() - sample.when > maxAgeMs) return false;
        out = sample.report;
        return true;
    }

    // A silent slot needs a proven report from this open handle. Never feed
    // the synthetic release back into LatestInput (especially the radio).
    bool GameInput(InputReport& out) const {
        if (!IsConnected()) return false;
        const Sample sample = m_input.Load();
        const DWORD age = GetTickCount() - sample.when;
        if (sample.session != Session() || age >= kLostMs || !IsConnected()) return false;
        if (age <= kFreshMs) out = sample.report;
        else {
            out = {};
            out.silent = true;
            out.bluetooth = sample.report.bluetooth;
            out.buttons[0] = 8; // neutral hat, zero means up
            out.counter = sample.report.counter;
            out.look = sample.report.look;
        }
        return true;
    }

    void NotifyDeviceChange() {
        ++m_notices;
        m_needScan.store(true);
        if (m_wakeEvent) SetEvent(m_wakeEvent);
    }
    unsigned Notices() const { return m_notices.load(std::memory_order_relaxed); }

private:
#ifndef UB_RELEASE
    friend struct TestPads;
#endif
    struct Sample { InputReport report; DWORD when; unsigned session; };

    // One producer per pad. Wake the first worker even if its own pad is
    // absent. Never block the reader on logging, discovery or a slow write.
    struct GapEntry { InputGap gap; std::atomic<bool> ready{}; };
    GapEntry m_gaps[8]{};
    unsigned m_put{}, m_take{};
    ControllerIo* m_root = this;
    std::atomic<bool> m_logPending{};
    void EndGap(InputGap gap, DWORD ms, bool open, unsigned failures) {
        if (!m_opts.log || ms <= kFreshMs) return;
        auto& entry = m_gaps[m_put % std::size(m_gaps)];
        if (entry.ready.load()) return;
        gap.ms = ms;
        gap.open = open;
        gap.during = failures - gap.failed;
        entry.gap = gap;
        entry.ready = true;
        ++m_put;
        m_root->m_logPending = true;
        SetEvent(m_root->m_wakeEvent);
    }
    void DrainGaps(GapSummary& summary, DWORD now) {
        for (int slot = kDirectSlot; slot < kEndSlot; ++slot) {
            auto* pad = ForSlot(slot);
            if (!pad) continue;
            for (;;) {
                auto& entry = pad->m_gaps[pad->m_take % std::size(m_gaps)];
                if (!entry.ready.load()) break;
                const InputGap gap = entry.gap;
                entry.ready = false;
                ++pad->m_take;
                summary.Add(gap, now, m_opts.log);
            }
        }
    }

    static LRESULT CALLBACK NotifyWndProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(b);
            SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<ControllerIo*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (self && (msg == WM_DEVICECHANGE || msg == WM_POWERBROADCAST)) {
            if (msg == WM_POWERBROADCAST) self->m_power.Message(a);
            self->NotifyDeviceChange();
        }
        return DefWindowProcW(w, msg, a, b);
    }

    static DWORD WINAPI ThreadEntry(LPVOID param) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        return static_cast<ControllerIo*>(param)->WorkerLoop();
    }

    static DWORD WINAPI Reader(LPVOID param) {
        auto& self = *static_cast<ControllerIo*>(param);
        HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!event) return 1;
        const HANDLE waits[] = { self.m_readerStop, event };
        uint8_t buf[kMaxHidReportBytes]{};
        InputGap before{};
        pad::ReaderMotion motion;
        DWORD last{};
        bool proven = false;
        while (WaitForSingleObject(self.m_readerStop, 0) == WAIT_TIMEOUT) {
            DWORD got = self.m_inLen, error = ERROR_SUCCESS;
#ifndef UB_RELEASE
            if (self.m_opts.test) {
                error = self.m_opts.test->read(self.m_readerStop, buf, got);
            } else
#endif
            {
                OVERLAPPED ov{};
                ov.hEvent = event;
                ResetEvent(event);
                if (!ReadFile(self.m_device, buf, self.m_inLen, &got, &ov)) {
                    error = GetLastError();
                    if (error == ERROR_IO_PENDING) {
                        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0 + 1)
                            CancelIoEx(self.m_device, &ov);
                        error = GetOverlappedResult(self.m_device, &ov, &got, TRUE) ? ERROR_SUCCESS : GetLastError();
                    }
                }
            }
            if (Gone(error)) {
                self.m_connected = false; // even if the writer is still busy
                break;
            }
            Sample s{};
            if (!error && got <= sizeof buf && DecodeInput(buf, got, self.IsBluetooth(), s.report)) {
                s.when = GetTickCount();
                const DWORD elapsed = proven ? s.when - last : 0;
                if (elapsed >= kLostMs) break;
                const unsigned want = self.m_opts.motion ? self.m_opts.motion->load(std::memory_order_relaxed) : 0;
                if (want) {
                    const auto* common = buf + (s.report.bluetooth ? 2 : 1);
                    motion.Update(s.report, common, self.m_calibration, want, (want & pad::Finger) ? SteadyNowSec() : 0,
                                  elapsed > 50);
                } else {
                    motion.enabled = 0;
                    s.report.look = motion.sum; // stay continuous even if a menu change races this publication
                }
                s.session = self.Session();
                const InputGap prior = before;
                last = s.when;
                proven = true;
                before.radio = last - self.m_lastRadio.load() <= kRecentOutputMs;
                before.haptics = last - self.m_lastHaptics.load() <= kRecentOutputMs;
                before.waiting = self.m_soundCount.load() + unsigned(self.m_stateWaiting.load());
                before.failed = self.m_failed.load();
                self.m_input.Store(s);
                if (elapsed > kFreshMs) self.EndGap(prior, elapsed, true, before.failed);
            } else if (error && WaitForSingleObject(self.m_readerStop, 20) != WAIT_TIMEOUT) break;
        }
        if (proven) self.EndGap(before, GetTickCount() - last, false, self.m_failed.load());
        CloseHandle(event);
        return 0;
    }

    void Blocked(const char* reason) {
        if (m_machine.OnBlockedExternal() && m_opts.log) m_opts.log(reason);
    }

    // Only the first worker enumerates. Others get a path on arrival and
    // keep their own reader, session, output queue and reconnect budget.
    void Discover() {
        std::vector<EnumResult> devices;
        const auto info = FindDualSenseHid(&devices);
        m_paths = AssignPaths(m_paths, devices);
        m_path = m_paths[0];
        m_path.sawSteamVirtualPad = info.sawSteamVirtualPad;
        m_path.sawViGEmVirtualPad = info.sawViGEmVirtualPad;
        for (int i = 1; i < kMaxPads; ++i) {
            auto& entry = m_extra[i-1];
            auto* io = entry.load();
            if (!io) {
                if (m_paths[i].path.empty()) continue;
                io = new(std::nothrow) ControllerIo;
                if (!io) continue;
                io->m_index = i;
                io->m_root = this;
                io->m_path = m_paths[i];
                if (!io->Start(m_opts)) { delete io; continue; }
                entry.store(io);
            } else {
                AcquireSRWLockExclusive(&io->m_lock);
                io->m_path = m_paths[i];
                ReleaseSRWLockExclusive(&io->m_lock);
                io->NotifyDeviceChange();
            }
        }
    }

    bool Open(HidDll& hid, const EnumResult& found) {
#ifndef UB_RELEASE
        if (m_opts.test) {
            m_bluetooth = m_opts.test->bluetooth;
            m_pid = kProductDualSense;
            m_inLen = m_opts.test->inReportLen ? m_opts.test->inReportLen
                                               : USHORT(IsBluetooth() ? kBtInputBytes : kUsbInputBytes);
            m_outLen = IsBluetooth() ? kBtOutputBytes : kUsbOutputBytes;
            return m_opts.test->open();
        }
#endif
        // Steam/ViGEm presence alone says nothing about access. Only a
        // successfully decoded report may displace a virtual XInput pad.
        if (found.path.empty()) {
            if ((found.sawSteamVirtualPad || found.sawViGEmVirtualPad) && IsHidHideDriverPresent())
                Blocked("DualSense: no visible pad behind virtual controller, keeping XInput");
            return false;
        }
        HANDLE h = CreateFileW(found.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            Blocked("DualSense: HID unavailable or held by another program, keeping XInput");
            return false;
        }
        PHIDP_PREPARSED_DATA prep = nullptr;
        HIDP_CAPS caps{};
        const bool valid = hid.Load() && hid.getPreparsed(h, &prep) && prep &&
                           hid.getCaps(prep, &caps) == kHidpStatusSuccess;
        if (prep) hid.freePreparsed(prep);
        if (!valid || !ValidPadCaps(caps)) {
            CloseHandle(h);
            Blocked("DualSense: unexpected HID layout, keeping XInput");
            return false;
        }
        m_bluetooth = DetectBluetoothTransport(found.path, caps);
        RequestBtFeature05(h, caps.FeatureReportByteLength, hid.getFeature, m_loggedFeature05Fail, m_opts.log,
                           &m_calibration, IsBluetooth());
        if (m_opts.multiple) m_serial = Serial(h, caps.FeatureReportByteLength, hid.getFeature);
        if (!IsBluetooth() && m_opts.cablePath) m_opts.cablePath(m_index, found.path.c_str());
        m_inLen = caps.InputReportByteLength;
        m_outLen = caps.OutputReportByteLength;
        m_pid = found.pid;
        m_device = h;
        return true;
    }

    DWORD Write(const BtSound& sound) {
        const size_t exact = sound.layout->bytes;
        const auto seq = m_machine.NextBtSeq();
        m_soundCounter = uint8_t(m_soundCounter + sound.layout->slots);
        uint8_t buf[kMaxHidReportBytes];
#ifndef UB_RELEASE
        if (m_opts.test)
            return m_opts.test->write(buf, DWORD(BuildBtSound(sound, seq, m_soundCounter, buf, sizeof buf)));
#endif
        const size_t padded = std::max<size_t>(m_outLen, exact);
        DWORD error = ERROR_BAD_LENGTH;
        if (BuildBtSound(sound, seq, m_soundCounter, buf, sizeof buf, padded))
            WriteBtWithFallback(buf, padded, exact, m_exact, error, [&](const uint8_t* p, DWORD n, DWORD& e) {
                return WriteReportBounded(m_device, m_writeEvent, p, n, kWriteTimeoutMs, e);
            });
        return error;
    }

    DWORD SendSound(const BtSound& sound) {
        const double start = SteadyNowSec();
        const DWORD sentAt = GetTickCount();
        if (sound.radio) m_lastRadio = sentAt;
        if (std::any_of(std::begin(sound.haptics), std::end(sound.haptics), [](int8_t x) { return x != 0; }))
            m_lastHaptics = sentAt;
        const DWORD error = Write(sound);
        const double now = SteadyNowSec();
        m_soundFails = error ? m_soundFails + 1 : 0;
        const bool stop = m_soundFails == kSoundFails;
        AcquireSRWLockExclusive(&m_lock);
        auto& stats = m_soundStats;
        stats.slowest = std::max(stats.slowest, now - start);
        if (error) {
            ++m_failed;
            ++stats.failed;
            stats.error = error;
        } else {
            ++stats.sent;
            stats.bytes += sound.layout->bytes;
            m_soundPause = 0;
        }
        if (stop) {
            m_soundCount = 0;
            m_soundPause = std::max(3., 2 * m_soundPause); // a pad that never takes it is asked less and less
            m_soundRetry = now + m_soundPause;
        }
        ReleaseSRWLockExclusive(&m_lock);
        if (stop) {
            m_soundFails = 0;
            if (!m_loggedSoundFail && m_opts.log) m_opts.log("DualSense: wireless sound and haptics refused, using rumble");
            m_loggedSoundFail = true;
        }
        return error;
    }

    DWORD Write(const OutputState& state) {
        const auto seq = m_machine.NextBtSeq();
#ifndef UB_RELEASE
        if (m_opts.test) {
            uint8_t buf[kBtOutputBytes]{};
            const size_t n = IsBluetooth() ? BuildBtOutput(state, seq, buf, sizeof buf)
                                           : BuildUsbOutput(state, buf, sizeof buf);
            return m_opts.test->write(buf, DWORD(n));
        }
#endif
        DWORD error = 0;
        SendStatePacket(m_device, m_writeEvent, IsBluetooth(), m_outLen, m_exact, seq, state, kWriteTimeoutMs, error);
        return error;
    }

    void Disconnect(bool goodbye) {
        m_connected = false;
        if (m_reader) {
            SetEvent(m_readerStop);
            WaitForSingleObject(m_reader, INFINITE);
            CloseHandle(m_reader);
            m_reader = nullptr;
        }
        if (goodbye && m_machine.sentAnyState) Write(MakeGoodbyeState());
        m_machine.OnUnplugged();
        if (m_device != INVALID_HANDLE_VALUE) CloseHandle(m_device);
        m_device = INVALID_HANDLE_VALUE;
        AcquireSRWLockExclusive(&m_lock);
        m_stateDirty = false;
        m_stateWaiting = false;
        m_soundCount = 0;
        m_soundRetry = m_soundPause = 0;
        ReleaseSRWLockExclusive(&m_lock);
        m_soundFails = 0;
    }

    DWORD WorkerLoop() {
        HidDll hid{};
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = NotifyWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"UbDualSenseNotifyWnd";
        RegisterClassExW(&wc);
        HWND window = CreateWindowExW(0, wc.lpszClassName, nullptr, 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, wc.hInstance, this);
        m_power.Register(window);
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        filter.dbcc_classguid = kGuidDevInterfaceHid;
        // Some XInput receivers announce a non-HID interface. Let the poller
        // sleep on empty slots only once the listener is installed.
        DWORD flags = DEVICE_NOTIFY_WINDOW_HANDLE;
        if (m_opts.multiple && !m_index) flags |= DEVICE_NOTIFY_ALL_INTERFACE_CLASSES;
        HDEVNOTIFY notice = window ? RegisterDeviceNotificationW(window, &filter, flags) : nullptr;
        if (notice) ++m_notices;
        m_readerStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_needScan = true;
        Reconnect retry{};
        GapSummary summary{};
        std::wstring openedPath;
        DWORD opened = 0;
        while (m_readerStop && m_writeEvent) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (WaitForSingleObject(m_stopEvent, 0) != WAIT_TIMEOUT) break;
            if (m_power.TakeSuspend()) {
                Disconnect(true);
                retry = {};
            }
            const bool noticeReceived = m_needScan.exchange(false);
            if (!m_power.suspended && (noticeReceived || (!m_reader && retry.Due(SteadyNowSec())))) {
                EnumResult found{};
#ifndef UB_RELEASE
                if (!m_opts.test)
#endif
                {
                    if (!m_opts.multiple) found = FindDualSenseHid();
                    else {
                        if (!m_index) Discover();
                        AcquireSRWLockShared(&m_lock);
                        found = m_path;
                        ReleaseSRWLockShared(&m_lock);
                        if (m_reader && _wcsicmp(found.path.c_str(), openedPath.c_str())) Disconnect(true);
                    }
                }
                // An unplug notice may arrive just after a failed read.
                // Its immediate scan must not cancel the delayed attempts.
                if (noticeReceived && !retry.left) retry = {};
                if (!m_reader && Open(hid, found)) {
                    openedPath = found.path;
                    m_exact = false;
                    ++m_session;
                    m_failed = 0;
                    opened = GetTickCount();
                    m_lastRadio = m_lastHaptics = opened - kRecentOutputMs - 1;
                    m_machine.OnConnected(SteadyNowSec());
                    ResetEvent(m_readerStop);
                    m_connected = true;
                    m_reader = CreateThread(nullptr, 0, Reader, this, 0, nullptr);
                    if (!m_reader) Disconnect(false);
                }
            }

            DWORD wait = m_reader ? 250 : retry.Wait(SteadyNowSec());
            if (!m_index) {
                const DWORD now = GetTickCount();
                wait = std::min(wait, summary.Wait(now, m_opts.log));
                if (m_logPending.exchange(false)) {
                    DrainGaps(summary, now);
                    wait = std::min(wait, 60000ul);
                }
            }
            if (m_reader) {
                const Sample sample = m_input.Load();
                const bool proven = sample.session == Session();
                const DWORD age = GetTickCount() - (proven ? sample.when : opened);
                const DWORD limit = proven ? kLostMs : 1000;
                // A new path still gets one second to prove itself. A valid
                // stream keeps its handle across short gaps, even at idle.
                if (!IsConnected() || age >= limit) {
                    if (proven || !retry.next) retry.Lost(SteadyNowSec());
                    Disconnect(IsConnected());
                    continue;
                }
                wait = std::min(wait, limit - age);
                BtSound sound;
                AcquireSRWLockExclusive(&m_lock);
                if (m_stateDirty) m_machine.SetDesired(m_desired);
                m_stateDirty = false;
                // Other shared writers can change the route between lines.
                // Reassert it before the first packet, even mid-haptics.
                const unsigned line = m_soundCount ? m_sound[0].radioLine : 0;
                if (line) m_machine.hasPendingState = true;
                const auto d = m_machine.Poll(SteadyNowSec());
                m_stateWaiting = m_machine.hasPendingState;
                ReleaseSRWLockExclusive(&m_lock);

                DWORD error = 0;
                if (d.action == StepAction::SendState) {
                    if (d.payload.motorLeft || d.payload.motorRight) m_lastHaptics = GetTickCount();
                    error = Write(d.payload);
                    if (error) ++m_failed;
#ifndef UB_RELEASE
                    if (line && m_opts.log) {
                        char detail[160];
                        sprintf_s(detail, "radio %u: HID 31 flags=%02X/%02X route=%02X volume=%02X preamp=%u error=%lu",
                                  line, d.payload.flags0, d.payload.flags1, d.payload.audioFlags, d.payload.speakerVolume,
                                  d.payload.audioControl2, error);
                        m_opts.log(detail);
                    }
#endif
                    if (error && RetryWrite(m_machine, error)) {
                        m_stateWaiting = true;
                        wait = 8;
                    }
                } else if (d.action == StepAction::WaitDelay) {
                    wait = DWORD(std::ceil(d.waitSec * 1000));
                }
                // A busy state write must not let the first voice packet
                // overtake its route. A new line may have arrived meanwhile.
                AcquireSRWLockExclusive(&m_lock);
                const bool play = m_soundCount && (!m_sound[0].radioLine ||
                    (m_sound[0].radioLine == line && d.action == StepAction::SendState && !error));
                if (play) {
                    sound = m_sound[0];
                    std::move(m_sound + 1, m_sound + m_soundCount--, m_sound);
                }
                const bool more = m_soundCount != 0;
                ReleaseSRWLockExclusive(&m_lock);
                if (play && !Gone(error)) {
                    const DWORD failed = SendSound(sound);
#ifndef UB_RELEASE
                    if (sound.radioLine && m_opts.log) {
                        char detail[128];
                        sprintf_s(detail, "radio %u: HID %02X bytes=%u error=%lu", sound.radioLine, sound.layout->id, sound.layout->bytes, failed);
                        m_opts.log(detail);
                    }
#endif
                    if (Gone(failed)) error = failed;
                    if (more) wait = 0;
                }
                if (Gone(error) || WaitForSingleObject(m_reader, 0) == WAIT_OBJECT_0) {
                    // Reopening a stale HID path may succeed and immediately
                    // fail the first read. Do not restart the retry budget then.
                    if (proven || (!retry.left && !retry.next)) retry.Lost(SteadyNowSec());
                    Disconnect(false);
                    continue;
                }
            }

            HANDLE waits[] = { m_stopEvent, m_wakeEvent, m_reader };
            if (MsgWaitForMultipleObjects(m_reader ? 3 : 2, waits, FALSE, wait, QS_ALLINPUT) == WAIT_FAILED) break;
        }
        Disconnect(true);
        if (!m_index && m_logPending.exchange(false)) DrainGaps(summary, GetTickCount());
        if (m_readerStop) CloseHandle(m_readerStop);
        if (m_writeEvent) CloseHandle(m_writeEvent);
        if (notice) UnregisterDeviceNotification(notice);
        m_power.Unregister();
        if (window) DestroyWindow(window);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        if (hid.mod) FreeLibrary(hid.mod);
        return 0;
    }

    static constexpr int kSoundQueue = 3, kSoundFails = 5;

    ControllerOptions m_opts{};
    pad::Calibration m_calibration{}; // set before starting the reader for each handle
    int m_index{};
    PathList m_paths{};
    EnumResult m_path{};
    std::atomic<ControllerIo*> m_extra[kMaxPads-1]{};
    std::atomic<uint64_t> m_serial{};
    SRWLOCK m_lock = SRWLOCK_INIT;
    OutputState m_desired{};
    bool m_stateDirty{}, m_loggedSoundFail{};
    BtSound m_sound[kSoundQueue]{};
    unsigned m_nextLine{}; // owned by the single sound producer
    bool m_nextRadio{};
    std::atomic<int> m_soundCount{};
    int m_soundFails{};
    std::atomic<bool> m_stateWaiting{};
    std::atomic<unsigned> m_failed{};
    std::atomic<DWORD> m_lastRadio{}, m_lastHaptics{};
    std::atomic<double> m_soundRetry{};
    double m_soundPause{};
    SoundStats m_soundStats{};
    uint8_t m_soundCounter{};
    Latest<Sample> m_input{};
    InputPower m_power{};
    LifecycleMachine m_machine{};
    HANDLE m_device{ INVALID_HANDLE_VALUE };
    HANDLE m_stopEvent{}, m_wakeEvent{}, m_thread{}, m_readerStop{}, m_reader{}, m_writeEvent{};
    USHORT m_inLen{}, m_outLen{};
    bool m_exact{}, m_loggedFeature05Fail{};
    std::atomic<bool> m_connected{}, m_bluetooth{}, m_needScan{};
    std::atomic<unsigned> m_notices{};
    std::atomic<uint16_t> m_pid{};
    std::atomic<unsigned> m_session{};
};

} // namespace ub::dualsense::io
