// Pure layout arithmetic for subtitle scaling, safe-width re-wrapping, background boxes,
// multi-speaker stacking, and centre-dot scaling. No Windows or engine calls.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>

namespace ub::subtitles {

constexpr int kMaxLines = 24;

struct SubRect { int minX, minY, maxX, maxY; };
struct BoxF { float x, y, w, h; };

struct LineSpan {
    size_t start = 0;
    size_t len = 0;
    float widthPx = 0.0f;
    int speaker = 0;
};

struct PlacedBlock {
    int firstLine = 0;
    int lineCount = 0;
    float centerX = 0.0f;
    float lineY[kMaxLines]{};
    BoxF box{};
    bool hasBox = false;
    SubRect remaining{};
};

inline int ClampSizePct(int pct) { return std::clamp(pct, 75, 200); }
inline int ClampDotPct(int pct) { return std::clamp(pct, 0, 200); }

inline int ParseIntOr(const char* s, int fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long v = std::strtol(s, &end, 10);
    return (end != s && !*end) ? int(v) : fallback;
}

inline float SizeScale(int sizePct) { return float(ClampSizePct(sizePct)) * 0.01f; }
inline float DotScale(int dotPct) { return float(ClampDotPct(dotPct)) * 0.01f; }

inline float Effective16x9H(float vpW, float vpH) {
    if (!(vpW > 0.0f) || !(vpH > 0.0f)) return 720.0f;
    float h16 = vpW * (9.0f / 16.0f);
    return h16 < vpH ? h16 : vpH;
}

inline float ScaledFontHeight(float vpW, float vpH, int sizePct) {
    return Effective16x9H(vpW, vpH) * SizeScale(sizePct);
}

// Centered 16:9 safe zone (80% width, [15%..85%] height), matching stock safe region without ultrawide underflow.
inline SubRect DefaultSafeRegion(float vpW, float vpH) {
    if (!(vpW > 0.0f) || !(vpH > 0.0f)) return { 0, 0, 0, 0 };
    float h16 = Effective16x9H(vpW, vpH);
    float w16 = std::min(vpW, h16 * (16.0f / 9.0f));
    float xPad = (vpW - w16) * 0.5f;
    float yPad = (vpH - h16) * 0.5f;
    int W = int(vpW), H = int(vpH);
    int minX = std::clamp(int(xPad + 0.10f * w16), 0, W);
    int maxX = std::clamp(int(xPad + 0.90f * w16), minX, W);
    int minY = std::clamp(int(yPad + 0.15f * h16), 0, H);
    int maxY = std::clamp(int(yPad + 0.85f * h16), minY, H);
    return { minX, minY, maxX, maxY };
}

inline SubRect SanitizeRegion(float vpW, float vpH, SubRect r) {
    if (!(vpW > 0.0f) || !(vpH > 0.0f)) return { 0, 0, 0, 0 };
    int W = int(vpW), H = int(vpH);
    SubRect safe = DefaultSafeRegion(vpW, vpH);
    if (r.minX < 0 || r.maxX > W + 4 || r.minY < 0 || r.maxY > H + 4 || r.minX >= r.maxX) {
        r = safe;
    }
    if (r.minX < safe.minX || r.maxX > safe.maxX) {
        int dL = safe.minX - r.minX;
        int dR = r.maxX - safe.maxX;
        int d = dL > dR ? dL : dR;
        r.minX += d;
        r.maxX -= d;
        if (r.minX >= r.maxX) { r.minX = safe.minX; r.maxX = safe.maxX; }
    }
    int safeMaxY = std::clamp(int(((vpH - Effective16x9H(vpW, vpH)) * 0.5f) + 0.90f * Effective16x9H(vpW, vpH)), 0, H);
    r.minX = std::clamp(r.minX, 0, W);
    r.maxX = std::clamp(r.maxX, r.minX, W);
    r.minY = std::clamp(r.minY, 0, safeMaxY);
    r.maxY = std::clamp(r.maxY, r.minY, safeMaxY);
    return r;
}

inline bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r'; }

// Match explicit line/speaker break at text[pos]: '\n', "\r\n", "\\n", or UE3's "/n".
inline size_t MatchBreak(const wchar_t* text, size_t pos) {
    if (text[pos] == L'\n') return 1;
    if (text[pos] == L'\r' && text[pos + 1] == L'\n') return 2;
    if ((text[pos] == L'\\' || text[pos] == L'/') && text[pos + 1] == L'n') return 2;
    return 0;
}

// Wrap text into lines fitting safeWidthPx. Splits explicit breaks into separate speaker indices
// and breaks single words wider than safeWidthPx character-by-character so nothing overflows.
template <class MeasureFn>
inline int WrapLines(const wchar_t* text, float safeWidthPx, MeasureFn&& measure, LineSpan (&out)[kMaxLines]) {
    if (!text || !*text || !(safeWidthPx > 0.0f)) return 0;
    int count = 0;
    int speaker = 0;
    bool emittedInSpeaker = false;

    size_t i = 0;
    while (text[i] && count < kMaxLines) {
        size_t brk = MatchBreak(text, i);
        if (brk > 0) {
            if (emittedInSpeaker) { ++speaker; emittedInSpeaker = false; }
            i += brk;
            continue;
        }
        size_t segEnd = i;
        while (text[segEnd] && MatchBreak(text, segEnd) == 0) ++segEnd;

        size_t pos = i;
        while (pos < segEnd && count < kMaxLines) {
            while (pos < segEnd && IsSpace(text[pos])) ++pos;
            if (pos >= segEnd) break;

            size_t wEnd = pos;
            while (wEnd < segEnd && !IsSpace(text[wEnd])) ++wEnd;
            float wWidth = measure(text + pos, wEnd - pos);

            if (wWidth > safeWidthPx) {
                // Single word longer than safeWidthPx: split inside the word.
                size_t lo = 1, hi = wEnd - pos, best = 1;
                float bestW = measure(text + pos, 1);
                while (lo <= hi) {
                    size_t mid = lo + (hi - lo) / 2;
                    float mw = measure(text + pos, mid);
                    if (mw <= safeWidthPx) {
                        best = mid;
                        bestW = mw;
                        lo = mid + 1;
                    } else {
                        if (mid == 1) break;
                        hi = mid - 1;
                    }
                }
                out[count++] = { pos, best, bestW, speaker };
                emittedInSpeaker = true;
                pos += best;
                continue;
            }

            size_t lineStart = pos;
            size_t lineEnd = wEnd;
            float lineW = wWidth;
            size_t scan = wEnd;
            while (scan < segEnd) {
                size_t nextStart = scan;
                while (nextStart < segEnd && IsSpace(text[nextStart])) ++nextStart;
                if (nextStart >= segEnd) { scan = segEnd; break; }
                size_t nextEnd = nextStart;
                while (nextEnd < segEnd && !IsSpace(text[nextEnd])) ++nextEnd;

                float candW = measure(text + lineStart, nextEnd - lineStart);
                if (candW <= safeWidthPx) {
                    lineEnd = nextEnd;
                    lineW = candW;
                    scan = nextEnd;
                } else {
                    break;
                }
            }
            out[count++] = { lineStart, lineEnd - lineStart, lineW, speaker };
            emittedInSpeaker = true;
            pos = lineEnd;
        }
        i = segEnd;
    }
    return count;
}

// Place wrapped lines and optional dark background box strictly inside avail and [0..vpW]x[0..vpH],
// returning the remaining SubRect so a second speaker call never overlaps lines or boxes.
inline PlacedBlock LayoutBlock(float vpW, float vpH, SubRect avail, const LineSpan* lines, int numLines,
                               float lineStepPx, bool bTop, bool wantBox) {
    PlacedBlock p{};
    avail = SanitizeRegion(vpW, vpH, avail);
    p.remaining = avail;
    if (!lines || numLines <= 0 || !(vpW > 0.0f) || !(vpH > 0.0f)) return p;
    if (avail.maxX <= avail.minX || avail.maxY <= avail.minY) return p;

    int capped = std::min(numLines, kMaxLines);
    float step = std::max(1.0f, std::floor(lineStepPx));
    float speakerGap = std::max(2.0f, std::round(step * 0.25f));
    float padX = wantBox ? std::max(4.0f, std::round(step * 0.45f)) : 0.0f;
    float padY = wantBox ? std::max(2.0f, std::round(step * 0.20f)) : 0.0f;

    float topBound = std::max(0.0f, float(avail.minY));
    float botBound = std::min(vpH, float(avail.maxY));
    float availH = botBound - topBound;
    if (availH < step) return p;

    // Fit as many lines as stay strictly inside [topBound, botBound] (including box vertical padding).
    int fit = 0;
    int transitions = 0;
    float usedPadY = padY;
    for (int k = 1; k <= capped; ++k) {
        if (k > 1 && lines[k - 1].speaker != lines[k - 2].speaker) ++transitions;
        float needed = k * step + transitions * speakerGap + 2.0f * padY;
        if (needed <= availH) {
            fit = k;
        } else if (k == 1 && step <= availH) {
            fit = 1;
            usedPadY = 0.5f * (availH - step);
        } else {
            break;
        }
    }
    if (fit <= 0) return p;

    int fitTransitions = 0;
    for (int i = 1; i < fit; ++i)
        if (lines[i].speaker != lines[i - 1].speaker) ++fitTransitions;
    float textH = fit * step + fitTransitions * speakerGap;

    float blockTop = bTop ? (topBound + usedPadY) : (botBound - usedPadY - textH);
    if (blockTop < topBound) blockTop = topBound;

    p.firstLine = 0;
    p.lineCount = fit;
    p.centerX = 0.5f * float(avail.minX + avail.maxX);

    float y = blockTop;
    float maxLineW = 0.0f;
    for (int i = 0; i < fit; ++i) {
        if (i > 0 && lines[i].speaker != lines[i - 1].speaker) y += speakerGap;
        p.lineY[i] = y;
        y += step;
        if (lines[i].widthPx > maxLineW) maxLineW = lines[i].widthPx;
    }
    float blockBot = y;

    if (wantBox) {
        float safeW = float(avail.maxX - avail.minX);
        float contentW = std::min(maxLineW, safeW);
        float boxW = std::min(vpW, contentW + 2.0f * padX);
        float boxX = p.centerX - 0.5f * boxW;
        if (boxX < 0.0f) boxX = 0.0f;
        if (boxX + boxW > vpW) boxX = std::max(0.0f, vpW - boxW);
        float boxY = std::max(0.0f, blockTop - usedPadY);
        float boxBot = std::min(vpH, blockBot + usedPadY);
        p.box = { boxX, boxY, boxW, std::max(0.0f, boxBot - boxY) };
        p.hasBox = true;
    }

    if (bTop) {
        float bottomEdge = wantBox ? (p.box.y + p.box.h) : blockBot;
        int nextMinY = int(std::ceil(bottomEdge + speakerGap));
        p.remaining.minY = std::clamp(nextMinY, avail.minY, avail.maxY);
    } else {
        float topEdge = wantBox ? p.box.y : blockTop;
        int nextMaxY = int(std::floor(topEdge - speakerGap));
        p.remaining.maxY = std::clamp(nextMaxY, avail.minY, avail.maxY);
    }
    return p;
}

} // namespace ub::subtitles
