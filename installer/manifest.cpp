#include "manifest.h"
#include "util.h"
#include "../src/core/parts.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <variant>

namespace ub_inst {

const FileRecord* FindFile(const std::vector<FileRecord>& list, const std::string& relPath, const std::string& sha256) {
    for (const auto& f : list) {
        if (ToLowerA(f.relPath) == ToLowerA(relPath) && (sha256.empty() || ToLowerA(f.sha256) == ToLowerA(sha256))) return &f;
    }
    return nullptr;
}

namespace {

// Minimal, strict UTF-8 JSON value + parser + serializer (zero external dependencies).
struct JsonVal;
using JsonObj = std::vector<std::pair<std::string, JsonVal>>;
using JsonArr = std::vector<JsonVal>;

struct JsonVal {
    enum Type { Null, Bool, UInt, String, Array, Object };
    Type        type = Null;
    bool        bVal = false;
    uint64_t    uVal = 0;
    std::string sVal;
    JsonArr     aVal;
    JsonObj     oVal;

    const JsonVal* Field(const char* name) const {
        if (type != Object) return nullptr;
        for (const auto& kv : oVal) {
            if (kv.first == name) return &kv.second;
        }
        return nullptr;
    }
    std::string Str(const char* name, const std::string& def = {}) const {
        const JsonVal* v = Field(name);
        return (v && v->type == String) ? v->sVal : def;
    }
    uint64_t UIntField(const char* name, uint64_t def = 0) const {
        const JsonVal* v = Field(name);
        return (v && v->type == UInt) ? v->uVal : def;
    }
    bool BoolField(const char* name, bool def = false) const {
        const JsonVal* v = Field(name);
        return (v && v->type == Bool) ? v->bVal : def;
    }
};

std::string EscapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool Parse(JsonVal& out) {
        // Skip optional UTF-8 BOM.
        if (src_.size() >= 3 && static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB && static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
        }
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return pos_ == src_.size();
    }

private:
    std::string_view src_;
    size_t           pos_ = 0;

    void SkipWs() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool Consume(char ch) {
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseValue(JsonVal& out) {
        SkipWs();
        if (pos_ >= src_.size()) return false;
        char c = src_[pos_];
        if (c == '{') return ParseObject(out);
        if (c == '[') return ParseArray(out);
        if (c == '"') {
            out.type = JsonVal::String;
            return ParseString(out.sVal);
        }
        if (c == 't' && src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out.type = JsonVal::Bool;
            out.bVal = true;
            return true;
        }
        if (c == 'f' && src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out.type = JsonVal::Bool;
            out.bVal = false;
            return true;
        }
        if (c == 'n' && src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out.type = JsonVal::Null;
            return true;
        }
        if ((c >= '0' && c <= '9') || c == '-') return ParseNumber(out);
        return false;
    }

    static void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > src_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        out = v;
        return true;
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= src_.size() &&
                            src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t lo = 0;
                            if (!ParseHex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                        }
                        AppendUtf8CodePoint(out, cp);
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(JsonVal& out) {
        size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        std::string num(src_.substr(start, pos_ - start));
        out.type = JsonVal::UInt;
        out.uVal = (num[0] == '-') ? 0 : strtoull(num.c_str(), nullptr, 10);
        return true;
    }

    bool ParseArray(JsonVal& out) {
        out.type = JsonVal::Array;
        out.aVal.clear();
        if (!Consume('[')) return false;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            JsonVal elem;
            if (!ParseValue(elem)) return false;
            out.aVal.push_back(std::move(elem));
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            return Consume(']');
        }
    }

    bool ParseObject(JsonVal& out) {
        out.type = JsonVal::Object;
        out.oVal.clear();
        if (!Consume('{')) return false;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            if (!Consume(':')) return false;
            JsonVal val;
            if (!ParseValue(val)) return false;
            out.oVal.emplace_back(std::move(key), std::move(val));
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            return Consume('}');
        }
    }
};

void AppendFileRecordsJson(std::string& out, const std::vector<FileRecord>& list, const char* indent) {
    out += "[";
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& f = list[i];
        out += "\n";
        out += indent;
        out += "  {\n";
        out += indent; out += "    \"path\": " + EscapeJsonString(f.relPath) + ",\n";
        out += indent; out += "    \"size\": " + std::to_string(f.size) + ",\n";
        out += indent; out += "    \"sha256\": " + EscapeJsonString(f.sha256) + ",\n";
        out += indent; out += "    \"date\": " + EscapeJsonString(f.date) + "\n";
        out += indent; out += "  }";
        if (i + 1 < list.size()) out += ",";
    }
    if (!list.empty()) {
        out += "\n";
        out += indent;
    }
    out += "]";
}

void AppendBackupRecordsJson(std::string& out, const std::vector<BackupRecord>& list, const char* indent) {
    out += "[";
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& b = list[i];
        out += "\n";
        out += indent;
        out += "  {\n";
        out += indent; out += "    \"id\": " + EscapeJsonString(b.id) + ",\n";
        out += indent; out += "    \"path\": " + EscapeJsonString(b.originalRelPath) + ",\n";
        out += indent; out += "    \"backup_path\": " + EscapeJsonString(b.backupRelPath) + ",\n";
        out += indent; out += "    \"size\": " + std::to_string(b.size) + ",\n";
        out += indent; out += "    \"sha256\": " + EscapeJsonString(b.sha256) + ",\n";
        out += indent; out += "    \"date\": " + EscapeJsonString(b.date) + ",\n";
        out += indent; out += "    \"reason\": " + EscapeJsonString(b.reason) + ",\n";
        out += indent; out += std::string("    \"restore_on_uninstall\": ") + (b.restoreOnUninstall ? "true" : "false") + "\n";
        out += indent; out += "  }";
        if (i + 1 < list.size()) out += ",";
    }
    if (!list.empty()) {
        out += "\n";
        out += indent;
    }
    out += "]";
}

// An incomplete but syntactically valid JSON file must not turn into an
// empty installation. Preserve unfamiliar filenames from later versions.
bool RecordName(std::string_view name) {
    return !name.empty() && name.back() != '.' && name.back() != ' ' &&
           name.find_first_of("/\\:") == name.npos && name.find('\0') == name.npos;
}

bool ValidRecord(std::string_view path, std::string_view hash, const JsonVal& el) {
    if (path.starts_with("unbound/")) path.remove_prefix(8);
    const auto size = el.Field("size");
    return RecordName(path) && size && size->type == JsonVal::UInt &&
           hash.size() == 64 && hash.find_first_not_of("0123456789abcdefABCDEF") == hash.npos;
}

bool ParseFileRecords(const JsonVal* arr, std::vector<FileRecord>& out) {
    out.clear();
    if (!arr || arr->type != JsonVal::Array) return false;
    for (const auto& el : arr->aVal) {
        FileRecord r;
        r.relPath = el.Str("path");
        r.size    = el.UIntField("size");
        r.sha256  = el.Str("sha256");
        r.date    = el.Str("date");
        if (!ValidRecord(r.relPath, r.sha256, el)) return false;
        out.push_back(std::move(r));
    }
    return true;
}

bool ParseBackupRecords(const JsonVal* arr, std::vector<BackupRecord>& out) {
    out.clear();
    if (!arr || arr->type != JsonVal::Array) return false;
    for (const auto& el : arr->aVal) {
        BackupRecord r;
        r.id                 = el.Str("id");
        r.originalRelPath    = el.Str("path");
        r.backupRelPath      = el.Str("backup_path");
        r.size               = el.UIntField("size");
        r.sha256             = el.Str("sha256");
        r.date               = el.Str("date");
        r.reason             = el.Str("reason");
        r.restoreOnUninstall = el.BoolField("restore_on_uninstall", false);
        const auto restore = el.Field("restore_on_uninstall");
        if (!restore || restore->type != JsonVal::Bool || !ValidRecord(r.originalRelPath, r.sha256, el) ||
            !RecordName(r.id) || r.backupRelPath != r.id + "/" + r.originalRelPath) return false;
        out.push_back(std::move(r));
    }
    return true;
}

} // namespace

bool LoadManifest(const std::wstring& manifestPath, Manifest& out, std::wstring& outErr) {
    out = Manifest{};
    std::vector<uint8_t> bytes;
    DWORD err = 0;
    if (!ReadFileBytes(manifestPath, bytes, &err)) {
        outErr = L"Failed to read manifest: " + FormatWin32Error(err);
        return false;
    }
    std::string_view sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    JsonVal root;
    JsonParser parser(sv);
    if (!parser.Parse(root) || root.type != JsonVal::Object) {
        outErr = L"Manifest JSON is malformed.";
        return false;
    }

    out.schemaVersion    = static_cast<int>(root.UIntField("schema_version", 1));
    if (root.Field("parts")) {
        auto mask = root.UIntField("parts", UINT64_MAX);
        if (mask > ub::parts::Players) { outErr = L"Invalid parts in manifest."; return false; }
        out.parts = static_cast<unsigned>(mask);
    }
    out.installerVersion = root.Str("installer_version");
    out.installed        = root.BoolField("installed", false);
    out.installedAt      = root.Str("installed_at");
    out.updatedAt        = root.Str("updated_at");
    out.uninstalledAt    = root.Str("uninstalled_at");
    out.uninstallRegHive = root.Str("uninstall_reg_hive");
    if (const JsonVal* exe = root.Field("game_exe")) {
        out.gameExeSha256 = exe->Str("sha256");
        out.gameExeSize   = exe->UIntField("size");
    }
    if (root.UIntField("schema_version") != 1 || !root.Field("installed") || root.Field("installed")->type != JsonVal::Bool ||
        !ParseFileRecords(root.Field("installed_files"), out.installedFiles) ||
        !ParseBackupRecords(root.Field("backups"), out.backups)) {
        outErr = L"Incomplete or unsupported Unbound manifest.";
        return false;
    }
    return true;
}

bool SaveManifest(const std::wstring& manifestPath, const Manifest& m, std::wstring& outErr) {
    std::string out;
    out += "{\n";
    out += "  \"schema_version\": " + std::to_string(m.schemaVersion) + ",\n";
    out += "  \"installer_version\": " + EscapeJsonString(m.installerVersion) + ",\n";
    if (m.parts) out += "  \"parts\": " + std::to_string(*m.parts) + ",\n";
    out += std::string("  \"installed\": ") + (m.installed ? "true" : "false") + ",\n";
    out += "  \"installed_at\": " + EscapeJsonString(m.installedAt) + ",\n";
    out += "  \"updated_at\": " + EscapeJsonString(m.updatedAt) + ",\n";
    out += "  \"uninstalled_at\": " + EscapeJsonString(m.uninstalledAt) + ",\n";
    out += "  \"uninstall_reg_hive\": " + EscapeJsonString(m.uninstallRegHive) + ",\n";
    out += "  \"game_exe\": {\n";
    out += "    \"path\": \"MirrorsEdge.exe\",\n";
    out += "    \"size\": " + std::to_string(m.gameExeSize) + ",\n";
    out += "    \"sha256\": " + EscapeJsonString(m.gameExeSha256) + "\n";
    out += "  },\n";
    out += "  \"installed_files\": ";
    AppendFileRecordsJson(out, m.installedFiles, "  ");
    out += ",\n";
    out += "  \"backups\": ";
    AppendBackupRecordsJson(out, m.backups, "  ");
    out += "\n}\n";

    DWORD err = 0;
    std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(out.data()), out.size());
    if (!WriteFileAtomic(manifestPath, data, &err)) {
        outErr = L"Failed to write manifest: " + FormatWin32Error(err);
        return false;
    }
    return true;
}

bool LoadPendingJournal(const std::wstring& pendingPath, PendingJournal& out, std::wstring& outErr) {
    out = PendingJournal{};
    std::vector<uint8_t> bytes;
    DWORD err = 0;
    if (!ReadFileBytes(pendingPath, bytes, &err)) {
        outErr = L"Failed to read pending journal: " + FormatWin32Error(err);
        return false;
    }
    std::string_view sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    JsonVal root;
    JsonParser parser(sv);
    if (!parser.Parse(root) || root.type != JsonVal::Object) {
        outErr = L"Pending journal JSON is malformed.";
        return false;
    }
    out.schemaVersion = static_cast<int>(root.UIntField("schema_version", 1));
    if (root.Field("parts")) {
        auto mask = root.UIntField("parts", UINT64_MAX);
        if (mask > ub::parts::Players) { outErr = L"Invalid parts in pending journal."; return false; }
        out.parts = static_cast<unsigned>(mask);
    }
    out.operation     = root.Str("operation");
    out.slotId        = root.Str("slot_id");
    out.startedAt     = root.Str("started_at");
    out.completedStep = static_cast<int>(root.UIntField("completed_step", 0));
    if (root.UIntField("schema_version") != 1 || !RecordName(out.slotId) ||
        (out.operation != "install" && out.operation != "repair") ||
        !ParseBackupRecords(root.Field("backups"), out.backups) ||
        !ParseFileRecords(root.Field("written_files"), out.writtenFiles)) {
        outErr = L"Incomplete or unsupported Unbound installation journal.";
        return false;
    }
    return true;
}

bool SavePendingJournal(const std::wstring& pendingPath, const PendingJournal& j, std::wstring& outErr) {
    std::string out;
    out += "{\n";
    out += "  \"schema_version\": " + std::to_string(j.schemaVersion) + ",\n";
    out += "  \"operation\": " + EscapeJsonString(j.operation) + ",\n";
    if (j.parts) out += "  \"parts\": " + std::to_string(*j.parts) + ",\n";
    out += "  \"slot_id\": " + EscapeJsonString(j.slotId) + ",\n";
    out += "  \"started_at\": " + EscapeJsonString(j.startedAt) + ",\n";
    out += "  \"completed_step\": " + std::to_string(j.completedStep) + ",\n";
    out += "  \"backups\": ";
    AppendBackupRecordsJson(out, j.backups, "  ");
    out += ",\n";
    out += "  \"written_files\": ";
    AppendFileRecordsJson(out, j.writtenFiles, "  ");
    out += "\n}\n";

    DWORD err = 0;
    std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(out.data()), out.size());
    if (!WriteFileAtomic(pendingPath, data, &err)) {
        outErr = L"Failed to write pending journal: " + FormatWin32Error(err);
        return false;
    }
    return true;
}

} // namespace ub_inst
