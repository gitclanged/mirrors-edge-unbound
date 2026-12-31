#include "ui.h"
#include "detect.h"
#include "ini_merge.h"
#include "resource.h"
#include "startup.h"
#include "util.h"
#include "version.h"
#include "ui_art.h"

#include <commctrl.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <atomic>
#include <bit>
#include <thread>
#include <initguid.h>
#include <oleacc.h>

namespace ub_inst {
namespace {

using art::Canvas;
using Gdiplus::RectF;
constexpr UINT WM_APP_INSPECT_DONE = WM_APP + 10;
constexpr UINT WM_APP_PROGRESS     = WM_APP + 11;
constexpr UINT WM_APP_ACTION_DONE  = WM_APP + 12;
constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

HICON SetupIcon(HINSTANCE instance, int metric, UINT dpi) {
    int size = GetSystemMetricsForDpi(metric, dpi);
    return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_SETUP), IMAGE_ICON, size, size, LR_SHARED));
}

std::wstring BrowseForFolder(HWND owner, const std::wstring& initialDir) {
    std::wstring chosen;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->SetTitle(L"Select Mirror's Edge Installation Folder");
        if (!initialDir.empty() && DirExists(initialDir)) {
            IShellItem* item = nullptr;
            std::wstring clean = StripExtendedPrefix(initialDir);
            if (SUCCEEDED(SHCreateItemFromParsingName(clean.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dlg->SetFolder(item);
                item->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* result = nullptr;
            if (SUCCEEDED(dlg->GetResult(&result))) {
                PWSTR psz = nullptr;
                if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                    chosen = psz;
                    CoTaskMemFree(psz);
                }
                result->Release();
            }
        }
        dlg->Release();
    }
    return chosen;
}

std::wstring QuoteArg(const std::wstring& s) {
    std::wstring out = L"\"";
    for (wchar_t c : s) {
        if (c == L'"') out += L"\\\"";
        else out.push_back(c);
    }
    if (!out.empty() && out.back() == L'\\') out.push_back(L'\\');
    out.push_back(L'"');
    return out;
}

// Give native edits names independent of their contents.
void Describe(HWND control, MSAAPROPID property, const wchar_t* text) {
    IAccPropServices* props = nullptr;
    if (control && SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&props)))) {
        props->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, property, text);
        props->Release();
    }
}


enum class Page { Main, Parts, Folder, Licences, Review, Mods, Remove, Working, Result, Startup };
constexpr UINT_PTR startupTimer = 1;
enum Id {
    Install = 100, Parts, Folder, Repair, Uninstall, Licences, Close, Details,
    Defaults, Accept, Cancel, Browse, Check, KeepMaps, RemoveMaps, Back,
    StartGame, Path, Text, Location, FirstPart
};
constexpr int partCount = static_cast<int>(std::size(ub::parts::choices));
constexpr int settings = FirstPart + partCount;
constexpr const wchar_t* labels[] = {
    L"FRAME RATE", L"PERFORMANCE", L"GRAPHICS", L"GLASS", L"INTERFACE", L"SOUND", L"UNINSTALL ENTRY"
};
constexpr const wchar_t* hints[] = {
    L"Keeps game speed steady as the frame rate changes.",
    L"Reduces CPU work and pauses during loading.",
    L"Adds reflections, shadows and picture settings.",
    L"Keeps broken glass on the ground for longer.",
    L"Improves controller prompts, menus and text.",
    L"Adds 3D headphone sound, surround sound and Windows spatial audio.",
    L"Lists Unbound under Installed apps in Windows Settings, so you can uninstall it there."
};
static_assert(std::size(labels) == partCount + 1 && std::size(hints) == std::size(labels));

struct Control {
    int id;
    HWND window;
    RectF rect;
    std::wstring label;
    bool row() const { return id == Location || id >= FirstPart; }
    bool edit() const { return id == Text || id == Path; }
};

struct InstallerWindow {
    HINSTANCE hInst{};
    HWND hwnd{}, heading{}, status{}, pathEdit{}, reader{};
    HFONT editFont{};
    HBRUSH editBrush{};
    art::Artwork assets;
    GuiLaunchOptions launchOpt;
    std::vector<Control> items;
    std::vector<DetectedGame> detected;
    GameInspection inspection;
    std::optional<unsigned> selection;
    unsigned draft{};
    bool registration{}, draftReg{}, inspectReady{}, busy{}, autoStartPending{};
    bool contrast{}, details{}, failed{}, preview{}, layingOut{};
    int width = 960, height = 600, active{}, pressed{}, progressPct{}, arrowDirection = 1;
    Page page = Page::Main;
    ActionKind action{};
    std::wstring path, log, title, section, message, outcome, reading, stage;
    startup::Log previousLog;
    startup::Result startupResult;
    unsigned installedParts{};
    bool offerLaunch{};
    ULONGLONG checkUntil{};
    std::thread worker;
    std::atomic<unsigned> inspectGen{};

    ~InstallerWindow() {
        if (worker.joinable()) worker.join();
        if (editFont) DeleteObject(editFont);
        if (editBrush) DeleteObject(editBrush);
    }

    RECT Pixels(RectF r) const {
        auto x = [&](float value) { return static_cast<LONG>(value * width / 960.f + .5f); };
        auto y = [&](float value) { return static_cast<LONG>(value * height / 600.f + .5f); };
        return {x(r.X), y(r.Y), x(r.GetRight()), y(r.GetBottom())};
    }

    void Place(HWND child, RectF r) {
        RECT p = Pixels(r);
        SetWindowPos(child, nullptr, p.left, p.top, p.right-p.left, p.bottom-p.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_SHOWWINDOW);
        if (child == pathEdit) InsetText(child);
    }

    void Refresh() {
        InvalidateRect(hwnd, nullptr, FALSE);
        for (const auto& item : items)
            if (item.edit()) InvalidateRect(item.window, nullptr, FALSE);
    }

    int InsetText(HWND edit) {
        RECT rc{};
        GetClientRect(edit, &rc);
        int pad = MulDiv(height, 7, 600);
        InflateRect(&rc, -pad, -pad);
        HDC dc = GetDC(edit);
        auto old = SelectObject(dc, editFont);
        TEXTMETRICW metrics{};
        GetTextMetricsW(dc, &metrics);
        SelectObject(dc, old);
        ReleaseDC(edit, dc);
        int line = std::max(1L, metrics.tmHeight);
        int rows = std::max(1L, (rc.bottom - rc.top) / line);
        rc.bottom = rc.top + rows * line;
        SendMessageW(edit, EM_SETRECTNP, 0, reinterpret_cast<LPARAM>(&rc));
        return rows;
    }

    void FitReader() {
        int rows = InsetText(reader);
        bool scroll = SendMessageW(reader, EM_GETLINECOUNT, 0, 0) > rows;
        if (scroll != ((GetWindowLongW(reader, GWL_STYLE) & WS_VSCROLL) != 0)) {
            ShowScrollBar(reader, SB_VERT, scroll);
            InsetText(reader);
        }
    }

    Control* Find(int id) {
        for (auto& item : items) if (item.id == id) return &item;
        return nullptr;
    }

    std::wstring GetPath() const {
        std::wstring value(GetWindowTextLengthW(pathEdit) + 1, L'\0');
        value.resize(GetWindowTextW(pathEdit, value.data(), static_cast<int>(value.size())));
        return value;
    }

    void AppendLog(const std::wstring& line) {
        if (!log.empty()) log += L"\r\n";
        log += line;
        if (page == Page::Working && details) {
            int end = GetWindowTextLengthW(reader);
            SendMessageW(reader, EM_SETSEL, end, end);
            SendMessageW(reader, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>((L"\r\n" + line).c_str()));
            FitReader();
            SendMessageW(reader, EM_SCROLLCARET, 0, 0);
        }
    }

    void StartInspection(const std::wstring& dir, bool keepPage = false) {
        if (busy) return;
        if (dir != path) selection.reset();
        path = dir;
        inspectReady = false;
        unsigned generation = ++inspectGen;
        if (!keepPage || page == Page::Main) Show(Page::Main, Folder);
        if (preview) return;
        if (worker.joinable()) worker.join();
        worker = std::thread([this, dir, generation] {
            auto result = std::make_unique<GameInspection>(InspectGameFolder(dir));
            if (inspectGen == generation && PostMessageW(hwnd, WM_APP_INSPECT_DONE, generation,
                                                        reinterpret_cast<LPARAM>(result.get()))) result.release();
        });
    }

    std::wstring Primary() const {
        if (inspection.interruptedInstall) return L"RESUME INSTALL";
        return inspection.unboundInstalled ? L"UPDATE" : L"INSTALL";
    }

    std::wstring Summary() const {
        const auto& info = inspection;
        if (!inspectReady) return L"Checking the game files.";
        if (info.gameRunning) return L"Mirror's Edge is running. Close it to continue.";
        if (!info.exeFound) return path.empty() ?
            L"Setup couldn't find Mirror's Edge. Choose your game folder." :
            L"Setup couldn't find MirrorsEdge.exe in this folder. Choose another game folder.";
        if (!info.exeVerified) return info.exeSha256.empty() ?
            L"Setup couldn't read MirrorsEdge.exe. Check the game folder." :
            L"This version of Mirror's Edge isn't supported. Install and repair require version 1.0.1.0 on Steam.";
        if (info.interruptedInstall)
            return L"Installation was interrupted.\nResume, repair or uninstall Unbound.";
        std::wstring first = info.unboundInstalled ? L"Unbound" +
            (info.installedVersion.empty() ? std::wstring() : L" " + info.installedVersion) + L" is installed." :
            L"Mirror's Edge 1.0.1.0 found.";
        if (!info.modNotes.empty()) return first + L"\nReview the other mods before continuing.";
        if (info.needsAdmin) return first + L"\nYou need administrator permission to change this folder.";
        if (info.unboundInstalled) return first + (launchOpt.resetIni ?
            L"\nUpdating resets your settings." : L"\nUpdating keeps your settings.");
        unsigned count = std::popcount(selection.value_or(info.parts) & ub::parts::Players);
        if (count == partCount) return first + L"\nSetup will install all six parts.";
        if (!count) return first + L"\nSetup will install only the core files.";
        return first + L"\nSetup will install " + std::to_wstring(count) + L" of 6 parts.";
    }

    std::wstring Report() const {
        const auto& info = inspection;
        std::wstring text = path.empty() ? L"No Steam, GOG or EA installation found." : path + L"\r\n" + info.exeStatusText;
        if (info.exeVerified) {
            text += L"\r\nParts for Install or Update: " + PartsList(selection.value_or(info.parts)) + L".";
            text += L"\r\nRepair keeps the current parts.";
        }
        if (info.unboundInstalled) {
            text += L"\r\nUnbound " + info.installedVersion + L" is installed.";
            text += launchOpt.resetIni ? L" Updating resets unbound.ini." : L" Updating keeps your unbound.ini settings.";
        }
        for (const auto& file : info.repairFiles)
            text += L"\r\nMissing or changed. Run Repair for " + file + L".";
        if (info.interruptedInstall) text += L"\r\nInstallation was interrupted. Resume, repair or uninstall.";
        if (info.gameRunning) text += L"\r\nClose the game, then choose Check Again.";
        if (info.needsAdmin) text += L"\r\nAdministrator permission is needed to write to this folder.";
        for (const auto& note : info.modNotes) text += L"\r\n\r\n" + note;
        return text;
    }

    void UpdateStatus() {
        if (page == Page::Parts) {
            if (active >= FirstPart) message = hints[active - FirstPart];
            else message = L"All six parts are recommended. Repair keeps the current parts.";
        } else if (page == Page::Working) {
            bool remove = action == ActionKind::Uninstall;
            stage = progressPct < 15 ? L"Checking game files" :
                remove ? (progressPct < 70 ? L"Removing Unbound" : L"Restoring backups") :
                progressPct < 25 ? L"Checking installed parts" :
                progressPct < 40 ? L"Backing up files" :
                progressPct < 90 ? L"Installing files" : L"Finishing installation";
            message = stage + L" " + std::to_wstring(progressPct) + L"%";
            CharUpperBuffW(stage.data(), static_cast<DWORD>(stage.size()));
        }
        SetWindowTextW(status, message.c_str());
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, status, OBJID_CLIENT, CHILDID_SELF);
    }

    void Focus(int id) {
        auto item = Find(id);
        if (!item) return;
        active = id;
        if (!preview && GetActiveWindow() == hwnd && GetFocus() != item->window)
            SetFocus(item->window);
        UpdateStatus();
        Refresh();
    }

    void Move(int direction) {
        int count = static_cast<int>(items.size());
        for (int i = 0; i < count; ++i)
            if (items[i].id == active) {
                Focus(items[(i + count + direction) % count].id);
                break;
            }
    }

    bool Enabled(int id) const {
        return id == settings ? draftReg : (draft & ub::parts::choices[id - FirstPart].bit) != 0;
    }

    std::wstring FolderValue() const {
        auto value = GetPath();
        for (size_t i = 0; i < detected.size(); ++i) {
            const auto& game = detected[i];
            if (game.rootDir != value) continue;
            auto source = game.source;
            CharUpperBuffW(source.data(), static_cast<DWORD>(source.size()));
            if (source != L"STEAM" && source != L"EA" && source != L"GOG") source = L"FOLDER";
            if (detected.size() > 1) source += L" " + std::to_wstring(i+1) + L" / " + std::to_wstring(detected.size());
            return source;
        }
        return value.empty() ? L"NONE" : L"CUSTOM";
    }

    void AnnounceValue(Control& item) {
        auto value = item.id == Location ? FolderValue() : Enabled(item.id) ? L"ON" : L"OFF";
        SetWindowTextW(item.window, (item.label + L", " + value).c_str());
        Describe(item.window, PROPID_ACC_VALUE, value.c_str());
        Describe(item.window, PROPID_ACC_DESCRIPTION, item.id == Location ?
                 L"Choose a folder with the left and right arrows." : hints[item.id - FirstPart]);
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, item.window, OBJID_CLIENT, CHILDID_SELF);
        NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, item.window, OBJID_CLIENT, CHILDID_SELF);
    }

    void Adjust(int id, int direction) {
        if (id == Location) {
            auto value = GetPath();
            int n = static_cast<int>(detected.size());
            if (!n) { Focus(Path); return; }
            int current = direction > 0 ? -1 : 0;
            for (int i = 0; i < n; ++i) if (detected[i].rootDir == value) current = i;
            SetWindowTextW(pathEdit, detected[(current + direction + n) % n].rootDir.c_str());
        } else if (id == settings) draftReg = !draftReg;
        else draft ^= ub::parts::choices[id - FirstPart].bit;
        AnnounceValue(*Find(id));
        Refresh();
    }

    void Add(int id, std::wstring label, RectF r) {
        HWND child = GetDlgItem(hwnd, id);
        if (!child) {
            child = CreateWindowExW(WS_EX_TRANSPARENT, L"BUTTON", nullptr, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                    0, 0, 1, 1, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
            SetWindowSubclass(child, ButtonProc, 1, reinterpret_cast<DWORD_PTR>(this));
        }
        items.push_back({id, child, r, std::move(label)});
        auto& item = items.back();
        if (item.row()) AnnounceValue(item);
        else if (!item.edit()) SetWindowTextW(child, item.label.c_str());
        Place(child, r);
    }

    void Buttons(std::initializer_list<std::pair<int, std::wstring>> buttons) {
        float x = 833;
        std::vector<Control> row;
        for (auto it = buttons.end(); it != buttons.begin();) {
            const auto& [id, label] = *--it;
            float w = std::max(52.f, 18.f + 12.4f * static_cast<float>(label.size()));
            x -= w;
            row.push_back({id, nullptr, {x, 471, w, 28}, label});
            x -= 20;
        }
        for (auto it = row.rbegin(); it != row.rend(); ++it) Add(it->id, it->label, it->rect);
    }

    void Read(const std::wstring& content, const wchar_t* name, RectF r, bool bottom = false) {
        Add(Text, L"", r);
        Describe(reader, PROPID_ACC_NAME, name);
        SetWindowTextW(reader, content.c_str());
        FitReader();
        int caret = bottom ? GetWindowTextLengthW(reader) : 0;
        SendMessageW(reader, EM_SETSEL, caret, caret);
        SendMessageW(reader, EM_SCROLLCARET, 0, 0);
    }

    void Menu() {
        section = L"MIRROR'S EDGE";
        title = L"UNBOUND";
        message = Summary();
        auto entry = [&](Id id, const std::wstring& name) {
            Add(id, name, {289, 250 + 37.f * items.size(), 321, 37});
        };
        bool canChange = inspectReady && !inspection.gameRunning;
        bool installed = inspection.unboundInstalled || inspection.interruptedInstall;
        if (inspectReady && inspection.gameRunning) entry(Check, L"CHECK AGAIN");
        if (canChange && inspection.exeVerified) entry(Install, Primary());
        if (inspectReady && inspection.exeVerified) entry(Parts, L"WHAT TO INSTALL");
        entry(Folder, L"GAME FOLDER");
        if (canChange && installed && inspection.exeVerified) entry(Repair, L"REPAIR");
        if (canChange && installed) entry(Uninstall, L"UNINSTALL");
        entry(Licences, L"LICENCES");
        entry(Close, L"CLOSE");
        if (inspectReady) Add(Details, L"DETAILS", {801,532,95,27});
    }

    void Show(Page next, int focus = 0) {
        if (page == Page::Startup && next != page) KillTimer(hwnd,startupTimer);
        layingOut = true;
        for (auto& item : items) ShowWindow(item.window, SW_HIDE);
        items.clear();
        page = next;
        section = L"UNBOUND";
        message.clear();
        pressed = 0;
        switch (page) {
        case Page::Main:
            Menu();
            break;
        case Page::Parts:
            section = L"OPTIONS";
            title = L"WHAT TO INSTALL";
            for (int i = 0; i <= partCount; ++i)
                Add(FirstPart + i, labels[i], {120, 139.f + i * 32.f, 426, 32});
            Buttons({{Defaults,L"DEFAULTS"}, {Accept,L"OK"}, {Cancel,L"CANCEL"}});
            break;
        case Page::Folder:
            section = L"OPTIONS";
            title = L"GAME FOLDER";
            message = L"Choose the Mirror's Edge folder or its Binaries folder.";
            Add(Location, L"INSTALLATION", {120,139,426,32});
            Add(Path, L"", {122,216,714,90});
            Buttons({{Browse,L"BROWSE"}, {Check,L"CHECK AGAIN"}, {Cancel,L"CANCEL"}});
            break;
        case Page::Licences:
            title = L"LICENCES";
            Read(reading, L"Licences and credits", {122,143,714,299});
            Buttons({{Back,L"BACK"}});
            break;
        case Page::Review:
            title = !inspection.exeVerified && !inspection.exeSha256.empty() ? L"UNSUPPORTED VERSION" : L"GAME FILES";
            Read(Report(), L"Game file checks", {122,143,714,299});
            Buttons({{Folder,L"GAME FOLDER"}, {Back,L"BACK"}});
            break;
        case Page::Mods:
            title = L"OTHER MODS";
            message = L"Continue with these changes or cancel to keep your current setup.";
            Read(reading, L"Other mods in Binaries", {122,192,714,250});
            Buttons({{Accept,L"CONTINUE"}, {Cancel,L"CANCEL"}});
            break;
        case Page::Remove:
            title = L"UNINSTALL";
            message = L"Remove Unbound and the prepared maps?\n\n"
                      L"The maps in %LOCALAPPDATA%\\Unbound\\city take up about 4.5 GB for a full set. "
                      L"All buildings can prepare them again.\n\n"
                      L"Setup leaves any folder you chose with CityFolder in unbound.ini untouched.";
            Buttons({{RemoveMaps,L"REMOVE ALL"}, {KeepMaps,L"KEEP MAPS"}, {Cancel,L"CANCEL"}});
            break;
        case Page::Working:
            title = action == ActionKind::Uninstall ? L"UNINSTALLING" :
                    action == ActionKind::Repair ? L"REPAIRING" :
                    inspection.unboundInstalled ? L"UPDATING" : L"INSTALLING";
            if (details) Read(log, L"Installation log", {122,248,714,191}, true);
            Buttons({{Details,details ? L"HIDE DETAILS" : L"DETAILS"}});
            break;
        case Page::Result:
            title = failed ? L"FAILED" : L"DONE";
            message = outcome;
            if (details) Read(log, L"Installation log", {122,225,714,214}, true);
            if (!failed && action != ActionKind::Uninstall)
                Buttons({{StartGame,offerLaunch ? L"START THE GAME" : L"CHECK STARTUP"},
                         {Details,details ? L"HIDE DETAILS" : L"DETAILS"}, {Back,L"BACK"}, {Close,L"CLOSE"}});
            else Buttons({{Details,details ? L"HIDE DETAILS" : L"DETAILS"}, {Back,L"BACK"}, {Close,L"CLOSE"}});
            break;
        case Page::Startup:
            title = L"FIRST START";
            message = startupResult.summary;
            Read(startupResult.details,L"Startup report",{122,199,714,240});
            Buttons({{Check,L"CHECK AGAIN"}, {Back,L"BACK"}, {Close,L"CLOSE"}});
            break;
        }
        SetWindowTextW(heading, (section + L" " + title).c_str());
        PlaceLabels();
        layingOut = false;
        Focus(Find(focus) ? focus : items.front().id);
    }

    void PlaceLabels() {
        Place(heading, page == Page::Main ? RectF(307,108,295,90) : RectF(112,38,710,80));
        Place(status, page == Page::Main ? RectF(638,122,292,150) :
                      page == Page::Parts || page == Page::Folder ? RectF(561,138,277,75) :
                      RectF(122,144,716,page == Page::Result ? 76.f : 44.f));
    }

    bool RelaunchElevated(ActionKind requested) {
        std::wstring self = GetSelfExePath();
        std::wstring dir = inspection.gameRoot;
        std::wstring params = L"/elevated-run /dir " + QuoteArg(dir);
        if (requested == ActionKind::Repair) params += L" /repair";
        else if (requested == ActionKind::Uninstall) params += L" /uninstall";
        else params += L" /install";
        if (selection && requested == ActionKind::Install) params += L" /parts " + PartsList(*selection);
        if (launchOpt.resetIni) params += L" /reset-ini";
        if (registration) {
            params += L" /register-uninstall";
        }

        SHELLEXECUTEINFOW sei{};
        sei.cbSize       = sizeof(sei);
        sei.fMask        = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd         = hwnd;
        sei.lpVerb       = L"runas";
        sei.lpFile       = self.c_str();
        sei.lpParameters = params.c_str();
        sei.nShow        = SW_SHOWNORMAL;

        if (!ShellExecuteExW(&sei)) {
            DWORD err = GetLastError();
            if (err != ERROR_CANCELLED) {
                AppendLog(L"Elevation failed: " + FormatWin32Error(err));
            } else {
                AppendLog(L"Administrator permission was cancelled.");
            }
            return false;
        }
        if (sei.hProcess) CloseHandle(sei.hProcess);
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return true;
    }


    void StartAction(ActionKind requested, int answer = 0) {
        if (busy || !inspectReady || preview) return;
        action = requested;
        if (path.empty() || !PathEqualsInsensitive(ResolveGameRoot(path), inspection.gameRoot) ||
            inspection.gameRunning || IsGameProcessRunning(inspection.exePath)) {
            StartInspection(path);
            return;
        }
        if (action != ActionKind::Uninstall && !inspection.exeVerified) {
            Show(Page::Review, Back);
            return;
        }
        if (inspection.needsAdmin && !IsProcessElevated()) {
            log = L"This folder requires administrator permission.";
            if (!RelaunchElevated(action)) {
                failed = details = true;
                outcome = L"Setup couldn't restart with administrator permission.";
                Show(Page::Result, Back);
            }
            return;
        }
        if (!answer && action == ActionKind::Uninstall) {
            Show(Page::Remove, Cancel);
            return;
        }
        if (!answer && !inspection.modNotes.empty()) {
            reading.clear();
            for (const auto& note : inspection.modNotes) reading += note + L"\r\n\r\n";
            Show(Page::Mods, Cancel);
            return;
        }

        ActionOptions opt;
        opt.action = action;
        opt.gameDir = inspection.gameRoot;
        opt.registerUninstall = registration;
        opt.resetIni = launchOpt.resetIni;
        if (action == ActionKind::Install) opt.parts = selection;
        if (action == ActionKind::Uninstall) opt.removeCityCache = answer == RemoveMaps;
        else opt.reviewedMods = inspection.modNotes;
        busy = true;
        details = false;
        progressPct = 0;
        log.clear();
        Show(Page::Working, Details);
        if (worker.joinable()) worker.join();
        worker = std::thread([this, opt] {
            auto result = std::make_unique<ActionResult>(ExecuteAction(opt, [this](int pct, const std::wstring& line) {
                auto copy = std::make_unique<std::wstring>(line);
                if (PostMessageW(hwnd, WM_APP_PROGRESS, pct, reinterpret_cast<LPARAM>(copy.get()))) copy.release();
            }));
            if (PostMessageW(hwnd, WM_APP_ACTION_DONE, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
        });
    }

    void Finish(const ActionResult& result) {
        busy = false;
        failed = result.exitCode != kExitOk;
        bool warnings = !result.warnings.empty();
        details = details || failed || warnings;
        outcome = failed ? L"Setup couldn't finish." :
            warnings ? L"Setup finished with warnings." :
            action == ActionKind::Uninstall ? L"Unbound has been uninstalled." :
            action == ActionKind::Repair ? L"Unbound has been repaired." :
            inspection.unboundInstalled ? (launchOpt.resetIni ? L"Unbound was updated and your settings were reset." :
                                            L"Unbound was updated and your settings were kept.") :
            L"Unbound has been installed.";
        if (!failed && action != ActionKind::Uninstall) {
            installedParts = result.installedParts;
            if (!preview) previousLog = startup::ReadLog(inspection.binariesDir);
            // Never start Steam or the game with Setup's admin rights.
            offerLaunch = !IsProcessElevated() && !previousLog.blocked;
            outcome += offerLaunch ? L"\nStart the game through Steam here to check Unbound." :
                                     L"\nStart the game in Steam, then choose Check Startup.";
        }
        if (!result.summary.empty() && log.find(result.summary) == std::wstring::npos) AppendLog(result.summary);
        selection.reset();
        Show(Page::Result, Close);
    }

    void CheckStartup(bool begin, bool launch = false) {
        if (preview) return;
        if (begin) checkUntil = GetTickCount64() + 120000;
        auto& bins = inspection.binariesDir;
        auto result = startup::Check(previousLog,startup::ReadLog(bins),GetTickCount64() >= checkUntil);
        if (auto missing = startup::Missing(bins,installedParts); !missing.empty()) {
            result = {L"Check the installed files.",missing,true};
        } else if (launch && !result.done && !IsGameProcessRunning(inspection.exePath)) {
            offerLaunch = false;
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",L"steam://rungameid/17410",
                                                        nullptr,nullptr,SW_SHOWNORMAL)) <= 32)
                result = {L"Setup couldn't open Steam.",L"Open Steam, start Mirror's Edge and choose Check Again.",true};
        }
        if (begin && !result.done && !SetTimer(hwnd,startupTimer,1000,nullptr))
            result = {L"Automatic checks are unavailable.",L"Choose Check Again at the main menu.",true};
        if (result.done) KillTimer(hwnd,startupTimer);
        else result = {L"Waiting for Unbound to start.",
                       L"Start the game in Steam if it isn't open. Setup checks this folder for two minutes.\r\n\r\n" + bins,false};
        if (!begin && !result.done) return;
        startupResult = std::move(result);
        Show(Page::Startup,begin ? Close : active);
    }

    void OpenLicences() {
        std::span<const uint8_t> data;
        reading.clear();
        if (LoadEmbeddedResource(IDR_PAYLOAD_LICENCES, data)) {
            auto source = Utf8ToWide({reinterpret_cast<const char*>(data.data()), data.size()});
            for (auto c : source) {
                if (c == L'\n' && !reading.empty() && reading.back() != L'\r') reading += L'\r';
                reading += c;
            }
        }
        if (reading.empty()) reading = L"Setup couldn't open the included licences.";
        Show(Page::Licences);
    }

    void Activate(int id, int direction = 1) {
        auto item = Find(id);
        if (!item) return;
        if (!inspectReady) autoStartPending = false;
        if (item->row()) {
            Adjust(id, direction);
            return;
        }
        switch (id) {
        case StartGame: CheckStartup(true,offerLaunch); break;
        case Install: StartAction(ActionKind::Install); break;
        case Repair: StartAction(ActionKind::Repair); break;
        case Uninstall: StartAction(ActionKind::Uninstall); break;
        case Parts:
            draft = selection.value_or(inspection.parts);
            draftReg = registration;
            Show(Page::Parts);
            break;
        case Defaults:
            draft = ub::parts::Players;
            draftReg = false;
            for (auto& control : items) if (control.row()) AnnounceValue(control);
            Focus(FirstPart);
            break;
        case Accept:
            if (page == Page::Parts) {
                selection = draft;
                registration = draftReg;
                Show(Page::Main, Parts);
            } else StartAction(action, id);
            break;
        case Folder:
            SetWindowTextW(pathEdit, path.c_str());
            Show(Page::Folder);
            break;
        case Browse: {
            auto picked = BrowseForFolder(hwnd, GetPath());
            if (!picked.empty()) StartInspection(ResolveGameRoot(picked));
            break;
        }
        case Path:
        case Check: {
            if (page == Page::Startup) { CheckStartup(true); break; }
            if (page == Page::Main) {
                StartInspection(path);
                break;
            }
            auto dir = GetPath();
            if (dir.empty()) {
                if (launchOpt.initialDir.empty()) detected = DiscoverGames();
                if (!detected.empty()) dir = detected.front().rootDir;
            }
            StartInspection(dir);
            break;
        }
        case Licences: OpenLicences(); break;
        case Details:
            if (page == Page::Main) Show(Page::Review, Back);
            else {
                details = !details;
                Show(page, Details);
            }
            break;
        case KeepMaps:
        case RemoveMaps:
            StartAction(ActionKind::Uninstall, id);
            break;
        case Back:
        case Cancel:
            if (page == Page::Startup) Show(Page::Result,StartGame);
            else if (page == Page::Result) StartInspection(path);
            else Show(Page::Main, page == Page::Parts ? Parts : page == Page::Folder ? Folder :
                      page == Page::Licences ? Licences : page == Page::Review ? Details :
                      page == Page::Remove ? Uninstall : action == ActionKind::Repair ? Repair : Install);
            break;
        case Close: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        }
    }

    bool Key(int key) {
        if (key == VK_ESCAPE) {
            if (page == Page::Main || page == Page::Result) Activate(Close);
            else if (page == Page::Working) { if (details) Activate(Details); }
            else Activate(Find(Cancel) ? Cancel : Back);
            return true;
        }
        if (key == VK_TAB) {
            Move(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
            return true;
        }
        auto item = Find(active);
        if (!item) return false;
        if (key == VK_RETURN) {
            if (active != Text) Activate(active);
            return true;
        }
        if (item->edit()) return false;
        if (key == VK_UP || key == VK_DOWN || key == VK_LEFT || key == VK_RIGHT) {
            int direction = key == VK_LEFT || key == VK_UP ? -1 : 1;
            if (item->row() && (key == VK_LEFT || key == VK_RIGHT)) Adjust(active, direction);
            else Move(direction);
            return true;
        }
        return false;
    }

    void Draw(Canvas& c) {
        using namespace Gdiplus;
        if (page == Page::Main) {
            auto current = Find(active);
            c.Slab(current && active != Details ? RectF(284,current->rect.Y,330,current->rect.Height) : RectF());
            c.Caps(section, Canvas::Slant, 18, {311,124,274,20}, c.paper);
            c.Caps(title, Canvas::Light, 29, {311,146,274,31}, c.paper);
            float helpWidth = inspectReady && inspection.gameRunning ? 218.f : 293.f;
            c.Paragraph(message, {929-helpWidth,123,helpWidth,147}, 17.5f, true);
            c.Caps(kAppVersion, Canvas::Body, 10, {24,556,140,24}, c.ink);
        } else {
            c.Panel();
            c.Caps(section, Canvas::Slant, 18, {114,63,720,20}, c.paper, StringAlignmentNear, true);
            c.Caps(title, Canvas::Light, 27, {114,84,720,30}, c.paper, StringAlignmentNear, true);
            if (page == Page::Parts || page == Page::Folder) {
                c.Paragraph(message, {565,139,273,243}, 17.5f, true);
                if (page == Page::Folder)
                    c.Caps(L"FULL PATH", Canvas::Body, 13, {122,185,302,24}, c.blue);
            } else if (page == Page::Working) {
                auto pct = std::to_wstring(progressPct) + L"%";
                c.Caps(stage, Canvas::Bold, 15, {124,148,610,30}, c.blue);
                c.Caps(pct, Canvas::Bold, 15, {740,148,94,30}, c.contrast ? c.ink : c.red, StringAlignmentFar);
                c.Fill(c.blue, {124,191,710,2});
                c.Fill(c.contrast ? c.selection : c.red, {124,190,7.1f*progressPct,4});
            } else if (!message.empty()) {
                c.Paragraph(message, {123,146,708,page == Page::Remove ? 295.f : page == Page::Result ? 76.f : 46.f}, 18);
            }
        }
        for (const auto& item : items) {
            RectF r = item.rect;
            bool hot = item.id == active;
            if (item.edit()) {
                if (hot) {
                    r.Inflate(3,3);
                    c.Frame(c.blue, r);
                }
            } else if (page == Page::Main && item.id != Details) {
                c.Caps(item.label, Canvas::Slant, 13.3f, {311,r.Y,278,r.Height}, hot ? c.selected : c.paper);
            } else if (item.row()) {
                if (hot && c.contrast) c.Fill(c.selection, r);
                auto color = hot ? (c.contrast ? c.selected : c.red) : c.blue;
                c.Caps(item.label, hot ? Canvas::Bold : Canvas::Body, 13, {122,r.Y,196,r.Height}, color);
                c.Arrow(344, r.Y+16, true, color);
                c.Arrow(533, r.Y+16, false, color);
                c.Caps(item.id == Location ? FolderValue() : Enabled(item.id) ? L"ON" : L"OFF",
                       Canvas::Bold, 13, {365,r.Y,149,r.Height}, color);
            } else c.Button(item.label, r, hot, item.id == pressed);
        }
    }

    void Paint(HDC dc, bool print) {
        HDC buffer = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
        auto old = SelectObject(buffer, bitmap);
        {
            Canvas canvas(buffer, assets, width, height, page != Page::Main, contrast);
            Draw(canvas);
        }
        for (const auto& item : items) if (item.edit()) {
            RECT r = Pixels(item.rect);
            if (print) {
                int saved = SaveDC(buffer);
                SetViewportOrgEx(buffer, r.left, r.top, nullptr);
                IntersectClipRect(buffer, 0, 0, r.right-r.left, r.bottom-r.top);
                SendMessageW(item.window, WM_PRINT, reinterpret_cast<WPARAM>(buffer), PRF_CLIENT | PRF_NONCLIENT | PRF_ERASEBKGND);
                RestoreDC(buffer, saved);
            } else ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
        }
        BitBlt(dc, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
        SelectObject(buffer, old);
        DeleteObject(bitmap);
        DeleteDC(buffer);
    }

    void Layout() {
        RECT client{};
        GetClientRect(hwnd, &client);
        if (!client.right || !client.bottom) return;
        width = client.right;
        height = client.bottom;
        HIGHCONTRASTW hc{sizeof(hc)};
        contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
        if (editBrush) DeleteObject(editBrush);
        editBrush = CreateSolidBrush(contrast ? GetSysColor(COLOR_WINDOW) : RGB(231,240,251));
        auto old = editFont;
        editFont = CreateFontW(-MulDiv(height, 16, 600), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH, L"Archivo");
        for (HWND edit : {pathEdit, reader}) SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(editFont), FALSE);
        if (old) DeleteObject(old);
        for (const auto& item : items) Place(item.window, item.rect);
        if (Find(Text)) FitReader();
        if (!items.empty()) PlaceLabels();
        Refresh();
    }
    static LRESULT CALLBACK ButtonProc(HWND button, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
        auto self = reinterpret_cast<InstallerWindow*>(ref);
        int id = GetDlgCtrlID(button);
        // The parent paints labels and buttons together. Keep the stock hit testing and MSAA providers.
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT) {
            ValidateRect(button, nullptr);
            return 0;
        }
        if (msg == WM_LBUTTONDOWN) {
            self->arrowDirection = id == Location && GET_X_LPARAM(lp) < self->width * 240 / 960 ? -1 : 1;
        } else if (msg == WM_SETFOCUS || msg == WM_MOUSEMOVE) {
            if (!self->layingOut && self->active != id && GetActiveWindow() == self->hwnd &&
                (msg == WM_SETFOCUS || (GetFocus() != self->reader && GetFocus() != self->pathEdit)))
                self->Focus(id);
        } else if (msg == BM_SETSTATE) {
            self->pressed = wp ? id : 0;
            self->Refresh();
        }
        return DefSubclassProc(button, msg, wp, lp);
    }

    void Create() {
        assets.Load();
        selection = launchOpt.parts;
        registration = launchOpt.registerUninstall;
        auto child = [&](LPCWSTR type, int id, DWORD flags) {
            return CreateWindowExW(0, type, nullptr, WS_CHILD | flags, 0, 0, 1, 1, hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        };
        heading = child(L"STATIC", 1, SS_OWNERDRAW);
        status = child(L"STATIC", 2, SS_OWNERDRAW);
        for (auto label : {heading, status})
            SetWindowSubclass(label, ButtonProc, 1, reinterpret_cast<DWORD_PTR>(this));
        DWORD edit = WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL;
        pathEdit = child(L"EDIT", Path, edit);
        reader = child(L"EDIT", Text, edit | ES_READONLY | WS_VSCROLL);
        Describe(pathEdit, PROPID_ACC_NAME, L"Full game folder path");
        SendMessageW(reader, EM_SETLIMITTEXT, 0, 0);
        Layout();
        if (preview) return;
        // An explicit folder also carries the target across elevation.
        if (launchOpt.initialDir.empty()) detected = DiscoverGames();
        path = launchOpt.initialDir;
        if (path.empty() && !detected.empty()) path = detected.front().rootDir;
        if (!path.empty()) {
            autoStartPending = launchOpt.autoStartAction;
            StartInspection(path);
        } else {
            inspectReady = true;
            Show(Page::Main);
        }
    }

    static RECT Bounds(UINT dpi, RECT area, const RECT* at = nullptr) {
        RECT frame{};
        AdjustWindowRectExForDpi(&frame, style, FALSE, 0, dpi);
        int dx = frame.right-frame.left, dy = frame.bottom-frame.top;
        int w = std::min({MulDiv(960, dpi, 96), static_cast<int>(area.right-area.left)-dx,
                          MulDiv(area.bottom-area.top-dy, 960, 600)});
        int h = MulDiv(w, 600, 960) + dy;
        w += dx;
        LONG x = at ? at->left : (area.left + area.right - w) / 2;
        LONG y = at ? at->top : (area.top + area.bottom - h) / 2;
        x = std::clamp(x, area.left, area.right-w);
        y = std::clamp(y, area.top, area.bottom-h);
        return {x, y, x+w, y+h};
    }

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE: Create(); return 0;
        case WM_TIMER:
            if (wp == startupTimer && page == Page::Startup && !startupResult.done) CheckStartup(false);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE && inspectReady && inspection.gameRunning)
                StartInspection(path, true);
            break;
        case WM_SETFOCUS: if (!preview && !layingOut) Focus(active); return 0;
        case WM_DPICHANGED: {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(SetupIcon(hInst, SM_CXICON, HIWORD(wp))));
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(SetupIcon(hInst, SM_CXSMICON, HIWORD(wp))));
            auto suggested = reinterpret_cast<RECT*>(lp);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST), &info);
            auto r = Bounds(HIWORD(wp), info.rcWork, suggested);
            SetWindowPos(hwnd, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top, SWP_NOACTIVATE | SWP_NOZORDER);
            return 0;
        }
        case WM_SIZE:
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            if (reader && !IsIconic(hwnd)) Layout();
            return 0;
        case WM_DRAWITEM: return TRUE; // Child controls share the parent's back buffer.
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            Paint(dc, false);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wp), true); return 0;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, contrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(8,32,58));
            SetBkColor(dc, contrast ? GetSysColor(COLOR_WINDOW) : RGB(231,240,251));
            return reinterpret_cast<LRESULT>(editBrush);
        }
        case WM_COMMAND: {
            if (layingOut) return 0;
            int id = LOWORD(wp);
            auto item = Find(id);
            if (!item) return 0;
            if (HIWORD(wp) == EN_SETFOCUS && item->edit()) Focus(id);
            if (id == Path && HIWORD(wp) == EN_CHANGE) {
                AnnounceValue(*Find(Location));
                Refresh();
            }
            if (!item->edit() && HIWORD(wp) == BN_CLICKED) {
                int direction = arrowDirection;
                arrowDirection = 1;
                Activate(id, direction);
            }
            return 0;
        }
        case WM_APP_INSPECT_DONE: {
            std::unique_ptr<GameInspection> result(reinterpret_cast<GameInspection*>(lp));
            if (inspectGen != wp) return 0;
            inspection = std::move(*result);
            inspectReady = true;
            if (page == Page::Main) Show(Page::Main);
            else if (page == Page::Review) Show(Page::Review, active);
            if (autoStartPending) {
                autoStartPending = false;
                StartAction(launchOpt.initialAction);
            }
            return 0;
        }
        case WM_APP_PROGRESS: {
            std::unique_ptr<std::wstring> line(reinterpret_cast<std::wstring*>(lp));
            progressPct = std::clamp(static_cast<int>(wp), progressPct, 100);
            AppendLog(*line);
            UpdateStatus();
            Refresh();
            return 0;
        }
        case WM_APP_ACTION_DONE: {
            std::unique_ptr<ActionResult> result(reinterpret_cast<ActionResult*>(lp));
            Finish(*result);
            return 0;
        }
        case WM_CLOSE:
            if (!busy) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY: {
            ++inspectGen;
            if (worker.joinable()) worker.join();
            MSG pending{};
            while (PeekMessageW(&pending, hwnd, WM_APP_INSPECT_DONE, WM_APP_INSPECT_DONE, PM_REMOVE))
                delete reinterpret_cast<GameInspection*>(pending.lParam);
            if (!preview) PostQuitMessage(0);
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        InstallerWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<InstallerWindow*>(cs->lpCreateParams);
            self->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<InstallerWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        }
        return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
    }
};


constexpr wchar_t windowClass[] = L"MirrorsEdgeUnboundInstallerWnd";

struct Runtime {
    ULONG_PTR token{};
    Runtime(HINSTANCE instance) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = InstallerWindow::WndProc;
        wc.hInstance = instance;
        wc.hIcon = SetupIcon(instance, SM_CXICON, GetDpiForSystem());
        wc.hIconSm = SetupIcon(instance, SM_CXSMICON, GetDpiForSystem());
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = windowClass;
        RegisterClassExW(&wc);
    }
    ~Runtime() {
        Gdiplus::GdiplusShutdown(token);
        CoUninitialize();
    }
};

} // namespace

int RunGui(HINSTANCE hInst, const GuiLaunchOptions& launchOpt) {
    Runtime runtime(hInst);
    InstallerWindow win;
    win.hInst = hInst;
    win.launchOpt = launchOpt;
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    auto r = InstallerWindow::Bounds(GetDpiForSystem(), area);
    HWND hwnd = CreateWindowExW(0, windowClass, kAppTitle, style, r.left, r.top, r.right-r.left, r.bottom-r.top,
                                nullptr, nullptr, hInst, &win);
    if (!hwnd) return kExitError;
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && (msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd)) &&
            win.Key(static_cast<int>(msg.wParam))) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return kExitOk;
}

} // namespace ub_inst
