// One 10 ms Opus frame for the DualSense: CELT, 48 kHz stereo, always 200 bytes.
#pragma once
#include <cstdint>
#include <memory>

namespace ub::dualsense {
class PadOpus {
    std::unique_ptr<uint64_t[]> state;
public:
    bool Open();
    bool Encode(const float mono[480], uint8_t packet[200]);
};
} // namespace ub::dualsense
