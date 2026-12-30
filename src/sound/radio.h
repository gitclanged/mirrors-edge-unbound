#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace sound {

struct RadioVoice {
    unsigned source = 0;
    std::vector<short> pcm;
    unsigned channels = 0;
    unsigned rate = 0;
    size_t fed = 0;
    double played = 0.0;
    double last = 0.0;
    bool streaming = false;

    void Begin(unsigned src, unsigned ch, unsigned sampleRate, bool isStreaming, double now) {
        End();
        if (src == 0 || sampleRate == 0 || (ch != 1 && ch != 2)) {
            return;
        }
        source = src;
        channels = ch;
        rate = sampleRate;
        streaming = isStreaming;
        last = (now < 0.0) ? 0.0 : now;
    }

    void Append(const short* data, size_t frames) {
        if (source == 0 || !data || frames == 0 || rate == 0 || (channels != 1 && channels != 2)) {
            return;
        }
        if (streaming && fed > 0) {
            // A pause may make us send the queued lead again on resume.
            const size_t drop = std::min(fed, size_t(played));
            const size_t dropSamples = drop * channels;
            if (dropSamples >= pcm.size()) {
                pcm.clear();
            } else {
                pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(dropSamples));
            }
            played -= double(drop);
            fed -= drop;
        }
        const size_t maxFrames = static_cast<size_t>(rate) * 60;
        const size_t storedFrames = pcm.size() / channels;
        if (storedFrames >= maxFrames) {
            return;
        }
        const size_t keepFrames = std::min(frames, maxFrames - storedFrames);
        pcm.insert(pcm.end(), data, data + keepFrames * channels);
    }

    void DiscardLead() {
        fed = std::min(fed, size_t(played));
    }

    void End() {
        std::vector<short>().swap(pcm);
        source = 0;
        channels = 0;
        rate = 0;
        fed = 0;
        played = 0.0;
        last = 0.0;
        streaming = false;
    }

    template <class Send>
    bool Step(double now, bool playing, float gain, Send send, float pitch = 1.f) {
        if (source == 0 || rate == 0 || (channels != 1 && channels != 2)) {
            return false;
        }
        if (now < 0.0) {
            now = 0.0;
        }
        if (!playing) {
            last = now;
            return true;
        }
        const double dt = (now > last) ? std::min(now - last, 0.25) : 0.0;
        last = now;
        const unsigned speed = unsigned(rate * double(pitch) + .5);
        played += dt * speed;

        const size_t totalFrames = pcm.size() / channels;
        const double ahead = played + 0.06 * speed;
        const size_t wanted = std::min(totalFrames, ahead > 0.0 ? static_cast<size_t>(ahead) : size_t(0));

        while (fed < wanted) {
            const unsigned block = static_cast<unsigned>(std::min<size_t>(1024, wanted - fed));
            if (!send(pcm.data() + fed * channels, block, channels, speed, gain)) {
                // The output worker may still be opening the pad. Keep the
                // next 60 ms, never replay speech that has already passed.
                if (played > double(fed)) fed = std::min(totalFrames, size_t(played));
                break;
            }
            fed += block;
        }

        if (!streaming && fed >= totalFrames) {
            return false;
        }
        return true;
    }
};

} // namespace sound
