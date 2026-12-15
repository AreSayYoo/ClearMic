#pragma once
#include "DSP.hpp"
#include <vector>

namespace cm {
// Prepared on the control thread. The HAL callback only reads this fixed audio
// array, advances its own cursor, and publishes progress once per block.
class PlaybackBuffer {
    std::vector<float> samples;
    uint32_t readCursor = 0;
    std::atomic<uint32_t> publishedCursor{0};
    std::atomic<float> volume{0.4f};
    float smoothVolume = 0;
    uint32_t fadeSamples = 0;
    float volumeCoefficient = 0;
public:
    PlaybackBuffer(const float *source, uint32_t count, double rate, float initialVolume)
      {
        if (!source || !count || count > 480000 || !std::isfinite(rate) || rate < 8000 || rate > 192000)
            throw std::runtime_error("Invalid sound-check playback format");
        fadeSamples = uint32_t(rate * 0.005);
        volumeCoefficient = float(1 - std::exp(-1 / (rate * 0.005)));
        setVolume(initialVolume);
        if (rate == 48000) samples.assign(source, source + count);
        else {
            samples.reserve(size_t(std::ceil(count * rate / 48000)) + 1);
            Resampler convert(48000, rate);
            for (uint32_t i = 0; i < count + 16; ++i)
                convert.feed(i < count ? source[i] : 0, [&](float x) { samples.push_back(safeSample(x)); });
        }
    }
    ~PlaybackBuffer() { std::fill(samples.begin(), samples.end(), 0); }
    void setVolume(float value) noexcept {
        volume.store(std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f, std::memory_order_relaxed);
    }
    float next() noexcept {
        if (readCursor >= samples.size()) return 0;
        smoothVolume += (volume.load(std::memory_order_relaxed) - smoothVolume) * volumeCoefficient;
        uint32_t remaining = uint32_t(samples.size()) - readCursor;
        float fade = std::min(1.f, float(remaining) / std::max(1u, fadeSamples));
        return safeSample(samples[readCursor++]) * smoothVolume * fade;
    }
    void publish() noexcept { publishedCursor.store(readCursor, std::memory_order_release); }
    uint32_t position() const noexcept { return publishedCursor.load(std::memory_order_acquire); }
    uint32_t total() const noexcept { return uint32_t(samples.size()); }
    bool finished() const noexcept { return position() >= total(); }
};
}
