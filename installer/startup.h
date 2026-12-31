#pragma once
#include "util.h"
#include "version.h"
#include "../src/core/parts.h"

namespace ub_inst::startup {

struct Log {
    std::string text;
    bool blocked{};
};

// The game truncates the log and holds it open for writing. Share that
// access even on the first poll, before the game opens it.
inline Log ReadLog(const std::wstring& bins) {
    auto path = ToExtendedPath(JoinPath(bins,L"unbound.log"));
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {{}, GetLastError() != ERROR_FILE_NOT_FOUND};
    std::string text(256 * 1024, '\0');
    DWORD bytes{};
    BOOL ok = ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &bytes, nullptr);
    CloseHandle(file);
    if (!ok) return {{},true};
    text.resize(bytes);
    return {std::move(text),false};
}

inline std::wstring Missing(const std::wstring& bins, unsigned parts) {
    for (auto name : {L"MirrorsEdge.exe", L"dinput8.dll", L"unbound.ini",
                      parts & ub::parts::RendererHosts ? L"unbound\\d3d9.dll" : L"",
                      parts & ub::parts::Sound ? L"unbound\\OpenAL32.dll" : L"",
                      parts & ub::parts::Sound ? L"unbound\\sound.conf" : L""}) {
        if (!*name || FileExists(JoinPath(bins,name))) continue;
        if (std::wstring_view(name) == L"MirrorsEdge.exe")
            return L"MirrorsEdge.exe is missing or blocked. Verify the game files in Steam.";
        return std::wstring(name) + L" is missing or blocked. Check antivirus history, close the game and choose Repair.";
    }
    return {};
}

struct Result {
    std::wstring summary, details;
    bool done{};
};

inline std::wstring Reason(std::string_view line) {
    if (line.starts_with("SKIP ")) line.remove_prefix(5);
    auto colon = line.find(": ");
    auto reason = colon == line.npos ? std::string_view{} : line.substr(colon+2);
    if (reason.starts_with("unexpected bytes") || reason.starts_with("unexpected code") ||
        reason.starts_with("call site ") || reason.starts_with("slot "))
        return Utf8ToWide(line.substr(0,colon)) + L" could not be applied. The game code differs from the expected version.";
    if (reason.starts_with("not a plain script function") || reason.starts_with("not found"))
        return Utf8ToWide(line.substr(0,colon)) + L" was missing or changed.";
    if (reason.starts_with("hook failed"))
        return Utf8ToWide(line.substr(0,colon)) + L" could not be applied. Check for other mods.";
    if (line.starts_with("module ") && reason == "NOT INSTALLED")
        return Utf8ToWide(line.substr(7,colon-7)) + L" did not load.";
    return Utf8ToWide(line);
}

inline Result Check(const Log& before, const Log& current, bool timeout) {
    if (before.blocked || current.blocked)
        return {L"Setup couldn't read unbound.log.",
                L"Check access to Binaries and antivirus history. Close the game and run Repair.",before.blocked || timeout};
    // Compare the timestamped startup lines, not file size or modification
    // time. Windows can defer the timestamp until the game exits.
    std::string_view text = current.text;
    if (text.empty() || text == before.text ||
        (before.text.find("engine ready") != std::string::npos && text.starts_with(before.text)))
        return {L"No new Unbound log yet.",
                L"Start this copy through Steam. If it is already open, check Binaries folder permissions and antivirus history. Close the game and run Repair.",timeout};
    auto line = [&]() {
        auto end = text.find('\n');
        if (end == text.npos) { text = {}; return std::string_view{}; }
        auto s = text.substr(0,end);
        text.remove_prefix(end+1);
        if (s.ends_with('\r')) s.remove_suffix(1);
        return s;
    };
    const auto header = line();
    if (header != "Unbound " UB_VERSION)
        return {L"Can't confirm this version of Unbound.",
                L"Check the game folder and version in Binaries\\unbound.log. Close the game and run Repair.",timeout || !header.empty()};
    bool ready = false, failed = false;
    constexpr std::string_view omitted = " (left out: ";
    std::wstring parts, notes;
    while (!text.empty()) {
        auto s = line();
        if (s.size() < 13 || s[2] != ':' || s[5] != ':' || s[8] != '.' || s[12] != ' ') continue;
        s.remove_prefix(13);
        if (s == "engine ready") ready = true;
        else if (s.starts_with("parts: ")) {
            s.remove_prefix(7);
            auto pos = s.find(omitted);
            if (pos != s.npos && s.ends_with(')')) {
                s.remove_suffix(1);
                parts = L"On   " + Utf8ToWide(s.substr(0,pos)) + L"\r\nOff   " + Utf8ToWide(s.substr(pos+omitted.size()));
            }
        } else if (s.starts_with("This is not the supported") || s == "hook library failed to start") {
            failed = true;
            notes += Utf8ToWide(s) + L"\r\n";
        } else if (notes.size() >= 16000) continue;
        else if (s.starts_with("settings: cannot read unbound.ini"))
            notes += L"Unbound couldn't read unbound.ini. Check file permissions and run Repair.\r\n";
        else if (s.starts_with("renderer: DXVK did not start") || s.starts_with("renderer: DXVK path unavailable"))
            notes += L"Vulkan didn't start. The game is using Direct3D. Check the renderer file and antivirus history.\r\n";
        else if (s.starts_with("Sound: OpenAL Soft unavailable"))
            notes += L"Unbound couldn't start OpenAL Soft. The game is using its original sound.\r\n";
        else if (s.find("SKIP") != s.npos || s.ends_with(": NOT INSTALLED") || s.starts_with("ERROR")) {
            if (s.starts_with("SKIP UTdGameEngine::Tick")) failed = true;
            notes += Reason(s) + L"\r\n";
        }
    }
    if (failed || !ready || parts.empty())
        return {L"Unbound loaded. Startup was not confirmed.", notes +
                L"Wait for the main menu. If startup stops, check Binaries\\unbound.log and verify the game files in Steam.",failed || timeout};
    if (notes.empty()) return {L"Unbound " UB_WIDE(UB_VERSION) L" started.", parts + L"\r\n\r\nNo startup skips reported.",true};
    return {L"Unbound started with warnings.",parts + L"\r\n\r\nSkipped features and errors\r\n" + notes +
            L"\r\nSee Binaries\\unbound.log for details.",true};
}

} // namespace ub_inst::startup
