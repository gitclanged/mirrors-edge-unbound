// link: bcrypt.lib advapi32.lib user32.lib
// Real sharing flags, fake game files. Never launch a window or a game.
#define UNICODE
#include "../installer/util.cpp"
#include "../installer/startup.h"
#include <cassert>
#include <filesystem>

int main() {
    namespace fs = std::filesystem;
    using namespace ub_inst::startup;
    auto folder = fs::absolute("build") / ("startup-" + std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(folder));
    auto bins = folder.wstring();
    auto contains = [](const std::wstring& text, const wchar_t* what) { return text.find(what) != text.npos; };
    auto touch = [&](const wchar_t* name) {
        HANDLE file = CreateFileW((folder/name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
        assert(file != INVALID_HANDLE_VALUE);
        CloseHandle(file);
    };
    assert(contains(Missing(bins,0),L"Steam"));
    touch(L"MirrorsEdge.exe");
    assert(contains(Missing(bins,0),L"antivirus"));
    touch(L"dinput8.dll");
    assert(contains(Missing(bins,0),L"unbound.ini"));
    touch(L"unbound.ini");
    assert(Missing(bins,0).empty());
    assert(contains(Missing(bins,ub::parts::Interface),L"d3d9.dll"));
    assert(contains(Missing(bins,ub::parts::Sound),L"OpenAL32.dll"));
    auto before = ReadLog(bins);
    assert(!before.blocked && !Check(before,before,false).done);
    assert(contains(Check(before,before,true).details,L"antivirus"));
    touch(L"unbound.log");
    auto path = folder/L"unbound.log";
    auto open = [&](DWORD share) {
        HANDLE file = CreateFileW(path.c_str(),GENERIC_WRITE,share,nullptr,CREATE_ALWAYS,0,nullptr);
        assert(file != INVALID_HANDLE_VALUE);
        return file;
    };
    auto file = open(0);
    assert(ReadLog(bins).blocked);
    CloseHandle(file);
    file = open(FILE_SHARE_READ);
    auto write = [&](std::string_view s) {
        DWORD count{};
        assert(WriteFile(file,s.data(),DWORD(s.size()),&count,nullptr) && count==s.size());
    };
    write("Unbound " UB_VERSION "\r\n01:02:03.456 parts: frame rate, glass (left out: performance, graphics, interface, sound)\r\n");
    write("01:02:03.457 engine ready");
    assert(!Check(before,ReadLog(bins),false).done);
    write("\r\n");
    auto first = ReadLog(bins);
    auto report = Check(before,first,false);
    assert(report.done && contains(report.summary,L"started") && contains(report.details,L"On   frame rate, glass\r\nOff   performance"));
    assert(!Check(first,first,false).done && contains(Check(first,first,true).summary,L"No new"));
    assert(Check({"Unbound " UB_VERSION "\r\n"},first,false).done);
    assert(!Check(first,{first.text+"01:02:05.001 module Music: on\r\n"},false).done);
    CloseHandle(file);
    file = open(FILE_SHARE_READ);
    write("Unbound " UB_VERSION "\r\n01:02:04.111 parts: none (left out: all)\r\n"
          "01:02:04.222 SKIP example: unexpected bytes at 12345678\r\n"
          "01:02:04.333 module Feature: NOT INSTALLED\r\n"
          "01:02:04.444 effects cores: SKIP, unknown version\r\n"
          "01:02:04.445 renderer: DXVK did not start (example, error 5), using the native one\r\n"
          "01:02:04.446 settings: cannot read unbound.ini, using defaults\r\n"
          "01:02:04.555 engine ready\r\n");
    report = Check(first,ReadLog(bins),false);
    assert(report.done && contains(report.summary,L"warnings") && contains(report.details,L"code differs"));
    assert(contains(report.details,L"Feature did not load") && contains(report.details,L"unknown version"));
    assert(contains(report.details,L"Direct3D") && contains(report.details,L"permissions"));
    assert(!contains(report.details,L"12345678"));
    CloseHandle(file);
    assert(!contains(Check({},{"Unbound old\r\n00:00:00.111 engine ready\r\n"},true).summary,L"started"));
    assert(Check({},{"Unbound " UB_VERSION "\r\n00:00:00.111 hook library failed to start\r\n"},false).done);
    fs::remove_all(folder);
    puts("Startup log and file checks passed");
}
