#include "detect.h"
#include "manifest.h"
#include "ini_merge.h"
#include "util.h"
#include "version.h"

#include <algorithm>
#include <cwctype>
#include <winver.h>

namespace ub_inst {

namespace {

// Read the DLL's version resource as data. A missing or incomplete resource
// must never hide a file conflict. Keep labels short and on one line.
std::wstring ModLabel(const std::wstring& path) {
    const auto full = ToExtendedPath(path);
    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(full.c_str(), &unused);
    if (!size || size > (1u << 20)) return L"Unknown mod";
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(full.c_str(), 0, size, data.data())) return L"Unknown mod";
    struct Translation { WORD language, codePage; };
    void* value = nullptr;
    UINT length = 0;
    std::vector<Translation> tables;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &value, &length)) {
        auto list = static_cast<const Translation*>(value);
        tables.assign(list, list + length / sizeof(Translation));
    }
    tables.push_back({0x0409, 1200});
    tables.push_back({0x0409, 1252});
    for (const auto& t : tables) {
        auto field = [&](const wchar_t* name) {
            wchar_t key[96];
            swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\%s", t.language, t.codePage, name);
            std::wstring result;
            if (VerQueryValueW(data.data(), key, &value, &length) && length) {
                const auto s = static_cast<const wchar_t*>(value);
                for (UINT i = 0; i < length && s[i] && result.size() < 60; ++i) {
                    if (s[i] < L' ' || (s[i] >= 0x2028 && s[i] <= 0x202E)) continue;
                    result += s[i];
                }
            }
            return result;
        };
        auto label = field(L"ProductName");
        const auto desc = field(L"FileDescription");
        if (label.empty()) label = desc;
        else if (!desc.empty() && desc != label) label += L" (" + desc + L")";
        if (label.empty()) continue;
        auto version = field(L"FileVersion");
        return version.empty() ? label : label + L" " + version;
    }
    return L"Unknown mod";
}

bool ReadRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName, REGSAM viewFlag, std::wstring& out) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ | viewFlag, &hKey) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    LONG rc = RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &cb);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb < sizeof(wchar_t)) {
        RegCloseKey(hKey);
        return false;
    }
    std::wstring buf(cb / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS) return false;
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    out = std::move(buf);
    return !out.empty();
}

// Simple Valve VDF parser for libraryfolders.vdf and appmanifest_17410.acf.
struct VdfNode {
    std::string                        key;
    std::string                        value;
    bool                               isObject = false;
    std::vector<VdfNode>               children;
};

class VdfParser {
public:
    explicit VdfParser(std::string_view src) : src_(src) {}

    std::vector<VdfNode> ParseRoot() {
        std::vector<VdfNode> nodes;
        while (true) {
            SkipWsAndComments();
            if (pos_ >= src_.size()) break;
            VdfNode n;
            if (!ParseEntry(n)) break;
            nodes.push_back(std::move(n));
        }
        return nodes;
    }

private:
    std::string_view src_;
    size_t           pos_ = 0;

    void SkipWsAndComments() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else if (c == '/' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '/') {
                pos_ += 2;
                while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseToken(std::string& out) {
        SkipWsAndComments();
        if (pos_ >= src_.size()) return false;
        out.clear();
        if (src_[pos_] == '"') {
            ++pos_;
            while (pos_ < src_.size()) {
                char c = src_[pos_++];
                if (c == '"') return true;
                if (c == '\\' && pos_ < src_.size()) {
                    char next = src_[pos_++];
                    if (next == 'n') out.push_back('\n');
                    else if (next == 't') out.push_back('\t');
                    else out.push_back(next);
                } else {
                    out.push_back(c);
                }
            }
            return false;
        }
        if (src_[pos_] == '{' || src_[pos_] == '}') return false;
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '{' || c == '}' || c == '"') break;
            out.push_back(c);
            ++pos_;
        }
        return !out.empty();
    }

    bool ParseEntry(VdfNode& out) {
        if (!ParseToken(out.key)) return false;
        SkipWsAndComments();
        if (pos_ < src_.size() && src_[pos_] == '{') {
            ++pos_;
            out.isObject = true;
            while (true) {
                SkipWsAndComments();
                if (pos_ >= src_.size()) return false;
                if (src_[pos_] == '}') {
                    ++pos_;
                    return true;
                }
                VdfNode child;
                if (!ParseEntry(child)) return false;
                out.children.push_back(std::move(child));
            }
        }
        out.isObject = false;
        return ParseToken(out.value);
    }
};

const VdfNode* FindChildCI(const std::vector<VdfNode>& nodes, std::string_view key) {
    std::string low = ToLowerA(key);
    for (const auto& n : nodes) {
        if (ToLowerA(n.key) == low) return &n;
    }
    return nullptr;
}

std::wstring ReadAppManifestInstallDir(const std::wstring& steamLibraryPath) {
    std::wstring acfPath = JoinPath(steamLibraryPath, L"steamapps\\appmanifest_17410.acf");
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(acfPath, bytes)) return {};
    VdfParser p(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    auto roots = p.ParseRoot();
    const VdfNode* appState = FindChildCI(roots, "AppState");
    if (!appState || !appState->isObject) return {};
    const VdfNode* installDir = FindChildCI(appState->children, "installdir");
    if (!installDir || installDir->isObject || installDir->value.empty()) return {};
    return Utf8ToWide(installDir->value);
}

void AddCandidate(std::vector<DetectedGame>& list, const std::wstring& dir, const std::wstring& source) {
    if (dir.empty()) return;
    std::wstring root = ResolveGameRoot(dir);
    std::wstring exe = JoinPath(root, L"Binaries\\MirrorsEdge.exe");
    if (!FileExists(exe)) return;
    for (const auto& existing : list) {
        if (PathEqualsInsensitive(existing.rootDir, root)) return;
    }
    list.push_back(DetectedGame{root, source});
}

void DiscoverSteam(std::vector<DetectedGame>& out) {
    std::vector<std::wstring> steamRoots;
    auto addSteamRoot = [&](const std::wstring& s) {
        if (s.empty()) return;
        std::wstring norm = NormalizeSlashes(s);
        for (const auto& existing : steamRoots) {
            if (PathEqualsInsensitive(existing, norm)) return;
        }
        steamRoots.push_back(norm);
    };

    std::wstring val;
    if (ReadRegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", 0, val)) addSteamRoot(val);
    if (ReadRegString(HKEY_LOCAL_MACHINE, L"Software\\Valve\\Steam", L"InstallPath", KEY_WOW64_32KEY, val)) addSteamRoot(val);
    if (ReadRegString(HKEY_LOCAL_MACHINE, L"Software\\Valve\\Steam", L"InstallPath", KEY_WOW64_64KEY, val)) addSteamRoot(val);

    std::vector<std::wstring> priorityLibs;
    std::vector<std::wstring> otherLibs;

    auto addLib = [](std::vector<std::wstring>& dst, const std::wstring& lib) {
        if (lib.empty()) return;
        std::wstring norm = NormalizeSlashes(lib);
        for (const auto& e : dst) {
            if (PathEqualsInsensitive(e, norm)) return;
        }
        dst.push_back(norm);
    };

    for (const auto& steamRoot : steamRoots) {
        addLib(otherLibs, steamRoot);
        std::wstring vdfPath = JoinPath(steamRoot, L"steamapps\\libraryfolders.vdf");
        std::vector<uint8_t> bytes;
        if (!ReadFileBytes(vdfPath, bytes)) continue;
        VdfParser parser(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        auto roots = parser.ParseRoot();
        const VdfNode* lf = FindChildCI(roots, "libraryfolders");
        if (!lf || !lf->isObject) continue;

        for (const auto& entry : lf->children) {
            if (entry.isObject) {
                const VdfNode* pathNode = FindChildCI(entry.children, "path");
                if (!pathNode || pathNode->isObject || pathNode->value.empty()) continue;
                std::wstring libPath = Utf8ToWide(pathNode->value);
                bool has17410 = false;
                if (const VdfNode* apps = FindChildCI(entry.children, "apps"); apps && apps->isObject) {
                    if (FindChildCI(apps->children, "17410") != nullptr) has17410 = true;
                }
                addLib(has17410 ? priorityLibs : otherLibs, libPath);
            } else {
                // Legacy Steam libraryfolders.vdf: numeric keys directly hold the path string.
                bool allDigits = !entry.key.empty() &&
                    std::all_of(entry.key.begin(), entry.key.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
                if (allDigits && !entry.value.empty()) {
                    addLib(otherLibs, Utf8ToWide(entry.value));
                }
            }
        }
    }

    auto checkLib = [&](const std::wstring& lib) {
        std::wstring installDir = ReadAppManifestInstallDir(lib);
        if (!installDir.empty()) {
            AddCandidate(out, JoinPath(JoinPath(lib, L"steamapps\\common"), installDir), L"Steam");
        }
        AddCandidate(out, JoinPath(lib, L"steamapps\\common\\mirrors edge"), L"Steam");
        AddCandidate(out, JoinPath(lib, L"steamapps\\common\\Mirror's Edge"), L"Steam");
    };

    for (const auto& lib : priorityLibs) checkLib(lib);
    for (const auto& lib : otherLibs) checkLib(lib);
}

void DiscoverGogView(std::vector<DetectedGame>& out, REGSAM view) {
    // Known GOG game ID for Mirror's Edge is 1801418160; also scan all GOG.com\Games subkeys.
    std::wstring val;
    if (ReadRegString(HKEY_LOCAL_MACHINE, L"Software\\GOG.com\\Games\\1801418160", L"path", view, val)) {
        AddCandidate(out, val, L"GOG");
    }

    HKEY hGames = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\GOG.com\\Games", 0, KEY_READ | view, &hGames) != ERROR_SUCCESS) return;
    wchar_t name[256];
    for (DWORD idx = 0; ; ++idx) {
        DWORD nameLen = static_cast<DWORD>(std::size(name));
        if (RegEnumKeyExW(hGames, idx, name, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        std::wstring subKey = std::wstring(L"Software\\GOG.com\\Games\\") + name;
        std::wstring gameName, exeFile, path;
        ReadRegString(HKEY_LOCAL_MACHINE, subKey.c_str(), L"gameName", view, gameName);
        ReadRegString(HKEY_LOCAL_MACHINE, subKey.c_str(), L"exeFile", view, exeFile);
        if (ToLowerW(exeFile).find(L"mirrorsedge.exe") != std::wstring::npos ||
            ToLowerW(gameName).find(L"mirror's edge") != std::wstring::npos) {
            if (ReadRegString(HKEY_LOCAL_MACHINE, subKey.c_str(), L"path", view, path)) {
                AddCandidate(out, path, L"GOG");
            }
        }
    }
    RegCloseKey(hGames);
}

void DiscoverEaView(std::vector<DetectedGame>& out, REGSAM view) {
    static constexpr const wchar_t* kEaKeys[] = {
        L"Software\\EA Games\\Mirror's Edge",
        L"Software\\Electronic Arts\\EA Games\\Mirror's Edge",
        L"Software\\Electronic Arts\\Mirror's Edge",
    };
    static constexpr const wchar_t* kValNames[] = {
        L"Install Dir",
        L"InstallDir",
        L"Path",
    };
    for (const wchar_t* key : kEaKeys) {
        for (const wchar_t* vname : kValNames) {
            std::wstring val;
            if (ReadRegString(HKEY_LOCAL_MACHINE, key, vname, view, val)) {
                AddCandidate(out, val, L"EA");
            }
        }
    }
}

} // namespace

std::wstring ResolveGameRoot(const std::wstring& userChosenDir) {
    if (userChosenDir.empty()) return {};
    std::wstring clean = StripExtendedPrefix(ToExtendedPath(userChosenDir));
    if (FileExists(JoinPath(clean, L"Binaries\\MirrorsEdge.exe"))) {
        return clean;
    }
    if (FileExists(JoinPath(clean, L"MirrorsEdge.exe"))) {
        if (ToLowerW(BaseName(clean)) == L"binaries") {
            return ParentPath(clean);
        }
    }
    return clean;
}

std::vector<DetectedGame> DiscoverGames() {
    std::vector<DetectedGame> found;
    DiscoverSteam(found);
    DiscoverGogView(found, KEY_WOW64_32KEY);
    DiscoverGogView(found, KEY_WOW64_64KEY);
    DiscoverEaView(found, KEY_WOW64_32KEY);
    DiscoverEaView(found, KEY_WOW64_64KEY);

    // Fallback well-known locations.
    auto common = [&](const wchar_t* path, const wchar_t* source) {
        wchar_t expanded[32768];
        DWORD n = ExpandEnvironmentStringsW(path, expanded, _countof(expanded));
        if (n && n <= _countof(expanded)) AddCandidate(found, expanded, source);
    };
    common(L"%ProgramFiles(x86)%\\Steam\\steamapps\\common\\mirrors edge", L"Steam");
    common(L"%ProgramFiles(x86)%\\Origin Games\\Mirror's Edge", L"EA");
    common(L"%ProgramFiles%\\EA Games\\Mirror's Edge", L"EA");
    common(L"%SystemDrive%\\GOG Games\\Mirror's Edge", L"GOG");
    return found;
}

GameInspection InspectGameFolder(const std::wstring& dir) {
    GameInspection info;
    if (dir.empty()) {
        info.exeStatusText = L"Choose a game folder and click Recheck.";
        return info;
    }
    info.gameRoot    = ResolveGameRoot(dir);
    info.binariesDir = JoinPath(info.gameRoot, L"Binaries");
    info.exePath     = JoinPath(info.binariesDir, L"MirrorsEdge.exe");

    if (!FileExists(info.exePath)) {
        info.exeFound      = false;
        info.exeVerified   = false;
        info.exeStatusText = L"MirrorsEdge.exe was not found in Binaries\\ inside the selected folder.";
        return info;
    }

    info.exeFound = true;
    DWORD err = 0;
    if (!Sha256File(info.exePath, info.exeSha256, &info.exeSize, &err)) {
        info.exeVerified   = false;
        info.exeStatusText = L"Could not read MirrorsEdge.exe (" + FormatWin32Error(err) + L").";
    } else if (ToLowerA(info.exeSha256) == kVerifiedExeSha256) {
        info.exeVerified   = true;
        info.exeStatusText = L"Verified: Mirror's Edge 1.0.1.0 (Steam)";
    } else {
        info.exeVerified = false;
        info.exeStatusText =
            L"Unsupported MirrorsEdge.exe version. Only Mirror's Edge 1.0.1.0 (Steam) is verified so far.\r\n"
            L"Found SHA-256:    " + Utf8ToWide(info.exeSha256) + L"\r\n"
            L"Expected SHA-256: " + Utf8ToWide(kVerifiedExeSha256) + L"\r\n"
            L"Install and Repair are unavailable.";
    }

    // Check running process and folder write permission.
    info.gameRunning = IsGameProcessRunning(info.exePath);
    bool accessDenied = false;
    TestDirectoryWritable(info.binariesDir, accessDenied);
    info.needsAdmin = accessDenied && !IsProcessElevated();

    // Check existing manifest and interrupted install journal.
    std::wstring backupDir    = JoinPath(info.binariesDir, L"unbound_backup");
    std::wstring manifestPath = JoinPath(backupDir, L"manifest.json");
    std::wstring pendingPath  = JoinPath(backupDir, L"pending.json");

    Manifest m;
    std::wstring loadErr;
    bool hasManifest = FileExists(manifestPath) && LoadManifest(manifestPath, m, loadErr);
    if (hasManifest && m.installed) {
        info.unboundInstalled = true;
        info.installedVersion = Utf8ToWide(m.installerVersion);
        // A setup predating FSR 4 has no records for these files.
        const DWORD folder = GetFileAttributesW(JoinPath(info.binariesDir, L"unbound").c_str());
        for (const char* rel : Fsr4Files) {
            if (!FindFile(m.installedFiles, rel)) continue;
            const auto path = JoinPath(info.binariesDir, JsonToRelPath(rel));
            std::string sha;
            if ((folder & FILE_ATTRIBUTE_REPARSE_POINT) ||
                (GetFileAttributesW(path.c_str()) & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
                !Sha256File(path, sha) || !FindFile(m.installedFiles, rel, sha))
                info.repairFiles.push_back(JsonToRelPath(rel));
        }
    }

    PendingJournal pj;
    bool hasPending = FileExists(pendingPath) && LoadPendingJournal(pendingPath, pj, loadErr);
    if (hasPending) {
        info.interruptedInstall = true;
    }
    std::vector<uint8_t> ini;
    if (hasPending && pj.parts) info.parts = *pj.parts;
    else if (ReadFileBytes(JoinPath(info.binariesDir, L"unbound.ini"), ini) && !ini.empty())
        info.parts = IniParts({reinterpret_cast<const char*>(ini.data()), ini.size()});
    else if (info.unboundInstalled && m.parts) info.parts = *m.parts;

    // Check for another framerate mod or third-party dinput8.dll.
    std::wstring dinputPath   = JoinPath(info.binariesDir, L"dinput8.dll");
    const bool frIni = FileExists(JoinPath(info.binariesDir, L"framerate-mod.ini"));
    bool foreign = false;
    if (FileExists(dinputPath)) {
        std::string curHash;
        foreign = !Sha256File(dinputPath, curHash) ||
                  !((hasManifest && m.installed && FindFile(m.installedFiles, "dinput8.dll", curHash)) ||
                    (hasPending && FindFile(pj.writtenFiles, "dinput8.dll", curHash)));
        if (foreign) {
            const auto label = ModLabel(dinputPath);
            std::wstring note = label + L" uses dinput8.dll. ";
            if (ToLowerW(label).find(L"reshade") != std::wstring::npos) {
                note += L"Reconfigure ReShade first to keep it active. Use d3d9.dll with Direct3D 9 or check your Vulkan layer settings. ";
            } else if (frIni) {
                note += L"This looks like Framerate Independence. Unbound replaces its timing changes. Do not load both mods together. ";
            }
            note += frIni ? L"Setup backs up both files and moves framerate-mod.ini out of Binaries. " :
                            L"Setup backs up the DLL before replacing it. ";
            info.modNotes.push_back(note + L"Uninstall restores the backup.");
        }
    }
    if (frIni && !foreign) {
        info.modNotes.push_back(L"Setup moves framerate-mod.ini into unbound_backup. Uninstall restores it.");
    }
    const auto d3d = JoinPath(info.binariesDir, L"d3d9.dll");
    if (FileExists(d3d)) {
        info.modNotes.push_back(ModLabel(d3d) + L" uses d3d9.dll. Setup leaves it in place. Set Renderer to Direct3D 9 "
                                L"(Backend=native) to use it. Unbound's Vulkan renderer uses a separate DLL.");
    }
    if (FileExists(JoinPath(info.binariesDir, L"mmultiplayer.dll"))) {
        info.modNotes.push_back(L"Setup leaves mmultiplayer.dll in place. Multiplayer may also change rendering and game timing. "
                                L"Compatibility is unverified.");
    }

    // Check PhysXLoader.dll (UnhobbleX) and PhysXLocal\PhysXLoader.dll — informational only, NEVER modified.
    std::wstring physxPath      = JoinPath(info.binariesDir, L"PhysXLoader.dll");
    std::wstring physxLocalPath = JoinPath(info.binariesDir, L"PhysXLocal\\PhysXLoader.dll");
    info.physxLocalPresent  = FileExists(physxLocalPath);
    if (FileExists(physxPath)) {
        std::string ph;
        const auto label = Sha256File(physxPath, ph) && ToLowerA(ph) == kKnownUnhobbleXSha256
                         ? L"UnhobbleX" : ModLabel(physxPath);
        info.modNotes.push_back(L"Setup leaves PhysXLoader.dll (" + label + L") in place. Unbound skips its particle fix "
                                L"if another mod already changed those calls.");
    }

    return info;
}

} // namespace ub_inst
