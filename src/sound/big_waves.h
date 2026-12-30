#pragma once
// Music without a copy. The game decodes a whole piece (6 MB and more) into an array of the wave, hands it to alBufferData
// and frees the array right after. OpenAL Soft fills the new buffer with zeros and then copies: 1.5 to 1.8 ms on the game thread,
// a late picture whenever the next piece of the chase starts. Here OpenAL plays straight from the game's array (alBufferDataStatic,
// AL_EXT_STATIC_BUFFER), and the array is freed when the buffer is gone.
#include <algorithm>
#include <vector>

namespace sound {
struct WaveArray { void* data; int num, max; };              // TArray<BYTE> at wave + 0xCC

class BigWaves {
    struct Held { unsigned buffer; void* data; double gone; };
    std::vector<Held> held;
public:
    static constexpr int kLeast = 1 << 20;                    // smaller ones cost less than .3 ms
    static constexpr double kRest = 1;                        // the mixer may still finish a block of a source that was just stopped
    // True: OpenAL plays from the array, which belongs to us now. The game still reads num, and frees nothing because max is 0.
    // upload: alBufferDataStatic, true without an error. A failure leaves everything as it was.
    template<class Upload> bool Take(unsigned buffer, const void* data, int size, WaveArray* wave, Upload upload) {
        if (!buffer || !data || size < kLeast || !wave || wave->data != data || wave->num != size || wave->max < size) return false;
        for (const Held& h : held) if (h.buffer == buffer && h.gone < 0) return false;                  // the same buffer again: never seen
        held.reserve(held.size() + 1);                        // nothing may throw once the memory has changed hands
        if (!upload()) return false;
        held.push_back({ buffer, wave->data, -1 });
        wave->data = nullptr; wave->max = 0;
        return true;
    }
    void Deleted(unsigned buffer, double now) { for (Held& h : held) if (h.buffer == buffer && h.gone < 0) h.gone = now; }
    template<class Free> void Step(double now, Free free) {
        if (held.empty()) return;
        for (size_t i = held.size(); i-- > 0;) if (const Held h = held[i]; h.gone >= 0 && !(now - h.gone < kRest && now >= h.gone)) { held.erase(held.begin() + i); free(h.data); }
    }
    // The device is closed: nothing reads any more.
    template<class Free> void All(Free free) { for (const Held& h : held) free(h.data); held.clear(); }
    size_t Count() const { return held.size(); }
};
} // namespace sound
