#pragma once
#include "ClearMic.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace cm {
// Used only by the worker. 500 x 10ms frames; the first 50 let RNNoise settle.
// A bounded histogram keeps levels, never voice samples or recordings.
class Calibration {
    std::array<uint32_t, 101> histogram{};
    CMCalibration result{CMCalibrationIdle, 0, -100, -80};
    uint32_t observed = 0, speechFrames = 0;
    bool clipped = false, interrupted = false;
    float percentile(double fraction) const noexcept {
        uint32_t rank = uint32_t(std::ceil(observed * fraction)), sum = 0;
        for (size_t i = 0; i < histogram.size(); ++i) {
            sum += histogram[i];
            if (sum >= rank) return float(i) - 100.f;
        }
        return 0;
    }
public:
    void begin() noexcept {
        histogram.fill(0);
        observed = speechFrames = 0;
        clipped = interrupted = false;
        result = {CMCalibrationCollecting, 0, -100, -80};
    }
    void cancel() noexcept { result = {CMCalibrationIdle, 0, -100, -80}; }
    CMCalibration snapshot() const noexcept { return result; }
    void observe(float level, float speech, bool clipping, bool dropped) noexcept {
        if (result.state != CMCalibrationCollecting) return;
        clipped |= clipping;
        interrupted |= dropped || !std::isfinite(level) || !std::isfinite(speech);
        ++result.frames;
        if (result.frames <= 50) return;
        if (std::isfinite(level)) {
            int bin = int(std::lround(std::clamp(level, -100.f, 0.f))) + 100;
            ++histogram[size_t(bin)];
            ++observed;
        }
        if (speech > 0.6f) ++speechFrames;
        if (result.frames < 500) return;
        result.noise_db = percentile(0.9);
        result.suggested_gate_db = std::clamp(result.noise_db + 6.f, -80.f, -10.f);
        if (clipped) result.state = CMCalibrationClipping;
        else if (interrupted || observed == 0) result.state = CMCalibrationInterrupted;
        else if (speechFrames > observed / 10) result.state = CMCalibrationSpeech;
        else if (result.noise_db > -25.f) result.state = CMCalibrationTooLoud;
        else if (result.noise_db - percentile(0.1) > 15.f) result.state = CMCalibrationUnstable;
        else result.state = CMCalibrationReady;
    }
};
}
