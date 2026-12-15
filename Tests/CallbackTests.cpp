// Internal integration harness: compile the actual engine implementation into
// this executable so callbacks and its worker can be exercised without HAL
// hardware, microphone permission, or shipping test hooks in the C API.
#include "../Sources/CClearMic/Engine.cpp"
#include <cstdlib>

static int checks = 0;
static void expect(bool condition, const char *message) {
    ++checks;
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
struct StereoBuffers {
    struct List { UInt32 count = 2; AudioBuffer buffers[2]; } list;
    std::array<float, 4096> left{}, right{};
    explicit StereoBuffers(UInt32 n) {
        left.fill(99); right.fill(99);
        list.buffers[0] = {1, n * UInt32(sizeof(float)), left.data()};
        list.buffers[1] = {1, n * UInt32(sizeof(float)), right.data()};
    }
    AudioBufferList *get() { return reinterpret_cast<AudioBufferList *>(&list); }
};
static void renderTests() {
    CMEngine engine;
    AudioUnitRenderActionFlags flags = 0;
    StereoBuffers buffers(512);
    CMEngine::renderCallback(&engine, &flags, nullptr, 0, 512, buffers.get());
    for (int i = 0; i < 512; ++i) expect(buffers.left[i] == 0 && buffers.right[i] == 0, "unprimed output is silent stereo");
    expect(flags & kAudioUnitRenderAction_OutputIsSilence, "silence flag set");
    expect(engine.underruns == 0, "startup silence not counted as underrun");
    expect(buffers.left[512] == 99, "callback respects frame count");
    for (int i = 0; i < 512; ++i) engine.outputRing.push(float(i) / 1024);
    engine.primed = true; flags = 0;
    CMEngine::renderCallback(&engine, &flags, nullptr, 0, 512, buffers.get());
    for (int i = 0; i < 512; ++i) expect(buffers.left[i] == float(i) / 1024 && buffers.right[i] == buffers.left[i], "mono duplicates to both BlackHole channels");
    expect(engine.outputRing.size() == 0, "render drains queue");
    expect(engine.outputDB > -20 && engine.outputDB < 0, "output meter reflects rendered signal");
    for (int i = 0; i < 512; ++i) engine.outputRing.push(0.5f);
    engine.mute = true; flags = 0;
    CMEngine::renderCallback(&engine, &flags, nullptr, 0, 512, buffers.get());
    for (int i = 0; i < 512; ++i) expect(buffers.left[i] == 0 && buffers.right[i] == 0, "mute zeros queued audio immediately");
    expect(engine.outputRing.size() == 0, "mute drains rather than accumulates stale audio");
    expect(engine.outputDB == -100, "muted output meter is silent");
    engine.mute = false;
    for (int i = 0; i < 17; ++i) engine.outputRing.push(0.25f);
    flags = 0;
    CMEngine::renderCallback(&engine, &flags, nullptr, 0, 512, buffers.get());
    expect(engine.underruns == 495, "underrun counts missing samples");
    expect(!engine.primed, "underrun requests re-prime");
    for (int i = 17; i < 512; ++i) expect(buffers.left[i] == 0 && buffers.right[i] == 0, "underrun tail zero-filled");
    engine.stop(); engine.stop();
}
static void workerTests(double inputRate, double outputRate) {
    CMEngine engine;
    engine.inputRate = inputRate; engine.outputRate = outputRate;
    engine.gateOn = false; engine.bypass = true;
    engine.processor = std::make_unique<cm::Processor>();
    engine.running = true;
    engine.worker = std::thread([&] { engine.process(); });
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    constexpr int total = 24000;
    int sent = 0, drained = 0;
    double peak = 0;
    // Deliberately irregular blocks, including non-480-aligned boundaries.
    const int blocks[] = {1, 127, 256, 513, 97, 1024};
    int block = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        int amount = std::min(blocks[block++ % 6], total - sent);
        if (engine.inputRing.size() < 4096) {
            for (int i = 0; i < amount; ++i) {
                float sample = float(0.1 * std::sin(2 * M_PI * 500 * sent / inputRate));
                expect(engine.inputRing.push(sample), "test input fits bounded queue");
                ++sent;
            }
        }
        // The producer won't normally outrun HAL; this test does. Drain only
        // complete callback blocks, keeping the same 30ms startup reservoir.
        if (engine.primed && engine.outputRing.size() >= 256) {
            StereoBuffers buffers(256);
            AudioUnitRenderActionFlags flags = 0;
            CMEngine::renderCallback(&engine, &flags, nullptr, 0, 256, buffers.get());
            for (int i = 0; i < 256; ++i) {
                expect(std::isfinite(buffers.left[i]), "worker output finite");
                expect(buffers.left[i] == buffers.right[i], "worker output dual mono");
                peak = std::max(peak, double(std::abs(buffers.left[i])));
            }
            drained += 256;
        } else std::this_thread::sleep_for(std::chrono::microseconds(100));
        double expected48 = std::floor((total - 17) * 48000.0 / inputRate / 480) * 480;
        if (sent == total && engine.processed >= uint64_t(expected48) && engine.outputRing.size() < 256) break;
    }
    expect(sent == total, "worker consumes complete synthetic input stream");
    expect(drained > 1000, "worker primes and renders output");
    expect(peak > 0.08 && peak < 0.12, "worker maintains bypass amplitude through resampling");
    expect(engine.inputDropped == 0 && engine.outputDropped == 0 && engine.underruns == 0, "irregular blocks process without loss");
    engine.stop();
    expect(!engine.worker.joinable() && !engine.running, "stop joins active worker");
    expect(engine.inputRing.size() == 0 && engine.outputRing.size() == 0, "stop clears both queues");
}
static void calibrationWorkerTest() {
    CMEngine engine;
    engine.processor = std::make_unique<cm::Processor>();
    engine.running = true;
    engine.mute = true;
    cm_engine_set_high_pass(&engine, 1);
    expect(cm_engine_begin_calibration(&engine) == 1, "active engine accepts calibration");
    expect(cm_engine_begin_calibration(&engine) == 0, "duplicate Begin cannot reset a collecting calibration");
    expect(cm_engine_calibration(&engine).state == CMCalibrationCollecting, "pending Begin is visible before worker consumes input");
    cm_engine_cancel_calibration(&engine);
    expect(cm_engine_calibration(&engine).state == CMCalibrationIdle, "Cancel is visible immediately even with no new audio");
    expect(cm_engine_begin_calibration(&engine) == 1, "Begin after pending Cancel starts a fresh calibration");
    engine.worker = std::thread([&] { engine.process(); });
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int sent = 0;
    while (std::chrono::steady_clock::now() < deadline && cm_engine_calibration(&engine).state == CMCalibrationCollecting) {
        if (engine.inputRing.size() < 4096 && sent < 260000) {
            for (int i = 0; i < 1024; ++i) { engine.inputRing.push(0); ++sent; }
        }
        float discarded;
        while (engine.outputRing.pop(discarded)) {}
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    auto result = cm_engine_calibration(&engine);
    expect(result.state == CMCalibrationReady && result.frames == 500, "actual worker completes five seconds of synthetic quiet input");
    expect(result.suggested_gate_db == -80, "worker publishes a bounded quiet-room suggestion");
    expect(engine.gateDB == -45, "collecting a suggestion never changes the gate without Apply");
    expect(engine.mute, "calibration completion never automatically unmutes output");
    engine.stop();
    expect(cm_engine_calibration(&engine).state == CMCalibrationIdle, "Stop resets worker calibration and published state");
}
int main() {
    renderTests();
    workerTests(48000, 48000);
    workerTests(44100, 48000);
    workerTests(96000, 44100);
    calibrationWorkerTest();
    std::printf("PASS: %d callback/worker integration checks (synthetic, no hardware).\n", checks);
}
