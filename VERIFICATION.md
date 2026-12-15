# ClearMic 0.4 verification

## Verified in this development session

- Xcode selected at `/Applications/Xcode.app/Contents/Developer`; Swift 6.2,
  AppleClang 17, Apple Silicon, macOS 26.7.3.
- CMake 4.5.1, Autoconf 2.73, Automake 1.20, GNU libtool 2.6.2 and pkg-config
  3.0.11 present. The build uses CMake, make and Apple’s compilers directly.
- BlackHole2ch.driver, JumpAudio.driver and JumpAudioMic.driver installed under
  `/Library/Audio/Plug-Ins/HAL`. Installation was checked read-only.
- Swift/SwiftUI app compiled for arm64 with macOS 13 deployment target.
- C/C++ core, probe and Swift app compiled; five test suites passed (core,
  callback/worker integration, microphone tuning, voice tools and Swift device/
  routing/shortcut checks).
  The DSP passed 10-minute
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
- Swift device/routing/shortcut checks passed. Selection tests cover APM arrival, transient
  empty lists, disconnect, saved state on relaunch, reconnect with a new numeric
  ID, name changes and input channel preservation.
- Swift system-routing tests inject mock devices: no writes on creation, reads
  or ordinary Stop; explicit opt-in selects only BlackHole; APM/default changes
  are corrected while opted in; the previous input snapshot survives repeated
  enable; Stop requests and confirms restoration. Async enable/restore, immediate
  opt-out before an enable completes, external choices, failed writes, missing
  devices and bounded recovery are also exercised.
- Source audit: the only system-default writer is the Swift control-thread
  backend’s default-input setter, reached through the opt-in routing controller.
  There are no default-output/system-output writes. Real device changes are not
  exercised by tests; they use the mock backend. No system defaults were changed
  on the actual Mac during development.
- New tuning checks verify pre-clamp RMS/peak/full-scale measurement, invalid
  samples, the high-pass response at 20/80/1000 Hz, DC rejection, smooth toggling,
  dry Bypass and the pre-gate analysis point. Calibration tests cover the five
  second window, settling interval, 6dB margin, threshold bounds, speech/clipping/
  loud/unstable/invalid/interrupted rejection, cancellation and restart.
- An actual processing worker consumes five seconds of synthetic silence and
  publishes the calibration suggestion. Integration checks verify that Begin
  and Cancel are visible before another audio frame, duplicate Begin is rejected,
  a new Begin can supersede Cancel, the gate does not change automatically,
  completion preserves mute, and Stop clears the calibration.
- Voice-tool checks verify bounded boost for soft detected speech, attenuation
  of loud speech, no requested boost for quiet non-speech, disabled behavior,
  invalid input recovery, the peak ceiling and original-signal Bypass.
- All 39 voice-tool and 57 Swift device/routing/shortcut checks passed.
- Comparison storage tests verify aligned original/filtered data, explicit
  recording, a fixed ten-second capacity, no incomplete/partial clip exposure,
  discard/reset and dropout rejection. An actual worker records synthetic input
  while muted, completes the comparison and clears it on Stop. API guards reject
  overlap with calibration and missing playback devices; the source restricts
  playback to hardware outputs and excludes virtual routes.
- Prepared playback is tested at 44.1/48/96 kHz for duration, its own volume,
  fades, bounded samples and zero-fill after completion. The actual preview
  callback is exercised with stereo buffers and no hardware audio unit.
- Shortcut tests use a fake backend: no registration before opt-in, single
  registration, action delivery, cleanup, conflict failure and stale callbacks
  after disable/re-enable. A press/release latch rejects held-key repetition.
  Real Carbon hotkey delivery/registration is not exercised during development.

## Unverified or blocked here

- Core Audio enumeration returned zero devices in this agent execution context.
  Reading all three default-device IDs returned zero. This does not establish
  whether the physical Mac has a connected interface or a working BlackHole
  device in its normal interactive login session.
- Earlier desktop inspection/launch attempts timed out, including an attempt
  using a separately extracted, signature-verified 0.1 app. Desktop access has
  not been established for 0.4; its visible UI and a successful interactive
  launch remain unverified. We do not claim a GUI smoke-test pass or that
  ClearMic is currently running.
- Microphone allow/deny prompts, actual AUHAL initialization/start on the user’s
  devices, input channel selection, audible output, CPU under everyday load,
  prolonged physical clock stability and physical latency remain unverified.
- The new 80 Hz filter needs an NT1 listening comparison. Clipping warnings and
  room-noise suggestions have only been verified with synthetic signals and
  deterministic measurements; actual gain levels, room noises, voices and
  microphone placement still need local acceptance testing.
- Actual headphone/speaker playback on selected hardware, Bluetooth/device-loss
  behavior, voice-leveling quality, comparison listening and global mute delivery
  in other applications remain unverified. Tests do not open a physical mic,
  start a physical playback unit, change system volume or register global keys.
- The earlier 0.1 memory/undefined-behavior sanitizer builds compiled, but both
  instrumented C/C++ suites timed out here (with `/bin/ps: Operation not
  permitted` diagnostics). A separate instrumented run also stalled and was
  interrupted. Sanitizer checks are **not** recorded as passing. Repeat the
  README’s optional checks from a normal local developer session.
- No live Jump Desktop session was available. End-to-end microphone forwarding,
  the installed version’s input selector and remote meeting compatibility are
  unverified. The new opt-in system-microphone control provides a default-input
  route if Jump lacks a selector, but actual system/default restoration and APM
  connection behavior have only been tested with mock devices. The checkbox has
  not been enabled on the physical Mac during development.

The README includes the physical microphone and Jump Desktop acceptance tests.

## Homebrew distribution

- Published `v0.4.0` and updated the cask to its signed archive, SHA-256
  `0baa4d328b78838cd7f606ac9d0f82c822bfccdbd67f60e0a70c086ba5ee4398`.
  Its unauthenticated public download matches the cask and GitHub asset digest;
  version/bundle identity, updated sound-check privacy description and strict
  code signature verification passed.
- The cask structure was previously parsed with Homebrew 7.0.21’s own loader.
  Version/checksum updates use Ruby syntax and the maintainer script’s
  archive/version/architecture/checksum checks.
- Downloaded the public release URL without authentication and verified its
  SHA-256 against the cask, bundle identifier/version and strict code signature.
  GitHub reports the same asset digest. The cask supports Apple Silicon only.
- A full Homebrew install/upgrade was not performed. The existing app in
  Applications was left in place; no audio devices/defaults or login items were
  changed. First-time migration and interactive macOS trust/microphone prompts
  remain to be checked locally. The app is not Developer ID signed/notarized.
