// The installer's own helpers: settings after an update are what Windows, and so the game, read before it, and a running game is found by every path.
// (Windows asks for administrator rights for a program with "install" in its name, so this one is called differently.)
// link: bcrypt.lib advapi32.lib user32.lib
#define UNICODE
#include "../installer/util.cpp"
#include "../installer/ini_merge.cpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace ub_inst;

namespace {
std::wstring dir;
std::string Read(const std::wstring& file, const wchar_t* section, const wchar_t* key) {
    wchar_t b[99];
    GetPrivateProfileStringW(section, key, L"(none)", b, 99, file.c_str());
    return WideToUtf8(b);
}
void Merge(const char* what, const std::string& text) {
    static const std::string plain = "; ours\n[Rate]\nLimit=0\nLateInput=0\n\n[Graphics]\nGlassReflections=1\nPeak=0\n";
    const auto file = dir + L"unbound.ini";
    const std::pair<const wchar_t*, const wchar_t*> all[] = {
        { L"Rate", L"Limit" }, { L"Rate", L"LateInput" }, { L"Graphics", L"GlassReflections" }, { L"Graphics", L"Peak" }, { L"Own", L"Note" } };
    std::vector<std::string> before, ours;
    auto write = [&](const std::string& s) { CHECK(WriteFileAtomic(file, { (const uint8_t*)s.data(), s.size() })); };
    // The old default and an explicit Off are indistinguishable. Only a
    // missing key inherits Automatic. Graphics presets never own this key.
    for (const char* old : {"", "0", "1", "auto"}) {
        std::string input = "[Input]\r\n";
        if (*old) input += std::string("MouseSmoothing=") + old + "\r\n";
        write(MergeIniPreservingUserSettings("[Input]\r\nMouseSmoothing=auto\r\n", input));
        CHECK(Read(file,L"Input",L"MouseSmoothing") == (*old ? old : "auto"));
    }
    write(plain);
    for (auto [s, k] : all) ours.push_back(Read(file, s, k));
    write(text);
    for (auto [s, k] : all) before.push_back(Read(file, s, k));
    CHECK(before[0] == "165");                                              // the file means what this test thinks
    const std::string merged = MergeIniPreservingUserSettings(plain, text);
    CHECK(MergeIniPreservingUserSettings(plain, merged) == merged);
    write(merged);
    for (size_t i = 0; i < before.size(); ++i) {
        const auto now = Read(file, all[i].first, all[i].second);
        if (now != (before[i] == "(none)" ? ours[i] : before[i])) {
            printf("%s: %ls was %s and is %s\n", what, all[i].second, before[i].c_str(), now.c_str());
            exit(1);
        }
    }
}
}

int main() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    dir = temp + (L"ub_ini_merge" + std::to_wstring(GetCurrentProcessId())) + L"\\";
    CHECK(CreateDirectoryW(dir.c_str(), nullptr));
    Merge("plain", "[Rate]\r\nLimit=165\r\n[Own]\r\nNote=mine\r\n");
    Merge("a key twice", "[Rate]\r\nLimit=165\r\nLimit=0\r\n");
    Merge("a section twice", "[Rate]\r\nLimit=165\r\n[Graphics]\r\nGlassReflections=2\r\n[Rate]\r\nLimit=0\r\nLateInput=1\r\n[Graphics]\r\nGlassReflections=1\r\n");
    const std::wstring wide = L"\xFEFF; \x416 own\r\n[Rate]\r\nLimit=165\r\n[Graphics]\r\nGlassReflections=2\r\n[Own]\r\nNote=\x416\x4F60\r\n";
    Merge("Unicode", std::string((const char*)wide.data(), wide.size() * 2));
    Merge("Unicode without the mark", std::string((const char*)wide.data() + 2, wide.size() * 2 - 2));
    Merge("text after the bracket", "[Graphics]\r\nPeak=600\r\n[Rate] ; mine\r\nLimit=165\r\n");
    const std::string beText = "[Parts]\nGlass=0\n[Render]\nDxvkPath=C:\\folder";
    std::string big = "\xFE\xFF";
    for (char c : beText) { big += '\0'; big += c; }
    CHECK(IniParts(big) == (ub::parts::Players ^ ub::parts::Glass));
    CHECK(MergeIniPreservingUserSettings("", big).starts_with("\xFF\xFE"));
    CHECK(IniParts("") == ub::parts::Players);
    CHECK(IniParts("[Parts]\nGlass=0 ; off\nGlass=1\n[Parts]\nGraphics=0") == (ub::parts::Players ^ ub::parts::Glass));
    const std::string plain = "[Parts]\nFrameRate=1\nPerformance=1\nGraphics=1\nGlass=1\nInterface=1\n";
    const auto quoted = IniParts("[Parts]\nGlass=\"0\" ; player's choice\nGraphics='0'; custom\n");
    const auto empty = IniParts("[Parts]\n[]\nGlass=0\n");
    const auto reset = MergeIniPreservingUserSettings(plain, "[Parts]\n[]\nGlass=0\n");
    // A NUL in the leading comment is valid UTF-16 data. Its decoded UTF-8
    // bytes used to be mistaken for another UTF-16 file.
    std::wstring padded = L"\xFEFF;";
    padded += L'\0';
    padded += L"\r\n[Parts]\r\nGlass=0\r\n[Own]\r\nNote=mine\r\n";
    if ((padded.size()-1) % 2) padded += L' ';
    auto merged = MergeIniPreservingUserSettings(plain, {reinterpret_cast<const char*>(padded.data()), padded.size()*2});
    ub::ini::Text decoded;
    const bool once = decoded.Decode(merged) && decoded.content.find("FrameRate=1") != std::string::npos &&
                      decoded.content.find("Note=mine") != std::string::npos &&
                      !(IniParts(merged) & ub::parts::Glass);
    printf("quoted mask %u, empty header %u/%u, wide merge %d\n", quoted, empty, IniParts(reset), once);
    CHECK(quoted == (ub::parts::Players & ~(ub::parts::Glass | ub::parts::Graphics)));
    CHECK(empty == ub::parts::Players && IniParts(reset) == empty && once);
    for (unsigned mask = 0; mask <= ub::parts::Players; ++mask) {
        CHECK(ParseParts(PartsList(mask)) == mask);
        auto own = MergeIniPreservingUserSettings(plain, "[pARTs]\nglass=0\nExtra=own\n[Rate]\nLimit=165", mask);
        CHECK(IniParts(own) == mask && own.find("Extra=own") != own.npos && own.find("Limit=165") != own.npos);
        auto unicode = MergeIniPreservingUserSettings(plain, {reinterpret_cast<const char*>(wide.data()), wide.size() * 2}, mask);
        CHECK(IniParts(unicode) == mask && unicode.starts_with("\xFF\xFE"));
        CHECK(MergeIniPreservingUserSettings(plain, unicode, mask) == unicode);
    }

    // This program is the game here. It is asked for by its own path, through a junction, and by a path with another file of that name.
    const std::wstring self = GetSelfExePath(), link = dir + L"link", other = dir + BaseName(self);
    CHECK(!_wsystem((L"mklink /J \"" + link + L"\" \"" + ParentPath(self) + L"\" >nul").c_str()));
    CHECK(IsGameProcessRunning(self) && IsGameProcessRunning(link + L"\\" + BaseName(self)));
    CHECK(CopyFileW(self.c_str(), other.c_str(), TRUE) && !IsGameProcessRunning(other));
    CHECK(RemoveDirectoryW(link.c_str()) && DeleteFileW(other.c_str()) && DeleteFileW((dir + L"unbound.ini").c_str()) && RemoveDirectoryW(dir.c_str()));
    puts("installer helpers passed");
}
