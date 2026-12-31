#pragma once

// Shared 32-bit <-> 64-bit upscaler bridge ABI and fault-safe completion latch.
// Pure C++20 with fixed-width layout so x86 DXVK, x64 upscale64.exe, and offline
// CPU fault-injection tests share one exact protocol and state machine.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#pragma warning(push)
#pragma warning(disable : 4324) // structure padded due to alignas(64)

namespace ub::upscale {

enum class Method : uint32_t {
    Fsr4 = 4,
    Dlss = 5,
    Xess = 6,
};

constexpr uint32_t MethodBit(Method m) { return 1u << static_cast<uint32_t>(m); }
constexpr uint32_t kMethodBitFsr4 = MethodBit(Method::Fsr4);
constexpr uint32_t kMethodBitDlss = MethodBit(Method::Dlss);
constexpr uint32_t kMethodBitXess = MethodBit(Method::Xess);
constexpr uint32_t kMethodMaskAll = kMethodBitFsr4 | kMethodBitDlss | kMethodBitXess;

constexpr bool ValidMethod(uint32_t m) {
    return m == static_cast<uint32_t>(Method::Fsr4) ||
           m == static_cast<uint32_t>(Method::Dlss) ||
           m == static_cast<uint32_t>(Method::Xess);
}

constexpr uint32_t kSharedMagic      = 0x55425536u; // "UBU6"
constexpr uint32_t kProtocolVersion  = 4u;
constexpr uint32_t kRingSize         = 16u;
static_assert((kRingSize & (kRingSize - 1u)) == 0);
constexpr uint64_t kStartTimeoutMs = 20000;
constexpr uint32_t kSharedImageCount = 6u; // 0:Color, 1:Motion, 2:Depth, 3:Mask, 4:OutColor, 5:Latch(16x1 R32_UINT)
// A helper that needs longer than this for one picture is treated as hung.
// Short enough that a hang costs one visible hitch, long enough that a busy
// GPU at 30 FPS (33 ms pictures) does not trip it.
constexpr uint32_t kStallTimeoutMs   = 100u;

// Vulkan formats of the shared images, as plain numbers so this header needs
// no Vulkan headers. Both sides static_assert them against the VkFormat names.
constexpr uint32_t kImageVkFormat[kSharedImageCount] = {
    97u,  // VK_FORMAT_R16G16B16A16_SFLOAT  color
    83u,  // VK_FORMAT_R16G16_SFLOAT        motion, previous - current, render pixels
    100u, // VK_FORMAT_R32_SFLOAT           depth, forward, near 0, infinity 1
    9u,   // VK_FORMAT_R8_UNORM             reactive mask
    97u,  // VK_FORMAT_R16G16B16A16_SFLOAT  output
    98u,  // VK_FORMAT_R32_UINT             per-picture completion latch, kRingSize x 1
};

// Both processes create the images with exactly these usage bits, or the
// import is undefined: TRANSFER_SRC | TRANSFER_DST | SAMPLED | STORAGE.
constexpr uint32_t kImageUsageBits = 0xFu;

// The adapter LUID travels on the command line as 16 hex digits, bytes in
// memory order, so both processes pick the same GPU.
inline void LuidToHex(const uint8_t luid[8], wchar_t out[17]) {
    static const wchar_t digits[] = L"0123456789abcdef";
    for (int i = 0; i < 8; ++i) {
        out[2 * i]     = digits[luid[i] >> 4];
        out[2 * i + 1] = digits[luid[i] & 15];
    }
    out[16] = 0;
}
inline bool HexToLuid(const wchar_t* s, uint8_t luid[8]) {
    auto nibble = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        return -1;
    };
    for (int i = 0; i < 8; ++i) {
        const int hi = nibble(s[2 * i]);
        if (hi < 0) return false;
        const int lo = nibble(s[2 * i + 1]);
        if (lo < 0) return false;
        luid[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return s[16] == 0;
}

// Quality modes share one ratio table across FSR 4, DLSS and XeSS so the
// renderer can size the inputs before the helper exists.
enum class Quality : uint32_t {
    Native      = 0, // 1.0x, anti-aliasing only
    Quality     = 1, // 1.5x
    Balanced    = 2, // 1.7x
    Performance = 3, // 2.0x
};
constexpr uint32_t QualityScale(uint32_t q) { // render / output, in 1/10000
    return q == 1u ? 6667u : q == 2u ? 5882u : q == 3u ? 5000u : 10000u;
}

// upscale64.exe --probe <luid hex> <mask> answers in its exit code. A crash
// exit code (0xC...) or any other value can never look like an answer.
constexpr uint32_t kProbeExitTag  = 0x55500000u;
constexpr uint32_t ProbeExitCode(uint32_t availableMask) { return kProbeExitTag | (availableMask & kMethodMaskAll); }
constexpr bool ProbeAnswer(uint32_t exitCode, uint32_t& availableMask) {
    if ((exitCode & ~kMethodMaskAll) != kProbeExitTag) return false;
    availableMask = exitCode & kMethodMaskAll;
    return true;
}

// Reasons the helper writes into helperFailed. Zero means healthy.
enum HelperError : uint32_t {
    kErrNone = 0, kErrArgs = 1, kErrShared = 2, kErrVulkan = 3, kErrAdapter = 4,
    kErrDll = 5, kErrDevice = 6, kErrImport = 7, kErrContext = 8, kErrRing = 9,
    kErrSubmit = 10, kErrDispatch = 11,
};

enum SharedImageIndex : uint32_t {
    kImgInColor  = 0,
    kImgInMotion = 1,
    kImgInDepth  = 2,
    kImgInMask   = 3,
    kImgOutColor = 4,
    kImgLatch    = 5,
};

// Unique non-zero 30-bit epoch per bridge frame so a zeroed or prior-cycle slot
// can never alias the current frame's FINISHED token.
constexpr uint32_t FrameEpoch(uint64_t bridgeIndex) {
    return static_cast<uint32_t>((bridgeIndex % 0x3FFFFFFEu) + 1u);
}
constexpr uint32_t LatchPending(uint32_t epoch)  { return (epoch << 2) | 0u; }
constexpr uint32_t LatchFinished(uint32_t epoch) { return (epoch << 2) | 1u; }
constexpr uint32_t LatchFallback(uint32_t epoch) { return (epoch << 2) | 2u; }

constexpr uint32_t ScaledDimension(uint32_t full, uint32_t scaleTenThousandths) {
    if (scaleTenThousandths >= 10000u) return full;
    uint32_t clamped = scaleTenThousandths;
    return static_cast<uint32_t>((static_cast<uint64_t>(full) * clamped + 5000ull) / 10000ull);
}

inline uint32_t JitterPhaseCount(uint32_t renderWidth, uint32_t outputWidth) {
    if (!renderWidth || !outputWidth || renderWidth >= outputWidth) return 8u;
    const double ratio = static_cast<double>(outputWidth) / static_cast<double>(renderWidth);
    const uint32_t phases = static_cast<uint32_t>(8.0 * ratio * ratio + 0.5);
    return std::clamp(phases, 8u, 128u);
}

struct alignas(64) UbUpscaleRingSlot {
    uint64_t sequence;
    uint32_t frameEpoch;
    uint32_t renderWidth;
    uint32_t renderHeight;
    uint32_t upscaleWidth;
    uint32_t upscaleHeight;
    float    jitterX;
    float    jitterY;
    float    frameTimeMs;
    float    cameraNear;
    float    fovVerticalRad;
    float    preExposure;
    uint32_t reset;
    uint32_t flags;
    uint32_t reserved;
};
static_assert(sizeof(UbUpscaleRingSlot) == 64);

// Published after signalling the renderer. The renderer reads a slot
// before publishing its next sequence, so helper and reader never overlap.
struct GpuStamps {
    uint64_t tick[4];
    uint32_t bits;
    uint32_t epoch;
};
static_assert(sizeof(GpuStamps) == 40);

// Both queues use the same adapter's calibrated device clock. Reject
// mismatched pictures and backwards gaps instead of reporting a huge wait.
inline bool GpuIntervals(const uint64_t game[5], const GpuStamps& helper,
                         uint32_t epoch, uint32_t bits, uint64_t delta[8]) {
    if (!epoch || helper.epoch != epoch || !bits || !helper.bits ||
        helper.bits > 64 || bits > 64) return false;
    const auto& h = helper.tick;
    const uint64_t ticks[] = {game[0], game[1], h[0], h[1], h[2], h[3], game[2], game[3], game[4]};
    const uint64_t mask = UINT64_MAX >> (64u - std::min(bits, helper.bits));
    for (unsigned i = 0; i < 8; ++i) {
        delta[i] = (ticks[i+1] - ticks[i]) & mask;
        if (delta[i] > (mask >> 1)) return false;
    }
    return true;
}

struct alignas(64) UbUpscaleShared {
    uint32_t magic;
    uint32_t version;
    uint32_t method;
    uint32_t scaleTenThousandths;
    uint32_t renderWidth;
    uint32_t renderHeight;
    uint32_t upscaleWidth;
    uint32_t upscaleHeight;
    uint8_t  adapterLuid[8];
    uint32_t helperReady;
    uint32_t helperFailed;
    uint32_t stopRequested;
    uint32_t helperDetached;
    uint32_t jitterPhases;
    uint32_t memoryKiB;
    uint64_t imgHandles[kSharedImageCount];
    uint64_t semHandle;
    uint64_t hostProcHandle;
    uint64_t wakeEventHandle;
    uint64_t framesCompleted;
    uint32_t trace;
    uint32_t quality;     // Quality
    uint32_t padHeader[10];
    UbUpscaleRingSlot ring[kRingSize];
    GpuStamps timestamps[kRingSize];
};
static_assert(offsetof(UbUpscaleShared, ring) == 192);
static_assert(offsetof(UbUpscaleShared, timestamps) == 1216);
static_assert(sizeof(UbUpscaleShared) == 1856);

enum class FrameRoute : uint8_t {
    Bridge       = 0, // Helper is ready and healthy: use shared images + timeline
    LateStart    = 1, // Helper still initializing: smooth current picture locally, keep waiting
    PermFallback = 2, // Helper died, hung, or refused: permanently use local smoothing
};

struct BeginFrameDecision {
    FrameRoute route = FrameRoute::PermFallback;
    uint64_t   bridgeIndex = 0;
    uint32_t   slot = 0;
    uint32_t   epoch = 0;
    uint64_t   waitBeforePre = 0;
    uint64_t   signalAfterPre = 0;
    uint64_t   waitBeforePost = 0;
    bool       forceReset = false;
};

enum class DrainAction : uint8_t {
    Complete   = 0, // Semaphore reached highestTimelineNeeded
    SignalEven = 1, // Current value is odd (2k+1): signal cur + 1 (2k+2) from CPU
    WaitForOdd = 2, // Current value is even (2k): wait for queued GPU pre-submit to signal 2k+1
};

// Thread-safe coordination between the renderer's command-recording thread and
// the background fault watcher thread. Never blocks the recording thread.
class Coordinator {
public:
    // There is one producer. Reserve an index and its drain target in
    // the same atomic operation, so a concurrent fault cannot miss either.
    BeginFrameDecision beginFrame(bool helperReady, bool helperFailed, uint64_t completed) {
        uint64_t k = m_state.load();
        if (k & Fault) return {};
        if (helperFailed || k - completed >= kRingSize) {
            m_state.fetch_or(Fault);
            return {};
        }
        if (!helperReady) {
            BeginFrameDecision d{};
            d.route = FrameRoute::LateStart;
            return d;
        }
        if (!m_state.compare_exchange_strong(k, k + 1)) return {};
        const uint64_t waitPost = 2ull * k + 2ull;

        BeginFrameDecision d{};
        d.route          = FrameRoute::Bridge;
        d.bridgeIndex    = k;
        d.slot           = static_cast<uint32_t>(k & (kRingSize - 1u));
        d.epoch          = FrameEpoch(k);
        d.waitBeforePre  = 2ull * k;
        d.signalAfterPre = 2ull * k + 1ull;
        d.waitBeforePost = waitPost;
        d.forceReset     = (k == 0ull);
        return d;
    }

    // Locks out future bridge frames and returns the immutable timeline target
    // that must be drained to unblock all already-queued post-upscale submits.
    bool triggerFault(uint64_t& outDrainTarget) {
        const uint64_t prev = m_state.fetch_or(Fault);
        outDrainTarget = 2 * (prev & ~Fault);
        return !(prev & Fault);
    }

    bool isFaulted() const { return (m_state.load() & Fault) != 0; }

    static DrainAction nextDrainStep(uint64_t currentSemValue, uint64_t drainTarget, uint64_t& outSignalValue) {
        outSignalValue = 0;
        if (currentSemValue >= drainTarget) return DrainAction::Complete;
        if ((currentSemValue & 1ull) == 1ull) {
            outSignalValue = currentSemValue + 1ull;
            return DrainAction::SignalEven;
        }
        return DrainAction::WaitForOdd;
    }

private:
    static constexpr uint64_t Fault = 1ull << 63;
    alignas(8) std::atomic<uint64_t> m_state{0};
};

inline bool SamePictureSize(const UbUpscaleRingSlot& slot, const UbUpscaleShared& shared) {
    return slot.renderWidth == shared.renderWidth && slot.renderHeight == shared.renderHeight &&
           slot.upscaleWidth == shared.upscaleWidth && slot.upscaleHeight == shared.upscaleHeight;
}

// The first picture may build pipelines inside the vendor runtime.
constexpr uint32_t kFirstPictureTimeoutMs = 2000u;
constexpr uint32_t StallLimitMs(uint64_t semValue) {
    return semValue <= 1ull ? kFirstPictureTimeoutMs : kStallTimeoutMs;
}

// Hang detection for the watcher thread. An odd timeline value 2k+1 means the
// renderer's inputs for picture k are ready and the helper owes 2k+2. Even
// values are the renderer's turn (a paused or minimised game is no hang).
class StallWatch {
public:
    bool hung(uint64_t nowMs, uint64_t semValue) {
        if (semValue != m_value) {
            m_value = semValue;
            m_since = nowMs;
            return false;
        }
        if ((semValue & 1ull) == 0ull) return false;
        return nowMs - m_since > StallLimitMs(semValue);
    }

private:
    uint64_t m_value = ~0ull;
    uint64_t m_since = 0;
};

// Exact CPU mirror of the 3 GPU compute dispatches on latchImg[slot]:
//   1. Pre-upscale init  : imageStore(PENDING(epoch))
//   2. Helper commit     : imageAtomicCompSwap(PENDING(epoch), FINISHED(epoch))
//   3. Post-upscale latch: imageAtomicCompSwap(PENDING(epoch), FALLBACK(epoch))
//                          followed by barrier + read(state == FINISHED(epoch))
struct GpuLatchOps {
    static void initPending(std::atomic<uint32_t>& cell, uint32_t epoch) {
        cell.store(LatchPending(epoch), std::memory_order_release);
    }

    static bool helperTryCommit(std::atomic<uint32_t>& cell, uint32_t epoch) {
        uint32_t expected = LatchPending(epoch);
        return cell.compare_exchange_strong(expected, LatchFinished(epoch), std::memory_order_acq_rel);
    }

    // Locks out any late helper commit before workgroups read the decision,
    // preventing both stale/incomplete outColor reads and mid-frame tearing.
    static uint32_t rendererLatch(std::atomic<uint32_t>& cell, uint32_t epoch) {
        uint32_t expected = LatchPending(epoch);
        cell.compare_exchange_strong(expected, LatchFallback(epoch), std::memory_order_acq_rel);
        return cell.load(std::memory_order_acquire);
    }

    static bool shouldShowHelperOutput(uint32_t latchedValue, uint32_t epoch) {
        return epoch != 0u && latchedValue == LatchFinished(epoch);
    }
};

} // namespace ub::upscale

#pragma warning(pop)
