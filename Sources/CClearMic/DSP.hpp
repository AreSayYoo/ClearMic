#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <stdexcept>
extern "C" {
#include "rnnoise.h"
}

namespace cm {
static_assert(std::atomic<uint64_t>::is_always_lock_free);
static_assert(std::atomic<uint32_t>::is_always_lock_free);
static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);
inline float db(float value) { return std::max(-100.f, 20.f * std::log10(std::max(value, 0.00001f))); }
inline float safeSample(float x) { return std::isfinite(x) ? std::clamp(x, -1.f, 1.f) : 0.f; }

struct InputLevels {
    double energy = 0;
    float peak = 0;
    uint32_t samples = 0;
    uint64_t clipped = 0;
    float observe(float raw) noexcept {
        float finite = std::isfinite(raw) ? raw : 0.f;
        float magnitude = std::abs(finite);
        peak = std::max(peak, magnitude);
        if (magnitude >= 0.999f) ++clipped;
        float value = safeSample(finite);
        energy += value * value;
        ++samples;
        return value;
    }
    float rmsDB() const noexcept { return samples ? db(float(std::sqrt(energy / samples))) : -100.f; }
    float peakDB() const noexcept { return db(peak); }
};

// 80 Hz, second-order Butterworth at the processor's fixed 48 kHz rate.
// Keep the filter warm while disabled and crossfade over ~5 ms when toggled.
class HighPass {
    double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
    float mix = 0;
public:
    HighPass() {
        double w = 2 * M_PI * 80 / 48000;
        double c = std::cos(w), alpha = std::sin(w) / std::sqrt(2.0);
        double denominator = 1 + alpha;
        b0 = b2 = (1 + c) / (2 * denominator);
        b1 = -(1 + c) / denominator;
        a1 = -2 * c / denominator;
        a2 = (1 - alpha) / denominator;
    }
    float process(float input, bool enabled) noexcept {
        double y = b0 * input + z1;
        z1 = b1 * input - a1 * y + z2;
        z2 = b2 * input - a2 * y;
        if (std::abs(z1) < 1e-25) z1 = 0;
        if (std::abs(z2) < 1e-25) z2 = 0;
        mix += ((enabled ? 1.f : 0.f) - mix) * 0.004158f;
        return float(input * (1 - mix) + y * mix);
    }
};

// Single producer/single consumer. Each side owns only its own cursor. A full
// ring drops NEW samples; neither producer ever modifies the consumer's cursor.
template<size_t N> class Ring {
    static_assert((N & (N - 1)) == 0);
    std::array<float, N> data{};
    alignas(64) std::atomic<uint64_t> write{0};
    alignas(64) std::atomic<uint64_t> read{0};
public:
    bool push(float x) noexcept {
        auto w = write.load(std::memory_order_relaxed);
        if (w - read.load(std::memory_order_acquire) == N) return false;
        data[w & (N - 1)] = x;
        write.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(float &x) noexcept {
        auto r = read.load(std::memory_order_relaxed);
        if (r == write.load(std::memory_order_acquire)) return false;
        x = data[r & (N - 1)];
        read.store(r + 1, std::memory_order_release);
        return true;
    }
    uint32_t size() const noexcept {
        // Called by the consumer, or for approximate UI telemetry only.
        auto r = read.load(std::memory_order_acquire);
        auto w = write.load(std::memory_order_acquire);
        return uint32_t(std::min<uint64_t>(w - r, N));
    }
    void reset() { write.store(0); read.store(0); } // only while both sides stopped
};

// Streaming windowed-sinc resampler, 32 taps. Keeps state across arbitrary input
// blocks. Cutoff follows the smaller Nyquist rate (including downsampling).
// emit() runs only on the processing worker, never an audio callback.
class Resampler {
    std::array<float, 64> history{};
    int64_t index = -1;
    double next = 0;
    double ratio, cutoff;
public:
    Resampler(double inputRate, double outputRate)
      : ratio(inputRate / outputRate), cutoff(std::min(1.0, outputRate / inputRate) * 0.94) {}
    template<class Emit> void feed(float sample, Emit emit, double correction = 1) {
        history[++index & 63] = sample;
        while (next + 16 <= double(index)) {
            auto center = int64_t(std::floor(next));
            double sum = 0, weightSum = 0;
            for (int tap = -15; tap <= 16; ++tap) {
                auto at = center + tap;
                double distance = double(at) - next;
                double z = distance * cutoff;
                double sinc = std::abs(z) < 1e-10 ? 1.0 : std::sin(M_PI * z) / (M_PI * z);
                double window = 0.5 + 0.5 * std::cos(M_PI * distance / 16.0);
                double weight = cutoff * sinc * window;
                float value = at < 0 ? 0.f : history[at & 63];
                sum += value * weight;
                weightSum += weight;
            }
            emit(float(sum / weightSum));
            next += ratio * correction;
        }
    }
};

class ClockRecovery {
    double correction = 1;
public:
    double update(uint32_t queued, double rate) {
        double error = (double(queued) - rate * 0.030) / rate;
        double wanted = 1 + std::clamp(error * 0.1, -0.005, 0.005);
        correction += (wanted - correction) * 0.01;
        return correction;
    }
};

class Gate {
    float gain = 0;
    bool open = false;
    int hold = 0;
public:
    void process(float *frame, bool enabled, float threshold) {
        double energy = 0;
        for (int i = 0; i < 480; ++i) energy += frame[i] * frame[i];
        float level = db(float(std::sqrt(energy / 480)));
        if (level >= threshold) { open = true; hold = 15; }
        else if (open && level < threshold - 5 && --hold <= 0) open = false;
        float target = (!enabled || open) ? 1.f : 0.f;
        // 5ms attack, 100ms release. Smooth per sample, with 150ms hold.
        float coefficient = target > gain ? 0.004158f : 0.00020831f;
        for (int i = 0; i < 480; ++i) {
            gain += (target - gain) * coefficient;
            frame[i] *= gain;
        }
    }
};

// Gentle speech-aware gain riding, capped at +9/-12 dB, plus a -1 dBFS peak
// ceiling. Quiet non-speech cannot request additional gain. Runs on the worker.
class VoiceLeveler {
    float gain = 1, mix = 0, limiter = 1;
public:
    void process(float *frame, bool enabled, float speech) noexcept {
        double energy = 0;
        for (int i = 0; i < 480; ++i) {
            if (!std::isfinite(frame[i])) frame[i] = 0;
            energy += double(frame[i]) * frame[i];
        }
        float rms = float(std::sqrt(energy / 480));
        float desired = std::clamp(0.1f / std::max(rms, 0.00001f), 0.251189f, 2.818383f);
        if (!enabled || speech < 0.6f || rms < 0.0031623f) desired = std::min(1.f, desired);
        for (int i = 0; i < 480; ++i) {
            float coefficient = desired < gain ? 0.0010411f : 0.000059522f;
            if (desired == 1 && gain > 1) coefficient = 0.00020831f;
            gain += (desired - gain) * coefficient;
            mix += ((enabled ? 1.f : 0.f) - mix) * 0.004158f;
            float leveled = frame[i] * gain;
            float required = std::min(1.f, 0.891251f / std::max(std::abs(leveled), 0.00001f));
            if (required < limiter) limiter = required;
            else limiter += (1 - limiter) * 0.00020831f;
            float blended = frame[i] * (1 - mix) + leveled * limiter * mix;
            frame[i] = enabled ? std::clamp(blended, -0.891251f, 0.891251f) : blended;
        }
    }
    float gainDB() const noexcept { return db(std::max(0.00001f, 1 + mix * (gain - 1))); }
};

class Processor {
    DenoiseState *state;
    Gate gate;
    HighPass highPass;
    VoiceLeveler leveler;
    std::array<float, 480> scaled{}, cleaned{}, dryDelay{};
    std::array<float, 480> comparisonDry{};
    float bypassMix = 0;
    float detectionDB = -100;
public:
    Processor() : state(rnnoise_create()) {
        if (!state) throw std::runtime_error("Cannot allocate RNNoise state");
        // Initialize RNNoise's process-global FFT/window tables before starting
        // any worker. This app owns a single processor at a time.
        rnnoise_process_frame(state, cleaned.data(), scaled.data());
    }
    ~Processor() { rnnoise_destroy(state); }
    Processor(const Processor &) = delete;
    float preGateDB() const noexcept { return detectionDB; }
    float levelGainDB() const noexcept { return leveler.gainDB(); }
    const float *comparisonInput() const noexcept { return comparisonDry.data(); }
    float process(const float *input, float *output, bool bypass, bool gateOn, float threshold,
                  bool highPassOn = false, bool levelingOn = false) {
        for (int i = 0; i < 480; ++i)
            scaled[i] = highPass.process(safeSample(input[i]), highPassOn) * 32768.f;
        float speech = rnnoise_process_frame(state, cleaned.data(), scaled.data());
        double energy = 0;
        for (int i = 0; i < 480; ++i) {
            output[i] = cleaned[i] / 32768.f;
            energy += output[i] * output[i];
        }
        detectionDB = db(float(std::sqrt(energy / 480)));
        gate.process(output, gateOn, threshold);
        leveler.process(output, levelingOn, speech);
        // RNNoise uses an overlapping 20ms window, with one frame of latency.
        // Delay the dry path by one frame and crossfade to avoid bypass clicks.
        for (int i = 0; i < 480; ++i) {
            comparisonDry[i] = dryDelay[i];
            bypassMix += ((bypass ? 1.f : 0.f) - bypassMix) * 0.004158f;
            output[i] = safeSample(output[i] * (1 - bypassMix) + dryDelay[i] * bypassMix);
            dryDelay[i] = safeSample(input[i]);
        }
        return speech;
    }
};
}
