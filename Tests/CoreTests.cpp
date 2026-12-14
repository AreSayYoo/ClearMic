#include "ClearMic.h"
#include "DSP.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>

static int checks = 0;
static void expect(bool condition, const char *message) {
    ++checks;
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static void ringTests() {
    cm::Ring<8> ring;
    float value = 0;
    expect(!ring.pop(value), "empty ring");
    for (int round = 0; round < 100; ++round) {
        for (int i = 0; i < 8; ++i) expect(ring.push(float(i)), "ring accepts full capacity");
        expect(!ring.push(100), "overflow drops new sample");
        expect(ring.size() == 8, "full size");
        for (int i = 0; i < 8; ++i) { expect(ring.pop(value), "pop full ring"); expect(value == i, "FIFO survives wrap"); }
        expect(!ring.pop(value), "empty after drain");
    }
    ring.push(3); ring.reset(); expect(!ring.pop(value), "reset while stopped");
    cm::Ring<1024> concurrent;
    constexpr int total = 500000;
    std::thread producer([&] {
        for (int i = 0; i < total; ++i) while (!concurrent.push(float(i))) std::this_thread::yield();
    });
    bool ordered = true;
    for (int i = 0; i < total; ++i) {
        while (!concurrent.pop(value)) std::this_thread::yield();
        if (value != i) ordered = false;
    }
    producer.join();
    expect(ordered, "concurrent SPSC preserves every sample in order");
}
static void resamplerTests() {
    for (double source : {8000., 16000., 44100., 48000., 96000., 192000.}) {
        for (double target : {16000., 44100., 48000., 96000.}) {
            cm::Resampler resampler(source, target);
            std::vector<float> output;
            for (int i = 0; i < int(source); ++i)
                resampler.feed(float(0.2 * std::sin(2 * M_PI * 997 * i / source)), [&](float x) { output.push_back(x); });
            double expected = std::floor((source - 17) * target / source + 1e-8) + 1;
            expect(std::abs(double(output.size()) - expected) < 2, "resampler preserves rate across boundaries");
            double square = 0, error = 0;
            for (size_t i = 100; i < output.size(); ++i) {
                expect(std::isfinite(output[i]), "resampler finite output");
                double ideal = 0.2 * std::sin(2 * M_PI * 997 * double(i) / target);
                error += std::pow(output[i] - ideal, 2);
                square += output[i] * output[i];
            }
            expect(std::sqrt(square / (output.size() - 100)) > 0.13, "resampler preserves voice-band amplitude");
            expect(std::sqrt(error / (output.size() - 100)) < 0.003, "resampler preserves phase and frequency");
        }
    }
    cm::Resampler down(48000, 16000);
    double energy = 0; int n = 0;
    for (int i = 0; i < 48000; ++i)
        down.feed(float(0.2 * std::sin(2 * M_PI * 20000 * i / 48000)), [&](float x) {
            if (++n > 100) energy += x * x;
        });
    expect(std::sqrt(energy / (n - 100)) < 0.005, "downsampling suppresses out-of-band aliases");
}
static void gateTests() {
    cm::Gate gate;
    std::array<float, 480> frame{};
    for (int k = 0; k < 30; ++k) { frame.fill(0.1f); gate.process(frame.data(), true, -45); }
    expect(frame.back() > 0.099, "gate opens for speech level");
    frame.fill(0.0001f); gate.process(frame.data(), true, -45);
    expect(frame.back() > 0.00009, "gate hold avoids clipping word endings");
    for (int k = 0; k < 200; ++k) { frame.fill(0.0001f); gate.process(frame.data(), true, -45); }
    expect(frame.back() < 1e-9, "gate closes on quiet breathing");
    for (int k = 0; k < 30; ++k) { frame.fill(0.001f); gate.process(frame.data(), false, -10); }
    expect(std::abs(frame.back() - 0.001f) < 1e-6, "disabled gate passes quiet input");
}
static void clockTests() {
    for (double rate : {44100., 48000., 96000.}) {
        for (double drift : {-0.001, -0.0005, 0., 0.0005, 0.001}) {
            cm::ClockRecovery clock;
            double queue = rate * 0.030;
            for (int tick = 0; tick < 60000; ++tick) { // ten simulated minutes
                auto correction = clock.update(uint32_t(queue), rate);
                queue += rate * 0.010 / correction - rate * 0.010 / (1 + drift);
                expect(queue > rate * 0.005 && queue < rate * 0.080, "independent clocks keep bounded reservoir");
            }
            expect(std::abs(queue / rate - (0.030 + drift / 0.1)) < 0.001, "clock recovery reaches expected occupancy");
        }
    }
}
static void modelTests() {
    cm::Processor processor;
    std::array<float, 480> input{}, output{};
    for (int k = 0; k < 20; ++k) {
        float speech = processor.process(input.data(), output.data(), false, false, -45);
        expect(std::isfinite(speech) && speech >= 0 && speech <= 1, "RNNoise probability in range");
        for (float x : output) expect(std::isfinite(x) && std::abs(x) < 1e-5, "RNNoise silence stable");
    }
    std::mt19937 generator(12345);
    std::normal_distribution<float> noise(0, 0.02f);
    double before = 0, after = 0;
    auto start = std::chrono::steady_clock::now();
    for (int k = 0; k < 1000; ++k) {
        for (auto &x : input) x = noise(generator);
        processor.process(input.data(), output.data(), false, false, -45);
        if (k > 100) for (int i = 0; i < 480; ++i) {
            before += input[i] * input[i]; after += output[i] * output[i];
            expect(std::isfinite(output[i]) && std::abs(output[i]) <= 1, "RNNoise output finite and bounded");
        }
    }
    double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    expect(after < before * 0.7, "RNNoise reduces stationary synthetic noise");
    std::printf("RNNoise: 10 seconds of synthetic audio in %.1f ms; noise RMS change %.1f dB.\n",
                milliseconds, 10 * std::log10(after / before));
    for (int k = 0; k < 50; ++k) {
        input.fill(0.2f);
        processor.process(input.data(), output.data(), true, true, -10);
    }
    expect(std::abs(output.back() - 0.2f) < 1e-5, "bypass passes dry path despite gate");
    input.fill(std::nanf(""));
    for (int k = 0; k < 3; ++k) processor.process(input.data(), output.data(), true, false, -45);
    for (float x : output) expect(std::isfinite(x) && std::abs(x) < 1e-5, "nonfinite input becomes silence");
}
static void lifecycleTests() {
    CMEngine *engine = cm_engine_create();
    expect(engine != nullptr, "engine allocates");
    char error[256]{};
    for (int i = 0; i < 10; ++i) {
        cm_engine_set_controls(engine, 1, 1, 1, std::nanf(""));
        expect(cm_engine_start(engine, 0, 0, 0, error, sizeof(error)) == 0, "invalid route rejected");
        expect(error[0] != 0, "failed start explains error");
        cm_engine_stop(engine); cm_engine_stop(engine);
        expect(cm_engine_stats(engine).input_db == -100, "stopped engine meters clear");
    }
    cm_engine_destroy(engine);
    cm_engine_stop(nullptr); cm_engine_destroy(nullptr);
}
int main() {
    ringTests(); resamplerTests(); gateTests(); clockTests(); modelTests(); lifecycleTests();
    std::printf("PASS: %d checks (buffering, concurrent SPSC, resampling, gate, RNNoise, lifecycle).\n", checks);
}
