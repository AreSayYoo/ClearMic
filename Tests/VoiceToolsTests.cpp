#include "DSP.hpp"
#include "SoundCheck.hpp"
#include "PlaybackBuffer.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>

static int checks = 0;
static void expect(bool value, const char *message) {
    ++checks;
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static double levelTone(float rms, float speech, bool enabled) {
    cm::VoiceLeveler leveler;
    std::array<float, 480> frame{};
    double energy = 0;
    for (int k = 0; k < 400; ++k) {
        for (int i = 0; i < 480; ++i) frame[i] = float(std::sqrt(2.0) * rms * std::sin(2 * M_PI * 1000 * i / 48000));
        leveler.process(frame.data(), enabled, speech);
        if (k >= 300) for (float x : frame) energy += x * x;
    }
    return std::sqrt(energy / 48000);
}
static void levelingTests() {
    double quiet = levelTone(0.03f, 0.95f, true);
    double loud = levelTone(0.4f, 0.95f, true);
    expect(quiet > 0.08 && quiet < 0.09, "soft detected speech receives bounded boost");
    expect(loud > 0.09 && loud < 0.11, "loud speech is brought toward target RMS");
    expect(loud / quiet < 1.5, "leveler narrows a large voice-volume difference");
    expect(std::abs(levelTone(0.01f, 0.0f, true) - 0.01) < 1e-5, "quiet background cannot request gain boost");
    expect(std::abs(levelTone(0.0001f, 0.95f, true) - 0.0001) < 1e-6, "very low-level input cannot request gain boost");
    expect(std::abs(levelTone(0.03f, 0.95f, false) - 0.03) < 1e-6, "leveling off preserves existing signal");
    cm::VoiceLeveler limiter;
    std::array<float, 480> frame{};
    bool bounded = true;
    for (int k = 0; k < 100; ++k) {
        frame.fill(k % 2 ? 0.99f : -0.99f);
        limiter.process(frame.data(), true, 0.95f);
        for (float x : frame) bounded &= std::isfinite(x) && std::abs(x) <= 0.891252f;
    }
    expect(bounded, "enabled limiter bounds positive and negative peaks to minus 1dBFS");
    frame.fill(std::nanf("")); limiter.process(frame.data(), true, 1);
    frame.fill(0.1f); limiter.process(frame.data(), true, 1);
    expect(std::isfinite(frame.back()) && std::isfinite(limiter.gainDB()), "invalid samples cannot poison leveling state");

    cm::Processor processor;
    std::array<float, 480> input{}, output{};
    input.fill(0.2f);
    processor.process(input.data(), output.data(), true, false, -45, true, true);
    expect(processor.comparisonInput()[0] == 0, "comparison dry path starts with the same one-frame delay as processing");
    input.fill(0.3f);
    processor.process(input.data(), output.data(), true, false, -45, true, true);
    expect(processor.comparisonInput()[0] == 0.2f, "comparison original uses previous raw frame, not a filtered signal");
    for (int k = 0; k < 50; ++k) processor.process(input.data(), output.data(), true, false, -45, true, true);
    expect(std::abs(output.back() - 0.3f) < 1e-5, "Bypass skips leveling and limiting along with the other filters");
}
static void soundCheckTests() {
    auto check = std::make_unique<cm::SoundCheck>();
    expect(check->data(false) == nullptr && check->snapshot().state == CMSoundCheckIdle, "no audio is exposed before explicit recording");
    std::array<float, 480> dry{}, wet{};
    dry.fill(0.2f); wet.fill(0.1f);
    check->begin(); check->append(dry.data(), wet.data(), false);
    expect(check->snapshot().samples == 0 && check->data(true) == nullptr, "first old delayed frame is excluded and incomplete audio is unavailable");
    for (int k = 0; k < 999; ++k) check->append(dry.data(), wet.data(), false);
    expect(check->snapshot().state == CMSoundCheckRecording, "sound check does not finish early");
    check->append(dry.data(), wet.data(), false);
    expect(check->snapshot().state == CMSoundCheckReady && check->snapshot().samples == 480000, "ten-second clip has fixed capacity");
    expect(check->data(false)[0] == 0.2f && check->data(true)[0] == 0.1f, "original and processed clips remain distinct");
    expect(check->data(false)[479999] == 0.2f && check->data(true)[479999] == 0.1f, "clip captures its final frame");
    dry.fill(0.9f);
    check->append(dry.data(), wet.data(), false);
    expect(check->data(false)[0] == 0.2f, "ready clip is immutable while the live mic continues");
    check->clear();
    expect(check->data(false) == nullptr && check->snapshot().samples == 0, "discard makes the prior recording unavailable");
    check->begin(); check->append(dry.data(), wet.data(), true);
    expect(check->snapshot().state == CMSoundCheckInterrupted && check->data(false) == nullptr, "input drop rejects and clears a partial comparison");
    check->begin(); dry.fill(std::nanf("")); wet.fill(2);
    for (int k = 0; k < 1001; ++k) check->append(dry.data(), wet.data(), false);
    expect(check->data(false)[0] == 0 && check->data(true)[0] == 1, "stored clip normalizes invalid/out-of-range samples");
}
static void playbackTests() {
    std::array<float, 48000> source{};
    source.fill(0.5f);
    for (double rate : {44100., 48000., 96000.}) {
        cm::PlaybackBuffer playback(source.data(), uint32_t(source.size()), rate, 0.5f);
        expect(std::abs(double(playback.total()) - rate) < 2, "playback conversion preserves duration");
        float peak = 0, last = 0;
        for (uint32_t i = 0; i < playback.total(); ++i) { last = playback.next(); peak = std::max(peak, std::abs(last)); }
        playback.publish();
        expect(peak > 0.24f && peak < 0.26f, "playback applies its own volume without changing source audio");
        expect(std::abs(last) < 0.002f, "playback fades its final samples");
        expect(playback.finished() && playback.position() == playback.total(), "playback completion is published safely");
        expect(playback.next() == 0, "finished playback zero-fills instead of reading past clip");
    }
    cm::PlaybackBuffer playback(source.data(), uint32_t(source.size()), 48000, 1);
    for (int i = 0; i < 1000; ++i) playback.next();
    playback.setVolume(0);
    float last = 0;
    for (int i = 0; i < 4800; ++i) last = playback.next();
    expect(std::abs(last) < 1e-5, "playback volume can be smoothly reduced to silence");
    playback.setVolume(std::nanf(""));
    expect(std::isfinite(playback.next()), "invalid playback volume is safe");
    bool rejected = false;
    try { cm::PlaybackBuffer invalid(source.data(), 48000, std::nan(""), 1); }
    catch (...) { rejected = true; }
    expect(rejected, "invalid playback sample rate is rejected before conversion");
}
int main() {
    levelingTests(); soundCheckTests(); playbackTests();
    std::printf("PASS: %d voice tool checks (leveling, comparison storage, bounded playback).\n", checks);
}
