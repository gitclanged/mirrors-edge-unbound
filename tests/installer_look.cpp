// Test the actual HWNDs and painter. No discovery, file operations in a game folder or visible windows.
#include "../installer/ui.cpp"
#include <cstdio>
#include <stdexcept>

namespace ub_inst {
namespace {

void CheckThat(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void CheckRow(HWND child, const wchar_t* expected) {
    IAccessible* acc{};
    CheckThat(SUCCEEDED(AccessibleObjectFromWindow(child, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
                        reinterpret_cast<void**>(&acc))), "MSAA provider");
    VARIANT self{}, role{};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    BSTR name{}, value{};
    acc->get_accName(self, &name);
    acc->get_accValue(self, &value);
    acc->get_accRole(self, &role);
    acc->Release();
    bool correct = name && wcsstr(name, L"FRAME RATE") && value && !wcscmp(value, expected) &&
                   role.vt == VT_I4 && role.lVal == ROLE_SYSTEM_PUSHBUTTON;
    SysFreeString(name);
    SysFreeString(value);
    CheckThat(correct, "MSAA row name, role or value");
}

void Capture(InstallerWindow& win, const wchar_t* name, int scale, bool pictures) {
    CheckThat(!IsWindowVisible(win.hwnd), "window must be hidden");
    CheckThat(win.width == 960 * scale && win.height == 600 * scale, "unexpected size");
    for (const auto& a : win.items) {
        auto r = win.Pixels(a.rect);
        CheckThat(r.left >= 0 && r.right <= win.width && r.top >= 0 && r.bottom <= win.height, "outside client");
        for (const auto& b : win.items) if (&a != &b) {
            RECT s = win.Pixels(b.rect), overlap{};
            CheckThat(!IntersectRect(&overlap, &r, &s), "overlapping controls");
        }
    }
    if (!pictures) return;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER),win.width,-win.height,1,32,BI_RGB};
    void* pixels{};
    HBITMAP dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    auto old = SelectObject(dc, dib);
    SendMessageW(win.hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    SelectObject(dc, old);
    DeleteDC(dc);

    static const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    auto file = std::wstring(L"build\\installer_look\\") + name + L"_" + std::to_wstring(100*scale) + L".png";
    {
        Gdiplus::Bitmap image(dib, nullptr);
        CheckThat(image.Save(file.c_str(), &png) == Gdiplus::Ok, "save failed");
    }
    DeleteObject(dib);
    std::wprintf(L"%ls\n", file.c_str());
}

void Run(int scale, bool pictures) {
    InstallerWindow win;
    win.preview = true;
    win.hInst = GetModuleHandleW(nullptr);
    HWND window = CreateWindowExW(0, windowClass, kAppTitle, WS_POPUP, 0, 0, 960*scale, 600*scale,
                                  nullptr, nullptr, win.hInst, &win);
    CheckThat(window != nullptr, "hidden window");
    CheckThat(GetClassLongPtrW(window, GCLP_HICON) && GetClassLongPtrW(window, GCLP_HICONSM), "window icons");
    CheckThat(win.assets.city && win.assets.city->GetWidth() == 1920, "city resource");
    for (auto face : {&win.assets.body, &win.assets.bold, &win.assets.menu, &win.assets.title})
        CheckThat(face->handle && face->fonts.GetFamilyCount() == 1, "font resource");
    win.contrast = false;
    auto shot = [&](auto name) { Capture(win, name, scale, pictures); };
    auto main = [&](auto name) { win.Show(Page::Main); shot(name); };
    auto& game = win.inspection;
    win.inspectReady = true;
    win.path = L"D:\\Games\\SteamLibrary\\steamapps\\common\\Mirror's Edge";
    win.detected = {{win.path,L"Steam"}, {L"D:\\Games\\Mirror's Edge",L"GOG"}};
    game.exeFound = game.exeVerified = true;
    game.exeStatusText = L"Verified: Mirror's Edge 1.0.1.0 (Steam)";
    main(L"main");
    win.Key(VK_DOWN);
    win.Key(VK_RETURN);
    CheckThat(win.page == Page::Parts, "parts");
    CheckRow(win.Find(FirstPart)->window, L"ON");
    shot(L"parts");
    win.Key(VK_RIGHT);
    CheckRow(win.Find(FirstPart)->window, L"OFF");
    win.Key(VK_ESCAPE);
    CheckThat(!win.selection && win.active == Parts, "cancel changes");
    win.Activate(Parts);
    win.Key(VK_DOWN);
    win.Key(VK_LEFT);
    win.Focus(settings);
    win.Key(VK_RIGHT);
    shot(L"settings");
    if (scale == 2) {
        SetWindowPos(window, nullptr, 0, 0, 2880, 1800, SWP_NOZORDER | SWP_NOACTIVATE);
        Capture(win, L"settings", 3, pictures);
        SetWindowPos(window, nullptr, 0, 0, 1920, 1200, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    win.Activate(Accept);
    CheckThat(win.registration && win.selection == (ub::parts::Players ^ ub::parts::Speed), "accept changes");
    win.selection.reset();
    win.Activate(Folder);
    shot(L"folder");
    win.Key(VK_LEFT);
    CheckThat(win.GetPath() == win.detected.back().rootDir, "cycle folders");
    win.Key(VK_ESCAPE);
    CheckThat(win.path == win.detected.front().rootDir, "retain original path");
    game.unboundInstalled = true;
    game.installedVersion = kAppVersion;
    main(L"installed");
    game.installedVersion = L"0.8.0";
    main(L"other_version");
    game.interruptedInstall = true;
    main(L"interrupted");
    game.interruptedInstall = false;
    game.gameRunning = true;
    main(L"running");
    CheckThat(!win.Find(Install) && !win.Find(Repair) && !win.Find(Uninstall), "running game");
    CheckThat(win.active == Check && win.items.front().id == Check, "check again first");
    win.Key(VK_RETURN);
    CheckThat(win.inspectGen == 1 && !win.inspectReady && win.path == win.detected.front().rootDir, "manual recheck");
    auto complete = [&](bool running) {
        auto result = new GameInspection(game);
        result->gameRunning = running;
        SendMessageW(window, WM_APP_INSPECT_DONE, win.inspectGen, reinterpret_cast<LPARAM>(result));
    };
    complete(true);
    SendMessageW(window, WM_ACTIVATE, WA_INACTIVE, 0);
    CheckThat(win.inspectGen == 1, "no check when leaving");
    SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
    CheckThat(win.inspectGen == 2 && !win.inspectReady, "check on activation");
    complete(false);
    SendMessageW(window, WM_ACTIVATE, WA_INACTIVE, 0);
    SendMessageW(window, WM_ACTIVATE, WA_CLICKACTIVE, 0);
    CheckThat(win.inspectGen == 2 && win.active == Install, "stop checking after game closes");
    game.unboundInstalled = false;
    game.needsAdmin = true;
    main(L"admin");
    game.needsAdmin = false;
    game.modNotes = {L"Another mod uses dinput8.dll. Setup backs up the DLL before replacing it. Uninstall restores the backup."};
    main(L"other_mods");
    win.reading = game.modNotes.front();
    win.Show(Page::Mods, Cancel);
    shot(L"mods_question");
    win.Key(VK_ESCAPE);
    game.modNotes.clear();
    game.exeVerified = false;
    game.exeSha256 = std::string(64,'0');
    game.exeStatusText = L"Unsupported MirrorsEdge.exe version. Only Mirror's Edge 1.0.1.0 (Steam) is verified so far.\r\n"
        L"Found SHA-256:    " + Utf8ToWide(game.exeSha256) + L"\r\nExpected SHA-256: " +
        Utf8ToWide(kVerifiedExeSha256) + L"\r\nInstall and Repair are unavailable.";
    main(L"unsupported");
    CheckThat(!win.Find(Install) && !win.Find(Repair), "unsupported game");
    win.Activate(Details);
    shot(L"unsupported_details");
    game = {};
    win.path.clear();
    main(L"not_found");
    win.OpenLicences();
    shot(L"licences");
    win.Show(Page::Remove, Cancel);
    shot(L"uninstall_question");
    win.Key(VK_ESCAPE);
    win.busy = true;
    win.progressPct = 40;
    win.log = L"Inspecting game folder...\r\nVerified: Mirror's Edge 1.0.1.0 (Steam) (SHA-256 matched).\r\n"
              L"Parts: FrameRate,Performance,Graphics,Glass,Interface,Sound\r\n"
              L"Backing up replaced files to Binaries\\unbound_backup\\20261229...";
    win.Show(Page::Working, Details);
    SendMessageW(window, WM_CLOSE, 0, 0);
    CheckThat(IsWindow(window), "busy close");
    shot(L"working");
    win.Key(VK_RETURN);
    shot(L"details");
    win.Key(VK_ESCAPE);
    win.Finish({});
    shot(L"done");
    for (auto kind : {ActionKind::Install, ActionKind::Repair, ActionKind::Uninstall}) {
        win.action = kind;
        game.unboundInstalled = true;
        win.Finish({});
        CheckThat((win.message.find(L"Steam") != std::wstring::npos) == (kind != ActionKind::Uninstall), "start instructions");
        shot(kind == ActionKind::Install ? L"updated" : kind == ActionKind::Repair ? L"repaired" : L"uninstalled");
    }
    game.unboundInstalled = false;
    win.action = ActionKind::Install;
    ActionResult error;
    error.exitCode = kExitAccessDenied;
    error.summary = L"Failed to write Binaries\\dinput8.dll: Access is denied.";
    win.Finish(error);
    CheckThat(win.message.find(L"Steam") == std::wstring::npos, "no launch advice on error");
    CheckThat(win.details, "show errors");
    shot(L"failed");
    win.log = L"WARNING: city.exe could not be installed. Everything else works, only Window glass: All buildings "
              L"cannot be prepared. Virus protection may have blocked it. Repair tries again.";
    ActionResult warning;
    warning.warnings.push_back(win.log);
    win.details = false;
    win.Finish(warning);
    CheckThat(win.details && !win.failed, "show warnings");
    shot(L"warning");
    win.contrast = true;
    main(L"high_contrast");
    DestroyWindow(window);
}

} // namespace
} // namespace ub_inst

int main(int argc, char** argv) {
    bool pictures = argc == 2 && std::string_view(argv[1]) == "--pictures";
    if (argc > 1 && !pictures) return 2;
    try {
        ub_inst::Runtime runtime(GetModuleHandleW(nullptr));
        for (int scale : {1,2}) ub_inst::Run(scale, pictures);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
