// A small host imports the same shell function as the game. No engine,
// no real Documents queries and no writes outside a fresh test folder.
#include <windows.h>
#include <shlobj.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2 && fs::is_regular_file(argv[1]));
    auto root = fs::absolute(L"build") / (L"stub-" + std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(root));
    auto test = root / L"Documents", proxy = root / L"release.dll", stub = root / L"devstub.dll";
    fs::copy_file(argv[1], proxy);
    fs::copy_file(L"build/devstub.dll", stub);
    auto env = root / L"unbound_dev.env";
    std::wstring data = L"\xfeffUNBOUND_DLL=" + proxy.wstring() + L"\r\nUNBOUND_USERDIR=" + test.wstring();
    std::ofstream(env, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), data.size() * sizeof(wchar_t));
    assert(!LoadLibraryW(stub.c_str())); // no test folder, stop before loading the proxy
    assert(!GetModuleHandleW(L"release.dll"));
    assert(fs::create_directory(test));
    assert(LoadLibraryW(stub.c_str()) && GetModuleHandleW(L"release.dll"));
    wchar_t path[MAX_PATH]{};
    assert(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, path) == S_OK && path == test);
    assert(SHGetFolderPathW(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, path) == S_OK && path == test);
    // This host is not MirrorsEdge.exe, so the proxy forwards DirectInput and leaves no file behind.
    assert(!fs::exists(root / "unbound.log"));
    assert(fs::remove(env));
    puts("devstub redirected both Documents queries and loaded the proxy in a non-game host");
}
