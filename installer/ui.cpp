#include "ui.h"
#include "detect.h"
#include "ini_merge.h"
#include "resource.h"
#include "util.h"
#include "version.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>

// GDI+ requires IStream/PROPID from objidl.h before gdiplus.h when WIN32_LEAN_AND_MEAN is set.
#include <objidl.h>
#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)

#include <algorithm>
#include <atomic>
#include <bit>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <initguid.h>
#include <oleacc.h>

namespace ub_inst {

namespace {

constexpr UINT WM_APP_INSPECT_DONE = WM_APP + 10;
constexpr UINT WM_APP_PROGRESS     = WM_APP + 11;
constexpr UINT WM_APP_ACTION_DONE  = WM_APP + 12;

enum ControlId : int {
    IDC_PATH_COMBO   = 1001,
    IDC_BROWSE_BTN   = 1002,
    IDC_RECHECK_BTN  = 1003,
    IDC_REG_CHECK    = 1004,
    IDC_LOG_EDIT     = 1005,
    IDC_PRIMARY_BTN  = 1006,
    IDC_REPAIR_BTN   = 1007,
    IDC_UNINST_BTN   = 1008,
    IDC_CLOSE_BTN    = 1009,
    IDC_PARTS_BTN    = 1010,
    IDC_LICENCES_BTN = 1011,
};

struct ThemeColors {
    bool     dark = false;
    COLORREF bg{};
    COLORREF card{};
    COLORREF cardBorder{};
    COLORREF editBg{};
    COLORREF text{};
    COLORREF textMuted{};
    COLORREF accent{};
    COLORREF accentHover{};
    COLORREF accentPress{};
    COLORREF accentText{};
    COLORREF btnBg{};
    COLORREF btnHover{};
    COLORREF btnPress{};
    COLORREF btnBorder{};
    COLORREF btnDisabledText{};
    COLORREF okColor{};
    COLORREF warnColor{};
    COLORREF errColor{};
    COLORREF progressTrack{};
};

ThemeColors MakeTheme(bool dark) {
    ThemeColors t;
    t.dark = dark;
    if (dark) {
        t.bg              = RGB(20, 22, 26);
        t.card            = RGB(29, 32, 38);
        t.cardBorder      = RGB(48, 53, 64);
        t.editBg          = RGB(23, 25, 30);
        t.text            = RGB(242, 244, 248);
        t.textMuted       = RGB(155, 163, 176);
        t.accent          = RGB(224, 42, 54);
        t.accentHover     = RGB(240, 62, 74);
        t.accentPress     = RGB(188, 30, 40);
        t.accentText      = RGB(255, 255, 255);
        t.btnBg           = RGB(39, 43, 52);
        t.btnHover        = RGB(50, 56, 68);
        t.btnPress        = RGB(32, 35, 43);
        t.btnBorder       = RGB(66, 73, 88);
        t.btnDisabledText = RGB(105, 112, 124);
        t.okColor         = RGB(52, 211, 153);
        t.warnColor       = RGB(251, 191, 36);
        t.errColor        = RGB(248, 113, 113);
        t.progressTrack   = RGB(42, 46, 56);
    } else {
        t.bg              = RGB(248, 249, 251);
        t.card            = RGB(255, 255, 255);
        t.cardBorder      = RGB(224, 228, 235);
        t.editBg          = RGB(255, 255, 255);
        t.text            = RGB(24, 26, 31);
        t.textMuted       = RGB(92, 99, 112);
        t.accent          = RGB(217, 30, 42);
        t.accentHover     = RGB(192, 22, 33);
        t.accentPress     = RGB(162, 16, 26);
        t.accentText      = RGB(255, 255, 255);
        t.btnBg           = RGB(255, 255, 255);
        t.btnHover        = RGB(241, 243, 247);
        t.btnPress        = RGB(229, 233, 240);
        t.btnBorder       = RGB(205, 211, 222);
        t.btnDisabledText = RGB(165, 171, 182);
        t.okColor         = RGB(16, 130, 92);
        t.warnColor       = RGB(178, 94, 9);
        t.errColor        = RGB(196, 30, 42);
        t.progressTrack   = RGB(226, 230, 238);
    }
    return t;
}

bool DetectSystemDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD val = 1, cb = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &cb);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && val == 0);
}

Gdiplus::Color ToGpColor(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void ApplyDwmTheme(HWND hwnd, bool dark) {
    BOOL useDark = dark ? TRUE : FALSE;
    // Attribute 20 on Windows 10 20H1+ / Windows 11, fallback 19 on older Win10 1903-1909.
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hwnd, 19, &useDark, sizeof(useDark));
    }
    // Rounded window corners on Windows 11 (DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2).
    DWORD cornerPref = 2;
    DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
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

// Painted captions have no HWND for accessibility clients to query.
void NameControl(HWND control, const wchar_t* name) {
    IAccPropServices* props = nullptr;
    if (control && SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&props)))) {
        props->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, PROPID_ACC_NAME, name);
        props->Release();
    }
}

struct InstallerWindow {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    GuiLaunchOptions launchOpt;

    UINT dpi = 96;
    ThemeColors theme;
    HBRUSH bgBrush = nullptr;
    HBRUSH cardBrush = nullptr;
    HBRUSH editBrush = nullptr;

    HFONT fontTitle = nullptr;
    HFONT fontSubtitle = nullptr;
    HFONT fontSection = nullptr;
    HFONT fontBody = nullptr;
    HFONT fontBodyBold = nullptr;
    HFONT fontMono = nullptr;

    HWND hPathCombo = nullptr;
    HWND hBrowseBtn = nullptr;
    HWND hRecheckBtn = nullptr;
    HWND hRegCheck = nullptr;
    HWND hPartsBtn = nullptr;
    HWND hLicencesBtn = nullptr;
    std::optional<unsigned> selection;
    HWND hLogEdit = nullptr;
    HWND hPrimaryBtn = nullptr;
    HWND hRepairBtn = nullptr;
    HWND hUninstBtn = nullptr;
    HWND hCloseBtn = nullptr;

    int hoverBtnId = 0;

    std::vector<DetectedGame> detected;
    GameInspection inspection;
    bool inspectReady = false;
    bool busy = false;
    int progressPct = 0;
    std::wstring progressLabel = L"Ready";
    bool autoStartPending = false;

    // Layout rectangles (in physical pixels) painted directly in WM_PAINT.
    RECT rcHeader{};
    RECT rcFolderCard{};
    RECT rcStatusCard{};
    RECT rcProgressBar{};
    RECT rcLogCard{};

    std::thread worker;
    std::atomic<uint64_t> inspectGen{0};

    int S(int px) const { return MulDiv(px, static_cast<int>(dpi), 96); }

    ~InstallerWindow() {
        if (worker.joinable()) worker.join();
        DestroyFonts();
        DestroyBrushes();
    }

    void DestroyBrushes() {
        if (bgBrush)   { DeleteObject(bgBrush);   bgBrush = nullptr; }
        if (cardBrush) { DeleteObject(cardBrush); cardBrush = nullptr; }
        if (editBrush) { DeleteObject(editBrush); editBrush = nullptr; }
    }

    void DestroyFonts() {
        auto del = [](HFONT& f) { if (f) { DeleteObject(f); f = nullptr; } };
        del(fontTitle);
        del(fontSubtitle);
        del(fontSection);
        del(fontBody);
        del(fontBodyBold);
        del(fontMono);
    }

    HFONT MakeFont(int pt, int weight, const wchar_t* face) const {
        int h = -MulDiv(pt, static_cast<int>(dpi), 72);
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, face);
    }

    void RebuildFonts() {
        DestroyFonts();
        fontTitle    = MakeFont(16, FW_SEMIBOLD, L"Segoe UI");
        fontSubtitle = MakeFont(9,  FW_NORMAL,   L"Segoe UI");
        fontSection  = MakeFont(10, FW_SEMIBOLD, L"Segoe UI");
        fontBody     = MakeFont(9,  FW_NORMAL,   L"Segoe UI");
        fontBodyBold = MakeFont(9,  FW_SEMIBOLD, L"Segoe UI");
        fontMono     = MakeFont(9,  FW_NORMAL,   L"Consolas");

        auto setF = [](HWND c, HFONT f) { if (c && f) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };
        setF(hPathCombo, fontBody);
        setF(hBrowseBtn, fontBody);
        setF(hRecheckBtn, fontBody);
        setF(hRegCheck, fontBody);
        setF(hPartsBtn, fontBody);
        setF(hLicencesBtn, fontBody);
        setF(hLogEdit, fontMono);
        setF(hPrimaryBtn, fontBodyBold);
        setF(hRepairBtn, fontBody);
        setF(hUninstBtn, fontBody);
        setF(hCloseBtn, fontBody);
    }

    void ApplyTheme(bool dark) {
        theme = MakeTheme(dark);
        DestroyBrushes();
        bgBrush   = CreateSolidBrush(theme.bg);
        cardBrush = CreateSolidBrush(theme.card);
        editBrush = CreateSolidBrush(theme.editBg);

        if (hwnd) ApplyDwmTheme(hwnd, dark);
        const wchar_t* themeName = dark ? L"DarkMode_Explorer" : L"Explorer";
        if (hPathCombo) SetWindowTheme(hPathCombo, dark ? L"DarkMode_CFD" : L"CFD", nullptr);
        if (hLogEdit)   SetWindowTheme(hLogEdit, themeName, nullptr);
        // Disable classic visual style on checkbox so WM_CTLCOLORSTATIC colors its text cleanly in dark mode.
        if (hRegCheck)  SetWindowTheme(hRegCheck, dark ? L"" : L"Explorer", dark ? L"" : nullptr);

        if (hwnd) {
            InvalidateRect(hwnd, nullptr, TRUE);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        }
    }

    void AppendLog(const std::wstring& line) {
        if (!hLogEdit) return;
        int len = GetWindowTextLengthW(hLogEdit);
        SendMessageW(hLogEdit, EM_SETSEL, len, len);
        std::wstring text = (len > 0 ? L"\r\n" : L"") + line;
        SendMessageW(hLogEdit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
        SendMessageW(hLogEdit, EM_SCROLLCARET, 0, 0);
    }

    void ClearLog() {
        if (hLogEdit) SetWindowTextW(hLogEdit, L"");
    }

    std::wstring GetSelectedPath() const {
        if (!hPathCombo) return {};
        int len = GetWindowTextLengthW(hPathCombo);
        if (len <= 0) return {};
        std::wstring s(static_cast<size_t>(len), L'\0');
        GetWindowTextW(hPathCombo, s.data(), len + 1);
        return s;
    }

    void UpdateButtonStates() {
        bool validExe = inspectReady && inspection.exeFound && inspection.exeVerified;
        bool running  = inspectReady && inspection.gameRunning;
        bool canInstall = !busy && validExe && !running;
        bool canRepair  = !busy && validExe && !running && (inspection.unboundInstalled || inspection.interruptedInstall);
        bool canUninst  = !busy && inspectReady && !running && (inspection.unboundInstalled || inspection.interruptedInstall);

        std::wstring primaryText = L"Install";
        if (inspectReady) {
            if (inspection.interruptedInstall) primaryText = L"Resume Install";
            else if (inspection.unboundInstalled) primaryText = L"Update";
        }
        if (inspectReady && inspection.needsAdmin && (canInstall || canRepair || canUninst)) {
            primaryText = L"\u26E8 " + primaryText; // Shield glyph cue for UAC
        }
        SetWindowTextW(hPrimaryBtn, primaryText.c_str());

        EnableWindow(hPathCombo, !busy);
        EnableWindow(hBrowseBtn, !busy);
        EnableWindow(hRecheckBtn, !busy);
        EnableWindow(hRegCheck, !busy);
        EnableWindow(hPartsBtn, !busy && inspectReady);
        auto chosen = selection.value_or(inspection.parts);
        std::wstring label = chosen == ub::parts::Players ? L"What to install (all)..." :
            L"What to install (" + std::to_wstring(std::popcount(chosen)) + L" of 5)...";
        SetWindowTextW(hPartsBtn, label.c_str());
        EnableWindow(hPrimaryBtn, canInstall);
        EnableWindow(hRepairBtn, canRepair);
        EnableWindow(hUninstBtn, canUninst);
        EnableWindow(hCloseBtn, !busy);

        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void StartInspection(const std::wstring& path, bool keepLog = false) {
        if (busy) return;
        if (!keepLog) ClearLog();
        inspectReady = false;
        uint64_t gen = ++inspectGen;
        progressLabel = L"Checking MirrorsEdge.exe checksum...";
        UpdateButtonStates();

        if (worker.joinable()) worker.join();
        worker = std::thread([this, path, gen]() {
            auto* res = new GameInspection(InspectGameFolder(path));
            if (inspectGen.load() == gen && IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_APP_INSPECT_DONE, static_cast<WPARAM>(gen), reinterpret_cast<LPARAM>(res));
            } else {
                delete res;
            }
        });
    }

    static INT_PTR CALLBACK LicencesDialog(HWND dialog, UINT msg, WPARAM wp, LPARAM) {
        if (msg == WM_INITDIALOG) {
            std::span<const uint8_t> bytes;
            if (!LoadEmbeddedResource(IDR_PAYLOAD_LICENCES, bytes) || bytes.empty()) {
                EndDialog(dialog, -1);
                return TRUE;
            }
            const auto source = Utf8ToWide({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
            std::wstring text;
            for (auto c : source) {
                if (c == L'\n' && !text.empty() && text.back() != L'\r') text += L'\r';
                text += c;
            }
            const auto edit = GetDlgItem(dialog, IDC_LICENCE_TEXT);
            NameControl(edit, L"Licences and credits");
            if (!SetWindowTextW(edit, text.c_str())) {
                EndDialog(dialog, -1);
                return TRUE;
            }
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, 0, 0);
            return FALSE;
        }
        if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
            EndDialog(dialog, LOWORD(wp));
            return TRUE;
        }
        return FALSE;
    }

    static INT_PTR CALLBACK PartsDialog(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<InstallerWindow*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<InstallerWindow*>(lp);
            SetWindowLongPtrW(dialog, DWLP_USER, lp);
        }
        if (!self) return FALSE;
        constexpr int n = static_cast<int>(std::size(ub::parts::choices));
        if (msg == WM_INITDIALOG || msg == WM_SETTINGCHANGE) {
            bool dark = self->theme.dark;
            ApplyDwmTheme(dialog, dark);
            for (int i = 0; i < n; ++i)
                SetWindowTheme(GetDlgItem(dialog, IDC_PART_FIRST + i), dark ? L"" : L"Explorer", dark ? L"" : nullptr);
            for (int id : {IDC_EVERYTHING, IDOK, IDCANCEL})
                SetWindowTheme(GetDlgItem(dialog, id), dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        }
        if (msg == WM_CTLCOLORDLG) return reinterpret_cast<INT_PTR>(self->bgBrush);
        if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
            auto dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, self->theme.text);
            SetBkColor(dc, self->theme.bg);
            return reinterpret_cast<INT_PTR>(self->bgBrush);
        }
        if (msg == WM_INITDIALOG || (msg == WM_COMMAND && LOWORD(wp) == IDC_EVERYTHING)) {
            unsigned mask = msg == WM_INITDIALOG ? self->selection.value_or(self->inspection.parts) : ub::parts::Players;
            for (int i = 0; i < n; ++i)
                CheckDlgButton(dialog, IDC_PART_FIRST + i, (mask & ub::parts::choices[i].bit) ? BST_CHECKED : BST_UNCHECKED);
            return TRUE;
        }
        if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
            if (LOWORD(wp) == IDOK) {
                unsigned mask = 0;
                for (int i = 0; i < n; ++i)
                    if (IsDlgButtonChecked(dialog, IDC_PART_FIRST + i) == BST_CHECKED) mask |= ub::parts::choices[i].bit;
                self->selection = mask;
                self->AppendLog(L"Selection for Install or Update: " + PartsList(mask) + L". Repair keeps the current parts.");
                self->UpdateButtonStates();
            }
            EndDialog(dialog, LOWORD(wp));
            return TRUE;
        }
        return FALSE;
    }

    bool RelaunchElevated(ActionKind action) {
        std::wstring self = GetSelfExePath();
        std::wstring dir = inspection.gameRoot;
        std::wstring params = L"/elevated-run /dir " + QuoteArg(dir);
        if (action == ActionKind::Repair) params += L" /repair";
        else if (action == ActionKind::Uninstall) params += L" /uninstall";
        else params += L" /install";
        if (selection && action == ActionKind::Install) params += L" /parts " + PartsList(*selection);
        if (launchOpt.resetIni) params += L" /reset-ini";
        if (SendMessageW(hRegCheck, BM_GETCHECK, 0, 0) == BST_CHECKED) {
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

    void StartAction(ActionKind action) {
        if (busy || !inspectReady) return;
        std::wstring dir = GetSelectedPath();
        if (dir.empty()) {
            AppendLog(L"Please select a Mirror's Edge folder first.");
            return;
        }

        if (!PathEqualsInsensitive(ResolveGameRoot(dir), inspection.gameRoot)) {
            StartInspection(dir);
            return;
        }
        // Re-check running game quickly before starting.
        if (inspection.gameRunning || IsGameProcessRunning(inspection.exePath)) {
            AppendLog(L"Mirror's Edge is currently running. Please close the game first, then click Recheck.");
            StartInspection(dir);
            return;
        }

        // Elevate on demand ONLY when the selected folder requires administrator rights.
        if (inspection.needsAdmin && !IsProcessElevated()) {
            AppendLog(L"This folder requires administrator rights. Requesting elevation...");
            RelaunchElevated(action);
            return;
        }

        ActionOptions opt;
        if (action == ActionKind::Uninstall) {
            int answer = MessageBoxW(hwnd,
                L"Also remove prepared maps from %LOCALAPPDATA%\\Unbound\\city?\n\n"
                L"This frees about 4.4 GB for a full set. All buildings can prepare them again. "
                L"A folder of your own from CityFolder in unbound.ini is not touched.",
                L"Remove prepared maps?", MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON2);
            if (answer != IDYES && answer != IDNO) return;
            opt.removeCityCache = answer == IDYES;
        } else {
            opt.reviewedMods = inspection.modNotes;
            if (!inspection.modNotes.empty()) {
                std::wstring message;
                for (const auto& note : inspection.modNotes) message += note + L"\n\n";
                message += L"Press OK to continue or Cancel to keep your current setup.";
                if (MessageBoxW(hwnd, message.c_str(), L"Other mods in Binaries", MB_ICONINFORMATION | MB_OKCANCEL | MB_DEFBUTTON2) != IDOK)
                    return;
            }
        }
        busy = true;
        progressPct = 0;
        progressLabel = (action == ActionKind::Uninstall) ? L"Uninstalling..." :
                        (action == ActionKind::Repair)    ? L"Repairing..." : L"Installing...";
        ClearLog();
        UpdateButtonStates();

        opt.gameDir           = inspection.gameRoot;
        if (action == ActionKind::Install) opt.parts = selection;
        opt.action            = action;
        opt.registerUninstall = (SendMessageW(hRegCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
        opt.resetIni          = launchOpt.resetIni;

        if (worker.joinable()) worker.join();
        worker = std::thread([this, opt]() {
            ActionResult* res = new ActionResult(ExecuteAction(opt, [this](int pct, const std::wstring& msg) {
                if (IsWindow(hwnd)) {
                    auto* copy = new std::wstring(msg);
                    PostMessageW(hwnd, WM_APP_PROGRESS, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(copy));
                }
            }));
            if (IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_APP_ACTION_DONE, 0, reinterpret_cast<LPARAM>(res));
            } else {
                delete res;
            }
        });
    }

    void Layout() {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int W = rc.right - rc.left;
        int H = rc.bottom - rc.top;
        const bool compact = H < S(490);
        int pad = S(compact ? 10 : 20);
        int gap = S(compact ? 6 : 12);

        // Header
        rcHeader = {0, 0, W, S(68)};
        MoveWindow(hLicencesBtn, W - S(222), S(18), S(88), S(30), TRUE);

        // Folder card
        int y = rcHeader.bottom + gap;
        int folderCardH = S(78);
        rcFolderCard = {pad, y, W - pad, y + folderCardH};

        int innerX = rcFolderCard.left + S(14);
        int innerR = rcFolderCard.right - S(14);
        int btnH = S(30);
        int browseW = S(88);
        int recheckW = S(82);
        int comboY = rcFolderCard.top + S(34);
        int comboW = std::max(S(160), (innerR - innerX) - browseW - recheckW - S(16));

        MoveWindow(hPathCombo, innerX, comboY, comboW, S(220), TRUE);
        MoveWindow(hBrowseBtn, innerX + comboW + S(8), comboY, browseW, btnH, TRUE);
        MoveWindow(hRecheckBtn, innerX + comboW + S(8) + browseW + S(8), comboY, recheckW, btnH, TRUE);

        // Status card
        y = rcFolderCard.bottom + gap;
        int statusCardH = S(compact ? 112 : 132);
        rcStatusCard = {pad, y, W - pad, y + statusCardH};

        // Options row (checkbox)
        y = rcStatusCard.bottom + S(10);
        int partsW = S(172);
        MoveWindow(hPartsBtn, pad, y, partsW, btnH, TRUE);
        MoveWindow(hRegCheck, pad + partsW + gap, y, W - pad * 2 - partsW - gap, btnH, TRUE);

        // Progress bar
        y += btnH + gap;
        rcProgressBar = {pad, y, W - pad, y + S(8)};

        // Footer buttons at bottom
        int footerBtnH = S(34);
        int footerY = H - pad - footerBtnH;
        int closeW = S(92);
        int uninstW = S(104);
        int repairW = S(94);
        int primaryW = S(140);

        MoveWindow(hPrimaryBtn, pad, footerY, primaryW, footerBtnH, TRUE);
        MoveWindow(hRepairBtn,  pad + primaryW + S(10), footerY, repairW, footerBtnH, TRUE);
        MoveWindow(hUninstBtn,  pad + primaryW + S(10) + repairW + S(10), footerY, uninstW, footerBtnH, TRUE);
        MoveWindow(hCloseBtn,   W - pad - closeW, footerY, closeW, footerBtnH, TRUE);

        // Activity log card fills remaining space between progress bar and footer
        int logTop = rcProgressBar.bottom + gap;
        int logBottom = footerY - gap;
        rcLogCard = {pad, logTop, W - pad, logBottom};
        MoveWindow(hLogEdit, rcLogCard.left + S(8), rcLogCard.top + S(8),
                   (rcLogCard.right - rcLogCard.left) - S(16),
                   (rcLogCard.bottom - rcLogCard.top) - S(16), TRUE);
    }

    void DrawOwnerButton(const DRAWITEMSTRUCT* dis) {
        HDC hdc = dis->hDC;
        RECT rc = dis->rcItem;
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        bool isPrimary = (dis->CtlID == IDC_PRIMARY_BTN);
        bool disabled  = (dis->itemState & ODS_DISABLED) != 0;
        bool pressed   = (dis->itemState & ODS_SELECTED) != 0;
        bool focused   = (dis->itemState & ODS_FOCUS) != 0;
        bool hovered   = (hoverBtnId == static_cast<int>(dis->CtlID)) && !disabled;

        COLORREF bgParent = (dis->CtlID == IDC_BROWSE_BTN || dis->CtlID == IDC_RECHECK_BTN) ? theme.card : theme.bg;
        COLORREF fill, border, textCol;
        if (isPrimary) {
            if (disabled) {
                fill = theme.btnBg;
                border = theme.cardBorder;
                textCol = theme.btnDisabledText;
            } else {
                fill = pressed ? theme.accentPress : (hovered ? theme.accentHover : theme.accent);
                border = fill;
                textCol = theme.accentText;
            }
        } else {
            fill = disabled ? theme.card : (pressed ? theme.btnPress : (hovered ? theme.btnHover : theme.btnBg));
            border = disabled ? theme.cardBorder : (focused ? theme.accent : theme.btnBorder);
            textCol = disabled ? theme.btnDisabledText : theme.text;
        }

        // Double-buffer button paint to eliminate flicker.
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));

        HBRUSH pbr = CreateSolidBrush(bgParent);
        RECT full{0, 0, w, h};
        FillRect(mem, &full, pbr);
        DeleteObject(pbr);

        {
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::GraphicsPath path;
            float r = static_cast<float>(S(6));
            AddRoundedRectPath(path, 0.5f, 0.5f, static_cast<float>(w - 1), static_cast<float>(h - 1), r);
            Gdiplus::SolidBrush sb(ToGpColor(fill));
            g.FillPath(&sb, &path);
            Gdiplus::Pen pen(ToGpColor(border), 1.0f);
            g.DrawPath(&pen, &path);
        }

        wchar_t text[128]{};
        GetWindowTextW(dis->hwndItem, text, static_cast<int>(std::size(text)));
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, textCol);
        HFONT oldF = static_cast<HFONT>(SelectObject(mem, isPrimary ? fontBodyBold : fontBody));
        DrawTextW(mem, text, -1, &full, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (focused) {
            RECT focus = full;
            InflateRect(&focus, -S(4), -S(4));
            DrawFocusRect(mem, &focus);
        }
        SelectObject(mem, oldF);

        BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
    }

    void Paint(HDC hdc) {
        RECT client{};
        GetClientRect(hwnd, &client);
        int W = client.right - client.left;
        int H = client.bottom - client.top;

        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(mem, bmp));

        FillRect(mem, &client, bgBrush);

        {
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            // Header surface + subtle bottom separator + Mirror's Edge red accent bar.
            Gdiplus::SolidBrush hdrBrush(ToGpColor(theme.card));
            g.FillRectangle(&hdrBrush, static_cast<INT>(rcHeader.left), static_cast<INT>(rcHeader.top),
                            static_cast<INT>(rcHeader.right - rcHeader.left), static_cast<INT>(rcHeader.bottom - rcHeader.top));
            Gdiplus::SolidBrush accentBrush(ToGpColor(theme.accent));
            g.FillRectangle(&accentBrush, static_cast<INT>(0), static_cast<INT>(0),
                            static_cast<INT>(S(5)), static_cast<INT>(rcHeader.bottom));
            Gdiplus::Pen sepPen(ToGpColor(theme.cardBorder), 1.0f);
            g.DrawLine(&sepPen, static_cast<INT>(0), static_cast<INT>(rcHeader.bottom - 1),
                       static_cast<INT>(W), static_cast<INT>(rcHeader.bottom - 1));

            auto drawCard = [&](const RECT& r) {
                Gdiplus::GraphicsPath p;
                AddRoundedRectPath(p, static_cast<float>(r.left), static_cast<float>(r.top),
                                   static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top),
                                   static_cast<float>(S(8)));
                Gdiplus::SolidBrush cb(ToGpColor(theme.card));
                Gdiplus::Pen cp(ToGpColor(theme.cardBorder), 1.0f);
                g.FillPath(&cb, &p);
                g.DrawPath(&cp, &p);
            };
            drawCard(rcFolderCard);
            drawCard(rcStatusCard);
            drawCard(rcLogCard);

            // Progress track & fill
            {
                float px = static_cast<float>(rcProgressBar.left);
                float py = static_cast<float>(rcProgressBar.top);
                float pw = static_cast<float>(rcProgressBar.right - rcProgressBar.left);
                float ph = static_cast<float>(rcProgressBar.bottom - rcProgressBar.top);
                Gdiplus::GraphicsPath track;
                AddRoundedRectPath(track, px, py, pw, ph, ph * 0.5f);
                Gdiplus::SolidBrush tb(ToGpColor(theme.progressTrack));
                g.FillPath(&tb, &track);

                int clamped = std::clamp(progressPct, 0, 100);
                if (clamped > 0) {
                    float fw = std::max(ph, pw * (static_cast<float>(clamped) / 100.0f));
                    Gdiplus::GraphicsPath fill;
                    AddRoundedRectPath(fill, px, py, fw, ph, ph * 0.5f);
                    Gdiplus::SolidBrush fb(ToGpColor(theme.accent));
                    g.FillPath(&fb, &fill);
                }
            }
        }

        SetBkMode(mem, TRANSPARENT);

        // Header text
        {
            HFONT old = static_cast<HFONT>(SelectObject(mem, fontTitle));
            SetTextColor(mem, theme.text);
            RECT rTitle{S(20), S(12), W - S(230), S(40)};
            DrawTextW(mem, kAppTitle, -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(mem, fontSubtitle);
            SetTextColor(mem, theme.textMuted);
            RECT rSub{S(20), S(40), W - S(230), S(60)};
            DrawTextW(mem, kAppSubtitle, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            RECT rVer{W - S(128), S(18), W - S(20), S(48)};
            std::wstring verText = std::wstring(L"v") + kAppVersion;
            if (IsProcessElevated()) verText += L" (Admin)";
            DrawTextW(mem, verText.c_str(), -1, &rVer, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(mem, old);
        }

        // Folder card label
        {
            HFONT old = static_cast<HFONT>(SelectObject(mem, fontSection));
            SetTextColor(mem, theme.text);
            RECT r{rcFolderCard.left + S(14), rcFolderCard.top + S(10), rcFolderCard.right - S(14), rcFolderCard.top + S(30)};
            DrawTextW(mem, L"Game Folder", -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(mem, old);
        }

        // Status card contents
        {
            int x = rcStatusCard.left + S(14);
            int rEdge = rcStatusCard.right - S(14);
            int y = rcStatusCard.top + S(10);

            HFONT old = static_cast<HFONT>(SelectObject(mem, fontSection));
            SetTextColor(mem, theme.text);
            RECT rHdr{x, y, rEdge, y + S(20)};
            DrawTextW(mem, L"Status and verification", -1, &rHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            y += S(24);

            auto drawLine = [&](const std::wstring& txt, COLORREF col, bool bold = false) {
                if (y >= rcStatusCard.bottom - S(8)) return;
                SelectObject(mem, bold ? fontBodyBold : fontBody);
                SetTextColor(mem, col);
                RECT rl{x, y, rEdge, rcStatusCard.bottom - S(8)};
                int drawnH = DrawTextW(mem, txt.c_str(), -1, &rl, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
                y += drawnH + S(4);
            };

            if (!inspectReady) {
                drawLine(progressLabel, theme.textMuted);
            } else {
                // 1. Exe verification
                if (inspection.exeVerified) {
                    drawLine(L"\u2714 " + inspection.exeStatusText, theme.okColor, true);
                } else {
                    drawLine(L"\u2716 " + inspection.exeStatusText, theme.errColor, true);
                }

                // 2. Installation state
                if (inspection.exeFound) {
                    if (inspection.interruptedInstall) {
                        drawLine(L"\u26A0 Previous installation was interrupted. Click Resume Install, Repair, or Uninstall.", theme.warnColor);
                    } else if (inspection.unboundInstalled) {
                        drawLine(L"\u2022 Mirror's Edge Unbound is installed (v" +
                                 (inspection.installedVersion.empty() ? std::wstring(kAppVersion) : inspection.installedVersion) +
                                 L"). Update keeps your unbound.ini settings.", theme.text);
                    } else if (inspection.exeVerified) {
                        drawLine(L"\u2022 Ready to install. Choose parts below or install everything.", theme.textMuted);
                    }
                }

                if (!inspection.modNotes.empty())
                    drawLine(L"\u26A0 Other mods found. Review the notes below before installing.", theme.warnColor);

                // Game running / Admin required
                if (inspection.gameRunning) {
                    drawLine(L"\u26A0 Mirror's Edge is running. Close the game and click Recheck.", theme.errColor, true);
                } else if (inspection.needsAdmin) {
                    drawLine(L"\u26E8 Administrator permission is needed to write to this folder.", theme.warnColor);
                }
            }
            SelectObject(mem, old);
        }

        BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
    }

    static LRESULT CALLBACK ButtonSubclassProc(HWND btn, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
        auto* self = reinterpret_cast<InstallerWindow*>(ref);
        if (msg == WM_MOUSEMOVE) {
            int id = GetDlgCtrlID(btn);
            if (self->hoverBtnId != id) {
                self->hoverBtnId = id;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, btn, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(btn, nullptr, FALSE);
            }
        } else if (msg == WM_MOUSELEAVE) {
            if (self->hoverBtnId == GetDlgCtrlID(btn)) {
                self->hoverBtnId = 0;
                InvalidateRect(btn, nullptr, FALSE);
            }
        }
        return DefSubclassProc(btn, msg, wp, lp);
    }

    HWND CreateModernButton(int id, const wchar_t* text) {
        HWND b = CreateWindowExW(0, L"BUTTON", text,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                 0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        SetWindowSubclass(b, ButtonSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
        return b;
    }

    void OnCreate() {
        dpi = GetDpiForWindow(hwnd);
        if (dpi == 0) dpi = 96;

        hLicencesBtn = CreateModernButton(IDC_LICENCES_BTN, L"Licences");
        NameControl(hLicencesBtn, L"Licences");
        hPathCombo  = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                      0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PATH_COMBO)), hInst, nullptr);
        hBrowseBtn  = CreateModernButton(IDC_BROWSE_BTN, L"Browse...");
        hRecheckBtn = CreateModernButton(IDC_RECHECK_BTN, L"Recheck");
        selection = launchOpt.parts;
        hPartsBtn   = CreateModernButton(IDC_PARTS_BTN, L"What to install...");
        hRegCheck   = CreateWindowExW(0, L"BUTTON", L"Add uninstall entry in Windows Settings (optional)",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                      0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_REG_CHECK)), hInst, nullptr);
        hLogEdit    = CreateWindowExW(0, L"EDIT", nullptr,
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                      0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOG_EDIT)), hInst, nullptr);
        hPrimaryBtn = CreateModernButton(IDC_PRIMARY_BTN, L"Install");
        hRepairBtn  = CreateModernButton(IDC_REPAIR_BTN, L"Repair");
        hUninstBtn  = CreateModernButton(IDC_UNINST_BTN, L"Uninstall");
        hCloseBtn   = CreateModernButton(IDC_CLOSE_BTN, L"Close");
        NameControl(hPathCombo, L"Game folder");
        COMBOBOXINFO box{sizeof(box)};
        if (GetComboBoxInfo(hPathCombo, &box)) NameControl(box.hwndItem, L"Game folder");
        NameControl(hLogEdit, L"Verification and installation log");

        if (launchOpt.registerUninstall) {
            SendMessageW(hRegCheck, BM_SETCHECK, BST_CHECKED, 0);
        }

        RebuildFonts();
        ApplyTheme(DetectSystemDarkMode());
        Layout();

        // An explicit /dir (also passed through elevation) already selects
        // the target. Avoid probing unrelated installations in that case.
        if (launchOpt.initialDir.empty()) detected = DiscoverGames();
        for (const auto& d : detected) {
            SendMessageW(hPathCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.rootDir.c_str()));
        }

        std::wstring initial = launchOpt.initialDir;
        if (initial.empty() && !detected.empty()) {
            initial = detected.front().rootDir;
        }
        if (!initial.empty()) {
            SetWindowTextW(hPathCombo, initial.c_str());
            autoStartPending = launchOpt.autoStartAction;
            StartInspection(initial);
        } else {
            inspectReady = true;
            inspection.exeStatusText = L"Mirror's Edge was not found automatically. Click Browse to choose your game folder.";
            AppendLog(L"No Steam, GOG, or EA installation detected automatically. Choose your Mirror's Edge folder.");
            UpdateButtonStates();
        }
    }

    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_CREATE:
                OnCreate();
                return 0;

            case WM_SIZE:
                Layout();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;

            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                mmi->ptMinTrackSize.x = S(560);
                mmi->ptMinTrackSize.y = S(462);
                return 0;
            }

            case WM_DPICHANGED: {
                dpi = HIWORD(wp);
                const RECT* suggested = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left, suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                RebuildFonts();
                Layout();
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }

            case WM_SETTINGCHANGE: {
                if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                    ApplyTheme(DetectSystemDarkMode());
                }
                return 0;
            }

            case WM_ERASEBKGND:
                return 1;

            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                Paint(hdc);
                EndPaint(hwnd, &ps);
                return 0;
            }

            case WM_DRAWITEM: {
                auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
                if (dis->CtlType == ODT_BUTTON) {
                    DrawOwnerButton(dis);
                    return TRUE;
                }
                break;
            }

            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                HWND ctrl = reinterpret_cast<HWND>(lp);
                if (ctrl == hLogEdit) {
                    SetTextColor(hdc, theme.text);
                    SetBkColor(hdc, theme.editBg);
                    return reinterpret_cast<LRESULT>(editBrush);
                }
                SetTextColor(hdc, theme.text);
                SetBkColor(hdc, theme.bg);
                return reinterpret_cast<LRESULT>(bgBrush);
            }

            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORLISTBOX: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, theme.text);
                SetBkColor(hdc, theme.editBg);
                return reinterpret_cast<LRESULT>(editBrush);
            }

            case WM_COMMAND: {
                int id = LOWORD(wp);
                int code = HIWORD(wp);
                if (id == IDC_LICENCES_BTN && code == BN_CLICKED) {
                    if (DialogBoxW(hInst, MAKEINTRESOURCEW(IDD_LICENCES), hwnd, LicencesDialog) == -1)
                        MessageBoxW(hwnd, L"Could not open the embedded licences.", L"Licences", MB_ICONERROR);
                    return 0;
                }
                if (id == IDC_PARTS_BTN && code == BN_CLICKED) {
                    DialogBoxParamW(hInst, MAKEINTRESOURCEW(IDD_PARTS), hwnd, PartsDialog, reinterpret_cast<LPARAM>(this));
                    return 0;
                }
                if (id == IDC_PATH_COMBO && code == CBN_EDITCHANGE) {
                    selection.reset();
                    inspectReady = false;
                    progressLabel = L"Click Recheck to verify this game folder.";
                    ++inspectGen;
                    UpdateButtonStates();
                    return 0;
                }
                if (id == IDC_BROWSE_BTN && code == BN_CLICKED) {
                    std::wstring picked = BrowseForFolder(hwnd, GetSelectedPath());
                    if (!picked.empty()) {
                        std::wstring resolved = ResolveGameRoot(picked);
                        selection.reset();
                        SetWindowTextW(hPathCombo, resolved.c_str());
                        StartInspection(resolved);
                    }
                    return 0;
                }
                if (id == IDC_RECHECK_BTN && code == BN_CLICKED) {
                    StartInspection(GetSelectedPath());
                    return 0;
                }
                if (id == IDC_PATH_COMBO && code == CBN_SELCHANGE) {
                    selection.reset();
                    int idx = static_cast<int>(SendMessageW(hPathCombo, CB_GETCURSEL, 0, 0));
                    if (idx >= 0) {
                        int len = static_cast<int>(SendMessageW(hPathCombo, CB_GETLBTEXTLEN, idx, 0));
                        if (len > 0) {
                            std::wstring s(static_cast<size_t>(len), L'\0');
                            SendMessageW(hPathCombo, CB_GETLBTEXT, idx, reinterpret_cast<LPARAM>(s.data()));
                            StartInspection(s);
                        }
                    }
                    return 0;
                }
                if (id == IDC_PRIMARY_BTN && code == BN_CLICKED) {
                    StartAction(ActionKind::Install);
                    return 0;
                }
                if (id == IDC_REPAIR_BTN && code == BN_CLICKED) {
                    StartAction(ActionKind::Repair);
                    return 0;
                }
                if (id == IDC_UNINST_BTN && code == BN_CLICKED) {
                    StartAction(ActionKind::Uninstall);
                    return 0;
                }
                if (id == IDC_CLOSE_BTN && code == BN_CLICKED) {
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    return 0;
                }
                break;
            }

            case WM_APP_INSPECT_DONE: {
                auto* res = reinterpret_cast<GameInspection*>(lp);
                if (static_cast<uint64_t>(wp) == inspectGen.load()) {
                    inspection = std::move(*res);
                    inspectReady = true;
                    if (!GetWindowTextLengthW(hLogEdit)) {
                        AppendLog(inspection.exeStatusText);
                        for (const auto& note : inspection.modNotes) AppendLog(note);
                        if (inspection.gameRunning) AppendLog(L"Close the game and click Recheck.");
                        if (inspection.interruptedInstall) AppendLog(L"Interrupted installation. Resume, repair or uninstall.");
                        if (inspection.exeVerified) AppendLog(L"Parts: " + PartsList(selection.value_or(inspection.parts)));
                    }
                    progressLabel = L"Ready";
                    UpdateButtonStates();
                    if (autoStartPending) {
                        autoStartPending = false;
                        if (inspection.exeVerified || launchOpt.initialAction == ActionKind::Uninstall) {
                            StartAction(launchOpt.initialAction);
                        }
                    }
                }
                delete res;
                return 0;
            }

            case WM_APP_PROGRESS: {
                auto* msgPtr = reinterpret_cast<std::wstring*>(lp);
                int pct = static_cast<int>(wp);
                if (pct > 0) progressPct = pct;
                AppendLog(*msgPtr);
                InvalidateRect(hwnd, &rcProgressBar, FALSE);
                delete msgPtr;
                return 0;
            }

            case WM_APP_ACTION_DONE: {
                auto* res = reinterpret_cast<ActionResult*>(lp);
                busy = false;
                progressPct = (res->exitCode == kExitOk) ? 100 : 0;
                selection.reset();
                delete res;
                // Keep the action log visible while refreshing the buttons.
                StartInspection(GetSelectedPath(), true);
                return 0;
            }

            case WM_CLOSE:
                if (busy) return 0; // Do not close mid-transaction.
                DestroyWindow(hwnd);
                return 0;

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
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

} // namespace

int RunGui(HINSTANCE hInst, const GuiLaunchOptions& launchOpt) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gdipIn;
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, nullptr);

    static constexpr wchar_t kClassName[] = L"MirrorsEdgeUnboundInstallerWnd";
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = InstallerWindow::WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    auto win = std::make_unique<InstallerWindow>();
    win->hInst = hInst;
    win->launchOpt = launchOpt;

    // Initial DPI-scaled window size centered on primary monitor work area.
    HDC screenDc = GetDC(nullptr);
    int initDpi = screenDc ? GetDeviceCaps(screenDc, LOGPIXELSX) : 96;
    if (screenDc) ReleaseDC(nullptr, screenDc);

    int w = MulDiv(680, initDpi, 96);
    int h = MulDiv(590, initDpi, 96);
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    w = std::min(w, static_cast<int>(workArea.right - workArea.left));
    h = std::min(h, static_cast<int>(workArea.bottom - workArea.top));
    int x = workArea.left + ((workArea.right - workArea.left) - w) / 2;
    int y = workArea.top  + ((workArea.bottom - workArea.top) - h) / 2;

    HWND hwnd = CreateWindowExW(
        0, kClassName, kAppTitle,
        WS_OVERLAPPEDWINDOW,
        x, y, w, h,
        nullptr, nullptr, hInst, win.get());

    if (!hwnd) {
        Gdiplus::GdiplusShutdown(gdipToken);
        CoUninitialize();
        return kExitError;
    }

    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    win.reset();
    Gdiplus::GdiplusShutdown(gdipToken);
    CoUninitialize();
    return kExitOk;
}

} // namespace ub_inst
