#include "DSP.hpp"
#include "Calibration.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

static int checks = 0;
static void expect(bool value, const char *message) {
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static void meteringTests() {
    cm::InputLevels levels;
    expect(levels.observe(0.5f) == 0.5f && levels.observe(-0.5f) == -0.5f, "meter preserves normalized samples");
    expect(std::abs(levels.rmsDB() + 6.0206f) < 0.001, "RMS calibration matches dBFS");
    expect(std::abs(levels.peakDB() + 6.0206f) < 0.001 && levels.clipped == 0, "clean input has no clipping hits");
    expect(levels.observe(1.2f) == 1.f, "over-range input is clamped for processing");
    levels.observe(-1.f); levels.observe(0.999f);
    expect(levels.clipped == 3, "full-scale detection uses original samples before processing clamp");
    expect(levels.peakDB() > 1.5f, "peak records original over-range input");
    expect(levels.observe(std::nanf("")) == 0 && levels.observe(std::numeric_limits<float>::infinity()) == 0,
           "nonfinite samples become silence");
    expect(std::isfinite(levels.rmsDB()) && levels.clipped == 3, "invalid input does not create false clipping events");
}
static double highPassGain(double frequency) {
    cm::HighPass filter;
    double before = 0, after = 0;
    for (int i = 0; i < 96000; ++i) {
        float input = float(0.2 * std::sin(2 * M_PI * frequency * i / 48000));
        float output = filter.process(input, true);
        if (i > 48000) { before += input * input; after += output * output; }
    }
    return std::sqrt(after / before);
}
static void filterTests() {
    expect(highPassGain(20) < 0.07, "80Hz high-pass strongly attenuates deep rumble");
    expect(highPassGain(80) > 0.70 && highPassGain(80) < 0.72, "Butterworth cutoff is about minus 3dB");
    expect(highPassGain(1000) > 0.999 && highPassGain(1000) < 1.001, "voice-band level is preserved");
    cm::HighPass filter;
    for (int i = 0; i < 48000; ++i) expect(filter.process(0.25f, false) == 0.25f, "disabled filter passes dry signal exactly");
    expect(std::abs(filter.process(0.25f, true) - 0.25f) < 0.002f, "enabling filter crossfades without a level step");
    float output = 0;
    for (int i = 0; i < 48000; ++i) output = filter.process(0.25f, true);
    expect(std::abs(output) < 1e-5, "high-pass rejects DC");
    expect(std::abs(filter.process(0.25f, false)) < 0.002f, "disabling filter crossfades from filtered signal");
    for (int i = 0; i < 48000; ++i) output = filter.process(0.25f, false);
    expect(std::abs(output - 0.25f) < 1e-5, "disabled filter settles back to dry signal");

    cm::Processor processor;
    std::array<float, 480> input{}, result{};
    input.fill(0.2f);
    for (int frame = 0; frame < 60; ++frame)
        processor.process(input.data(), result.data(), true, true, -10, true);
    expect(std::abs(result.back() - 0.2f) < 1e-5f, "Bypass also skips the new high-pass filter");
    expect(processor.preGateDB() < -80, "calibration meter is after filtering/denoising but before gate and bypass");
}
static CMCalibration calibrate(float level, float speech = 0, bool clip = false, bool dropped = false) {
    cm::Calibration calibration;
    calibration.begin();
    for (int i = 0; i < 500; ++i) calibration.observe(level, speech, clip, dropped);
    return calibration.snapshot();
}
static void calibrationTests() {
    auto normal = calibrate(-60);
    expect(normal.state == CMCalibrationReady && normal.frames == 500, "five seconds yields a suggestion");
    expect(normal.noise_db == -60 && normal.suggested_gate_db == -54, "suggestion has 6dB margin above filtered noise");
    auto silence = calibrate(-100);
    expect(silence.state == CMCalibrationReady && silence.suggested_gate_db == -80, "silence suggestion stays in supported gate range");
    expect(calibrate(-50, 0.9f).state == CMCalibrationSpeech, "speech-contaminated room measurement is rejected");
    expect(calibrate(-50, 0, true).state == CMCalibrationClipping, "input clipping invalidates calibration");
    expect(calibrate(-50, 0, false, true).state == CMCalibrationInterrupted, "lost input invalidates calibration");
    expect(calibrate(-20).state == CMCalibrationTooLoud, "very loud rooms do not get aggressive automatic suggestions");
    expect(calibrate(std::nanf("")).state == CMCalibrationInterrupted, "invalid level data cannot produce a suggestion");
    expect(calibrate(-50, std::nanf("")).state == CMCalibrationInterrupted, "invalid speech data cannot produce a suggestion");
    cm::Calibration calibration;
    calibration.begin();
    for (int i = 0; i < 50; ++i) calibration.observe(-10, 1, false, false);
    for (int i = 50; i < 500; ++i) calibration.observe(-65, 0, false, false);
    expect(calibration.snapshot().state == CMCalibrationReady && calibration.snapshot().noise_db == -65,
           "first half-second is excluded from noise/speech estimation while model settles");
    calibration.begin();
    for (int i = 0; i < 500; ++i) calibration.observe(i % 2 ? -70 : -40, 0, false, false);
    expect(calibration.snapshot().state == CMCalibrationUnstable, "unstable room noise is rejected");
    calibration.begin();
    for (int i = 0; i < 499; ++i) calibration.observe(-55, 0, false, false);
    expect(calibration.snapshot().state == CMCalibrationCollecting, "calibration does not complete early");
    calibration.cancel();
    calibration.observe(-55, 0, false, false);
    expect(calibration.snapshot().state == CMCalibrationIdle && calibration.snapshot().frames == 0, "cancel discards statistics");
    calibration.begin();
    for (int i = 0; i < 500; ++i) calibration.observe(-70, 0, false, false);
    expect(calibration.snapshot().state == CMCalibrationReady && calibration.snapshot().suggested_gate_db == -64,
           "restarting calibration discards the prior histogram and rejection flags");
    calibration.observe(-1, 1, true, true);
    expect(calibration.snapshot().state == CMCalibrationReady, "completed result stays unchanged until another explicit calibration");

    auto *engine = cm_engine_create();
    expect(engine != nullptr && cm_engine_begin_calibration(engine) == 0, "calibration requires an active engine");
    cm_engine_set_high_pass(engine, 1);
    cm_engine_cancel_calibration(engine); cm_engine_stop(engine);
    expect(cm_engine_calibration(engine).state == CMCalibrationIdle, "stop clears pending calibration commands");
    cm_engine_destroy(engine);
    expect(cm_engine_begin_calibration(nullptr) == 0, "null calibration engine is safely rejected");
}
int main() {
    meteringTests(); filterTests(); calibrationTests();
    std::printf("PASS: %d microphone tuning checks (metering, 80Hz filter, room calibration).\n", checks);
}
