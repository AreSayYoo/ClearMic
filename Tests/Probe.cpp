#include "ClearMic.h"
#include <CoreAudio/CoreAudio.h>
#include <cstdio>
#include <vector>

static UInt32 readDefault(AudioObjectPropertySelector selector) {
    AudioObjectPropertyAddress address{selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 result = 0, size = sizeof(result);
    auto status = AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, 0, nullptr, &size, &result);
    std::printf("Default selector %u: device %u (status %d)\n", selector, result, status);
    return result;
}
int main() {
    std::vector<CMDevice> devices(256);
    int count = cm_devices(devices.data(), int(devices.size()));
    std::printf("Core Audio sees %d devices. Enumeration only; no capture or routing changes.\n", count);
    for (int i = 0; i < count && i < int(devices.size()); ++i) {
        auto &d = devices[i];
        std::printf("%u | %s | uid=%s | in=%u out=%u rate=%.0f | hardware=%d BlackHole=%d\n",
                    d.id, d.name, d.uid, d.input_channels, d.output_channels, d.sample_rate,
                    d.hardware_input, d.blackhole_output);
    }
    readDefault(kAudioHardwarePropertyDefaultInputDevice);
    readDefault(kAudioHardwarePropertyDefaultOutputDevice);
    readDefault(kAudioHardwarePropertyDefaultSystemOutputDevice);
    return count < 0 ? 1 : 0;
}
