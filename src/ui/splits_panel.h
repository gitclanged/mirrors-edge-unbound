// Speedrun splits panel in the game's Options look using overlay_style.h.
// Composes opaque pixels into a caller-supplied buffer; redraws only changed areas
// and caps running-timer digit redraws at 60 per second.
#pragma once
#include "overlay_style.h"
#include "splits.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace ub::splits {

inline constexpr int kMaxPanelRows = 7;
inline constexpr unsigned kGainGreen = 0xFF006356; // same green as practice.cpp
inline constexpr unsigned kLossRed = panel::game::Red;
inline constexpr int64_t kTimerRedrawIntervalUs = (1000000 + 59) / 60;

enum class DeltaTone : uint8_t { Neutral, Gain, Loss };

inline DeltaTone ComparisonTone(int64_t us) noexcept {
    // Same half-centisecond rounding as FormatDelta, including +0.00.
    return us <= -5000 ? DeltaTone::Gain : us >= 5000 ? DeltaTone::Loss : DeltaTone::Neutral;
}

struct SplitRowView {
    char name[64]{};
    char delta[24]{};
    char time[24]{};
    DeltaTone tone{DeltaTone::Neutral};
    bool active{};

    bool operator==(const SplitRowView& o) const noexcept {
        return tone == o.tone && active == o.active &&
               std::strncmp(name, o.name, sizeof name) == 0 &&
               std::strncmp(delta, o.delta, sizeof delta) == 0 &&
               std::strncmp(time, o.time, sizeof time) == 0;
    }
};

struct SplitsBodyView {
    char title[64]{};
    char subtitle[32]{};
    int rowCount{};
    std::array<SplitRowView, kMaxPanelRows> rows{};
    char sumOfBest[24]{};
    char possibleSave[24]{};

    bool operator==(const SplitsBodyView& o) const noexcept {
        const int count = std::clamp(rowCount, 0, kMaxPanelRows);
        if (count != std::clamp(o.rowCount, 0, kMaxPanelRows) ||
            std::strncmp(title, o.title, sizeof title) != 0 ||
            std::strncmp(subtitle, o.subtitle, sizeof subtitle) != 0 ||
            std::strncmp(sumOfBest, o.sumOfBest, sizeof sumOfBest) != 0 ||
            std::strncmp(possibleSave, o.possibleSave, sizeof possibleSave) != 0) return false;
        for (int i = 0; i < count; ++i) {
            if (!(rows[static_cast<size_t>(i)] == o.rows[static_cast<size_t>(i)])) return false;
        }
        return true;
    }
};

struct SplitsView {
    SplitsBodyView body{};
    size_t firstSegment{};
    char timer[24]{"0.000"};
    DeltaTone timerTone{DeltaTone::Neutral};
    bool running{};
};

inline void CopyTruncated(char* dst, size_t cap, std::string_view src) noexcept {
    if (!cap) return;
    size_t n = std::min(cap - 1, src.size());
    while (n && n < src.size() && (src[n] & 0xC0) == 0x80) --n;
    if (n) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

inline SplitsView BuildSplitsView(const Route& route, const Tracker& tracker, std::string_view mode,
                                  Clock clock = Clock::Game) {
    SplitsView v{};
    v.running = tracker.IsRunning();

    const std::string_view heading = !route.title.empty() ? std::string_view(route.title)
                                   : !route.key.empty()   ? std::string_view(route.key)
                                                          : std::string_view("SPLITS");
    CopyTruncated(v.body.title, sizeof v.body.title, heading);
    CopyTruncated(v.body.subtitle, sizeof v.body.subtitle,
                  mode == kMode62 ? "62 Hz" : "Every frame");

    const Run* pb = Best(route, mode, clock);
    const auto bestSegs = BestSegments(route, mode, clock);
    const auto sob = SumOfBest(bestSegs);
    CopyTruncated(v.body.sumOfBest, sizeof v.body.sumOfBest, sob ? Format(*sob) : std::string_view("--"));

    const size_t total = route.segments.size();
    const size_t active = std::min(tracker.CurrentSegment(), total > 0 ? total - 1 : 0);
    const int64_t elapsed = tracker.Elapsed(clock);
    const auto& curTimes = tracker.CurrentRun().times;

    // Possible time save: active segment when running and available, otherwise remaining sum across PB.
    std::optional<int64_t> saveUs;
    if (pb) {
        if (tracker.IsRunning() && tracker.CurrentSegment() < total) {
            saveUs = PossibleSave(pb, bestSegs, tracker.CurrentSegment(), clock);
        } else {
            int64_t totalSave = 0;
            bool any = false;
            for (size_t i = 0; i < total; ++i) {
                if (auto s = PossibleSave(pb, bestSegs, i, clock)) {
                    totalSave += *s;
                    any = true;
                }
            }
            if (any) saveUs = totalSave;
        }
    }
    CopyTruncated(v.body.possibleSave, sizeof v.body.possibleSave,
                  saveUs ? Format(*saveUs) : std::string_view("--"));

    // Select up to 7 segments centered around the current segment.
    if (total > 0) {
        const size_t count = std::min<size_t>(total, kMaxPanelRows);
        size_t first = 0;
        if (total > count) {
            const size_t half = count / 2;
            if (active > half) first = std::min(active - half, total - count);
        }
        v.firstSegment = first;
        v.body.rowCount = static_cast<int>(count);

        for (size_t r = 0; r < count; ++r) {
            const size_t idx = first + r;
            SplitRowView& row = v.body.rows[r];
            CopyTruncated(row.name, sizeof row.name, route.segments[idx]);
            row.active = tracker.IsRunning() && (idx == tracker.CurrentSegment());

            const bool reachedNow = (idx < curTimes.size() && curTimes[idx].Has(clock));
            if (reachedNow) {
                CopyTruncated(row.time, sizeof row.time, Format(curTimes[idx].Value(clock)));
                if (auto d = SplitDelta(curTimes, pb, idx, clock)) {
                    CopyTruncated(row.delta, sizeof row.delta, FormatDelta(*d));
                    row.tone = ComparisonTone(*d);
                }
            } else if (idx < tracker.CurrentSegment() && (tracker.IsRunning() || tracker.IsFinished())) {
                CopyTruncated(row.time, sizeof row.time, "-");
            } else {
                if (pb && idx < pb->times.size() && pb->times[idx].Has(clock)) {
                    CopyTruncated(row.time, sizeof row.time, Format(pb->times[idx].Value(clock)));
                } else {
                    CopyTruncated(row.time, sizeof row.time, "--");
                }
                if (row.active) {
                    if (auto ld = LiveDelta(curTimes, idx, elapsed, pb, bestSegs, clock)) {
                        CopyTruncated(row.delta, sizeof row.delta, FormatDelta(*ld));
                        row.tone = ComparisonTone(*ld);
                    }
                }
            }
        }
    }

    CopyTruncated(v.timer, sizeof v.timer, Format(elapsed));
    if (tracker.IsFinished() && pb && total > 0 && curTimes.size() >= total && curTimes[total - 1].Has(clock) &&
        pb->times.size() >= total && pb->times[total - 1].Has(clock)) {
        const auto ms = [](int64_t us) { return (us + 500) / 1000; };
        const auto diff = ms(curTimes[total - 1].Value(clock)) - ms(pb->times[total - 1].Value(clock));
        v.timerTone = diff < 0 ? DeltaTone::Gain : diff > 0 ? DeltaTone::Loss : DeltaTone::Neutral;
    } else if (tracker.IsRunning() && tracker.CurrentSegment() < total) {
        if (auto ld = LiveDelta(curTimes, tracker.CurrentSegment(), elapsed, pb, bestSegs, clock)) {
            v.timerTone = ComparisonTone(*ld);
        }
    }
    return v;
}

enum class RedrawResult : uint8_t { None, TimerOnly, Full };

class SplitsPanel {
public:
    static int WidthForPicture(int pictureHeight) noexcept {
        return std::clamp(pictureHeight / 3, 240, 1440);
    }

    int Px(int designUnits) const noexcept {
        return (designUnits * width_ + 180) / 360;
    }

    bool Make(int pictureHeight, const panel::game::Book& book, D3DFORMAT format) {
        if (!panel::PixelSize(format) || pictureHeight < 240) return false;
        format_ = format;
        width_ = WidthForPicture(pictureHeight);
        // Design grid: 360 wide; header 34, 7 rows * 25 = 175, timer band 58, footer 54 -> 326.
        height_ = Px(326);
        timerRect_ = RECT{Px(10), Px(215), width_ - Px(10), Px(270)};

        if (!titleFont_.Make(Px(24), book, panel::game::Headline) ||
            !labelFont_.Make(Px(17), book, panel::game::Regular) ||
            !valueFont_.Make(Px(17), book, panel::game::Bold) ||
            !bigFont_.Make(Px(44), book, panel::game::Bold, "0123456789:.")) {
            return false;
        }
        MakeFixedDigits(valueFont_);
        MakeFixedDigits(bigFont_);
        Invalidate();
        ready_ = true;
        return true;
    }

    void Invalidate() noexcept {
        hasCached_ = false;
        lastTimerDrawUs_ = INT64_MIN / 2;
    }

    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }
    RECT TimerRect() const noexcept { return timerRect_; }
    D3DFORMAT Format() const noexcept { return format_; }

    RedrawResult Compose(SplitsView view, int64_t nowUs, void* pixels, int pitch,
                         RECT* dirtyOut = nullptr, RECT* deltaOut = nullptr) {
        if (deltaOut) *deltaOut = {};
        if (!ready_ || !pixels || pitch < width_ * panel::PixelSize(format_)) {
            if (dirtyOut) *dirtyOut = RECT{};
            return RedrawResult::None;
        }

        // The public view is a fixed-size buffer, including when supplied by
        // another producer. Bound it before any font measurement or caching.
        auto terminate = [](auto& field) { field[sizeof field - 1] = '\0'; };
        terminate(view.timer);
        terminate(view.body.title);
        terminate(view.body.subtitle);
        terminate(view.body.sumOfBest);
        terminate(view.body.possibleSave);
        auto& count = view.body.rowCount;
        count = std::clamp(count, 0, kMaxPanelRows);
        for (int i = 0; i < count; ++i) {
            auto& row = view.body.rows[i];
            terminate(row.name);
            terminate(row.time);
            terminate(row.delta);
        }
        const bool bodyChanged = !hasCached_ || !(view.body == cachedBody_);
        // A live comparison can change with every reading. Give callers
        // supporting two uploads just its digit cell and the main clock.
        int live = -1;
        if (bodyChanged && deltaOut && hasCached_ && view.running && cachedRunning_) {
            auto copy = cachedBody_;
            for (int i = 0; i < copy.rowCount; ++i) {
                auto& row = copy.rows[i];
                if (!row.active) continue;
                CopyTruncated(row.delta, sizeof row.delta, view.body.rows[i].delta);
                row.tone = view.body.rows[i].tone;
                if (copy == view.body) live = i;
                break;
            }
        }
        if (bodyChanged && live < 0) {
            DrawFull(view, pixels, pitch);
            cachedBody_ = view.body;
            CopyTruncated(cachedTimer_, sizeof cachedTimer_, view.timer);
            cachedTimerTone_ = view.timerTone;
            cachedRunning_ = view.running;
            hasCached_ = true;
            lastTimerDrawUs_ = nowUs;
            if (dirtyOut) *dirtyOut = RECT{0, 0, width_, height_};
            return RedrawResult::Full;
        }

        const bool timerChanged = (std::strcmp(view.timer, cachedTimer_) != 0) ||
                                  (view.timerTone != cachedTimerTone_) ||
                                  (view.running != cachedRunning_);
        if (!timerChanged && live < 0) {
            if (dirtyOut) *dirtyOut = RECT{};
            return RedrawResult::None;
        }

        // Cap live running-time redraws at 60 Hz; always draw state transitions (stop/finish) immediately.
        if (view.running && cachedRunning_ && (nowUs - lastTimerDrawUs_ < kTimerRedrawIntervalUs)) {
            if (dirtyOut) *dirtyOut = RECT{};
            return RedrawResult::None;
        }

        if (live >= 0) {
            *deltaOut = DrawDelta(view.body.rows[live], live, pixels, pitch);
            cachedBody_ = view.body;
        }
        DrawTimerArea(view, pixels, pitch);
        CopyTruncated(cachedTimer_, sizeof cachedTimer_, view.timer);
        cachedTimerTone_ = view.timerTone;
        cachedRunning_ = view.running;
        lastTimerDrawUs_ = nowUs;
        if (dirtyOut) *dirtyOut = timerRect_;
        return RedrawResult::TimerOnly;
    }

private:
    // Ensure '0'..'9' share an identical cell advance and centered ink even on GDI Segoe UI fallback.
    static void MakeFixedDigits(panel::game::Font& f) noexcept {
        if (!f.ink || f.height <= 0) return;
        int maxAdv = 1;
        for (int c = '0'; c <= '9'; ++c) {
            maxAdv = std::max(maxAdv, f.advance[c - 32]);
        }
        for (int c = '0'; c <= '9'; ++c) {
            const int idx = c - 32;
            const int oldAdv = f.advance[idx];
            if (oldAdv < maxAdv) {
                const int shift = (maxAdv - oldAdv) / 2;
                if (shift > 0 && maxAdv <= f.height) {
                    for (int row = 0; row < f.height; ++row) {
                        BYTE* cell = f.ink.get() + (row * 96 + idx) * f.height;
                        std::memmove(cell + shift, cell, static_cast<size_t>(oldAdv));
                        std::memset(cell, 0, static_cast<size_t>(shift));
                    }
                }
                f.advance[idx] = std::min(maxAdv, f.height);
            }
        }
    }

    static unsigned ToneColor(DeltaTone tone, unsigned neutral) noexcept {
        if (tone == DeltaTone::Gain) return kGainGreen;
        if (tone == DeltaTone::Loss) return kLossRed;
        return neutral;
    }

    static panel::game::OpaquePanel SubPanel(void* base, int pitch, D3DFORMAT fmt, RECT r) noexcept {
        const int bytes = panel::PixelSize(fmt);
        BYTE* ptr = static_cast<BYTE*>(base) + r.top * pitch + r.left * bytes;
        return panel::game::OpaquePanel{D3DLOCKED_RECT{pitch, ptr}, r.right - r.left, r.bottom - r.top, fmt};
    }

    void FitText(char* out, size_t cap, const char* src, const panel::game::Font& font, int maxWidth) const noexcept {
        CopyTruncated(out, cap, src);
        if (font.Width(out) <= maxWidth) return;
        const int dots = font.Width("..");
        size_t n = std::strlen(out);
        while (n > 0 && font.Width(out) + dots > maxWidth) {
            do { --n; } while (n && (out[n] & 0xC0) == 0x80);
            out[n] = '\0';
        }
        if (n + 2 < cap) {
            out[n] = '.';
            out[n + 1] = '.';
            out[n + 2] = '\0';
        }
    }

    RECT DeltaRect(const SplitRowView& row, int index) const noexcept {
        const int y = Px(38) + index * Px(24);
        // Reserve the measured time plus a gap, even for multi-hour splits.
        const int right = std::clamp(width_ - Px(20) - valueFont_.Width(row.time),
                                     Px(130), width_ - Px(96));
        return {right - Px(88), y, right, y + Px(24) - 1};
    }

    RECT DrawDelta(const SplitRowView& row, int index, void* pixels, int pitch) const {
        namespace g = panel::game;
        const RECT rect = DeltaRect(row, index);
        auto cell = SubPanel(pixels,pitch,format_,rect);
        unsigned bg = row.active ? g::Strip : g::Paper;
        cell.Clear(bg);
        cell.Text(valueFont_,cell.width - valueFont_.Width(row.delta),Px(3),row.delta,
                  ToneColor(row.tone,g::Steel),bg);
        return rect;
    }

    void DrawFull(const SplitsView& v, void* pixels, int pitch) const {
        namespace g = panel::game;
        g::OpaquePanel full{D3DLOCKED_RECT{pitch, pixels}, width_, height_, format_};
        full.Clear(g::Paper);

        // Header strip.
        const int headerH = Px(34);
        SubPanel(pixels, pitch, format_, RECT{0, 0, width_, headerH}).Clear(g::Strip);
        const int subW = labelFont_.Width(v.body.subtitle);
        const int pad = Px(14);
        char clippedTitle[64];
        FitText(clippedTitle, sizeof clippedTitle, v.body.title, titleFont_,
                std::max(Px(80), width_ - 2 * pad - subW - Px(10)));
        full.Text(titleFont_, pad, Px(5), clippedTitle, g::Blue, g::Strip);
        full.Text(labelFont_, width_ - pad - subW, Px(8), v.body.subtitle, g::Steel, g::Strip);

        // Up to 7 segment rows.
        const int rowTop0 = Px(38);
        const int rowStep = Px(24);
        const int timeRight = width_ - pad;

        for (int i = 0; i < kMaxPanelRows; ++i) {
            const int y = rowTop0 + i * rowStep;
            if (i >= v.body.rowCount) continue;
            const SplitRowView& row = v.body.rows[static_cast<size_t>(i)];
            unsigned bg = g::Paper;
            if (row.active) {
                bg = g::Strip;
                SubPanel(pixels, pitch, format_, RECT{Px(6), y, width_ - Px(6), y + rowStep - 1}).Clear(bg);
                SubPanel(pixels, pitch, format_, RECT{Px(6), y, Px(9), y + rowStep - 1}).Clear(g::Blue);
            }
            const auto delta = DeltaRect(row, i);
            const int nameMax = delta.left - Px(6) - pad;
            char clippedName[64];
            FitText(clippedName, sizeof clippedName, row.name, row.active ? valueFont_ : labelFont_, nameMax);
            full.Text(row.active ? valueFont_ : labelFont_, pad, y + Px(3), clippedName,
                      row.active ? g::Navy : g::Blue, bg);

            if (row.delta[0]) DrawDelta(row,i,pixels,pitch);
            if (row.time[0]) {
                const int tw = valueFont_.Width(row.time);
                auto cell = SubPanel(pixels, pitch, format_, {delta.right + Px(6), y, timeRight, delta.bottom});
                cell.Text(valueFont_, cell.width - tw, Px(3), row.time, g::Blue, bg);
            }
        }

        // Upper rule before current running time.
        SubPanel(pixels, pitch, format_, RECT{pad, Px(211), width_ - pad, Px(211) + std::max(1, Px(1))}).Clear(g::Rule);

        // Large current time digits area.
        DrawTimerArea(v, pixels, pitch);

        // Lower rule before Sum of Best and Possible Time Save.
        SubPanel(pixels, pitch, format_, RECT{pad, Px(273), width_ - pad, Px(273) + std::max(1, Px(1))}).Clear(g::Rule);

        full.Text(labelFont_, pad, Px(279), "Sum of best", g::Steel, g::Paper);
        full.Text(valueFont_, timeRight - valueFont_.Width(v.body.sumOfBest), Px(279),
                  v.body.sumOfBest, g::Blue, g::Paper);

        full.Text(labelFont_, pad, Px(301), "Possible time save", g::Steel, g::Paper);
        full.Text(valueFont_, timeRight - valueFont_.Width(v.body.possibleSave), Px(301),
                  v.body.possibleSave, g::Blue, g::Paper);
    }

    void DrawTimerArea(const SplitsView& v, void* pixels, int pitch) const {
        namespace g = panel::game;
        g::OpaquePanel area = SubPanel(pixels, pitch, format_, timerRect_);
        area.Clear(g::Paper);
        const unsigned color = ToneColor(v.timerTone, v.running ? g::Blue : g::Steel);
        const int tw = bigFont_.Width(v.timer);
        const int localX = std::max<int>(0, int(timerRect_.right - timerRect_.left) - Px(4) - tw);
        const int localY = std::max<int>(0, (int(timerRect_.bottom - timerRect_.top) - bigFont_.height) / 2);
        area.Text(bigFont_, localX, localY, v.timer, color, g::Paper);
    }

    D3DFORMAT format_{D3DFMT_A8R8G8B8};
    int width_{};
    int height_{};
    RECT timerRect_{};
    panel::game::Font titleFont_{};
    panel::game::Font labelFont_{};
    panel::game::Font valueFont_{};
    panel::game::Font bigFont_{};
    bool ready_{};

    bool hasCached_{};
    SplitsBodyView cachedBody_{};
    char cachedTimer_[24]{};
    DeltaTone cachedTimerTone_{DeltaTone::Neutral};
    bool cachedRunning_{};
    int64_t lastTimerDrawUs_{INT64_MIN / 2};
};

} // namespace ub::splits
