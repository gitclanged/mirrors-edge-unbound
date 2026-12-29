#pragma once
#include "../../src/ui/counter_panel.h"
#include "../../src/ui/counter_run.h"
#include <vector>
#include <stdexcept>
#include <string>

namespace panel {
inline bool ReadFlight(const char* path, std::vector<FlightRow>& rows) {
    FILE* in = fopen(path, "r");
    if (!in) return false;
    char line[128];
    bool ok = fgets(line, sizeof line, in) && !strcmp(line, Header);
    while (ok && fgets(line, sizeof line, in)) {
        const char *p = line, *end = line + strlen(line);
        auto field = [&](auto& value, char separator) {
            auto result = std::from_chars(p, end, value);
            p = result.ptr;
            return result.ec == std::errc{} && p < end && *p++ == separator;
        };
        FlightRow r;
        // A process killed inside fflush can leave an unfinished final line.
        bool tail = feof(in) && end != p && end[-1] != '\n';
        if (tail) { line[end - line] = '\n'; ++end; }
        ok = field(r.at, ',') && field(r.game, ',') && field(r.steps, ',') && field(r.pieces, '\n')
            && std::isfinite(r.at) && std::isfinite(r.game);
        if (!ok && tail) { ok = true; break; }
        if (ok) rows.push_back(r);
    }
    ok = ok && !ferror(in) && !rows.empty();
    fclose(in);
    if (!ok) rows.clear();
    return ok;
}

struct Result {
    std::string title;
    double fps, low, rare, slowest, seconds;
    size_t frames;
};

inline std::vector<FlightRow> Load(const std::string& path) {
    std::vector<FlightRow> rows;
    if (!ReadFlight(path.c_str(), rows)) throw std::runtime_error("Cannot read counter CSV " + path);
    // Keep the last flight, discarding a menu or previous level and the loading second.
    while (!rows.empty() && rows.back().game < 1) rows.pop_back();
    size_t first = rows.size();
    while (first && rows[first-1].game >= 1) {
        if (first < rows.size() && rows[first-1].game > rows[first].game) break;
        --first;
    }
    rows.erase(rows.begin(), rows.begin() + first);
    if (rows.size() < 2) throw std::runtime_error("No loaded flight in " + path);
    for (size_t i = 1; i < rows.size(); ++i)
        if (rows[i].at <= rows[i-1].at) throw std::runtime_error("Non-increasing real time in " + path);
    return rows;
}

inline Result Results(const std::vector<FlightRow>& rows, const std::string& title, double from, double to) {
    auto first = std::lower_bound(rows.begin(), rows.end(), float(from), [](auto& r, float t) { return r.game < t; });
    auto end = std::upper_bound(rows.begin(), rows.end(), float(to), [](float t, auto& r) { return t < r.game; });
    if (end - first < 2) throw std::runtime_error("No complete frame intervals for " + title);
    std::vector<double> ms;
    for (auto i = first + 1; i != end; ++i) ms.push_back((i->at - (i-1)->at) * 1000);
    double seconds = (end-1)->at - first->at;
    std::sort(ms.begin(), ms.end(), std::greater<double>());
    auto low = [&](size_t divisor) {
        size_t n = std::max<size_t>(1, ms.size() / divisor);
        double sum = 0;
        for (size_t i = 0; i < n; ++i) sum += ms[i];
        return 1000. * n / sum;
    };
    return {title, double(ms.size()) / seconds, low(100), low(1000), ms.front(), seconds, ms.size()};
}

struct Timeline {
    const std::vector<FlightRow>& rows;
    std::unique_ptr<History> history = std::make_unique<History>();
    size_t next = 0;
    Reading reading{-1, -1, -1, -1, -1, -1, -1};

    // Prime the rolling windows from the level start, including samples before the edit.
    bool Advance(double clock) {
        bool changed = false;
        while (next < rows.size() && rows[next].game <= float(clock)) {
            const auto& r = rows[next++];
            if (next == 1) history->Start(r.at, r.steps);
            else if (history->Sample(r.at, r.steps, r.pieces, reading)) changed = true;
        }
        return changed;
    }
};
} // namespace panel
