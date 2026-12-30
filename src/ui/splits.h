// Pure speedrun split timer, route history, comparisons and time formatting.
// No Windows headers or engine dependencies. All times are integer microseconds.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ub::splits {

inline constexpr size_t kMaxRuns = 50;
inline constexpr const char* kMode62 = "62";
inline constexpr const char* kModeEveryFrame = "every frame";

enum class Clock { Real, Game };

struct SegmentTime {
    bool reached{};
    int64_t us{};
    int64_t gameUs{};
    // An imported best segment is a duration, not a reached split in a PB.
    // A negative value denotes a clock absent from the source file.
    bool duration{};

    bool Has(Clock clock) const noexcept { return reached && Value(clock) >= 0; }

    int64_t Value(Clock clock) const noexcept {
        return clock == Clock::Real ? us : gameUs;
    }
    bool operator==(const SegmentTime&) const = default;
};

struct Run {
    std::string date;
    std::string mode;
    std::string modVersion;
    std::string settings;
    bool finished{};
    std::vector<SegmentTime> times;

    bool operator==(const Run&) const = default;
};

// A segment duration exists only when the segment itself was reached and,
// for any segment after the first, the immediately preceding segment was also reached.
// A skipped segment has no time, and the segment after a skipped one spans multiple
// segments so it never counts as a single segment time.
inline std::optional<int64_t> SingleSegmentUs(const std::vector<SegmentTime>& times, size_t index,
                                              Clock clock = Clock::Game) noexcept {
    if (index >= times.size() || !times[index].Has(clock)) return std::nullopt;
    int64_t end = times[index].Value(clock);
    if (times[index].duration) return end;
    int64_t start = 0;
    if (index > 0) {
        if (!times[index - 1].Has(clock) || times[index - 1].duration) return std::nullopt;
        start = times[index - 1].Value(clock);
    }
    if (end < start) return std::nullopt;
    return end - start;
}

// Trims run history per mode to at most limitPerMode runs without ever dropping,
// for any mode or clock (Real, Game), the personal best finished run or any run
// holding a best single-segment time; drops the oldest of the remaining runs.
inline void TrimRuns(std::vector<Run>& runs, size_t segmentCount, size_t limitPerMode = kMaxRuns) {
    if (runs.size() <= limitPerMode) return;

    std::vector<std::string> modes;
    for (const auto& r : runs) {
        if (std::find(modes.begin(), modes.end(), r.mode) == modes.end()) modes.push_back(r.mode);
    }

    std::vector<bool> drop(runs.size(), false);
    for (const auto& mode : modes) {
        std::vector<size_t> idx;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].mode == mode) idx.push_back(i);
        }
        if (idx.size() <= limitPerMode) continue;

        std::vector<bool> keep(runs.size(), false);
        for (Clock clock : {Clock::Real, Clock::Game}) {
            if (segmentCount > 0) {
                const size_t last = segmentCount - 1;
                size_t bestPb = runs.size();
                int64_t bestTotal = 0;
                for (size_t i : idx) {
                    const auto& r = runs[i];
                    if (!r.finished || last >= r.times.size() || !r.times[last].Has(clock)) continue;
                    const int64_t t = r.times[last].Value(clock);
                    if (bestPb == runs.size() || t < bestTotal) {
                        bestPb = i;
                        bestTotal = t;
                    }
                }
                if (bestPb < runs.size()) keep[bestPb] = true;
            }
            for (size_t s = 0; s < segmentCount; ++s) {
                size_t bestHolder = runs.size();
                int64_t bestSeg = 0;
                for (size_t i : idx) {
                    auto seg = SingleSegmentUs(runs[i].times, s, clock);
                    if (!seg) continue;
                    if (bestHolder == runs.size() || *seg < bestSeg) {
                        bestHolder = i;
                        bestSeg = *seg;
                    }
                }
                if (bestHolder < runs.size()) keep[bestHolder] = true;
            }
        }

        size_t remaining = idx.size();
        for (size_t i : idx) {
            if (remaining <= limitPerMode) break;
            if (!keep[i]) {
                drop[i] = true;
                --remaining;
            }
        }
    }

    size_t write = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        if (!drop[i]) {
            if (write != i) runs[write] = std::move(runs[i]);
            ++write;
        }
    }
    runs.resize(write);
}

struct Route {
    std::string key;
    std::string title;
    std::vector<std::string> segments;
    std::vector<Run> runs;
    int attempts{};
    bool complete{};

    void AddRun(Run run) {
        if (run.times.size() < segments.size()) run.times.resize(segments.size());
        runs.push_back(std::move(run));
        TrimRuns(runs, segments.size(), kMaxRuns);
    }
};

inline const Run* Best(const Route& route, std::string_view mode, Clock clock = Clock::Game) noexcept {
    if (route.segments.empty()) return nullptr;
    const size_t last = route.segments.size() - 1;
    const Run* best = nullptr;
    int64_t bestTime = 0;
    for (const auto& run : route.runs) {
        if (!run.finished || run.mode != mode) continue;
        if (last >= run.times.size() || !run.times[last].Has(clock)) continue;
        int64_t total = run.times[last].Value(clock);
        if (!best || total < bestTime) {
            best = &run;
            bestTime = total;
        }
    }
    return best;
}

inline std::vector<std::optional<int64_t>> BestSegments(const Route& route, std::string_view mode,
                                                        Clock clock = Clock::Game) {
    std::vector<std::optional<int64_t>> best(route.segments.size());
    for (const auto& run : route.runs) {
        if (run.mode != mode) continue;
        const size_t n = std::min(route.segments.size(), run.times.size());
        for (size_t i = 0; i < n; ++i) {
            auto seg = SingleSegmentUs(run.times, i, clock);
            if (!seg) continue;
            if (!best[i] || *seg < *best[i]) best[i] = *seg;
        }
    }
    return best;
}

inline std::optional<int64_t> SumOfBest(const std::vector<std::optional<int64_t>>& bestSegments) noexcept {
    if (bestSegments.empty()) return std::nullopt;
    int64_t sum = 0;
    for (const auto& seg : bestSegments) {
        if (!seg) return std::nullopt;
        sum += *seg;
    }
    return sum;
}

inline std::optional<int64_t> SumOfBest(const Route& route, std::string_view mode,
                                        Clock clock = Clock::Game) {
    return SumOfBest(BestSegments(route, mode, clock));
}

inline std::optional<int64_t> PossibleSave(const Run* bestRun,
                                           const std::vector<std::optional<int64_t>>& bestSegments,
                                           size_t index, Clock clock = Clock::Game) noexcept {
    if (!bestRun || index >= bestSegments.size() || !bestSegments[index]) return std::nullopt;
    auto pbSeg = SingleSegmentUs(bestRun->times, index, clock);
    if (!pbSeg) return std::nullopt;
    return std::max<int64_t>(0, *pbSeg - *bestSegments[index]);
}

inline std::optional<int64_t> PossibleSave(const Route& route, std::string_view mode, size_t index,
                                           Clock clock = Clock::Game) {
    const Run* pb = Best(route, mode, clock);
    if (!pb) return std::nullopt;
    auto best = BestSegments(route, mode, clock);
    return PossibleSave(pb, best, index, clock);
}

// Cumulative difference against the personal best at a completed split, or live on the
// active segment once the active segment is slower than the best segment (or already past PB).
inline std::optional<int64_t> SplitDelta(const std::vector<SegmentTime>& current, const Run* bestRun,
                                         size_t index, Clock clock = Clock::Game) noexcept {
    if (!bestRun || index >= current.size() || index >= bestRun->times.size()) return std::nullopt;
    if (!current[index].Has(clock) || !bestRun->times[index].Has(clock)) return std::nullopt;
    return current[index].Value(clock) - bestRun->times[index].Value(clock);
}

inline std::optional<int64_t> LiveDelta(const std::vector<SegmentTime>& current, size_t activeIndex,
                                        int64_t currentTotalUs, const Run* bestRun,
                                        const std::vector<std::optional<int64_t>>& bestSegments,
                                        Clock clock = Clock::Game) noexcept {
    if (!bestRun || activeIndex >= bestRun->times.size() || !bestRun->times[activeIndex].Has(clock))
        return std::nullopt;
    const int64_t pbSplit = bestRun->times[activeIndex].Value(clock);
    bool show = currentTotalUs > pbSplit;
    if (!show && activeIndex < bestSegments.size() && bestSegments[activeIndex]) {
        bool prevOk = (activeIndex == 0) ||
                      (activeIndex - 1 < current.size() && current[activeIndex - 1].Has(clock));
        if (prevOk) {
            int64_t segStart = activeIndex == 0 ? 0 : current[activeIndex - 1].Value(clock);
            int64_t segElapsed = currentTotalUs - segStart;
            if (segElapsed > *bestSegments[activeIndex]) show = true;
        }
    }
    if (!show) return std::nullopt;
    return currentTotalUs - pbSplit;
}

inline std::optional<int64_t> Delta(const Route& route, std::string_view mode,
                                    const std::vector<SegmentTime>& current, size_t index,
                                    std::optional<int64_t> liveTotalUs = std::nullopt,
                                    Clock clock = Clock::Game) {
    const Run* pb = Best(route, mode, clock);
    if (!pb) return std::nullopt;
    if (index < current.size() && current[index].Has(clock)) return SplitDelta(current, pb, index, clock);
    if (!liveTotalUs) return std::nullopt;
    auto best = BestSegments(route, mode, clock);
    return LiveDelta(current, index, *liveTotalUs, pb, best, clock);
}

// 1:23.456, 23.456, 1:02:03.456. Rounds to nearest millisecond before splitting units.
inline std::string Format(int64_t us) {
    if (us < 0) us = 0;
    const int64_t totalMs = (us + 500) / 1000;
    const int ms = static_cast<int>(totalMs % 1000);
    const int64_t totalSec = totalMs / 1000;
    const int sec = static_cast<int>(totalSec % 60);
    const int64_t totalMin = totalSec / 60;
    const int min = static_cast<int>(totalMin % 60);
    const int64_t hours = totalMin / 60;

    char buf[48];
    if (hours > 0) {
        std::snprintf(buf, sizeof buf, "%lld:%02d:%02d.%03d", static_cast<long long>(hours), min, sec, ms);
    } else if (totalMin > 0) {
        std::snprintf(buf, sizeof buf, "%d:%02d.%03d", min, sec, ms);
    } else {
        std::snprintf(buf, sizeof buf, "%d.%03d", sec, ms);
    }
    return buf;
}

// +0.42, -1.07, +1:02.34, -1:02:03.45. Rounds to nearest centisecond; never "-0.00".
inline std::string FormatDelta(int64_t us) {
    const bool neg = us < 0;
    const uint64_t absUs = neg ? static_cast<uint64_t>(-(us + 1)) + 1u : static_cast<uint64_t>(us);
    const uint64_t totalCs = (absUs + 5000u) / 10000u;
    const char sign = (neg && totalCs > 0) ? '-' : '+';

    const int cs = static_cast<int>(totalCs % 100u);
    const uint64_t totalSec = totalCs / 100u;
    const int sec = static_cast<int>(totalSec % 60u);
    const uint64_t totalMin = totalSec / 60u;
    const int min = static_cast<int>(totalMin % 60u);
    const uint64_t hours = totalMin / 60u;

    char buf[48];
    if (hours > 0) {
        std::snprintf(buf, sizeof buf, "%c%llu:%02d:%02d.%02d", sign,
                      static_cast<unsigned long long>(hours), min, sec, cs);
    } else if (totalMin > 0) {
        std::snprintf(buf, sizeof buf, "%c%d:%02d.%02d", sign, min, sec, cs);
    } else {
        std::snprintf(buf, sizeof buf, "%c%d.%02d", sign, sec, cs);
    }
    return buf;
}

class Tracker {
public:
    enum class State { Idle, Running, Finished };

    explicit Tracker(Route& route) : route_(route) {}

    void Configure(std::string mode, std::string modVersion = {}, std::string settings = {},
                   std::string date = {}) {
        SetMode(std::move(mode));
        modVersion_ = std::move(modVersion);
        settings_ = std::move(settings);
        date_ = std::move(date);
    }

    void SetDate(std::string date) { date_ = std::move(date); }
    void SetMode(std::string mode) {
        if (IsRunning() && mode != mode_) {
            // A mixed-rate attempt must not contribute even a best segment.
            DiscardAttempt();
        }
        mode_ = std::move(mode);
    }
    void SetSettings(std::string settings) { settings_ = std::move(settings); }

    void Start(int64_t now) {
        if (state_ == State::Running) StoreUnfinished();
        state_ = State::Running;
        paused_ = false;
        startUs_ = now;
        lastUs_ = now;
        loadTotalUs_ = 0;
        gameUs_.reset();
        pauseStartUs_ = 0;
        cursor_ = 0;
        lastId_ = -1;
        ++route_.attempts;

        current_ = Run{};
        current_.date = date_;
        current_.mode = mode_;
        current_.modVersion = modVersion_;
        current_.settings = settings_;
        current_.finished = false;
        current_.times.assign(route_.segments.size(), SegmentTime{});
    }

    bool Split(int id, std::string_view name, int64_t now) {
        if (state_ != State::Running) return false;
        Advance(now);

        if (!route_.complete) {
            if (!name.empty()) {
                for (size_t i = 0; i < cursor_ && i < route_.segments.size(); ++i) {
                    if (route_.segments[i] == name) return false;
                }
                for (size_t i = cursor_; i < route_.segments.size(); ++i) {
                    if (route_.segments[i] == name) {
                        RecordAt(i);
                        lastId_ = static_cast<int>(i);
                        cursor_ = i + 1;
                        return true;
                    }
                }
            }
            if (id >= 0 && id <= lastId_) return false;
            size_t idx = cursor_;
            if (id >= 0) {
                idx = static_cast<size_t>(id);
                if (idx < cursor_) return false;
            }
            while (route_.segments.size() <= idx) {
                std::string label = (route_.segments.size() == idx && !name.empty())
                    ? std::string(name)
                    : ("Checkpoint " + std::to_string(route_.segments.size() + 1));
                AppendDiscoveredSegment(std::move(label));
            }
            if (!name.empty() && route_.segments[idx].starts_with("Checkpoint "))
                route_.segments[idx] = std::string(name);
            RecordAt(idx);
            lastId_ = static_cast<int>(idx);
            cursor_ = idx + 1;
            return true;
        }

        size_t idx = route_.segments.size();
        if (!name.empty()) {
            if (id >= 0 && static_cast<size_t>(id) >= cursor_ &&
                static_cast<size_t>(id) < route_.segments.size() &&
                route_.segments[static_cast<size_t>(id)] == name) {
                idx = static_cast<size_t>(id);
            } else {
                for (size_t i = cursor_; i < route_.segments.size(); ++i) {
                    if (route_.segments[i] == name) { idx = i; break; }
                }
            }
        } else if (id >= 0) {
            idx = static_cast<size_t>(id);
        }
        if (idx < cursor_ || idx >= route_.segments.size()) return false;
        RecordAt(idx);
        lastId_ = static_cast<int>(idx);
        cursor_ = idx + 1;
        return true;
    }

    bool Finish(int64_t now, std::string_view finishName = "Finish") {
        if (state_ != State::Running) return false;
        Advance(now);

        if (!route_.complete) {
            std::string label = finishName.empty() ? "Finish" : std::string(finishName);
            // A longer abandoned attempt may have discovered a different tail.
            // Drop its times too, so none are reinterpreted as finish times.
            route_.segments.resize(cursor_);
            current_.times.resize(cursor_);
            for (auto& run : route_.runs) run.times.resize(cursor_);
            if (!cursor_ || route_.segments.back() != label)
                AppendDiscoveredSegment(std::move(label));
            RecordAt(route_.segments.size() - 1);
            route_.complete = true;
        } else {
            if (route_.segments.empty()) {
                AppendDiscoveredSegment(finishName.empty() ? "Finish" : std::string(finishName));
                route_.complete = true;
            }
            RecordAt(route_.segments.size() - 1);
        }

        cursor_ = route_.segments.size();
        current_.finished = true;
        state_ = State::Finished;
        paused_ = false;
        route_.AddRun(current_);
        return true;
    }

    void Reset() {
        if (state_ == State::Running) StoreUnfinished();
        DiscardAttempt();
    }

    void PauseLoading(int64_t now) noexcept {
        if (state_ != State::Running || paused_) return;
        Advance(now);
        paused_ = true;
        pauseStartUs_ = lastUs_;
    }

    void ResumeLoading(int64_t now) noexcept {
        if (state_ != State::Running || !paused_) return;
        Advance(now);
        loadTotalUs_ += (lastUs_ - pauseStartUs_);
        paused_ = false;
    }

    void OnDeath() noexcept {} // Death never resets or pauses a speedrun attempt.

    // Trials and chapter races supply an absolute elapsed clock, independent
    // of real time (including script pauses, dilation and fixed world steps).
    void SetGameTime(int64_t us) noexcept {
        if (IsRunning() && us >= 0) gameUs_ = us;
    }

    int64_t Now(int64_t now, Clock clock = Clock::Game) noexcept {
        if (state_ == State::Running) Advance(now);
        return Elapsed(clock);
    }

    int64_t Elapsed(Clock clock = Clock::Game) const noexcept {
        if (state_ == State::Idle) return 0;
        if (state_ == State::Finished && !current_.times.empty())
            return current_.times.back().Value(clock);
        const int64_t real = lastUs_ - startUs_;
        if (clock == Clock::Real) return real;
        if (gameUs_) return *gameUs_;
        const int64_t loading = loadTotalUs_ + (paused_ ? (lastUs_ - pauseStartUs_) : 0);
        return std::max<int64_t>(0, real - loading);
    }

    State GetState() const noexcept { return state_; }
    bool IsRunning() const noexcept { return state_ == State::Running; }
    bool IsFinished() const noexcept { return state_ == State::Finished; }
    bool IsLoading() const noexcept { return paused_; }
    size_t CurrentSegment() const noexcept { return cursor_; }
    const Run& CurrentRun() const noexcept { return current_; }
    const Route& GetRoute() const noexcept { return route_; }
    Route& GetRoute() noexcept { return route_; }
    bool IsRouteSealed() const noexcept { return route_.complete; }
    void SealRoute() noexcept { route_.complete = !route_.segments.empty(); }

private:
    void DiscardAttempt() {
        state_ = State::Idle;
        paused_ = false;
        cursor_ = 0;
        lastId_ = -1;
        current_ = Run{};
    }

    void Advance(int64_t now) noexcept {
        if (now > lastUs_) lastUs_ = now;
    }

    void RecordAt(size_t idx) {
        if (current_.times.size() <= idx) current_.times.resize(idx + 1);
        current_.times[idx] = SegmentTime{true, Elapsed(Clock::Real), Elapsed(Clock::Game)};
    }

    void AppendDiscoveredSegment(std::string label) {
        route_.segments.push_back(std::move(label));
        current_.times.resize(route_.segments.size());
        for (auto& run : route_.runs) {
            if (run.times.size() < route_.segments.size()) run.times.resize(route_.segments.size());
        }
    }

    void StoreUnfinished() {
        bool anyReached = std::any_of(current_.times.begin(), current_.times.end(),
                                      [](const SegmentTime& t) { return t.reached; });
        if (anyReached) {
            current_.finished = false;
            route_.AddRun(current_);
        }
    }

    Route& route_;
    State state_{State::Idle};
    bool paused_{};
    int64_t startUs_{};
    int64_t lastUs_{};
    int64_t loadTotalUs_{};
    int64_t pauseStartUs_{};
    std::optional<int64_t> gameUs_;
    size_t cursor_{};
    int lastId_{-1};
    std::string mode_{kModeEveryFrame};
    std::string modVersion_;
    std::string settings_;
    std::string date_;
    Run current_{};
};

} // namespace ub::splits
