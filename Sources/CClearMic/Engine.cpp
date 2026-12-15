#include "ClearMic.h"
#include "DSP.hpp"
#include "Calibration.hpp"
#include "SoundCheck.hpp"
#include "PlaybackBuffer.hpp"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr UInt32 maxFrames = 16384;
AudioObjectPropertyAddress address(AudioObjectPropertySelector selector,
                                   AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return {selector, scope, kAudioObjectPropertyElementMain};
}
template<class T> bool property(AudioObjectID id, AudioObjectPropertySelector selector, T &value,
                                AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    auto a = address(selector, scope);
    UInt32 size = sizeof(value);
    return AudioObjectGetPropertyData(id, &a, 0, nullptr, &size, &value) == noErr;
}
void stringProperty(AudioObjectID id, AudioObjectPropertySelector selector, char *target, size_t size) {
    CFStringRef value = nullptr;
    if (property(id, selector, value) && value) {
        CFStringGetCString(value, target, size, kCFStringEncodingUTF8);
        CFRelease(value);
    }
}
UInt32 channels(AudioDeviceID id, AudioObjectPropertyScope scope) {
    auto a = address(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(id, &a, 0, nullptr, &size) || size < sizeof(AudioBufferList)) return 0;
    std::vector<uint8_t> storage(size);
    auto list = reinterpret_cast<AudioBufferList *>(storage.data());
    if (AudioObjectGetPropertyData(id, &a, 0, nullptr, &size, list)) return 0;
    UInt32 count = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) count += list->mBuffers[i].mNumberChannels;
    return count;
}
std::vector<CMDevice> devices() {
    auto a = address(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size)) return {};
    std::vector<AudioDeviceID> ids(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, ids.data())) return {};
    std::vector<CMDevice> result;
    for (auto id : ids) {
        UInt32 alive = 0, transport = 0;
        if (!property(id, kAudioDevicePropertyDeviceIsAlive, alive) || !alive) continue;
        CMDevice d{};
        d.id = id;
        stringProperty(id, kAudioObjectPropertyName, d.name, sizeof(d.name));
        stringProperty(id, kAudioDevicePropertyDeviceUID, d.uid, sizeof(d.uid));
        d.input_channels = channels(id, kAudioDevicePropertyScopeInput);
        d.output_channels = channels(id, kAudioDevicePropertyScopeOutput);
        property(id, kAudioDevicePropertyNominalSampleRate, d.sample_rate);
        property(id, kAudioDevicePropertyTransportType, transport);
        bool virtualDevice = transport == kAudioDeviceTransportTypeVirtual || transport == kAudioDeviceTransportTypeAggregate;
        // Only the installed BlackHole driver's UID is accepted as an output.
        d.blackhole_output = std::strstr(d.uid, "BlackHole") && d.output_channels == 2;
        d.hardware_input = d.input_channels && !virtualDevice &&
          !std::strstr(d.uid, "BlackHole") && !std::strstr(d.name, "Jump") && !std::strstr(d.name, "Parrot");
        d.hardware_output = d.output_channels && !virtualDevice &&
          !std::strstr(d.uid, "BlackHole") && !std::strstr(d.name, "Jump") && !std::strstr(d.name, "Parrot");
        result.push_back(d);
    }
    return result;
}
void check(OSStatus status, const char *operation) {
    if (status != noErr) throw std::runtime_error(std::string(operation) + " (Core Audio " + std::to_string(status) + ")");
}
void set(AudioUnit unit, AudioUnitPropertyID p, AudioUnitScope scope, AudioUnitElement bus,
         const void *value, UInt32 size, const char *label) {
    check(AudioUnitSetProperty(unit, p, scope, bus, value, size), label);
}
AudioStreamBasicDescription format(double rate, UInt32 count) {
    AudioStreamBasicDescription f{};
    f.mSampleRate = rate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved;
    f.mBytesPerPacket = f.mBytesPerFrame = sizeof(float);
    f.mFramesPerPacket = 1;
    f.mChannelsPerFrame = count;
    f.mBitsPerChannel = 32;
    return f;
}
AudioUnit makeUnit() {
    AudioComponentDescription description{kAudioUnitType_Output, kAudioUnitSubType_HALOutput,
                                        kAudioUnitManufacturer_Apple, 0, 0};
    auto component = AudioComponentFindNext(nullptr, &description);
    if (!component) throw std::runtime_error("HAL audio unit is unavailable");
    AudioUnit unit = nullptr;
    check(AudioComponentInstanceNew(component, &unit), "Create audio unit");
    return unit;
}
}

struct CMPreview {
    AudioUnit unit = nullptr;
    AudioDeviceID device;
    double rate;
    cm::PlaybackBuffer buffer;
    CMPreview(const float *samples, uint32_t count, AudioDeviceID output, double sampleRate, float volume)
      : device(output), rate(sampleRate), buffer(samples, count, sampleRate, volume) {}
    ~CMPreview() {
        if (unit) {
            AudioOutputUnitStop(unit);
            AudioUnitUninitialize(unit);
            AudioComponentInstanceDispose(unit);
        }
    }
    static OSStatus render(void *context, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *,
                           UInt32, UInt32 count, AudioBufferList *buffers) noexcept {
        auto &preview = *static_cast<CMPreview *>(context);
        bool silent = preview.buffer.finished();
        for (UInt32 i = 0; i < count; ++i) {
            float sample = preview.buffer.next();
            for (UInt32 b = 0; b < buffers->mNumberBuffers; ++b) {
                auto &buffer = buffers->mBuffers[b];
                if (buffer.mData && (i + 1) * sizeof(float) <= buffer.mDataByteSize)
                    static_cast<float *>(buffer.mData)[i] = sample;
            }
        }
        preview.buffer.publish();
        if (silent) *flags |= kAudioUnitRenderAction_OutputIsSilence;
        return noErr;
    }
};

struct CMEngine {
    AudioUnit inputUnit = nullptr, outputUnit = nullptr;
    cm::Ring<16384> inputRing, outputRing;
    std::array<float, maxFrames> capture{};
    std::atomic<bool> running{false}, primed{false}, mute{false}, bypass{false}, gateOn{true};
    std::atomic<bool> highPassOn{false};
    std::atomic<bool> levelingOn{false};
    std::atomic<float> levelGainDB{0};
    std::unique_ptr<cm::SoundCheck> soundCheck = std::make_unique<cm::SoundCheck>();
    std::atomic<uint64_t> soundCheckCommand{0};
    uint64_t soundCheckGeneration = 0;
    std::atomic<uint64_t> soundCheckDropStart{0};
    std::atomic<int> soundCheckState{CMSoundCheckIdle};
    std::atomic<uint32_t> soundCheckSamples{0};
    std::unique_ptr<CMPreview> preview;
    std::atomic<float> gateDB{-45}, inputDB{-100}, outputDB{-100}, speech{0};
    std::atomic<float> inputPeakDB{-100};
    std::atomic<uint64_t> inputClipped{0};
    // Low two bits: 1=begin, 2=cancel. Generation bits prevent an old Begin
    // acknowledgement from clearing a newer Cancel -> Begin request.
    std::atomic<uint64_t> calibrationCommand{0};
    uint64_t calibrationGeneration = 0; // control thread only
    std::atomic<uint64_t> calibrationClipStart{0}, calibrationDropStart{0};
    std::atomic<int> calibrationState{CMCalibrationIdle};
    std::atomic<uint32_t> calibrationFrames{0};
    std::atomic<float> calibrationNoise{-100}, calibrationGate{-80};
    std::atomic<uint64_t> captured{0}, rendered{0}, processed{0}, inputDropped{0}, outputDropped{0}, underruns{0};
    std::atomic<int32_t> callbackError{0};
    std::thread worker;
    std::unique_ptr<cm::Processor> processor;
    double inputRate = 48000, outputRate = 48000;

    void publishCalibration(CMCalibration snapshot) noexcept {
        calibrationFrames.store(snapshot.frames, std::memory_order_relaxed);
        calibrationNoise.store(snapshot.noise_db, std::memory_order_relaxed);
        calibrationGate.store(snapshot.suggested_gate_db, std::memory_order_relaxed);
        calibrationState.store(snapshot.state, std::memory_order_release);
    }
    void publishSoundCheck() noexcept {
        auto snapshot = soundCheck->snapshot();
        soundCheckSamples.store(snapshot.samples, std::memory_order_relaxed);
        soundCheckState.store(snapshot.state, std::memory_order_release);
    }

    static OSStatus captureCallback(void *context, AudioUnitRenderActionFlags *flags,
                                    const AudioTimeStamp *time, UInt32, UInt32 count, AudioBufferList *) noexcept {
        auto &e = *static_cast<CMEngine *>(context);
        if (count > maxFrames) { e.callbackError.store(kAudioUnitErr_TooManyFramesToProcess); return noErr; }
        AudioBufferList buffers{};
        buffers.mNumberBuffers = 1;
        buffers.mBuffers[0] = {1, count * UInt32(sizeof(float)), e.capture.data()};
        OSStatus status = AudioUnitRender(e.inputUnit, flags, time, 1, count, &buffers);
        if (status) { e.callbackError.store(status); return noErr; }
        cm::InputLevels levels;
        uint64_t dropped = 0;
        for (UInt32 i = 0; i < count; ++i) {
            float value = levels.observe(e.capture[i]);
            if (!e.inputRing.push(value)) ++dropped;
        }
        e.inputDropped.fetch_add(dropped, std::memory_order_relaxed);
        // log10/sqrt have bounded execution and allocate no storage.
        if (count) {
            e.inputDB.store(levels.rmsDB(), std::memory_order_relaxed);
            e.inputPeakDB.store(levels.peakDB(), std::memory_order_relaxed);
            e.inputClipped.fetch_add(levels.clipped, std::memory_order_relaxed);
        }
        e.captured.fetch_add(count, std::memory_order_relaxed);
        return noErr;
    }
    static OSStatus renderCallback(void *context, AudioUnitRenderActionFlags *flags,
                                   const AudioTimeStamp *, UInt32, UInt32 count, AudioBufferList *buffers) noexcept {
        auto &e = *static_cast<CMEngine *>(context);
        bool silent = e.mute.load(std::memory_order_relaxed);
        bool ready = e.primed.load(std::memory_order_acquire);
        double energy = 0;
        uint64_t missing = 0;
        for (UInt32 i = 0; i < count; ++i) {
            float value = 0;
            if (ready && !e.outputRing.pop(value)) ++missing;
            if (silent) value = 0;
            energy += value * value;
            for (UInt32 b = 0; b < buffers->mNumberBuffers; ++b) {
                auto &buffer = buffers->mBuffers[b];
                if (buffer.mData && (i + 1) * sizeof(float) <= buffer.mDataByteSize)
                    static_cast<float *>(buffer.mData)[i] = value;
            }
        }
        if (missing) {
            e.underruns.fetch_add(missing, std::memory_order_relaxed);
            e.primed.store(false, std::memory_order_release);
        }
        if (silent || !ready) *flags |= kAudioUnitRenderAction_OutputIsSilence;
        if (count) e.outputDB.store(cm::db(float(std::sqrt(energy / count))), std::memory_order_relaxed);
        e.rendered.fetch_add(count, std::memory_order_relaxed);
        return noErr;
    }
    void process() noexcept {
        // All storage here is fixed-size. The worker performs the model and
        // resampling, never the HAL callbacks or the Swift main actor.
        cm::Resampler to48(inputRate, 48000), toOutput(48000, outputRate);
        std::array<float, 480> frame{}, result{};
        size_t used = 0;
        cm::ClockRecovery clock;
        cm::Calibration calibration;
        uint64_t clippingBaseline = 0, droppedBaseline = 0;
        uint64_t soundDropBaseline = 0;
        const double target = outputRate * 0.030; // 30ms jitter/clock reservoir
        while (running.load(std::memory_order_acquire)) {
            float sample;
            bool worked = false;
            while (running.load(std::memory_order_relaxed) && inputRing.pop(sample)) {
                worked = true;
                to48.feed(sample, [&](float value) {
                    frame[used++] = value;
                    if (used != 480) return;
                    used = 0;
                    uint64_t request = calibrationCommand.load(std::memory_order_acquire);
                    int command = int(request & 3);
                    if (command == 1) {
                        calibration.begin();
                        clippingBaseline = calibrationClipStart.load();
                        droppedBaseline = calibrationDropStart.load();
                    } else if (command == 2) calibration.cancel();
                    if (command) {
                        publishCalibration(calibration.snapshot());
                        // Publish the requested state before acknowledging it.
                        // A newer Cancel/Begin remains pending for the next frame.
                        calibrationCommand.compare_exchange_strong(request, 0, std::memory_order_acq_rel);
                    }
                    uint64_t soundRequest = soundCheckCommand.load(std::memory_order_acquire);
                    int soundCommand = int(soundRequest & 3);
                    if (soundCommand == 1) { soundCheck->begin(); soundDropBaseline = soundCheckDropStart.load(); }
                    else if (soundCommand == 2) soundCheck->clear();
                    if (soundCommand) {
                        publishSoundCheck();
                        soundCheckCommand.compare_exchange_strong(soundRequest, 0, std::memory_order_acq_rel);
                    }
                    float probability = processor->process(frame.data(), result.data(), bypass.load(), gateOn.load(),
                                                           gateDB.load(), highPassOn.load(), levelingOn.load());
                    speech.store(probability);
                    levelGainDB.store(processor->levelGainDB(), std::memory_order_relaxed);
                    calibration.observe(processor->preGateDB(), probability,
                                        inputClipped.load() > clippingBaseline, inputDropped.load() > droppedBaseline);
                    publishCalibration(calibration.snapshot());
                    soundCheck->append(processor->comparisonInput(), result.data(), inputDropped.load() > soundDropBaseline);
                    publishSoundCheck();
                    // Correct independent input/output clock drift gradually.
                    // Limit to +/-0.5%; larger disruptions use bounded drops or
                    // silence/re-prime instead of an unbounded latency backlog.
                    double correction = clock.update(outputRing.size(), outputRate);
                    for (float x : result) toOutput.feed(x, [&](float y) {
                        if (!outputRing.push(cm::safeSample(y))) outputDropped.fetch_add(1, std::memory_order_relaxed);
                    }, correction);
                    processed.fetch_add(480, std::memory_order_relaxed);
                    if (!primed.load(std::memory_order_acquire) && outputRing.size() >= uint32_t(target))
                        primed.store(true, std::memory_order_release);
                });
            }
            if (!worked) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void stop() {
        preview.reset();
        // Stop/join callbacks before disposing buffers or resetting ring cursors.
        if (inputUnit) AudioOutputUnitStop(inputUnit);
        if (outputUnit) AudioOutputUnitStop(outputUnit);
        running.store(false, std::memory_order_release);
        if (worker.joinable()) worker.join();
        if (inputUnit) { AudioUnitUninitialize(inputUnit); AudioComponentInstanceDispose(inputUnit); inputUnit = nullptr; }
        if (outputUnit) { AudioUnitUninitialize(outputUnit); AudioComponentInstanceDispose(outputUnit); outputUnit = nullptr; }
        processor.reset();
        inputRing.reset(); outputRing.reset(); primed.store(false);
        inputDB.store(-100); outputDB.store(-100); speech.store(0);
        inputPeakDB.store(-100);
        calibrationCommand.store(0); calibrationGeneration = 0; calibrationState.store(CMCalibrationIdle);
        calibrationFrames.store(0); calibrationNoise.store(-100); calibrationGate.store(-80);
        soundCheck->clear(); soundCheckGeneration = 0; soundCheckCommand.store(0);
        publishSoundCheck(); levelGainDB.store(0);
    }
    ~CMEngine() { stop(); }
};

extern "C" {
int cm_devices(CMDevice *destination, int capacity) {
    try {
        auto list = devices();
        for (int i = 0; destination && i < capacity && i < int(list.size()); ++i) destination[i] = list[i];
        return int(list.size());
    } catch (...) { return -1; }
}
int cm_device_unchanged(uint32_t id, double sampleRate) {
    UInt32 alive = 0; double rate = 0;
    return property(id, kAudioDevicePropertyDeviceIsAlive, alive) && alive &&
           property(id, kAudioDevicePropertyNominalSampleRate, rate) && std::abs(rate - sampleRate) < 0.1;
}
CMEngine *cm_engine_create() { try { return new CMEngine; } catch (...) { return nullptr; } }
void cm_engine_destroy(CMEngine *engine) { delete engine; }
void cm_engine_stop(CMEngine *engine) { if (engine) engine->stop(); }
int cm_engine_start(CMEngine *e, uint32_t input, uint32_t channel, uint32_t output, char *error, size_t capacity) {
    if (!e) return 0;
    e->stop();
    try {
        CMDevice in{}, out{};
        for (auto &d : devices()) { if (d.id == input) in = d; if (d.id == output) out = d; }
        if (!in.hardware_input || channel >= in.input_channels) throw std::runtime_error("Select an available hardware microphone and input channel.");
        if (!out.blackhole_output || input == output) throw std::runtime_error("Select BlackHole 2ch as the virtual output.");
        if (in.sample_rate < 8000 || in.sample_rate > 192000 || out.sample_rate < 8000 || out.sample_rate > 192000)
            throw std::runtime_error("Supported device sample rates are 8–192 kHz. Choose 48 kHz in Audio MIDI Setup for best results.");
        e->inputRate = in.sample_rate; e->outputRate = out.sample_rate;
        e->captured = 0; e->rendered = 0; e->processed = 0;
        e->inputDropped = 0; e->outputDropped = 0; e->underruns = 0; e->callbackError = 0;
        e->inputClipped = 0;
        e->processor = std::make_unique<cm::Processor>();
        e->inputUnit = makeUnit();
        UInt32 on = 1, off = 0, maximum = maxFrames;
        set(e->inputUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on, sizeof(on), "Enable input");
        set(e->inputUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off, sizeof(off), "Disable input monitor");
        set(e->inputUnit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &input, sizeof(input), "Select microphone");
        auto inputFormat = format(e->inputRate, 1);
        set(e->inputUnit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &inputFormat, sizeof(inputFormat), "Set mono input format");
        SInt32 map = SInt32(channel);
        set(e->inputUnit, kAudioOutputUnitProperty_ChannelMap, kAudioUnitScope_Output, 1, &map, sizeof(map), "Select input channel");
        set(e->inputUnit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maximum, sizeof(maximum), "Set input capacity");
        AURenderCallbackStruct capture{CMEngine::captureCallback, e};
        set(e->inputUnit, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &capture, sizeof(capture), "Set input callback");
        check(AudioUnitInitialize(e->inputUnit), "Initialize microphone");

        e->outputUnit = makeUnit();
        set(e->outputUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &off, sizeof(off), "Disable virtual input");
        set(e->outputUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &on, sizeof(on), "Enable output");
        set(e->outputUnit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &output, sizeof(output), "Select BlackHole");
        auto outputFormat = format(e->outputRate, 2);
        set(e->outputUnit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &outputFormat, sizeof(outputFormat), "Set BlackHole stereo format");
        set(e->outputUnit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maximum, sizeof(maximum), "Set output capacity");
        AURenderCallbackStruct render{CMEngine::renderCallback, e};
        set(e->outputUnit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &render, sizeof(render), "Set output callback");
        check(AudioUnitInitialize(e->outputUnit), "Initialize BlackHole");
        e->running.store(true, std::memory_order_release);
        e->worker = std::thread([e] { e->process(); });
        check(AudioOutputUnitStart(e->outputUnit), "Start BlackHole");
        check(AudioOutputUnitStart(e->inputUnit), "Start microphone");
        if (error && capacity) error[0] = 0;
        return 1;
    } catch (const std::exception &failure) {
        e->stop();
        if (error && capacity) std::snprintf(error, capacity, "%s", failure.what());
        return 0;
    } catch (...) {
        e->stop();
        if (error && capacity) std::snprintf(error, capacity, "Unable to start the audio engine.");
        return 0;
    }
}
void cm_engine_set_controls(CMEngine *e, int mute, int bypass, int enabled, float threshold) {
    if (!e) return;
    e->mute.store(mute != 0); e->bypass.store(bypass != 0); e->gateOn.store(enabled != 0);
    e->gateDB.store(std::isfinite(threshold) ? std::clamp(threshold, -80.f, -10.f) : -45.f);
}
void cm_engine_set_high_pass(CMEngine *e, int enabled) {
    if (e) e->highPassOn.store(enabled != 0, std::memory_order_relaxed);
}
void cm_engine_set_leveling(CMEngine *e, int enabled) {
    if (e) e->levelingOn.store(enabled != 0, std::memory_order_relaxed);
}
int cm_engine_begin_calibration(CMEngine *e) {
    if (!e || !e->running.load() || e->bypass.load()) return 0;
    if (cm_engine_sound_check(e).state == CMSoundCheckRecording) return 0;
    int pending = int(e->calibrationCommand.load(std::memory_order_acquire) & 3);
    if (pending == 1 || (pending != 2 && e->calibrationState.load() == CMCalibrationCollecting)) return 0;
    e->preview.reset();
    e->mute.store(true, std::memory_order_relaxed);
    e->calibrationClipStart.store(e->inputClipped.load());
    e->calibrationDropStart.store(e->inputDropped.load());
    e->calibrationCommand.store((++e->calibrationGeneration << 2) | 1, std::memory_order_release);
    return 1;
}
void cm_engine_cancel_calibration(CMEngine *e) {
    if (!e) return;
    e->calibrationCommand.store((++e->calibrationGeneration << 2) | 2, std::memory_order_release);
}
CMCalibration cm_engine_calibration(CMEngine *e) {
    if (!e) return {CMCalibrationIdle, 0, -100, -80};
    int pending = int(e->calibrationCommand.load(std::memory_order_acquire) & 3);
    if (pending == 1) return {CMCalibrationCollecting, 0, -100, -80};
    if (pending == 2) return {CMCalibrationIdle, 0, -100, -80};
    auto state = static_cast<CMCalibrationState>(e->calibrationState.load(std::memory_order_acquire));
    return {state, e->calibrationFrames.load(), e->calibrationNoise.load(), e->calibrationGate.load()};
}
int cm_engine_begin_sound_check(CMEngine *e) {
    if (!e || !e->running.load() || e->bypass.load() || cm_engine_calibration(e).state == CMCalibrationCollecting) return 0;
    if (cm_engine_sound_check(e).state == CMSoundCheckRecording) return 0;
    e->preview.reset();
    e->mute.store(true, std::memory_order_relaxed);
    e->soundCheckDropStart.store(e->inputDropped.load());
    e->soundCheckCommand.store((++e->soundCheckGeneration << 2) | 1, std::memory_order_release);
    return 1;
}
void cm_engine_discard_sound_check(CMEngine *e) {
    if (!e) return;
    e->preview.reset();
    e->soundCheckCommand.store((++e->soundCheckGeneration << 2) | 2, std::memory_order_release);
}
CMSoundCheck cm_engine_sound_check(CMEngine *e) {
    if (!e) return {CMSoundCheckIdle, 0, cm::SoundCheck::capacity};
    int pending = int(e->soundCheckCommand.load(std::memory_order_acquire) & 3);
    if (pending == 1) return {CMSoundCheckRecording, 0, cm::SoundCheck::capacity};
    if (pending == 2) return {CMSoundCheckIdle, 0, cm::SoundCheck::capacity};
    auto state = static_cast<CMSoundCheckState>(e->soundCheckState.load(std::memory_order_acquire));
    return {state, e->soundCheckSamples.load(), cm::SoundCheck::capacity};
}
void cm_engine_stop_playback(CMEngine *e) { if (e) e->preview.reset(); }
void cm_engine_set_playback_volume(CMEngine *e, float volume) { if (e && e->preview) e->preview->buffer.setVolume(volume); }
CMPlayback cm_engine_playback(CMEngine *e) {
    if (!e || !e->preview) return {};
    return {!e->preview->buffer.finished(), e->preview->buffer.position(), e->preview->buffer.total()};
}
int cm_engine_play_sound_check(CMEngine *e, int filtered, uint32_t device, float volume, char *error, size_t capacity) {
    if (!e) return 0;
    e->preview.reset();
    try {
        if (!e->running.load() || cm_engine_sound_check(e).state != CMSoundCheckReady)
            throw std::runtime_error("Record a sound check while processing before playing it.");
        if (cm_engine_calibration(e).state == CMCalibrationCollecting)
            throw std::runtime_error("Finish calibration before playing a sound check.");
        CMDevice output{};
        for (const auto &candidate : devices()) if (candidate.id == device) output = candidate;
        if (!output.hardware_output || output.blackhole_output)
            throw std::runtime_error("Choose headphones or another hardware output for sound-check playback.");
        if (output.sample_rate < 8000 || output.sample_rate > 192000)
            throw std::runtime_error("Unsupported playback sample rate. Use 8–192 kHz.");
        const float *audio = e->soundCheck->data(filtered != 0);
        if (!audio) throw std::runtime_error("The sound check is not ready.");
        e->mute.store(true, std::memory_order_relaxed);
        auto preview = std::make_unique<CMPreview>(audio, cm::SoundCheck::capacity, device, output.sample_rate, volume);
        preview->unit = makeUnit();
        UInt32 on = 1, off = 0;
        set(preview->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &off, sizeof(off), "Disable playback input");
        set(preview->unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &on, sizeof(on), "Enable sound-check output");
        set(preview->unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device, sizeof(device), "Select playback device");
        auto playbackFormat = format(output.sample_rate, std::min(2u, output.output_channels));
        set(preview->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &playbackFormat, sizeof(playbackFormat), "Set playback format");
        AURenderCallbackStruct render{CMPreview::render, preview.get()};
        set(preview->unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &render, sizeof(render), "Set playback callback");
        check(AudioUnitInitialize(preview->unit), "Initialize sound-check playback");
        check(AudioOutputUnitStart(preview->unit), "Start sound-check playback");
        e->preview = std::move(preview);
        if (error && capacity) error[0] = 0;
        return 1;
    } catch (const std::exception &failure) {
        if (error && capacity) std::snprintf(error, capacity, "%s", failure.what());
        return 0;
    } catch (...) {
        if (error && capacity) std::snprintf(error, capacity, "Unable to play the sound check.");
        return 0;
    }
}
CMStats cm_engine_stats(CMEngine *e) {
    if (!e) return {};
    return {e->inputDB.load(), e->outputDB.load(), e->speech.load(), e->captured.load(), e->rendered.load(),
            e->processed.load(), e->inputDropped.load(), e->outputDropped.load(), e->underruns.load(),
            e->outputRing.size(), e->callbackError.load(), e->inputPeakDB.load(), e->inputClipped.load(), e->levelGainDB.load()};
}
}
