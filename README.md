# ClearMic 0.2

A native Swift/SwiftUI macOS menu bar app for local microphone noise suppression.
The app routes a chosen hardware input channel through RNNoise and an adjustable
noise gate to BlackHole 2ch. Its optional **Use ClearMic as system microphone**
control keeps the Mac’s default input on BlackHole while processing. It changes
that default only after you opt in and start processing. It never changes default
outputs, records audio, uploads audio, or starts capturing automatically.

## Install and update with Homebrew

One-time setup on Apple Silicon:

```sh
brew tap aresayyoo/clearmic https://github.com/AreSayYoo/ClearMic.git
brew install --cask aresayyoo/clearmic/clearmic
```

Quit ClearMic before upgrading. For later published versions:

```sh
brew update
brew upgrade --cask aresayyoo/clearmic/clearmic
```

Open ClearMic from Applications after installing/upgrading. Ordinary upgrades
keep its settings. If an older manually copied ClearMic.app is already in
Applications, quit it and move that copy to Trash once before the first Homebrew
installation. Homebrew manages later replacements; do not use `--force` to
overwrite an unknown app. `--adopt` is also available when the existing bundle
is identical to the release being installed.

The same public repository serves as the tap via its explicit Git URL. Release
ZIPs have versioned URLs and pinned SHA-256 checksums. The cask does not install
drivers, open the app, or change audio settings. Install BlackHole 2ch separately
if needed. This is an Apple Silicon development build, locally ad-hoc signed
and not notarized; Homebrew does not provide Apple signing/notarization, and
macOS may ask for approval or renewed microphone access after an update.

To build from source instead, follow the steps below. Maintainer instructions
for publishing later Homebrew versions are in `RELEASING.md`.

## Build and open

Requires macOS 13+, Apple command line tools/Xcode, CMake and make. BlackHole 2ch
must be installed separately to route audio. RNNoise and its model are vendored;
there are no package managers, API keys, model downloads or network calls in the
build or app. Autoconf, Automake, GNU libtool and pkg-config are available on this
Mac but are not needed by this CMake build.

In Terminal, from this project folder:

```sh
./scripts/check-dependencies.sh
./scripts/build.sh
./scripts/run.sh
```

The build produces **ClearMic.zip**, containing the signed ClearMic.app. The run
script extracts it to a stable per-user temporary folder outside synced
Documents, verifies the signature, and opens it. For a permanent installation,
extract the ZIP and move ClearMic.app into your Applications folder yourself.
Quit ClearMic before rebuilding or replacing its running bundle. Click its
microphone icon in the macOS menu bar to open the controls. No Dock icon
is shown. Quit from the panel. The app is locally ad-hoc signed, not notarized;
this is a local development build. Rebuilds can require renewed microphone
approval because an ad-hoc signature changes when the executable changes.

The source project uses CMake for C/C++ and Apple's Swift compiler for the native
SwiftUI app. Edit `Sources/ClearMic/ClearMicApp.swift` in Xcode or another editor;
the build script is the supported build entry point. Builds use the current Mac’s
architecture (Apple Silicon on this machine), with macOS 13 as the deployment
target. No system-wide installation or startup item is created. Packaging uses
a ZIP because this workspace’s file provider adds Finder metadata to unarchived
app bundles, which invalidates strict signature verification. The signed bundle
inside the ZIP does not carry that metadata.

## First use

1. Connect the NT1/audio interface. Select it under **Input device** in ClearMic. If the
   interface has multiple channels, select the channel with the NT1 connected
   (usually Channel 1). ClearMic deliberately does not treat virtual/aggregate
   devices as hardware microphones.
2. Select **BlackHole 2ch** as the virtual output. It must be visible to Core
   Audio; an installed driver folder alone does not prove it is available.
3. Press **Start**, then allow ClearMic’s microphone request. Permission is only
   requested when starting. If denied, use **Microphone Privacy Settings**, enable
   ClearMic, and try again. Restart the app if macOS asks you to.
4. In the meeting/recording application’s own microphone selector, choose
   **BlackHole 2ch**. Leave its speakers/headphones on the normal playback device.
   ClearMic does not perform this selection for you.
5. Speak and confirm both meters move. Start the gate around **−45 dB**. Raising
   it toward −35 dB blocks more quiet sounds but can cut off soft speech. Turning
   off the gate leaves RNNoise enabled. The gate cannot reliably distinguish
   breathing from speech at the same level.
6. **Mute** zeros the signal at the output callback and drains buffered audio.
   **Bypass** crossfades to the delayed original signal and bypasses both RNNoise
   and the gate; mute still applies. **Stop** releases both audio units and clears
   the queues. Starting is always manual, including after reconnect or sleep.

ClearMic remembers the selected input UID and channel, gate threshold and
gate-enabled setting. It does not remember Start or Bypass. Input selection is
explicit: connecting APM/AirPods or another device cannot replace your chosen
mic. A disconnected input stays selected and is shown as unavailable; Start is
disabled until it returns or you choose another device. A reconnect with a new
Core Audio device ID is matched by its stable UID.

## Keep the Mac’s microphone on ClearMic

ClearMic’s physical **Input device** and the Mac’s **default microphone** are
separate settings. Use your NT1/interface as ClearMic’s source, and BlackHole as
the destination for apps to receive the processed signal.

Enable **Use ClearMic as system microphone**, then press **Start**. This explicitly
authorizes ClearMic to make BlackHole 2ch the Mac’s default input while it is
processing. It checks once per second and requests BlackHole again if connecting
APM/AirPods or another app changes that default. The displayed **Mac microphone**
is read from the system, so it may briefly show another device before a change
takes effect. Routing changes are not instantaneous and are not a guarantee that
every application follows the new default. Apps with a fixed microphone choice
must still select BlackHole in their own settings.

This option starts off and remembers an explicit choice for later launches.
Opening ClearMic alone does not change the system input, even with the option
remembered; processing must be started manually. Turning the option off, Stop,
or normal Quit requests restoration of the input used before the option was
enabled. Restoration is verified on a subsequent read. If a different input has
already been chosen outside ClearMic, it is preserved. If restoration fails or
the previous device is unavailable, the app keeps the recovery information and
offers **Retry restoring previous microphone**; you can also choose an input in
System Settings → Sound → Input. Normal Quit waits briefly for restoration and
stays open with an explanation if it cannot finish. Repeated conflicting default
changes are bounded rather than fought indefinitely.

Force Quit, a crash, shutdown, or sudden device loss may leave BlackHole selected.
Choose an available microphone manually in Sound settings in that case. Default
speaker/system-output selections are never changed by this feature.

## Audio architecture

```text
Chosen interface + channel (device-native sample rate)
  → AUHAL capture callback
  → bounded SPSC input ring
  → processing worker: windowed-sinc conversion to 48 kHz mono
  → RNNoise: exactly 480 float samples per 10 ms frame
  → noise gate: RMS threshold, 5 dB hysteresis, 150 ms hold,
                5 ms attack, 100 ms release
  → windowed-sinc conversion to BlackHole’s existing sample rate
  → bounded SPSC output ring, clock-drift recovery
  → AUHAL output callback: mute + dual-mono duplication
  → BlackHole 2ch → meeting app
```

Devices retain their existing rates and buffer sizes. Rates from 8–192 kHz are
accepted; both devices at 48 kHz are recommended. ClearMic does not write device
sample rates, gain, buffer size, or system defaults. If you choose to change a
rate manually in Audio MIDI Setup, stop ClearMic first and refresh afterward.

The C++ callback boundary has no Swift, ARC, heap allocation, mutex, logging,
file/network I/O or model inference. Its buffers are allocated before Start;
atomics used by the callbacks are required to be lock-free at compile time.
RNNoise and sample-rate conversion run on a dedicated worker. This is a regular
worker thread with a 1 ms idle sleep, not a guaranteed real-time scheduled
thread; CPU pressure can still cause dropouts.

Both SPSC rings have a fixed capacity of 16,384 mono samples. Full rings drop new
samples without overwriting unread samples. The output starts/restarts after
building a 30 ms reservoir and zero-fills underruns. Adaptive resampling corrects
independent clocks within ±0.5%. Queue/dropped/underrun telemetry is displayed;
the queue value is not an end-to-end latency measurement. An overloaded worker
can produce audible drops; Stop/Start clears a backlog. The 32-tap sinc converter
is a voice-oriented MVP implementation; extreme rate ratios deserve additional
listening tests.

RNNoise receives PCM values scaled to approximately ±32768, with normalized
float conversion at its boundaries. Its 10 ms overlap delay is matched on the
dry bypass path. A soft gate envelope and bypass crossfade avoid abrupt filter
switches. Samples are clamped to ±1 and nonfinite values become zero.

The UI polls meter/counter atomics every 100 ms and re-enumerates devices every
2 seconds. Disconnect, sample-rate change, callback error, or a stream stalled
for 3 seconds stops the engine and shows a recovery message. Reconnection never
starts recording automatically. There is no automatic relaunch after sleep.

Budget roughly **40–80 ms plus device/application buffering** as an initial
latency estimate, not a measured result. RNNoise, framing and the 30 ms output
reservoir contribute to this. Physical loopback measurement is still required.

## Tests and diagnostics

```sh
ctest --test-dir build --output-on-failure
./build/clearmic-probe
```

The probe only enumerates devices and reads current default IDs. It never opens
a microphone or changes a route. Test binaries use synthetic samples and do not
request microphone access. Tests cover concurrent SPSC ordering and overflow,
resampling rate/amplitude/phase and alias rejection, gate envelopes, RNNoise
silence/noise/amplitude handling, bypass, independent clock recovery, invalid
routes and repeated stop, actual output callbacks, immediate mute, stereo
duplication, underrun zero-fill/re-prime, and the actual processing worker with
irregular input blocks at multiple rates. The Swift device-routing suite uses a
fake backend to test explicit input selection, APM connection, missing/reconnected
devices, opt-in enforcement, no writes while opted out, restoration, asynchronous
property updates, external choices, unavailable devices and bounded failures.
These tests never modify the Mac’s real default input.

Optional memory/undefined-behavior checks on a normal local developer session:

```sh
cmake -S . -B build-sanitize -DCMAKE_BUILD_TYPE=Debug -DCLEARMIC_SANITIZE=ON
cmake --build build-sanitize --parallel
ctest --test-dir build-sanitize --output-on-failure
```

See `VERIFICATION.md` for observed build/test results and limitations. The
vendored RNNoise baseline emits two existing compiler warnings about intentional
null-pointer traps on invalid activation types. The bundled model uses valid
activation types; the vendor source has been preserved unchanged.

## Physical microphone acceptance test — still required

With headphones and a local recorder that can choose BlackHole 2ch:

1. Record speech, quiet speech, sentence endings, breathing, keyboard clicks and
   steady fan noise. Compare **Bypass** versus processing at the same interface
   gain. Check whether raising the gate clips syllables.
2. Verify BlackHole’s left and right channels both contain the microphone. Speak
   while muted: its output meter and the recorder should show silence. Unmute
   and confirm that old speech does not play back. Stop/Start several times.
3. Run for 20–30 minutes and watch the queue/dropout counters. Try the actual
   interface’s supported sample rates, device reconnect and Mac sleep/wake.
   Confirm the engine stops with an explanation and restarts only on request.
4. Check permission denial/recovery in a fresh local build. Measure actual
   input-to-recorder latency with a loopback or clap test; synthetic benchmark
   speed is not capture-to-output latency.
5. With **Use ClearMic as system microphone** off, check that all system defaults
   stay unchanged. Choose your NT1/interface, then connect APM/AirPods: ClearMic’s
   input must stay pinned. Disconnect the interface and confirm no fallback is
   chosen and Start is disabled.
6. Separately opt into **Use ClearMic as system microphone**, Start, and verify
   that System Settings → Sound → Input shows BlackHole. Connect APM/AirPods and
   confirm BlackHole is requested again within the next poll. Stop or turn off
   the option and verify restoration of the prior input. Test a missing prior
   device and the retry action. Default output/system-output must stay unchanged.

## Jump Desktop acceptance test — still required

The Jump audio drivers are installed on this Mac, but no connected remote session
was available for testing. We have not established which side of the connection
runs the meeting app or which local input selector the installed Jump version
offers; compatibility is not yet verified.

First establish that a local recorder can hear BlackHole. If the meeting runs
locally, select BlackHole directly in that meeting app and verify the far end.
If the meeting runs on the remote computer, inspect Jump’s local microphone
forwarding controls and select BlackHole there **if an explicit selector exists**;
then choose the forwarded microphone in the remote meeting app. Compare mute,
Bypass and processing from the far end, and check reconnect and latency.

If Jump only forwards the Mac’s default input and has no explicit device
selector, the optional **Use ClearMic as system microphone** control is the
opt-in path for forwarding BlackHole. Test from the remote end after enabling
it and starting ClearMic. No real default-device change was made during this
development session; the new behavior still needs hardware/Jump verification.

## Scope

This is an MVP for evaluating the pipeline with your hardware. RNNoise is not
guaranteed to remove breaths, competing voices or every keyboard transient.
There is no echo cancellation, automatic gain control, compressor, global
hotkey, auto-start, virtual driver of our own, or cloud processing. Disable extra
noise filtering in the receiving application during comparisons if its controls
allow it, so you can hear ClearMic’s contribution.

RNNoise v0.1 and its model are pinned to commit
`cdf196b1e9de2f8ff1003328ebf9a4316477429d` for an offline, reproducible baseline.
See `THIRD_PARTY_NOTICES.md` and the retained upstream license.
