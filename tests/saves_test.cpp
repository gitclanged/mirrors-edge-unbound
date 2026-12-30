// link: /BASE:0x10000 /FIXED /SECTION:.game,ERW
#include "game_image.h"
#include <filesystem>

// Simulate Cloud Files metadata on a normal local file. Track data opens
// separately from attribute probes and simulate a writer changing the size.
namespace {
constexpr DWORD cloud = 0x9000001A, junction = 0xA0000003, link = 0xA000000C;
DWORD tag, recall;
int reads, probes;
bool changing;
HANDLE WINAPI Metadata(LPCWSTR path, WIN32_FIND_DATAW* data) {
    auto h = FindFirstFileW(path,data);
    if (h != INVALID_HANDLE_VALUE) {
        ++probes;
        if (changing) data->nFileSizeLow += probes;
        if (tag) {
            data->dwFileAttributes |= FILE_ATTRIBUTE_REPARSE_POINT | recall;
            data->dwReserved0 = tag;
        }
    }
    return h;
}
HANDLE WINAPI Open(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                   DWORD creation, DWORD flags, HANDLE model) {
    if (access & GENERIC_READ) ++reads;
    return CreateFileW(path,access,share,sa,creation,flags,model);
}
BOOL WINAPI GetInfo(HANDLE h, BY_HANDLE_FILE_INFORMATION* info) {
    if (!GetFileInformationByHandle(h,info)) return FALSE;
    if (tag) info->dwFileAttributes |= FILE_ATTRIBUTE_REPARSE_POINT | recall;
    return TRUE;
}
BOOL WINAPI GetTag(HANDLE h, FILE_INFO_BY_HANDLE_CLASS kind, LPVOID out, DWORD size) {
    if (tag && kind == FileAttributeTagInfo && size >= sizeof(FILE_ATTRIBUTE_TAG_INFO)) {
        *static_cast<FILE_ATTRIBUTE_TAG_INFO*>(out) = {FILE_ATTRIBUTE_REPARSE_POINT | recall,tag};
        return TRUE;
    }
    return GetFileInformationByHandleEx(h,kind,out,size);
}
}
#define FindFirstFileW Metadata
#define CreateFileW Open
#define GetFileInformationByHandle GetInfo
#define GetFileInformationByHandleEx GetTag
#include "../src/ui/saves.cpp"
#undef FindFirstFileW
#undef CreateFileW
#undef GetFileInformationByHandle
#undef GetFileInformationByHandleEx
#include <fstream>

namespace ub {
void* FindObject(const char*, const char*) { return nullptr; }
int FieldOffset(void*, const char*) { return -1; }
bool HookScript(const char*, ScriptHandler) { return false; }
bool IsA(const void* self, const void* cls) { return self == cls; }
void ScriptCall::original() { done = true; }
}
namespace {
int messages;
void __fastcall Message(void* self, void*, void* fn, void* params, void*) {
    CHECK(self == mainMenu && fn == display && wcsstr(*(wchar_t**)params, L"Windows"));
    ++messages;
}
void Digest(ALG_ID id, const BYTE* p, DWORD size, BYTE* out, DWORD count) {
    HCRYPTPROV provider;
    HCRYPTHASH hash;
    CHECK(CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT));
    CHECK(CryptCreateHash(provider, id, 0, 0, &hash) && CryptHashData(hash, p, size, 0));
    CHECK(CryptGetHashParam(hash, HP_HASHVAL, out, &count, 0));
    CryptDestroyHash(hash);
    CryptReleaseContext(provider, 0);
}
Bytes Sample(BYTE mark) {
    Bytes b(9134256);
    b[0] = 3;
    DWORD offset = 100000;
    for (unsigned i = 0; i < 35; ++i) {
        Slot s{};
        s.capacity = i < 30 ? 300000 : i < 33 ? 10000 : i == 33 ? 4000 : 256;
        if (i == 33) {
            s.type = 4;
            s.flags = 1;
            s.used = 64;
            b[offset + 31] = mark;
            Digest(CALG_SHA1, &b[offset + 20], 44, &b[offset], 20);
            Digest(CALG_MD5, &b[offset], s.used, s.digest, 16);
        }
        memcpy(&b[4 + i * sizeof s], &s, sizeof s);
        offset += s.capacity;
    }
    Digest(CALG_MD5, &b[4], 1400, &b[1404], 16);
    return b;
}
void Write(const fs::path& path, const Bytes& b) {
    std::ofstream out(path, std::ios::binary);
    CHECK(out.write((const char*)b.data(), (int)b.size()));
}
std::vector<fs::path> Copies(const fs::path& file) {
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(file.parent_path() / L"Unbound Backups" / file.filename()))
        if (Own(e.path().filename().native())) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    return files;
}
}
int main() {
    game::Load();
    fs::path root = fs::absolute(L"build") / (L"test-\u03A9\u96EA-" + std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    SetEnvironmentVariableW(L"UNBOUND_USERDIR", root.c_str());
    auto dir = GameFolder() / L"Savefiles";
    CHECK(fs::create_directories(dir) && Probe(dir) && fs::is_empty(dir));
    auto file = dir / L"\u03A9\u96EA.dat";
    keep = 2;
    Bytes b = Sample(1), read;
    CHECK(Valid(b, false));
    Write(file, b);
    Scan(dir, false);
    auto initial = Copies(file);
    CHECK(initial.size() == 1 && Read(initial[0], read) && b == read);
    CHECK(Backup(file, false) && Copies(file) == initial);
    auto other = initial[0].parent_path() / L"ub-000000000000000Z.bak";
    Write(other, {1});
    CHECK(!Publish(initial[0], {1}, read) && Read(initial[0], read) && read == b);
    b[4] ^= 1;
    CHECK(!Valid(b, false));
    b[4] ^= 1;
    b[9130031] ^= 1;
    Write(file, b);
    CHECK(!Backup(file, false) && Copies(file) == initial);
    Write(file, {});
    CHECK(!Backup(file, false) && Copies(file) == initial);
    for (BYTE i = 2; i <= 3; ++i) {
        b = Sample(i);
        Write(file, b);
        CHECK(Backup(file, false));
        CHECK(Read(file, read) && read == b);
    }
    auto copies = Copies(file);
    CHECK(copies.size() == 2 && !fs::exists(initial[0]) && fs::exists(other));
    CHECK(Read(copies[0], read) && read == Sample(2));
    CHECK(Read(copies[1], read) && read == b);
    auto profile = GameFolder() / L"Profiles" / L"user.profile";
    CHECK(fs::create_directory(profile.parent_path()));
    Bytes data(b.begin() + 9130000, b.begin() + 9130064);
    for (BYTE i = 1; i <= 12; ++i) {
        keep = 10;
        data.back() = i;
        Digest(CALG_SHA1, &data[20], 44, data.data(), 20);
        Write(profile, data);
        CHECK(Backup(profile, true));
    }
    // S1. Synced folders and resident placeholders are usable. A cloud-only
    // source must never be opened for data, even during a direct retry.
    tag = cloud;
    CHECK(Directory(profile.parent_path()) && Read(profile,read) && read == data);
    CHECK(Backup(profile,true) && Copies(profile).size() == 10);
    for (DWORD flag : {0x1000u,0x40000u,0x400000u}) {
        recall = flag;
        reads = 0;
        Scan(profile.parent_path(),true);
        CHECK(!Read(profile,read) && !reads && warning.load() == None);
    }
    recall = 0;
    for (DWORD surrogate : {junction,link}) {
        tag = surrogate;
        CHECK(!Directory(profile.parent_path()) && !Read(profile,read));
    }
    tag = 0;
    // S2. TdGame is shorter than 180 characters, but the temporary file
    // inside the backup directory will cross the 260-character boundary.
    auto docs = root;
    if (root.native().size() < 133) docs /= std::wstring(134 - root.native().size(), L'd');
    SetEnvironmentVariableW(L"UNBOUND_USERDIR",docs.c_str());
    auto wide = GameFolder() / L"Profiles" / (std::wstring(60,L'w') + L".profile");
    CHECK(fs::create_directories(wide.parent_path()));
    Write(wide,data);
    CHECK(Backup(wide,true) && Copies(wide).size() == 1);
    CHECK(Copies(wide)[0].native().size() >= MAX_PATH);
    SetEnvironmentVariableW(L"UNBOUND_USERDIR",root.c_str());
    // S3. A clock rollback after a crash must not block the next publish.
    auto previous = Copies(profile).back();
    auto future = previous.parent_path() / L"ub-F000000000000000.bak";
    auto orphan = previous.parent_path() / L"ub-F000000000000001.bak.tmp";
    auto unrelated = previous.parent_path() / L"ub-F00000000000000Z.bak.tmp";
    fs::rename(previous, future);
    Write(orphan,{1});
    Write(unrelated,{2});
    data.back() = 15;
    Digest(CALG_SHA1, &data[20], 44, data.data(), 20);
    Write(profile,data);
    CHECK(Backup(profile,true) && !fs::exists(orphan) && fs::exists(unrelated));
    CHECK(fs::exists(future) && Copies(profile).size() == 10);
    // S4. No data open while a writer is still changing the file.
    reads = probes = 0;
    changing = true;
    CHECK(!Backup(profile,true) && reads == 0 && probes >= 2);
    changing = false;
    CHECK(Backup(profile,true) && reads > 0);
    {
        File writer{CreateFileW(profile.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr)};
        CHECK(writer.h != INVALID_HANDLE_VALUE && !Read(profile,read,true));
    }
    CHECK(Read(profile,read,true) && read == data);
    data.back() ^= 1;
    Write(profile, data);
    CHECK(!Backup(profile, true) && Copies(profile).size() == 10);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    Scan(dir, false);
    CHECK(warning.load() == SaveFolder);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    game::Jump(0x114AB80, (void*)Message);
    uintptr_t vt = 0x1D24398;
    mainMenu = &vt;
    display = &read;
    int active = 0;
    ub::Frame f{};
    f.locals = (BYTE*)&active;
    ub::ScriptCall call{mainMenu, f, nullptr, false};
    Menu(call); CHECK(!messages);
    active = 1;
    Menu(call); Menu(call); CHECK(messages == 1);
    ub::paths::Path clean{};
    CHECK(ub::paths::Full(clean,root.c_str(),true));
    fs::remove_all(clean);
    puts("Saves: integrity, rotation, Unicode, read-only warning and no replacement passed");
}
