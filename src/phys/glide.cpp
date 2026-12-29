#include "glide.h"

namespace {
void PreTick(float) {
    char* w = ub::Global<char*>(0x1FFBCA4);
    char* level = w ? ub::At<char*>(w, 0x50) : nullptr;
    char** actors = level ? ub::At<char**>(level, 0x3C) : nullptr;
    if (actors && actors[0]) ub::Shared().glideClock += std::clamp(ub::At<float>(actors[0], 0xC40), 0.0f, 0.4f);        // WorldInfo.DeltaSeconds
}
} // namespace
UB_MODULE(glide, "Glide", nullptr, nullptr, PreTick, nullptr);
