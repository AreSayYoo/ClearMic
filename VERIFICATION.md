# ClearMic verification — December 13, 2026

## Verified in this development session

- Xcode selected at `/Applications/Xcode.app/Contents/Developer`; Swift 6.2,
  AppleClang 17, Apple Silicon, macOS 26.7.3.
- CMake 4.5.1, Autoconf 2.73, Automake 1.20, GNU libtool 2.6.2 and pkg-config
  3.0.11 present. The build uses CMake, make and Apple’s compilers directly.
- BlackHole2ch.driver, JumpAudio.driver and JumpAudioMic.driver installed under
  `/Library/Audio/Plug-Ins/HAL`. Installation was checked read-only.
- Swift/SwiftUI app compiled for arm64 with macOS 13 deployment target.
- C/C++ core and probe compiled; two release test suites passed (core and actual
  callback/worker integration). The final DSP revision also passed 10-minute
  simulated clock-drift cases at ±500 and ±1000 ppm across several rates.
- Concurrent SPSC FIFO ordering/overflow/wrap, sinc rate/phase/amplitude and
  downsampling alias suppression, gate hold/release, RNNoise silence/noise and
  PCM scaling, bypass, nonfinite input, invalid routes and repeated Stop tested.
- Actual output callback tested directly with synthetic buffers: startup
  silence, both stereo channels, output metering, immediate mute of queued audio,
  continued drain while muted, underrun zero-fill and re-prime request.
- Actual worker exercised with irregular blocks at 48→48, 44.1→48 and
  96→44.1 kHz, including worker join/queue clearing on Stop.
- Representative release RNNoise-only benchmark: 10 seconds of synthetic input
  processed in about 80 ms, with stationary noise RMS reduced by 15.8 dB.
  This excludes device I/O and is not a listening or end-to-end latency result.
- Info.plist validated. RNNoise statically linked; remaining dynamic dependencies
  are macOS/Swift system libraries. The app has no runtime network dependency.
- Packaged `ClearMic.zip` extracted into a separate temporary directory and
  passed `codesign --verify --strict`. Identifier `com.local.clearmic`, local
  ad-hoc signature, sealed resources and bound microphone usage description.
- Source audit: no `AudioObjectSetPropertyData` call or default-device property
  write. Device properties are read; routing changes are confined to this app’s
  explicitly selected AudioUnit instances. No system audio defaults were changed.

## Unverified or blocked here

- Core Audio enumeration returned zero devices in this agent execution context.
  Reading all three default-device IDs returned zero. This does not establish
  whether the physical Mac has a connected interface or a working BlackHole
  device in its normal interactive login session.
- Desktop inspection/launch attempts timed out, including an attempt using a
  separately extracted, signature-verified app. Visible UI operation and a
  successful interactive launch could not be observed. We do not claim a GUI
  smoke-test pass or that ClearMic is currently running.
- Microphone allow/deny prompts, actual AUHAL initialization/start on the user’s
  devices, input channel selection, audible output, CPU under everyday load,
  prolonged physical clock stability and physical latency remain unverified.
- Memory/undefined-behavior sanitizer builds compiled, but both instrumented
  test suites timed out in this environment (with `/bin/ps: Operation not
  permitted` diagnostics). A separate instrumented run also stalled and was
  interrupted. Sanitizer checks are **not** recorded as passing. Repeat the
  README’s optional checks from a normal local developer session.
- No live Jump Desktop session was available. End-to-end microphone forwarding,
  the installed version’s input selector and remote meeting compatibility are
  unverified. Jump may require a default-input change if it lacks a selector;
  that change was not performed and needs separate user consent.

The README includes the physical microphone and Jump Desktop acceptance tests.
