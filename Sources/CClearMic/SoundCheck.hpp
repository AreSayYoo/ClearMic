#pragma once
#include "ClearMic.h"
#include "DSP.hpp"
#include <array>

namespace cm {
class SoundCheck {
public:
    static constexpr uint32_t capacity = 480000; // ten seconds, 48 kHz mono
private:
    std::array<float, capacity> original{}, processed{};
    CMSoundCheck status{CMSoundCheckIdle, 0, capacity};
    bool settling = false;
public:
    void clear() noexcept {
        original.fill(0); processed.fill(0);
        status = {CMSoundCheckIdle, 0, capacity};
        settling = false;
    }
    void begin() noexcept { clear(); status.state = CMSoundCheckRecording; settling = true; }
    void append(const float *dry, const float *wet, bool dropped) noexcept {
        if (status.state != CMSoundCheckRecording) return;
        if (dropped) { clear(); status.state = CMSoundCheckInterrupted; return; }
        // The dry signal is delayed to match RNNoise. Skip its first old frame.
        if (settling) { settling = false; return; }
        for (uint32_t i = 0; i < 480 && status.samples < capacity; ++i) {
            original[status.samples] = safeSample(dry[i]);
            processed[status.samples] = safeSample(wet[i]);
            ++status.samples;
        }
        if (status.samples == capacity) status.state = CMSoundCheckReady;
    }
    CMSoundCheck snapshot() const noexcept { return status; }
    const float *data(bool filtered) const noexcept {
        if (status.state != CMSoundCheckReady) return nullptr;
        return filtered ? processed.data() : original.data();
    }
};
}
