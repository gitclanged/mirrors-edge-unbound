// Optional G7 Pro side channel. Ordinary buttons, sticks and triggers stay with XInput.
// tools/g7_test includes this translation unit with only the game glue left out.
#include "gamesir.h"
#ifndef UB_G7_TOOL
#include "../core/step_hooks.h"
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#include <tlhelp32.h>
#include <cfgmgr32.h>
#include <roapi.h>
#include <windows.gaming.input.custom.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <initguid.h>
#include <devpkey.h>
#include <usbiodef.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

namespace {
using namespace ub::gamesir;
using namespace Microsoft::WRL;
namespace wgi = ABI::Windows::Gaming::Input;
namespace custom = wgi::Custom;

// Failures end this worker, without any retry of an output operation.
struct Failure { const char* why; HRESULT code = E_FAIL; };
void Check(HRESULT hr, const char* what) {
    if (FAILED(hr)) throw Failure{what, hr};
}
void Note(const char* message) {
#ifdef UB_G7_TOOL
    std::puts(message);
#else
    ub::Log("GameSir: %s", message);
#endif
}
double Seconds() {
    LARGE_INTEGER ticks, frequency;
    QueryPerformanceCounter(&ticks);
    QueryPerformanceFrequency(&frequency);
    return double(ticks.QuadPart) / frequency.QuadPart;
}

void CheckNexus() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) throw Failure{"Cannot check for GameSir Nexus."};
    PROCESSENTRY32W p{sizeof p};
    bool found = false;
    for (BOOL ok = Process32FirstW(snapshot, &p); ok; ok = Process32NextW(snapshot, &p)) {
        _wcslwr_s(p.szExeFile);
#ifdef UB_G7_TOOL
        if (!wcscmp(p.szExeFile, L"mirrorsedge.exe")) {
            CloseHandle(snapshot);
            throw Failure{"Exit Mirror's Edge before running the console check."};
        }
#endif
        if (!wcsncmp(p.szExeFile, L"hjc.gamesir", 11) ||
            (wcsstr(p.szExeFile, L"gamesir") && wcsstr(p.szExeFile, L"nexus"))) {
            found = true;
            break;
        }
    }
    const auto error = GetLastError();
    CloseHandle(snapshot);
    if (found) throw Failure{"GameSir Nexus is running. Close it and restart to use the extra inputs.", HRESULT_FROM_WIN32(ERROR_BUSY)};
    if (error != ERROR_NO_MORE_FILES) throw Failure{"Cannot check for GameSir Nexus.", HRESULT_FROM_WIN32(error)};
}

struct Device {
    uint16_t pid{};
    DEVINST node{};
    std::wstring location;
    uint64_t arrival{};
    bool session{};
    bool operator==(const Device& other) const {
        return pid == other.pid && location == other.location && arrival == other.arrival && session == other.session;
    }
};

bool Property(DEVINST node, const DEVPROPKEY& key, DEVPROPTYPE expected, void* value, ULONG bytes) {
    DEVPROPTYPE type{};
    return CM_Get_DevNode_PropertyW(node, &key, &type, static_cast<BYTE*>(value), &bytes, 0) == CR_SUCCESS && type == expected;
}
uint64_t Arrival(DEVINST node) {
    uint64_t stamp{};
    return Property(node, DEVPKEY_Device_LastArrivalDate, DEVPROP_TYPE_FILETIME, &stamp, sizeof stamp) ? stamp : 0;
}

// Only physical USB parents. Do not count MI_00, IG_ or HID collections as separate pads.
// A failed scan must never look like a removal and re-arm the switch.
std::vector<Device> Devices() {
    constexpr ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    std::vector<wchar_t> ids;
    for (int attempt = 0;; ++attempt) {
        ULONG n{};
        if (CM_Get_Device_ID_List_SizeW(&n, L"USB", flags) != CR_SUCCESS || !n || n > 1000000)
            throw Failure{"Cannot size the USB device list."};
        ids.resize(n);
        auto result = CM_Get_Device_ID_ListW(L"USB", ids.data(), n, flags);
        if (result == CR_SUCCESS) break;
        if (result != CR_BUFFER_SMALL || attempt >= 3) throw Failure{"Cannot read the USB device list."};
    }
    std::vector<Device> found;
    constexpr wchar_t prefix[] = L"USB\\VID_3537&PID_";
    for (auto id = ids.data(); *id; id += wcslen(id) + 1) {
        if (_wcsnicmp(id, prefix, _countof(prefix)-1)) continue;
        auto product = id + _countof(prefix)-1;
        wchar_t* end{};
        auto pid = wcstoul(product, &end, 16);
        if (*end != L'\\' || end-product != 4 || !Known(Vendor, uint16_t(pid))) continue;
        Device d;
        d.pid = uint16_t(pid);
        auto& node = d.node;
        ULONG status{}, problem{};
        if (CM_Locate_DevNodeW(&node, id, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS &&
            CM_Get_DevNode_Status(&status, &problem, node, 0) == CR_SUCCESS && (status & DN_STARTED) && !problem) {
            wchar_t path[2048]{}, name[256]{};
            if (Property(node, DEVPKEY_Device_LocationPaths, DEVPROP_TYPE_STRING_LIST, path, sizeof path))
                d.location = path;
            d.arrival = Arrival(node);
            d.session = Gip(Vendor, d.pid) && d.pid != 0x1004;
            if (d.pid == 0x1004 && Property(node, DEVPKEY_Device_BusReportedDeviceDesc, DEVPROP_TYPE_STRING, name, sizeof name)) {
                _wcslwr_s(name);
                for (auto& ch : name) if (ch == L'-') ch = L' ';
                d.session = wcsstr(name, L"g7 pro") != nullptr;
            }
        }
        found.push_back(d);
    }
    return found;
}

struct Caps {
    XINPUT_CAPABILITIES base;
    WORD vid, pid, version, reserved;
    DWORD extra;
};
static_assert(offsetof(Caps, vid) == 20);
struct Xbox {
    using Identify = DWORD(WINAPI*)(DWORD, DWORD, DWORD, Caps*);
    HMODULE dll = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Identify identify = dll ? reinterpret_cast<Identify>(GetProcAddress(dll, MAKEINTRESOURCEA(108))) : nullptr;
    decltype(&XInputSetState) send = dll ? reinterpret_cast<decltype(send)>(GetProcAddress(dll, "XInputSetState")) : nullptr;
    ~Xbox() { if (dll) FreeLibrary(dll); }
    Caps Slot(DWORD slot) const {
        Caps c{};
        if (identify && identify(1, slot, 0, &c) == ERROR_SUCCESS) return c;
        return {};
    }
    int Target() const {
        if (!identify || !send) throw Failure{"XInput cannot identify the physical controller slot."};
        int target = -1;
        for (int i = 0; i < XUSER_MAX_COUNT; ++i) {
            const auto c = Slot(i);
            if (c.vid != Vendor || c.pid != XInputProduct) continue;
            if (target != -1) throw Failure{"More than one GameSir 100A slot. No switch attempted."};
            target = i;
        }
        return target;
    }
    bool Same(int slot, const Device& from) const {
        if (Arrival(from.node) != from.arrival) return false;
        const auto c = Slot(slot);
        return c.vid == Vendor && c.pid == XInputProduct;
    }
};

std::atomic<bool> wanted{}, stopping{}, focusLost{};
Wrappers::Event control; // demand, game state change or shutdown

// A control wake changes no USB state. Only consume a device notice once.
bool Wait(HANDLE event, DWORD timeout) {
    const HANDLE handles[]{event, control.Get()};
    const auto result = WaitForMultipleObjects(2, handles, FALSE, timeout);
    if (result == WAIT_FAILED) throw Failure{"GameSir event wait failed.", HRESULT_FROM_WIN32(GetLastError())};
    return result == WAIT_OBJECT_0;
}

struct UsbWatch {
    Wrappers::Event changed{CreateEventW(nullptr, FALSE, TRUE, nullptr)}; // first inventory after registration
    HCMNOTIFICATION registration{};
    Device device;
    static DWORD CALLBACK Notify(HCMNOTIFICATION, void* event, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD) {
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
            SetEvent(event);
        return ERROR_SUCCESS;
    }
    UsbWatch() {
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof filter;
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = GUID_DEVINTERFACE_USB_DEVICE;
        if (!changed.IsValid() || CM_Register_Notification(&filter, changed.Get(), Notify, &registration) != CR_SUCCESS)
            throw Failure{"Cannot register for USB arrivals and removals."};
    }
    ~UsbWatch() { CM_Unregister_Notification(registration); } // worker only, before closing changed
    void Update(DWORD timeout) {
        if (!Wait(changed.Get(), timeout)) return;
        const auto roots = Devices();
        if (roots.size() > 1) throw Failure{"More than one possible G7 Pro. Leave just one connected."};
        device = roots.empty() ? Device{} : roots.front();
    }
};

#ifdef UB_G7_TOOL
HWND console;
bool InFront() { return console && GetForegroundWindow() == console; }
#else
bool InFront() {
    DWORD pid{};
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
#endif
bool Quit() {
#ifndef UB_G7_TOOL
    if (ub::Global<volatile LONG>(0x2020780)) stopping = true; // GIsRequestingExit, as in Controller
#endif
    return stopping;
}
bool Active() { return wanted && !focusLost && !Quit(); }

// The signature takes about 0.2 s and nothing may come between its packets. While it runs, the game's vibration for this one pad is
// dropped. Other pads keep theirs. The game's ordinal 3 is already routed by XInput, so observe that one entry point.
std::atomic<int> leased{-1};
std::atomic<unsigned> calls{};
bool guarded{};
#ifndef UB_G7_TOOL
decltype(&XInputSetState) gameOutput;
DWORD WINAPI Rumble(DWORD slot, XINPUT_VIBRATION* v) {
    ++calls; // before looking at the lease, so the worker can wait for calls already on their way
    const int pad = leased;
    const DWORD result = pad >= 0 && pad == ub::Shared().active ? ERROR_SUCCESS : gameOutput(slot, v);
    --calls;
    return result;
}

bool GuardRumble() {
    if (!ub::steps::Find("XInput")) return false;
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; d->Name; ++d) {
        if (!d->OriginalFirstThunk || _stricmp(reinterpret_cast<char*>(base + d->Name), "XINPUT1_3.dll")) continue;
        auto n = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto f = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; n->u1.Ordinal; ++n, ++f) {
            if (n->u1.Ordinal != (IMAGE_ORDINAL_FLAG | 3)) continue;
            // Only chain the installed local XInput hook, never an outside replacement.
            const auto target = f->u1.Function;
            MEMORY_BASIC_INFORMATION a{}, b{};
            if (!VirtualQuery(reinterpret_cast<void*>(target), &a, sizeof a) ||
                !VirtualQuery(reinterpret_cast<void*>(Rumble), &b, sizeof b) || a.AllocationBase != b.AllocationBase ||
                a.Protect != PAGE_EXECUTE_READ || target == uintptr_t(Rumble)) return false;
            return ub::HookSlot(uintptr_t(f), 0, target, (void*)Rumble, (void**)&gameOutput, "GameSir rumble guard");
        }
    }
    return false;
}
#endif

struct Lease {
    const Xbox& api;
    int slot;
    const Device& from;
    bool quiet{}, sent{};
    Lease(const Xbox& x, int i, const Device& d) : api(x), slot(i), from(d) {
        leased = slot;
        for (int wait = 0; wait < 50 && calls; ++wait) Sleep(1);
        quiet = !calls;
    }
    ~Lease() {
        // The signature ends on a nonzero pair. Usually the pad has left by now. If it stayed, it must not keep humming, also when
        // Windows cannot identify it for a moment. Never send anything to a replacement in the same slot.
        XINPUT_VIBRATION zero{};
        for (int i = 0; sent && i < 10; ++i) {
            if (api.Same(slot, from) && api.send(slot, &zero) == ERROR_SUCCESS) break;
            Sleep(20);
        }
        leased = -1;
    }
};

// A short local timer avoids changing the game's timer resolution. Count the
// checks between writes toward the 20 ms spacing, including on a busy machine.
struct Spacing {
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                         TIMER_MODIFY_STATE | SYNCHRONIZE);
    double next{};
    ~Spacing() { if (timer) CloseHandle(timer); }
    void Wait() const {
        const double left = next - Seconds();
        if (left <= 0) return;
        LARGE_INTEGER due{};
        due.QuadPart = -LONGLONG(left * 1e7 + 1);
        if (!timer || !SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(timer, spacingMs + 20) == WAIT_FAILED) Sleep(DWORD(left * 1000 + 1));
    }
};

// False means no packet sent. After the first attempt an interruption or timeout
// ends the worker. No retry on a slot change, focus change or failed PnP scan.
bool Switch(const Xbox& api, UsbWatch& usb, bool tried) {
    const auto& from = usb.device;
    if (!guarded || !from.arrival || from.location.empty() || from.pid != XInputProduct || tried || !Active()) return false;
    const int slot = api.Target();
    if (slot < 0) return false;
    const auto c = api.Slot(slot);
    if (!MaySwitch({c.vid, c.pid, guarded, Active(), InFront(), Arrival(from.node) == from.arrival, tried})) return false;
    CheckNexus();
    {
        Lease lease{api, slot, from};
        if (!lease.quiet) return false;
        Spacing spacing;
        const auto send = [&](Pair pair) {
            spacing.Wait();
            if (!Active() || !api.Same(slot, from)) throw Failure{"Switch interrupted. Replug to restore XInput mode."};
            XINPUT_VIBRATION motors{pair.LeftMotor(), pair.RightMotor()};
            lease.sent = true;
            spacing.next = Seconds() + spacingMs * .001;
            const auto error = api.send(slot, &motors);
            if (error != ERROR_SUCCESS) throw Failure{"Windows refused the switch.", HRESULT_FROM_WIN32(error)};
        };
        send({}); // the motors may be running
        for (auto pair : sequence) send(pair);
        spacing.Wait();
    }
    Note("Waiting up to 15 seconds for the G7 Pro on the same USB port.");
    const auto deadline = GetTickCount64() + returnMs;
    const auto location = from.location;
    while (!Quit()) {
        const auto left = RemainingMs(deadline, GetTickCount64());
        if (!left) break;
        usb.Update(left);
        if (usb.device.session && usb.device.location == location) return true;
    }
    XINPUT_VIBRATION zero{};
    if (api.Same(slot, from)) api.send(slot, &zero); // it never left
    throw Failure{"No GIP return on the same port. No further switch will be sent. Replug the device."};
}

// G7 InputBridge, VendorRegistration.h and GipAggregation.h. The first GUID is
// Microsoft.Xbox.Input.IGamepad in the GIP descriptor. The second is the Windows
// host's SetOuter contract, absent from windows.gaming.input.custom.h.
constexpr GUID gamepadInterface{0x082e402c,0x07df,0x45e1,{0xa5,0xab,0xa3,0x12,0x7a,0xf1,0x97,0xb5}};
MIDL_INTERFACE("06E58977-7684-4DC5-BAD1-CDA52A4AA06D") IGipAggregation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE SetOuter(IInspectable* outer) = 0;
};

struct Packet { double time; uint8_t data[60]; };
struct Binding {
    ComPtr<IUnknown> identity;
    ComPtr<custom::IGameControllerProvider> source;
    ComPtr<custom::IGipGameControllerProvider> gip;
    uint16_t pid{};
    bool suspended{};
};

// Windows owns the callback threads. Only copy and timestamp here. The worker
// drains the queue, integrates motion and publishes a single coherent snapshot.
struct Factory final : RuntimeClass<custom::ICustomGameControllerFactory, FtmBase> {
    InspectableClass(L"Unbound.GameSir.Factory", BaseTrust)
public:
    std::mutex lock;
    Wrappers::Event wake{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    Binding pad;
    Packet packets[32]{};
    unsigned head{}, tail{};
    bool closed{}, listening{};
    HRESULT error = S_OK;

    HRESULT Bind(Binding binding) {
        std::lock_guard guard(lock);
        if (closed) return RO_E_CLOSED;
        if (pad.identity) return error = HRESULT_FROM_WIN32(ERROR_DUP_NAME);
        pad = std::move(binding); // retain the controlling Windows object until removal
        SetEvent(wake.Get());
        return S_OK;
    }
    void Drop(IUnknown* identity) {
        Binding old;
        std::lock_guard guard(lock);
        if (!identity) closed = true;
        if (identity && identity != pad.identity.Get()) return;
        old = std::move(pad); // release COM references outside the lock
        listening = false;
        head = tail = 0;
        SetEvent(wake.Get());
    }
    void Suspend(IUnknown* identity, bool off) {
        std::lock_guard guard(lock);
        if (identity != pad.identity.Get()) return;
        pad.suspended = off;
        head = tail = 0;
        SetEvent(wake.Get());
    }
    void Push(IUnknown* identity, const BYTE* data) {
        std::lock_guard guard(lock);
        if (!listening || pad.suspended || identity != pad.identity.Get()) return;
        if (tail - head == _countof(packets)) ++head;
        auto& p = packets[tail++ % _countof(packets)];
        p.time = Seconds();
        memcpy(p.data, data, sizeof p.data);
        SetEvent(wake.Get());
    }
    bool Pop(Packet& p) {
        std::lock_guard guard(lock);
        if (head == tail) return false;
        p = packets[head++ % _countof(packets)];
        return true;
    }
    Binding Current() {
        std::lock_guard guard(lock);
        Check(error, "Windows could not bind a unique GameSir GIP provider.");
        return pad;
    }
    bool Listen(IUnknown* identity) {
        std::lock_guard guard(lock);
        listening = identity && identity == pad.identity.Get() && !pad.suspended && SUCCEEDED(error);
        if (!listening) head = tail = 0;
        return listening;
    }
    STDMETHOD(CreateGameController)(custom::IGameControllerProvider* provider, IInspectable** value) override;
    STDMETHOD(OnGameControllerAdded)(wgi::IGameController*) override { return S_OK; }
    STDMETHOD(OnGameControllerRemoved)(wgi::IGameController* controller) override {
        ComPtr<IUnknown> id;
        if (controller && SUCCEEDED(controller->QueryInterface(IID_PPV_ARGS(&id)))) Drop(id.Get());
        return S_OK;
    }
};

// Non-delegating WRL shell. Windows attaches its IGameController before asking
// for either sink interface. Those interfaces delegate identity and reference
// counting to that outer. A plain standalone WRL sink would have a second identity.
struct Shell final : RuntimeClass<IGipAggregation, FtmBase> {
    InspectableClass(L"Unbound.GameSir.Controller", BaseTrust)
public:
    struct Sink final : custom::IGameControllerInputSink, custom::IGipGameControllerInputSink {
        ComPtr<Factory> factory;
        IUnknown* identity{};
        std::atomic<IInspectable*> outer{};
        STDMETHOD(QueryInterface)(REFIID id, void** out) override { return outer.load()->QueryInterface(id, out); }
        STDMETHOD_(ULONG, AddRef)() override { return outer.load()->AddRef(); }
        STDMETHOD_(ULONG, Release)() override { return outer.load()->Release(); }
        STDMETHOD(GetIids)(ULONG* n, IID** ids) override { return outer.load()->GetIids(n, ids); }
        STDMETHOD(GetRuntimeClassName)(HSTRING* name) override { return outer.load()->GetRuntimeClassName(name); }
        STDMETHOD(GetTrustLevel)(TrustLevel* level) override { return outer.load()->GetTrustLevel(level); }
        STDMETHOD(OnInputResumed)(UINT64) override { factory->Suspend(identity, false); return S_OK; }
        STDMETHOD(OnInputSuspended)(UINT64) override { factory->Suspend(identity, true); return S_OK; }
        STDMETHOD(OnKeyReceived)(UINT64, BYTE, boolean) override { return S_OK; }
        // The SDK gives no unit for this UINT64. Push timestamps receipt with QPC for both dt and age.
        STDMETHOD(OnMessageReceived)(UINT64, custom::GipMessageClass kind, BYTE id, BYTE, UINT32 n, BYTE* data) override {
            if (kind == custom::GipMessageClass_Command && id == 0x10 && n == 60 && data && data[0] == 0xe0)
                factory->Push(identity, data);
            return S_OK;
        }
    } sink;
    Binding binding;
    std::atomic_flag bound{};
    STDMETHOD(SetOuter)(IInspectable* outer) override {
        if (!outer || outer == static_cast<IGipAggregation*>(this)) return E_INVALIDARG;
        if (bound.test_and_set()) return E_ILLEGAL_METHOD_CALL;
        HRESULT hr = outer->QueryInterface(IID_PPV_ARGS(&binding.identity));
        if (FAILED(hr)) return hr;
        sink.identity = binding.identity.Get();
        sink.outer = outer;
        return sink.factory->Bind(std::move(binding));
    }
    HRESULT CustomQueryInterface(REFIID id, void** value, bool* handled) {
        *handled = false;
        if (!sink.outer) return S_OK;
        if (id == __uuidof(custom::IGameControllerInputSink)) *value = static_cast<custom::IGameControllerInputSink*>(&sink);
        else if (id == __uuidof(custom::IGipGameControllerInputSink)) *value = static_cast<custom::IGipGameControllerInputSink*>(&sink);
        else return S_OK;
        sink.AddRef();
        *handled = true;
        return S_OK;
    }
};

HRESULT STDMETHODCALLTYPE Factory::CreateGameController(custom::IGameControllerProvider* provider, IInspectable** value) {
    if (!provider || !value) return E_POINTER;
    *value = nullptr;
    uint16_t vid{}, pid{};
    if (FAILED(provider->get_HardwareVendorId(&vid)) || FAILED(provider->get_HardwareProductId(&pid)) ||
        !Gip(vid, pid)) return S_OK;
    {
        std::lock_guard guard(lock);
        if (closed) return S_OK;
    }
    auto shell = Make<Shell>();
    if (!shell) return E_OUTOFMEMORY;
    auto& b = shell->binding;
    auto hr = provider->QueryInterface(IID_PPV_ARGS(&b.gip));
    if (FAILED(hr)) {
        std::lock_guard guard(lock);
        error = hr;
        return S_OK;
    }
    b.source = provider;
    b.pid = pid;
    shell->sink.factory = this;
    *value = shell.Detach();
    return S_OK;
}

// Registration is process-local and has no unregister. After shutdown all
// callbacks are inert. Never run COM destructors from DLL_PROCESS_DETACH.
struct Session {
    ComPtr<Factory> factory;
    bool apartment{};
    ~Session() {
        if (factory) factory->Drop(nullptr);
        factory.Reset();
        if (apartment) RoUninitialize();
    }
    void Open() {
        if (factory) return;
        Check(RoInitialize(RO_INIT_MULTITHREADED), "Cannot start Windows Gaming Input.");
        apartment = true;
        factory = Make<Factory>();
        if (!factory || !factory->wake.IsValid()) throw Failure{"Cannot create the GameSir input receiver."};
        ComPtr<custom::IGameControllerFactoryManagerStatics> manager;
        Wrappers::HStringReference name(RuntimeClass_Windows_Gaming_Input_Custom_GameControllerFactoryManager);
        Check(RoGetActivationFactory(name.Get(), IID_PPV_ARGS(&manager)), "Windows Gaming Input Custom is unavailable.");
        Check(manager->RegisterCustomFactoryForGipInterface(factory.Get(), gamepadInterface), "Windows refused GIP registration.");
    }

    // Only these two session messages can reach the vendor channel. Windows
    // supplies the wire header, sequence and length.
    bool Send(const Binding& b, bool begin) {
        boolean connected{};
        const HRESULT hr = b.source->get_IsConnected(&connected);
        if (hr == RO_E_CLOSED || hr == RPC_E_DISCONNECTED || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED) ||
            (SUCCEEDED(hr) && !connected)) {
            factory->Drop(b.identity.Get());
            return false;
        }
        Check(hr, "Cannot check the GameSir provider.");
        if (!Active() || !factory->Listen(b.identity.Get())) return false;
        BYTE session[]{0xf2, 0};
        Check(b.gip->SendMessage(custom::GipMessageClass_Command, 0x0f, begin ? 1 : 2, session),
              "Windows refused the GameSir session. Ordinary XInput is unchanged.");
        return true;
    }

    template<class Consumer>
    void Stream(UsbWatch& usb, Consumer& sink) {
        auto& device = usb.device;
        const Device bound = device;
        if (!device.session || device.location.empty() || !Active()) return;
        CheckNexus();
        Open();
        auto start = GetTickCount64();
        auto next = start;
        Binding current;
        double last = 0;
        while (Active() && !sink.Done()) {
            // Scans only after Windows announced a change. Another pad on the same product ID must not take over the session.
            usb.Update(0);
            if (device != bound) break;
            const auto now = GetTickCount64();
            auto provider = factory->Current();
            if (current.identity && provider.identity != current.identity) {
                if (!provider.identity) device = {}; // wait for the next USB arrival
                break;
            }
            if (provider.identity && provider.suspended) {
                factory->Listen(nullptr);
                if (!InFront()) break;
                Wait(factory->wake.Get(), 1000);
                start = next = GetTickCount64();
                last = 0;
                continue;
            }
            if (now >= next) {
                if (!InFront()) break;
                if (!provider.identity || provider.pid != device.pid) {
                    if (now - start >= 5000) throw Failure{"No matching GIP provider from Windows."};
                } else {
                    if (!Send(provider, !current.identity)) {
                        if (!factory->Current().identity) device = {};
                        break;
                    }
                    current = provider;
                }
                if (last ? Seconds() - last >= 10 : now - start >= 10000)
                    throw Failure{"No GameSir motion packets in ten seconds."};
                next = now + heartbeatMs;
            }
            Packet p;
            while (factory->Pop(p)) {
                Reading reading;
                if (!Active() || !Fresh(p.time, Seconds()) || !Decode(0, 0x10, p.data, sizeof p.data, reading)) continue;
                sink.Sample(reading, p.time, SampleDt(last, p.time));
                last = p.time;
            }
            if (const auto delay = RemainingMs(next, GetTickCount64())) Wait(factory->wake.Get(), delay);
        }
        factory->Listen(nullptr);
    }
};

#ifndef UB_G7_TOOL
// Publish to the other slot, then flip the index. A writer preempted halfway
// through cannot make a held button look released. Atomic fields also cover a
// reader preempted long enough for the writer to lap it.
struct Published {
    struct Slot { std::atomic<unsigned> yaw{}, pitch{}, reports{}, buttons{}, when{}; } slots[2];
    std::atomic<unsigned> version{};
    std::atomic<bool> live{};
    void Store(const ub::pad::Look& look, uint8_t bits, double time) {
        const auto next = version + 1;
        auto& s = slots[next & 1];
        s.yaw = look.yaw;
        s.pitch = look.pitch;
        s.reports = look.reports;
        s.buttons = bits;
        s.when = GetTickCount() - DWORD((Seconds() - time) * 1000);
        version = next;
        live = true;
    }
} published;
bool Read(ub::pad::Extras& value) {
    if (!wanted || !published.live) return false;
    // A failed try means a new report came in meanwhile, every 16 ms at most. Giving up would look like a released button.
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto before = published.version.load();
        const auto& s = published.slots[before & 1];
        ub::pad::Extras copy{};
        copy.look.yaw = s.yaw;
        copy.look.pitch = s.pitch;
        copy.look.reports = s.reports;
        copy.buttons = uint8_t(s.buttons.load());
        const auto stamp = s.when.load();
        if (before != published.version) continue;
        if (GetTickCount() - stamp > 150 || !published.live) return false;
        value = copy;
        return true;
    }
    return false;
}

struct Game {
    MotionSink motion;
    bool Done() const { return false; }
    void Sample(const Reading& reading, double time, double dt) {
        motion.Sample(reading.dps, reading.g, dt);
        published.Store(motion.look, reading.buttons, time);
    }
};

void Run() {
    UsbWatch usb;
    Xbox api;
    Session session;
    Game game;
    std::vector<Device> attempts;
    Device waiting, measured;
    int retries = 0;
    DWORD delay = 0;
    while (!Quit()) {
        if (!wanted) {
            WaitForSingleObject(control.Get(), INFINITE);
            delay = 0; // a USB notification may be pending
            continue;
        }
        usb.Update(delay);
        delay = INFINITE;
        auto& device = usb.device;
        focusLost = false;
        if (!Active() || !device.pid) continue;
        if (!InFront()) { delay = 1000; continue; } // Smooth's foreground events are optional
        if (device.pid == XInputProduct) {
            if (!guarded || !device.arrival || device.location.empty())
                throw Failure{"Missing rumble guard or USB arrival information. No switch attempted."};
            bool tried = false;
            for (const auto& previous : attempts) if (previous == device) tried = true;
            const Device original = device;
            if (device != waiting) { waiting = device; retries = 20; }
            if (!Switch(api, usb, tried)) {
                // XInput may list the pad seconds after USB does, and nothing announces that.
                if (!InFront()) delay = 1000;
                else if (!tried && retries && !--retries) Note("Windows offers no XInput slot for the G7 Pro.");
                else if (!tried && retries) delay = 500;
                continue;
            }
            attempts.push_back(original);
        }
        if (device.session && !device.location.empty()) {
            if (device != measured) { game.motion.gyro = MotionSink{}.gyro; measured = device; } // drift belongs to one pad
            session.Stream(usb, game);
            published.live = false;
            delay = 0; // consume any USB event that arrived during the stream
        }
    }
}
DWORD WINAPI Worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    try { Run(); }
    catch (const Failure& e) { ub::Log("GameSir: %s (%08lX)", e.why, static_cast<unsigned long>(e.code)); }
    catch (...) { Note("Cannot start or maintain the extra input channel."); }
    published.live = false;
    stopping = true;
    return 0;
}

// Only installed while the worker exists. The active slot can change after
// USB arrival. Foreground changes have separate timestamps from Smooth.
void Post(float) {
    if (Quit()) {
        if (auto m = ub::steps::Find("GameSir")) m->postTick = nullptr;
        SetEvent(control.Get());
        return;
    }
    auto& s = ub::Shared();
    const LONG slot = s.active;
    const DWORD came = s.frontCame, left = s.frontLeft;
    static LONG oldSlot = -1;
    static DWORD oldCame = came, oldLeft = left;
    if (slot == oldSlot && came == oldCame && left == oldLeft) return;
    if (wanted && left != oldLeft) focusLost = true;
    oldSlot = slot;
    oldCame = came;
    oldLeft = left;
    if (wanted) SetEvent(control.Get());
}

// Ready and Want both run on the game thread. An earlier module may express
// demand from its own Ready before this module's callback runs.
bool ready{}, started{};
void StartIfNeeded() {
    if (!ready || started || !wanted) return;
    started = true;
    control.Attach(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    HANDLE t = control.IsValid() ? CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr) : nullptr;
    if (!t) { Note("Worker unavailable. Ordinary XInput is unchanged."); return; }
    CloseHandle(t);
    if (auto m = ub::steps::Find("GameSir")) m->postTick = Post;
}
void Want(bool rotation, bool buttons) {
    wanted = rotation || buttons;
    if (!wanted) published.live = false;
    if (control.IsValid()) SetEvent(control.Get());
    StartIfNeeded();
}
bool Early() {
    if (ub::CfgInt("Input", "GameSir", 0) != 1) return true;
    guarded = GuardRumble();
    if (!guarded) Note("Could not verify the XInput rumble hook. Automatic switching disabled.");
    return ub::Offer("GameSir.Read", reinterpret_cast<void*>(ub::pad::ReadExtras(Read))) &&
           ub::Offer("GameSir.Want", reinterpret_cast<void*>(ub::pad::WantExtras(Want)));
}
void Ready() {
    ready = true;
    StartIfNeeded();
}
#endif
} // namespace
#ifndef UB_G7_TOOL
UB_MODULE(gamesir, "GameSir", Early, Ready, nullptr, nullptr);
#endif
