// libopus sends CELT-only packets as one header byte and the CELT frame. Calling its CELT encoder directly
// leaves out the speech codec, the decoder and the mode decisions.
#include "pad_opus.h"
#include <cmath>
#include <cstring>
#include <new>
extern "C" {
#include "../../third_party/opus/celt.h"
}

namespace ub::dualsense {
bool PadOpus::Open() {
    if (state) return true;
    const size_t bytes = size_t(celt_encoder_get_size(2));
    std::unique_ptr<uint64_t[]> fresh(new(std::nothrow) uint64_t[bytes / 8 + 1]{});
    auto celt = reinterpret_cast<CELTEncoder*>(fresh.get());
    if (!celt || celt_encoder_init(celt, 48000, 2, 0) != OPUS_OK ||
        celt_encoder_ctl(celt, CELT_SET_SIGNALLING(0)) != OPUS_OK ||
        celt_encoder_ctl(celt, OPUS_SET_VBR(0)) != OPUS_OK ||
        celt_encoder_ctl(celt, OPUS_SET_BITRATE(OPUS_BITRATE_MAX)) != OPUS_OK ||
        celt_encoder_ctl(celt, OPUS_SET_COMPLEXITY(5)) != OPUS_OK) return false;
    state = std::move(fresh);
    return true;
}

bool PadOpus::Encode(const float mono[480], uint8_t packet[200]) {
    if (!state) return false;
    float stereo[960];
    for (int i = 0; i < 480; ++i) stereo[2 * i] = stereo[2 * i + 1] = mono[i];
    packet[0] = 0xF4; // full band, 10 ms, stereo, one frame
    ec_enc range;
    ec_enc_init(&range, packet + 1, 199);
    return celt_encode_with_ec(reinterpret_cast<CELTEncoder*>(state.get()), stereo, 480, nullptr, 199, &range) == 199;
}
} // namespace ub::dualsense
