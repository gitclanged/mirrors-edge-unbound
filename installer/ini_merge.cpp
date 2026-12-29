#include "ini_merge.h"
#include "util.h"
#include "../src/core/ini_text.h"

#include <cstdlib>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace ub_inst {

namespace {

std::string Trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return std::string(s.substr(a, b - a));
}

std::vector<std::string> SplitLines(std::string_view text) {
    // Strip UTF-8 BOM if present.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.emplace_back(line);
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    // Remove single trailing empty element produced by trailing newline.
    if (!lines.empty() && lines.back().empty() && !text.empty() && text.back() == '\n') {
        lines.pop_back();
    }
    return lines;
}

bool ParseSectionHeader(std::string_view line, std::string& outSection) {
    std::string t = Trim(line);
    if (t.empty() || t[0] != '[') return false;
    outSection = Trim(std::string_view(t).substr(1, t.find(']') - 1)); // Windows ignores what follows the bracket
    return true; // even [] ends the previous section
}

bool ParseKeyValue(std::string_view line, std::string& outKey, std::string& outRawValue) {
    std::string t = Trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[') return false;
    size_t eq = line.find('=');
    if (eq == std::string_view::npos) return false;
    outKey = Trim(line.substr(0, eq));
    if (outKey.empty()) return false;
    // Preserve value (trimming outer whitespace only; keep inline comments if user wrote one).
    outRawValue = Trim(line.substr(eq + 1));
    return true;
}

struct UserKey {
    std::string originalKey;
    std::string value;
    bool emitted = false;
};

struct UserSection {
    std::string originalName;
    std::vector<std::pair<std::string, UserKey>> keys; // lowerKey -> UserKey (preserves order)

    UserKey* Find(const std::string& lowerKey) {
        for (auto& kv : keys) {
            if (kv.first == lowerKey) return &kv.second;
        }
        return nullptr;
    }
};

} // namespace

std::optional<unsigned> ParseParts(std::wstring_view list) {
    if (ToLowerW(list) == L"all") return ub::parts::Players;
    if (ToLowerW(list) == L"none") return 0;
    unsigned mask = 0;
    for (;;) {
        const auto end = list.find(L',');
        auto name = ToLowerW(list.substr(0, end));
        unsigned bit = 0;
        for (auto& c : ub::parts::choices) if (name == ToLowerW(Utf8ToWide(c.key))) bit = c.bit;
        if (!bit || (mask & bit)) return {};
        mask |= bit;
        if (end == list.npos) return mask;
        list.remove_prefix(end + 1);
    }
}

std::wstring PartsList(unsigned parts) {
    if (parts == ub::parts::Players) return L"all";
    std::wstring list;
    for (auto& c : ub::parts::choices) if (parts & c.bit) {
        if (!list.empty()) list += L',';
        list += Utf8ToWide(c.key);
    }
    return list.empty() ? L"none" : list;
}

unsigned IniParts(std::string_view ini) {
    ub::ini::Text text;
    if (!text.Decode(ini)) return ub::parts::Players;
    ini = text.content;
    unsigned mask = ub::parts::Players, seen = 0;
    bool inParts = false;
    for (const auto& line : SplitLines(ini)) {
        std::string section, key, value;
        if (ParseSectionHeader(line, section)) {
            if (inParts) break; // Windows uses the first section, and the first value for each key.
            inParts = ToLowerA(section) == "parts";
        } else if (inParts && ParseKeyValue(line, key, value)) {
            for (auto& c : ub::parts::choices) if (!(seen & c.bit) && ToLowerA(key) == ToLowerA(c.key)) {
                seen |= c.bit;
                value = ub::ini::Value(value);
                char* end;
                const auto number = std::strtol(value.c_str(), &end, 0);
                if (end != value.c_str() && !*end && !number) mask &= ~c.bit;
            }
        }
    }
    return mask;
}

static std::string MergeDecoded(std::string_view newTemplate, std::string_view existingUserIni,
                                std::optional<unsigned> parts) {
    // Parse existing user INI into ordered sections and keys.
    std::vector<std::pair<std::string, UserSection>> userSections; // lowerSec -> UserSection
    auto findOrAddSec = [&](const std::string& secName) -> UserSection& {
        std::string low = ToLowerA(secName);
        for (auto& p : userSections) {
            if (p.first == low) return p.second;
        }
        userSections.push_back({low, UserSection{secName, {}}});
        return userSections.back().second;
    };

    auto findSec = [&](const std::string& secName) -> UserSection* {
        std::string low = ToLowerA(secName);
        for (auto& p : userSections) {
            if (p.first == low) return &p.second;
        }
        return nullptr;
    };

    // As Windows reads it, and so the game: only the first section of a name counts, and in it the first line of a key.
    std::string curSec;
    bool repeated = false;
    for (const std::string& line : SplitLines(existingUserIni)) {
        std::string sec;
        if (ParseSectionHeader(line, sec)) {
            curSec = sec;
            repeated = findSec(sec) != nullptr;
            findOrAddSec(curSec);
            continue;
        }
        std::string key, val;
        if (!repeated && ParseKeyValue(line, key, val)) {
            UserSection& us = findOrAddSec(curSec);
            std::string lowKey = ToLowerA(key);
            if (!us.Find(lowKey)) us.keys.push_back({lowKey, UserKey{key, val, false}});
        }
    }

    if (parts) {
        auto& section = findOrAddSec("Parts");
        for (auto& c : ub::parts::choices) {
            auto key = ToLowerA(c.key);
            const char* value = *parts & c.bit ? "1" : "0";
            if (auto old = section.Find(key)) old->value = value;
            else section.keys.push_back({key, UserKey{c.key, value}});
        }
    }

    std::vector<std::string> outLines;
    std::string tmplSec;

    auto flushExtraKeysForCurrentSection = [&]() {
        UserSection* us = findSec(tmplSec);
        if (!us) return;
        // Insert extra user keys right before any trailing blank lines of the section.
        size_t insertAt = outLines.size();
        while (insertAt > 0 && Trim(outLines[insertAt - 1]).empty()) --insertAt;
        std::vector<std::string> extras;
        for (auto& kv : us->keys) {
            if (!kv.second.emitted) {
                extras.push_back(kv.second.originalKey + "=" + kv.second.value);
                kv.second.emitted = true;
            }
        }
        if (!extras.empty()) {
            outLines.insert(outLines.begin() + static_cast<ptrdiff_t>(insertAt), extras.begin(), extras.end());
        }
    };

    for (const std::string& line : SplitLines(newTemplate)) {
        std::string sec;
        if (ParseSectionHeader(line, sec)) {
            flushExtraKeysForCurrentSection();
            tmplSec = sec;
            outLines.push_back(line);
            continue;
        }
        std::string key, defaultVal;
        if (ParseKeyValue(line, key, defaultVal)) {
            if (UserSection* us = findSec(tmplSec)) {
                if (UserKey* uk = us->Find(ToLowerA(key))) {
                    outLines.push_back(key + "=" + uk->value);
                    uk->emitted = true;
                    continue;
                }
            }
        }
        outLines.push_back(line);
    }
    flushExtraKeysForCurrentSection();

    // Append any completely custom sections from existingUserIni that weren't in newTemplate.
    for (auto& secPair : userSections) {
        UserSection& us = secPair.second;
        bool hasUnemitted = false;
        for (const auto& kv : us.keys) {
            if (!kv.second.emitted) {
                hasUnemitted = true;
                break;
            }
        }
        if (!hasUnemitted) continue;
        if (!outLines.empty() && !Trim(outLines.back()).empty()) outLines.emplace_back("");
        if (!us.originalName.empty()) outLines.push_back("[" + us.originalName + "]");
        for (auto& kv : us.keys) {
            if (!kv.second.emitted) {
                outLines.push_back(kv.second.originalKey + "=" + kv.second.value);
                kv.second.emitted = true;
            }
        }
    }

    std::string result;
    for (const std::string& l : outLines) {
        result += l;
        result += "\r\n";
    }
    return result;
}

std::string MergeIniPreservingUserSettings(std::string_view newTemplate, std::string_view existingUserIni,
                                          std::optional<unsigned> parts) {
    // Decode once. Fresh and byte-oriented updates are UTF-8 without a
    // signature. UTF-16 input remains UTF-16, little endian with a signature.
    ub::ini::Text original;
    if (!original.Decode(existingUserIni)) return std::string(existingUserIni);
    auto merged = MergeDecoded(newTemplate, original.content, parts);
    if (!original.wide) return merged;
    original.content = std::move(merged);
    std::string result;
    return original.Encode(result) ? result : std::string(existingUserIni);
}

} // namespace ub_inst
