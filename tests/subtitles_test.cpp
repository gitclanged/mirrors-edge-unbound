// Offline tests for src/ui/subtitles.h across sizes 75/100/150/200 and 16:9, 21:9, 4:3:
// long lines, single word longer than the safe width, two speakers (inline and sequential),
// dark background box bounds, and strict containment inside [0, vpW] x [0, vpH].
#include "../src/ui/subtitles.h"
#include <cmath>
#include <cstdio>
#include <cwchar>

using namespace ub::subtitles;

static int g_fails = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        if (g_fails < 30) std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
        ++g_fails; \
    } \
} while (0)

struct Mode { const char* name; float w, h; };

static constexpr Mode kModes[] = {
    { "16:9 720p",   1280.0f,  720.0f },
    { "16:9 1080p",  1920.0f, 1080.0f },
    { "16:9 4K",     3840.0f, 2160.0f },
    { "21:9 1080p",  2560.0f, 1080.0f },
    { "21:9 1440p",  3440.0f, 1440.0f },
    { "4:3 768p",    1024.0f,  768.0f },
    { "4:3 1200p",   1600.0f, 1200.0f },
};

static constexpr int kSizes[] = { 75, 100, 150, 200 };

// Base line step at 720p 100% (~24px in stock MultiFont * 1.1).
static float StepFor(const Mode& m, int sizePct) {
    return std::floor(24.0f * (ScaledFontHeight(m.w, m.h, sizePct) / 720.0f));
}

// Stand-in for the native measurement call on machines without the game.
static int WrapLinesForStep(const wchar_t* s, float width, float step, LineSpan (&lines)[kMaxLines]) {
    return WrapLines(s, width, [step](const wchar_t*, size_t n) { return n * step * 0.5f; }, lines);
}

static void CheckInsidePicture(const Mode& m, const PlacedBlock& p, const LineSpan* lines, float step) {
    for (int i = 0; i < p.lineCount; ++i) {
        const auto& ln = lines[p.firstLine + i];
        float left = p.centerX - 0.5f * ln.widthPx;
        float right = p.centerX + 0.5f * ln.widthPx;
        float top = p.lineY[i];
        float bot = top + step;
        CHECK(left >= -0.01f && right <= m.w + 0.01f);
        CHECK(top >= -0.01f && bot <= m.h + 0.01f);
        if (i > 0) CHECK(top >= p.lineY[i - 1] + step - 0.01f);
        if (p.hasBox) {
            CHECK(p.box.x <= left + 0.01f && p.box.x + p.box.w >= right - 0.01f);
            CHECK(p.box.y <= top + 0.01f && p.box.y + p.box.h >= bot - 0.01f);
        }
    }
    if (p.hasBox) {
        CHECK(p.box.x >= 0.0f && p.box.y >= 0.0f);
        CHECK(p.box.x + p.box.w <= m.w + 0.01f);
        CHECK(p.box.y + p.box.h <= m.h + 0.01f);
        CHECK(p.box.w > 0.0f && p.box.h > 0.0f);
    }
}

static void TestLongLinesAndSizes() {
    const wchar_t* kLong =
        L"Merc: Faith, CPF tactical units are locking down the plaza elevators and scanning every rooftop exit "
        L"between Charter Hill and the Shard, so keep moving along the cranes and stay out of sight!";

    for (const auto& m : kModes) {
        SubRect safe = DefaultSafeRegion(m.w, m.h);
        float safeW = float(safe.maxX - safe.minX);
        CHECK(safe.minX >= 0 && safe.maxX <= int(m.w) && safe.minX < safe.maxX);
        CHECK(safe.minY >= 0 && safe.maxY <= int(m.h) && safe.minY < safe.maxY);

        int prevLines = 0;
        float prevFontH = 0.0f;
        for (int sz : kSizes) {
            float fh = ScaledFontHeight(m.w, m.h, sz);
            CHECK(fh > prevFontH);
            prevFontH = fh;

            float step = StepFor(m, sz);
            LineSpan lines[kMaxLines]{};
            int n = WrapLinesForStep(kLong, safeW, step, lines);
            CHECK(n >= 1);
            CHECK(n >= prevLines);
            prevLines = n;

            for (int i = 0; i < n; ++i) {
                CHECK(lines[i].len > 0);
                CHECK(lines[i].widthPx <= safeW + 0.01f);
            }

            for (bool box : { false, true }) {
                for (bool bTop : { false, true }) {
                    PlacedBlock p = LayoutBlock(m.w, m.h, safe, lines, n, step, bTop, box);
                    CHECK(p.lineCount >= 1 && p.lineCount <= n);
                    CHECK(p.hasBox == box);
                    CheckInsidePicture(m, p, lines, step);
                }
            }
        }
    }
}

static void TestSingleWordLongerThanLine() {
    wchar_t giant[220];
    for (int i = 0; i < 219; ++i) giant[i] = (i % 2) ? L'W' : L'M';
    giant[219] = 0;

    for (const auto& m : kModes) {
        SubRect safe = DefaultSafeRegion(m.w, m.h);
        float safeW = float(safe.maxX - safe.minX);
        for (int sz : kSizes) {
            float step = StepFor(m, sz);
            LineSpan lines[kMaxLines]{};
            int n = WrapLinesForStep(giant, safeW, step, lines);
            CHECK(n >= 2);
            size_t totalChars = 0;
            for (int i = 0; i < n; ++i) {
                CHECK(lines[i].len >= 1);
                CHECK(lines[i].widthPx <= safeW + 0.01f);
                CHECK(lines[i].start == totalChars);
                totalChars += lines[i].len;
            }
            if (n < kMaxLines) CHECK(totalChars == 219);

            PlacedBlock p = LayoutBlock(m.w, m.h, safe, lines, n, step, false, true);
            CHECK(p.lineCount >= 2);
            CheckInsidePicture(m, p, lines, step);
        }
    }
}

static void TestTwoSpeakersNoOverlap() {
    const wchar_t* kInlineTwo =
        L"Merc: Patrol helicopters are sweeping the ventilation shafts ahead, stay low!/n"
        L"Faith: I see them. Cutting through the maintenance stairwell right now.";
    const wchar_t* kSpeakerA =
        L"Celeste: You cannot keep running along the edge forever without looking down at what they built.";
    const wchar_t* kSpeakerB =
        L"Faith: Watch me. Meet at the storm drain marker in two minutes and keep your radio off.";

    for (const auto& m : kModes) {
        SubRect safe = DefaultSafeRegion(m.w, m.h);
        float safeW = float(safe.maxX - safe.minX);

        for (int sz : kSizes) {
            float step = StepFor(m, sz);

            // 1) Two speakers in one cue separated by /n (or \n): extra speaker gap, no overlap, inside picture.
            LineSpan both[kMaxLines]{};
            int nBoth = WrapLinesForStep(kInlineTwo, safeW, step, both);
            CHECK(nBoth >= 2);
            bool sawSpeaker0 = false, sawSpeaker1 = false;
            for (int i = 0; i < nBoth; ++i) {
                if (both[i].speaker == 0) sawSpeaker0 = true;
                if (both[i].speaker == 1) sawSpeaker1 = true;
                CHECK(both[i].widthPx <= safeW + 0.01f);
            }
            CHECK(sawSpeaker0 && sawSpeaker1);

            for (bool box : { false, true }) {
                PlacedBlock p = LayoutBlock(m.w, m.h, safe, both, nBoth, step, false, box);
                CHECK(p.lineCount >= 2);
                CheckInsidePicture(m, p, both, step);
                for (int i = 1; i < p.lineCount; ++i) {
                    float minDelta = step + (both[i].speaker != both[i - 1].speaker ? 2.0f : 0.0f);
                    CHECK(p.lineY[i] >= p.lineY[i - 1] + minDelta - 0.01f);
                }
            }

            // 2) Two sequential DisplaySubtitle calls sharing SubRect: neither lines nor boxes overlap.
            LineSpan linesA[kMaxLines]{}, linesB[kMaxLines]{};
            int nA = WrapLinesForStep(kSpeakerA, safeW, step, linesA);
            int nB = WrapLinesForStep(kSpeakerB, safeW, step, linesB);
            CHECK(nA >= 1 && nB >= 1);

            for (bool box : { false, true }) {
                // Bottom-up stacking (bTop = false)
                PlacedBlock pA = LayoutBlock(m.w, m.h, safe, linesA, nA, step, false, box);
                PlacedBlock pB = LayoutBlock(m.w, m.h, pA.remaining, linesB, nB, step, false, box);
                CHECK(pA.lineCount >= 1);
                CheckInsidePicture(m, pA, linesA, step);
                if (pB.lineCount > 0) {
                    CheckInsidePicture(m, pB, linesB, step);
                    float topA = box ? pA.box.y : pA.lineY[0];
                    float botB = box ? (pB.box.y + pB.box.h) : (pB.lineY[pB.lineCount - 1] + step);
                    CHECK(botB <= topA - 1.0f);
                }

                // Top-down stacking (bTop = true)
                PlacedBlock tA = LayoutBlock(m.w, m.h, safe, linesA, nA, step, true, box);
                PlacedBlock tB = LayoutBlock(m.w, m.h, tA.remaining, linesB, nB, step, true, box);
                CHECK(tA.lineCount >= 1);
                CheckInsidePicture(m, tA, linesA, step);
                if (tB.lineCount > 0) {
                    CheckInsidePicture(m, tB, linesB, step);
                    float botA = box ? (tA.box.y + tA.box.h) : (tA.lineY[tA.lineCount - 1] + step);
                    float topB = box ? tB.box.y : tB.lineY[0];
                    CHECK(topB >= botA + 1.0f);
                }
            }
        }
    }
}

static void TestOverflowClampingAndCentreDot() {
    // Huge multi-speaker block at 200% on 1024x768 4:3 + bogus ultrawide underflow input rect: never outside picture.
    wchar_t flood[1600]{};
    for (int s = 0; s < 14; ++s) {
        std::wcscat(flood, L"Runner alert: heavy pursuit team closing on sector seven rooftop perimeter!\\n");
    }
    Mode m43{ "4:3 768p", 1024.0f, 768.0f };
    SubRect bogus{ -500, 2147483000, 99999, 2147483600 };
    SubRect clean = SanitizeRegion(m43.w, m43.h, bogus);
    CHECK(clean.minX >= 0 && clean.maxX <= 1024 && clean.minY >= 0 && clean.maxY <= 768);

    float step = StepFor(m43, 200);
    LineSpan lines[kMaxLines]{};
    int n = WrapLinesForStep(flood, float(clean.maxX - clean.minX), step, lines);
    CHECK(n > 6);
    PlacedBlock p = LayoutBlock(m43.w, m43.h, bogus, lines, n, step, false, true);
    CHECK(p.lineCount >= 1);
    CheckInsidePicture(m43, p, lines, step);

    // CentreDot clamping and scale factors.
    CHECK(ClampDotPct(-10) == 0 && DotScale(0) == 0.0f);
    CHECK(ClampDotPct(100) == 100 && std::fabs(DotScale(100) - 1.0f) < 1e-6f);
    CHECK(ClampDotPct(200) == 200 && std::fabs(DotScale(200) - 2.0f) < 1e-6f);
    CHECK(ClampDotPct(350) == 200);
}

static void TestMeasuredWidth() {
    LineSpan lines[kMaxLines]{};
    auto differentWidths = [](const wchar_t* s, size_t n) {
        float w = 0;
        for (size_t i = 0; i < n; ++i) w += s[i] == L'W' ? 10.0f : 2.0f;
        return w;
    };
    int n = WrapLines(L"WW ii WW", 26, differentWidths, lines);
    CHECK(n == 2 && lines[0].len == 5 && lines[0].widthPx == 26);
    CHECK(lines[1].start == 6 && lines[1].widthPx == 20);
    auto placed = LayoutBlock(1280, 720, DefaultSafeRegion(1280, 720), lines, n, 20, false, true);
    CHECK(placed.hasBox && placed.box.w == 44);
    auto empty = SanitizeRegion(1280, 720, {100, 690, 1180, 710});
    CHECK(empty.minY == empty.maxY);
}

int main() {
    TestMeasuredWidth();
    TestLongLinesAndSizes();
    TestSingleWordLongerThanLine();
    TestTwoSpeakersNoOverlap();
    TestOverflowClampingAndCentreDot();
    std::printf("subtitles_test: %d failures\n", g_fails);
    return g_fails != 0;
}
