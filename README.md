# ClearMic 0.4

A native Swift/SwiftUI macOS menu bar app for local microphone noise suppression.
The app routes a chosen hardware input channel through RNNoise and an adjustable
noise gate to BlackHole 2ch. Its optional **Use ClearMic as system microphone**
control keeps the Mac’s default input on BlackHole while processing. It changes
that default only after you opt in and start processing. It never changes default
outputs, uploads audio, or starts capturing automatically. A sound check records
ten seconds only when you click Record and keeps that comparison only in memory
until discarded, stopped or quit.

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
   **Bypass all filters** crossfades to the delayed original signal and bypasses
   the high-pass filter, RNNoise, gate and voice leveling; mute still applies. **Stop** releases
   both audio units and clears the queues. Starting is always manual, including
   after reconnect or sleep.

ClearMic remembers the selected input UID and channel, gate threshold,
gate-enabled setting, high-pass/leveling preferences, playback device and global
mute shortcut preference. It does not remember Start, Bypass, playback volume or
sound-check recordings. Input selection is explicit: connecting APM/AirPods or another device cannot replace your chosen
mic. A disconnected input stays selected and is shown as unavailable; Start is
disabled until it returns or you choose another device. A reconnect with a new
Core Audio device ID is matched by its stable UID.

## Hear and control your microphone

Start, Stop and Mute stay visible above the scrolling settings panel.

**Voice volume leveling** is optional and off initially. It gently boosts detected
speech or reduces loud speech, aiming around −20 dBFS RMS within a +9/−12 dB gain
range. Quiet non-speech cannot request an upward gain adjustment. Gain changes
smoothly, and a −1 dBFS limiter controls high peaks while enabled. This happens
after the gate, so room calibration still measures the noise before any leveling.
The voice-gain readout shows its current adjustment. Compare it with your natural
voice; voice detection and gain behavior still need listening tests on your mic.
Leveling cannot repair distortion caused by excessive interface gain. Bypass
skips both leveling and its limiter.

**Global mute shortcut · ⌃⌥⌘M** is optional and off initially. Enable it to toggle
ClearMic’s virtual-microphone mute with Control–Option–Command–M while another
app is active. The menu bar icon shows the mute state. Holding the key fires once
until release; conflicts reported by macOS leave the shortcut disabled with an
explanation. The app registers this specific hotkey rather than monitoring or
recording general keystrokes. During calibration or sound-check recording it
keeps output muted. During sample playback it stops playback and keeps the
meeting mic muted; a later deliberate press can unmute it.
The shortcut controls ClearMic’s output. Confirm your meeting app uses BlackHole
for that mute to apply; applications capturing another mic have their own controls.

**Sound check** compares your original and processed voice:

1. Start processing, turn off Bypass, and choose the filters you want to compare.
2. Click **Record 10-second test** and speak normally. This explicitly records
   the next ten seconds of processed audio frames. ClearMic mutes the meeting
   microphone first and leaves it muted after recording. It retains aligned
   original and filtered mono samples in memory; no file is saved or uploaded.
3. Choose a physical **Playback device**—headphones are recommended. No playback
   device is chosen automatically. Set its app-only playback volume (initially
   40%), then use **Play Original** and **Play Filtered** at the same volume.
4. Use **Stop playback** or **Discard** when finished. Unmute the meeting mic
   manually when ready. Stop or Quit also clears the stored comparison.

Playback goes to a separate audio unit pinned to the selected hardware device.
Virtual/aggregate outputs, including BlackHole and Jump virtual audio, cannot be
chosen for playback. The Mac’s default output and system volume are unchanged.
Playback stops if the selected output disconnects, changes rate or stalls.
The meeting mic stays muted during playback, including when pressing its global
mute key; that key stops playback instead of unexpectedly unmuting the mic.

The comparison contains ClearMic’s processing before its final mute, not any
additional filtering/compression performed by a meeting app or the remote end.
Filters are held while recording. Changing a filter afterward discards the old
comparison so it cannot be mistaken for the new settings. Input dropouts reject
the recording rather than exposing a partial clip. Calibration and sound-check
recording/playback cannot run over each other. A clip stays only in memory while
processing is active; Discard hides it immediately and queues clearing on the
worker, and Stop joins the worker and clears the buffers.

## Tune the NT1 signal

**Low rumble filter · 80 Hz high-pass** is optional and off initially. It reduces
low-frequency rumble and vibration before RNNoise. The second-order Butterworth
filter has an 80 Hz cutoff and fades in/out over about 5 ms. Toggle it while
speaking to compare your voice with and without the low-frequency reduction.
Bypass skips this filter along with RNNoise and the gate. Changing the filter
discards any earlier room-calibration suggestion so it cannot be applied to a
different processing setup.

**Input peak/clipping warnings** inspect the captured signal before any filter
or software clamp. Peaks at or above −1 dBFS, or newly detected samples at
approximately full scale, hold a warning for three seconds. The orange indicator
remembers full-scale hits since the most recent Start. Lower the audio interface’s
physical gain when the signal is too hot. This measures digital headroom; it
does not prove or repair analog distortion that occurred before capture.

**Calibrate room noise** suggests a gate threshold:

1. Select your input/channel, press Start, turn off Bypass, and choose the
   high-pass setting you intend to use.
2. Click **Calibrate room noise**, then stay quiet for five seconds. Calibration
   mutes the output and leaves it muted afterward. It collects only a bounded
   histogram of sound levels; no audio recording is saved.
3. ClearMic measures the filtered/denoised signal **before** the gate. It skips
   the first half-second while RNNoise settles, then suggests a threshold 6 dB
   above the 90th-percentile noise level, within the gate’s supported range.
4. Review the result and click **Apply suggested … dB gate** to enable/set the
   gate. Measuring alone never changes its threshold. Unmute manually and check
   quiet speech and word endings; adjust the suggestion if needed.

Obvious speech activity, full-scale input, large noise changes, a very loud room,
or dropped/invalid input reject the measurement and show guidance to retry.
Cancel and Stop discard the calibration. The mute control, Bypass and high-pass
setting are held during collection; Stop and Cancel remain available. Recalibrate
after changing your interface gain, microphone position, room or filter setting.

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
  → optional 80 Hz high-pass filter
  → RNNoise: exactly 480 float samples per 10 ms frame
  → pre-gate level statistics for explicit room-noise calibration
  → noise gate: RMS threshold, 5 dB hysteresis, 150 ms hold,
                5 ms attack, 100 ms release
  → optional speech-aware voice leveling and peak limiting
  → optional explicit sound-check capture (aligned raw + filtered, pre-mute)
  → windowed-sinc conversion to BlackHole’s existing sample rate
  → bounded SPSC output ring, clock-drift recovery
  → AUHAL output callback: mute + dual-mono duplication
  → BlackHole 2ch → meeting app
```

Devices retain their existing rates and buffer sizes. Rates from 8–192 kHz are
accepted; both devices at 48 kHz are recommended. The audio engine does not write
device sample rates, gain or buffer size. The separate system-microphone control
changes only the default input, and only after opt-in. If you choose to change
a rate manually in Audio MIDI Setup, stop ClearMic first and refresh afterward.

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
The microphone-tuning suite tests input peaks and full-scale detection before
clamping, filter frequency response/DC rejection, smooth toggling, dry Bypass,
calibration statistics and rejection cases. Worker integration tests verify
calibration completion, immediate command visibility, cancellation/restart,
explicit gate application and preservation of mute.
Voice-tool checks cover bounded speech gain, quiet non-speech, peak limiting,
disabled/Bypass behavior, comparison alignment/capacity/discard, playback rate
conversion, fades, volume and silence after completion. Actual worker and preview
callbacks are tested with synthetic samples. Swift tests inject a fake shortcut
backend for opt-in, conflicts, cleanup and stale events; a press/release latch
test prevents held-key repetition. Tests do not register a real global hotkey.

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
7. Compare the 80 Hz filter with your normal voice, low rumble and desk vibration.
   Carefully check normal loud speech for peak warnings at your current gain;
   reduce gain rather than intentionally overloading the mic/interface. Calibrate
   a quiet room, apply the suggestion, unmute and check soft speech. Repeat with
   deliberate speech during calibration to check rejection guidance. Confirm
   Stop/Cancel never cause an unexpected unmute.
8. Enable voice leveling and compare quiet/loud speech using a sound check with
   headphones. Verify both samples are audible, playback stays on the chosen
   device, the meeting mic remains muted, and Discard/Stop clear the clip. Test
   playback device disconnect and rate changes without a default-output change.
9. Explicitly enable the global mute shortcut and test it from your meeting app
   and other normal applications. Hold/release it to confirm a single toggle per
   press. Check conflict reporting, disabling it, and pressing it during private
   recording/playback. Actual macOS event delivery remains a manual check.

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
There is no echo cancellation, automatic processing at login, advanced compressor
rack, virtual driver of our own, or cloud processing. Disable extra
noise filtering in the receiving application during comparisons if its controls
allow it, so you can hear ClearMic’s contribution.

RNNoise v0.1 and its model are pinned to commit
`cdf196b1e9de2f8ff1003328ebf9a4316477429d` for an offline, reproducible baseline.
See `THIRD_PARTY_NOTICES.md` and the retained upstream license.
