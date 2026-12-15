import SwiftUI
import AppKit
import AVFoundation
import Combine
import CClearMic

@MainActor
final class AppModel: ObservableObject {
    private let engine: OpaquePointer?
    private let systemMicrophone = SystemMicrophoneRouting()
    private let globalMuteShortcut = GlobalMuteShortcut()
    private var timer: AnyCancellable?
    private var terminationObserver: AnyCancellable?
    private var quitting = false
    private var ticks = 0
    private var activeInput: AudioDevice?
    private var activeOutput: AudioDevice?
    private var lastInputFrames: UInt64 = 0
    private var lastOutputFrames: UInt64 = 0
    private var lastInputAt = Date()
    private var lastOutputAt = Date()
    private var startGeneration = 0
    private var clippingWarningUntil = Date.distantPast
    private var lastClippedSamples: UInt64 = 0
    private var activePlaybackDevice: AudioDevice?
    private var lastPlaybackSamples: UInt32 = 0
    private var lastPlaybackAt = Date()
    @Published var devices: [AudioDevice] = []
    @Published private(set) var inputSelection = InputSelection() {
        didSet {
            UserDefaults.standard.set(inputSelection.uid, forKey: "inputUID")
            UserDefaults.standard.set(inputSelection.name, forKey: "inputName")
            UserDefaults.standard.set(inputSelection.channel, forKey: "inputChannel")
        }
    }
    @Published var outputUID = "" { didSet { UserDefaults.standard.set(outputUID, forKey: "outputUID") } }
    var inputUID: String {
        get { inputSelection.uid }
        set { inputSelection.choose(uid: newValue, from: inputs) }
    }
    var channel: Int {
        get { inputSelection.channel }
        set { inputSelection.channel = max(0, newValue) }
    }
    // Off until explicitly chosen. Remembering the choice does not change any
    // system setting on launch: routing starts only after the user presses Start.
    @Published var useSystemMicrophone = false {
        didSet {
            UserDefaults.standard.set(useSystemMicrophone, forKey: "useSystemMicrophone")
            if oldValue != useSystemMicrophone && running { applySystemMicrophonePreference() }
        }
    }
    @Published var systemInputName = "Checking…"
    @Published var needsSystemRestore = false
    @Published var running = false
    @Published var starting = false
    @Published var message = "Choose your microphone, then start."
    @Published var errorMessage: String?
    @Published var muted = false { didSet { pushControls() } }
    @Published var bypass = false { didSet { pushControls(); invalidateSoundCheck() } }
    @Published var gateEnabled = true { didSet { pushControls(); UserDefaults.standard.set(gateEnabled, forKey: "gateEnabled"); invalidateSoundCheck() } }
    @Published var threshold: Double = -45 { didSet { pushControls(); UserDefaults.standard.set(threshold, forKey: "threshold"); invalidateSoundCheck() } }
    @Published var highPassEnabled = false {
        didSet {
            pushControls()
            UserDefaults.standard.set(highPassEnabled, forKey: "highPassEnabled")
            invalidateSoundCheck()
            if oldValue != highPassEnabled && running {
                cancelCalibration()
                calibrationNote = "Filter changed. Calibrate again for the new setting."
            }
        }
    }
    @Published var levelingEnabled = false {
        didSet { pushControls(); UserDefaults.standard.set(levelingEnabled, forKey: "levelingEnabled"); invalidateSoundCheck() }
    }
    @Published var levelGainDB: Float = 0
    @Published var muteShortcutEnabled = false {
        didSet {
            UserDefaults.standard.set(muteShortcutEnabled, forKey: "muteShortcutEnabled")
            if oldValue != muteShortcutEnabled { configureMuteShortcut() }
        }
    }
    @Published var shortcutError: String?
    @Published var soundCheck = CMSoundCheck()
    @Published var soundCheckNote: String?
    @Published var playbackPlaying = false
    @Published var playbackUID = "" {
        didSet {
            if oldValue != playbackUID { stopSoundPlayback() }
            UserDefaults.standard.set(playbackUID, forKey: "playbackUID")
        }
    }
    @Published var playbackVolume: Double = 0.4 {
        didSet { cm_engine_set_playback_volume(engine, Float(playbackVolume)) }
    }
    @Published var inputPeakDB: Float = -100
    @Published var showClippingWarning = false
    @Published var inputClippedSamples: UInt64 = 0
    @Published var calibration = CMCalibration()
    @Published var calibrationNote: String?
    @Published var inputDB: Float = -100
    @Published var outputDB: Float = -100
    @Published var dropped: UInt64 = 0
    @Published var underruns: UInt64 = 0
    @Published var queuedMS = 0.0
    var inputs: [AudioDevice] { devices.filter(\.isHardware) }
    var outputs: [AudioDevice] { devices.filter(\.isBlackHole) }
    var selectedInput: AudioDevice? { inputSelection.device(in: inputs) }
    var selectedOutput: AudioDevice? { outputs.first { $0.uid == outputUID } }
    var playbackDevices: [AudioDevice] { devices.filter(\.isHardwareOutput) }
    var selectedPlayback: AudioDevice? { playbackDevices.first { $0.uid == playbackUID } }
    var canStart: Bool { engine != nil && selectedInput != nil && selectedOutput != nil && !starting && !needsSystemRestore }
    var isCalibrating: Bool { calibration.state == CMCalibrationCollecting }
    var isSoundRecording: Bool { soundCheck.state == CMSoundCheckRecording }
    var privateTestActive: Bool { isCalibrating || isSoundRecording || playbackPlaying }
    var soundCheckStatus: String {
        if let soundCheckNote { return soundCheckNote }
        switch soundCheck.state {
        case CMSoundCheckRecording: return "Speak normally for ten seconds. ClearMic output stays muted."
        case CMSoundCheckReady:
            return "Sample ready. Choose headphones, then compare Original and Filtered. " +
                (muted ? "ClearMic output is muted." : "Playback will mute ClearMic output.")
        case CMSoundCheckInterrupted: return "Recording was interrupted. Check the audio device and record again."
        default: return "Record a ten-second local comparison. Kept only in memory until Discard, Stop or Quit."
        }
    }
    var calibrationStatus: String {
        if let calibrationNote { return calibrationNote }
        switch calibration.state {
        case CMCalibrationCollecting: return "Stay quiet for five seconds. Output will remain muted afterward."
        case CMCalibrationReady:
            return "Filtered room noise: about \(Int(calibration.noise_db)) dBFS. Review the suggested threshold, then test soft speech."
        case CMCalibrationSpeech: return "Speech was detected. Stay quiet and try calibration again."
        case CMCalibrationClipping: return "Input reached full scale. Lower your interface gain and try again."
        case CMCalibrationUnstable: return "Room noise changed too much. Keep the room quiet and try again."
        case CMCalibrationTooLoud: return "Room noise is too loud for a useful gate suggestion. Reduce the noise or gain and retry."
        case CMCalibrationInterrupted: return "Audio was interrupted. Check the device and retry calibration."
        default: return "Mute and measure five seconds of room noise to suggest a gate threshold. No recording is saved."
        }
    }

    init() {
        engine = cm_engine_create()
        inputSelection = InputSelection(uid: UserDefaults.standard.string(forKey: "inputUID") ?? "",
                                        name: UserDefaults.standard.string(forKey: "inputName") ?? "",
                                        channel: UserDefaults.standard.integer(forKey: "inputChannel"))
        outputUID = UserDefaults.standard.string(forKey: "outputUID") ?? ""
        useSystemMicrophone = UserDefaults.standard.bool(forKey: "useSystemMicrophone")
        highPassEnabled = UserDefaults.standard.bool(forKey: "highPassEnabled")
        levelingEnabled = UserDefaults.standard.bool(forKey: "levelingEnabled")
        muteShortcutEnabled = UserDefaults.standard.bool(forKey: "muteShortcutEnabled")
        playbackUID = UserDefaults.standard.string(forKey: "playbackUID") ?? ""
        if UserDefaults.standard.object(forKey: "threshold") != nil {
            threshold = min(-10, max(-80, UserDefaults.standard.double(forKey: "threshold")))
        }
        if UserDefaults.standard.object(forKey: "gateEnabled") != nil {
            gateEnabled = UserDefaults.standard.bool(forKey: "gateEnabled")
        }
        refreshDevices()
        updateSystemInputStatus()
        pushControls()
        configureMuteShortcut()
        if engine == nil { errorMessage = "ClearMic could not allocate its audio buffers." }
        timer = Timer.publish(every: 0.1, on: .main, in: .common).autoconnect().sink { [weak self] _ in
            self?.poll()
        }
        terminationObserver = NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)
            .sink { [weak self] _ in self?.stop() }
    }
    deinit {
        timer?.cancel()
        terminationObserver?.cancel()
        globalMuteShortcut.disable()
        try? systemMicrophone.disable()
        cm_engine_destroy(engine)
    }
    func refreshDevices() {
        // Capacity is intentionally bounded. Device enumeration never runs in a
        // real-time callback, and the list is revalidated by the core on Start.
        var raw = [CMDevice](repeating: CMDevice(), count: 256)
        let count = raw.withUnsafeMutableBufferPointer { cm_devices($0.baseAddress, Int32($0.count)) }
        if count < 0 { errorMessage = "Could not read the Mac’s audio device list."; return }
        let found = raw.prefix(min(Int(count), raw.count)).map { value -> AudioDevice in
            var d = value
            let name = withUnsafePointer(to: &d.name) { p in
                p.withMemoryRebound(to: CChar.self, capacity: 256) { String(cString: $0) }
            }
            let uid = withUnsafePointer(to: &d.uid) { p in
                p.withMemoryRebound(to: CChar.self, capacity: 256) { String(cString: $0) }
            }
            return AudioDevice(id: d.id, uid: uid, name: name, inputs: Int(d.input_channels),
                               outputs: Int(d.output_channels), rate: d.sample_rate,
                               isHardware: d.hardware_input != 0, isBlackHole: d.blackhole_output != 0,
                               isHardwareOutput: d.hardware_output != 0)
        }.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
        if found != devices { devices = found }
        if !running && !starting {
            inputSelection.refresh(from: inputs)
            if !outputs.contains(where: { $0.uid == outputUID }) { outputUID = outputs.first?.uid ?? "" }
        }
    }
    func pushControls() {
        cm_engine_set_controls(engine, muted ? 1 : 0, bypass ? 1 : 0, gateEnabled ? 1 : 0, Float(threshold))
        cm_engine_set_high_pass(engine, highPassEnabled ? 1 : 0)
        cm_engine_set_leveling(engine, levelingEnabled ? 1 : 0)
    }
    private func configureMuteShortcut() {
        if !muteShortcutEnabled { globalMuteShortcut.disable(); shortcutError = nil; return }
        do { try globalMuteShortcut.enable { [weak self] in self?.toggleMute() }; shortcutError = nil }
        catch {
            muteShortcutEnabled = false
            shortcutError = error.localizedDescription
        }
    }
    func toggleMute() {
        if privateTestActive {
            stopSoundPlayback()
            muted = true
        } else { muted.toggle() }
    }
    func beginSoundCheck() {
        guard running, !bypass, !isCalibrating, !isSoundRecording else { return }
        stopSoundPlayback()
        muted = true
        soundCheckNote = nil
        guard cm_engine_begin_sound_check(engine) != 0 else {
            soundCheckNote = "Finish calibration and turn off Bypass before recording a test."
            return
        }
        soundCheck = cm_engine_sound_check(engine)
    }
    func discardSoundCheck() {
        stopSoundPlayback()
        cm_engine_discard_sound_check(engine)
        soundCheck = CMSoundCheck()
        soundCheckNote = muted ? "Sample discarded. ClearMic output is still muted." : "Sample discarded."
    }
    private func invalidateSoundCheck() {
        guard soundCheck.state != CMSoundCheckIdle else { return }
        discardSoundCheck()
        soundCheckNote = "Filters changed. Record a new comparison with these settings."
    }
    func playSoundCheck(filtered: Bool) {
        guard running, !isCalibrating, soundCheck.state == CMSoundCheckReady, let device = selectedPlayback else { return }
        stopSoundPlayback()
        muted = true
        var error = [CChar](repeating: 0, count: 1024)
        let ok = cm_engine_play_sound_check(engine, filtered ? 1 : 0, device.id, Float(playbackVolume), &error, error.count)
        guard ok != 0 else { soundCheckNote = String(cString: error); return }
        activePlaybackDevice = device
        lastPlaybackSamples = 0; lastPlaybackAt = Date()
        playbackPlaying = true
        soundCheckNote = filtered ? "Playing the filtered sample. ClearMic output is muted." : "Playing the original sample. ClearMic output is muted."
    }
    func stopSoundPlayback() {
        cm_engine_stop_playback(engine)
        activePlaybackDevice = nil
        playbackPlaying = false
        soundCheckNote = nil
    }
    func beginCalibration() {
        guard running, !bypass, !isCalibrating, !isSoundRecording else { return }
        stopSoundPlayback()
        muted = true
        calibrationNote = nil
        guard cm_engine_begin_calibration(engine) != 0 else {
            calibrationNote = "Start processing and turn off Bypass before calibrating. Output is muted."
            return
        }
        calibration = cm_engine_calibration(engine)
    }
    func cancelCalibration() {
        cm_engine_cancel_calibration(engine)
        calibration = CMCalibration()
        calibrationNote = "Calibration cancelled. Output stays muted; unmute when ready."
    }
    func applyCalibration() {
        guard running, !bypass, !isSoundRecording, calibration.state == CMCalibrationReady else { return }
        threshold = Double(calibration.suggested_gate_db)
        gateEnabled = true
        calibrationNote = "Suggested gate applied. Unmute when ready and check soft speech."
    }
    func start() {
        guard canStart, !running else { return }
        errorMessage = nil
        starting = true
        startGeneration += 1
        let generation = startGeneration
        Task { [weak self] in
            guard let self else { return }
            let allowed: Bool
            switch AVCaptureDevice.authorizationStatus(for: .audio) {
            case .authorized: allowed = true
            case .notDetermined: allowed = await AVCaptureDevice.requestAccess(for: .audio)
            default: allowed = false
            }
            guard generation == self.startGeneration else { return }
            defer { self.starting = false }
            guard allowed else {
                self.errorMessage = "Microphone access is required. Enable ClearMic in System Settings → Privacy & Security → Microphone, then try again."
                return
            }
            guard let input = self.selectedInput, let output = self.selectedOutput else {
                self.errorMessage = "The selected audio device is unavailable. Refresh and select it again."
                return
            }
            self.pushControls()
            var error = [CChar](repeating: 0, count: 1024)
            let ok = cm_engine_start(self.engine, input.id, UInt32(self.channel), output.id, &error, error.count)
            guard ok != 0 else { self.errorMessage = String(cString: error); return }
            self.activeInput = input; self.activeOutput = output
            self.lastInputFrames = 0; self.lastOutputFrames = 0
            self.lastInputAt = Date(); self.lastOutputAt = Date()
            self.running = true
            self.lastClippedSamples = 0
            self.inputClippedSamples = 0
            self.clippingWarningUntil = .distantPast
            self.showClippingWarning = false
            self.calibrationNote = nil
            self.message = "Processing locally → \(output.name)"
            self.applySystemMicrophonePreference()
        }
    }
    func stop(reason: String? = nil) {
        startGeneration += 1
        starting = false
        var restoreError: String?
        do { try systemMicrophone.disable() }
        catch { restoreError = error.localizedDescription }
        cm_engine_stop(engine)
        activePlaybackDevice = nil; playbackPlaying = false
        soundCheck = CMSoundCheck(); soundCheckNote = nil
        running = false
        activeInput = nil; activeOutput = nil
        inputDB = -100; outputDB = -100; queuedMS = 0
        inputPeakDB = -100; showClippingWarning = false
        calibration = CMCalibration(); calibrationNote = nil
        message = "Stopped."
        if let reason { errorMessage = reason }
        if let restoreError {
            errorMessage = [reason, restoreError].compactMap { $0 }.joined(separator: " ")
        }
        updateSystemInputStatus()
    }
    private func applySystemMicrophonePreference() {
        do {
            if useSystemMicrophone, running, let output = activeOutput {
                try systemMicrophone.enable(blackHole: output)
            } else {
                try systemMicrophone.disable()
            }
            updateSystemInputStatus()
        } catch {
            stop(reason: error.localizedDescription)
            useSystemMicrophone = false
        }
    }
    private func updateSystemInputStatus() {
        systemInputName = (try? systemMicrophone.currentInput().name) ?? "Unavailable"
        needsSystemRestore = systemMicrophone.needsRestore
    }
    func restoreSystemInput() {
        do { try systemMicrophone.retryRestore(); errorMessage = nil }
        catch { errorMessage = error.localizedDescription }
        updateSystemInputStatus()
    }
    private func poll() {
        ticks += 1
        if ticks % 20 == 0 { refreshDevices() }
        if ticks % 10 == 0 {
            if systemMicrophone.needsRestore {
                do { try systemMicrophone.disable() }
                catch { errorMessage = error.localizedDescription }
            }
            updateSystemInputStatus()
        }
        guard running else { return }
        let stats = cm_engine_stats(engine)
        inputDB = stats.input_db; outputDB = stats.output_db
        inputPeakDB = stats.input_peak_db
        inputClippedSamples = stats.input_clipped_samples
        if inputPeakDB >= -1 || inputClippedSamples > lastClippedSamples {
            clippingWarningUntil = Date().addingTimeInterval(3)
        }
        lastClippedSamples = inputClippedSamples
        showClippingWarning = Date() < clippingWarningUntil
        calibration = cm_engine_calibration(engine)
        soundCheck = cm_engine_sound_check(engine)
        levelGainDB = stats.level_gain_db
        if playbackPlaying {
            let playback = cm_engine_playback(engine)
            if playback.samples != lastPlaybackSamples { lastPlaybackAt = Date(); lastPlaybackSamples = playback.samples }
            if playback.playing == 0 { stopSoundPlayback() }
            else if let output = activePlaybackDevice,
                    cm_device_unchanged(output.id, output.rate) == 0 || Date().timeIntervalSince(lastPlaybackAt) > 2 {
                stopSoundPlayback()
                soundCheckNote = "Playback stopped because its audio device changed or stalled. Choose the device again."
            }
        }
        dropped = stats.input_dropped + stats.output_dropped
        underruns = stats.output_underruns
        queuedMS = Double(stats.output_queued) / (activeOutput?.rate ?? 48000) * 1000
        if stats.callback_error != 0 {
            stop(reason: "Audio stopped responding (Core Audio \(stats.callback_error)). Check the devices and start again.")
            return
        }
        let now = Date()
        if stats.input_frames != lastInputFrames { lastInputAt = now; lastInputFrames = stats.input_frames }
        if stats.output_frames != lastOutputFrames { lastOutputAt = now; lastOutputFrames = stats.output_frames }
        if now.timeIntervalSince(lastInputAt) > 3 || now.timeIntervalSince(lastOutputAt) > 3 {
            stop(reason: "The audio stream stopped. Reconnect your devices or wake the Mac, then start again.")
            return
        }
        if ticks % 10 == 0, let input = activeInput, let output = activeOutput {
            if cm_device_unchanged(input.id, input.rate) == 0 || cm_device_unchanged(output.id, output.rate) == 0 {
                stop(reason: "An audio device disconnected or its sample rate changed. Select your devices and start again.")
                return
            }
            do { try systemMicrophone.reconcile(); updateSystemInputStatus() }
            catch {
                stop(reason: error.localizedDescription)
                useSystemMicrophone = false
            }
        }
    }
    func openPrivacySettings() {
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone")!)
    }
    func quit() {
        guard !quitting else { return }
        quitting = true
        stop()
        Task {
            // Give Core Audio time to apply/confirm an asynchronous restore.
            for _ in 0..<6 where systemMicrophone.needsRestore {
                try? await Task.sleep(nanoseconds: 500_000_000)
                do { try systemMicrophone.disable() }
                catch { errorMessage = error.localizedDescription; break }
                updateSystemInputStatus()
            }
            quitting = false
            guard !systemMicrophone.needsRestore else { return }
            NSApplication.shared.terminate(nil)
        }
    }
}

struct LevelMeter: View {
    let title: String
    let level: Float
    var body: some View {
        VStack(alignment: .leading, spacing: 5) {
            HStack {
                Text(title)
                Spacer()
                Text(level < -99 ? "−∞ dBFS" : String(format: "%.0f dBFS", level))
                    .monospacedDigit().foregroundStyle(.secondary)
            }
            GeometryReader { geometry in
                ZStack(alignment: .leading) {
                    Capsule().fill(.quaternary)
                    Capsule().fill(level > -3 ? Color.orange : Color.green)
                        .frame(width: geometry.size.width * CGFloat(min(1, max(0, (level + 60) / 60))))
                }
            }.frame(height: 7)
        }.accessibilityElement(children: .ignore)
            .accessibilityLabel("\(title), \(Int(level)) decibels")
    }
}

struct ClearMicPanel: View {
    @EnvironmentObject private var model: AppModel
    var body: some View {
        VStack(spacing: 0) {
            VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 10) {
                Image(systemName: model.muted ? "mic.slash.fill" : "waveform.circle.fill")
                    .font(.system(size: 30)).foregroundStyle(model.running ? .green : .secondary)
                VStack(alignment: .leading, spacing: 2) {
                    Text("ClearMic").font(.title2.bold())
                    Text("Local microphone noise suppression").font(.caption).foregroundStyle(.secondary)
                }
                Spacer()
                Circle().fill(model.running ? Color.green : Color.gray).frame(width: 8, height: 8)
                    .accessibilityLabel(model.running ? "Running" : "Stopped")
            }
            HStack {
                Button(model.starting ? "Cancel" : (model.running ? "Stop" : "Start")) {
                    if model.running || model.starting { model.stop() } else { model.start() }
                }.buttonStyle(.borderedProminent)
                    .disabled(!model.running && !model.starting && !model.canStart)
                Toggle(isOn: $model.muted) {
                    Label(model.muted ? "Muted" : "Mute", systemImage: model.muted ? "mic.slash.fill" : "mic.fill")
                }.toggleStyle(.button).tint(.red).disabled(model.privateTestActive)
                Spacer()
                Button("Quit") { model.quit() }
            }
                Toggle("Global mute shortcut · ⌃⌥⌘M", isOn: $model.muteShortcutEnabled).font(.caption)
                if let error = model.shortcutError {
                    Text(error).font(.caption).foregroundStyle(.orange)
                }
            }.padding(20)
            Divider()
            ScrollView { ClearMicView() }
        }.frame(width: 440, height: 680)
    }
}

struct SoundCheckControls: View {
    @EnvironmentObject private var model: AppModel
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("Sound check").font(.headline)
            HStack {
                Button(model.isSoundRecording ? "Cancel recording" : "Record 10-second test") {
                    if model.isSoundRecording { model.discardSoundCheck() } else { model.beginSoundCheck() }
                }.disabled(!model.running || model.bypass || model.isCalibrating)
                if model.soundCheck.state != CMSoundCheckIdle {
                    Button("Discard") { model.discardSoundCheck() }
                }
            }
            if model.isSoundRecording {
                ProgressView(value: Double(model.soundCheck.samples), total: Double(max(1, model.soundCheck.total_samples)))
            }
            Text(model.soundCheckStatus).font(.caption).foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            if model.soundCheck.state == CMSoundCheckReady {
                Picker("Playback device", selection: $model.playbackUID) {
                    Text("Choose headphones…").tag("")
                    if !model.playbackUID.isEmpty && model.selectedPlayback == nil {
                        Text("Saved playback device unavailable").tag(model.playbackUID).disabled(true)
                    }
                    ForEach(model.playbackDevices) { Text($0.name).tag($0.uid) }
                }
                HStack {
                    Text("Playback volume").font(.caption)
                    Slider(value: $model.playbackVolume, in: 0...1).accessibilityLabel("Sound-check playback volume")
                }
                HStack {
                    Button("Play Original") { model.playSoundCheck(filtered: false) }
                        .disabled(model.selectedPlayback == nil || model.isCalibrating)
                    Button("Play Filtered") { model.playSoundCheck(filtered: true) }
                        .disabled(model.selectedPlayback == nil || model.isCalibrating)
                    if model.playbackPlaying { Button("Stop playback") { model.stopSoundPlayback() } }
                }
                Text("Headphones recommended. Playback uses this device and volume only; your Mac’s output settings stay unchanged.")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
        }
    }
}

struct ClearMicView: View {
    @EnvironmentObject private var model: AppModel
    var body: some View {
        VStack(alignment: .leading, spacing: 17) {
            VStack(alignment: .leading, spacing: 10) {
                Picker("Input device", selection: $model.inputUID) {
                    Text("Choose a microphone…").tag("")
                    if !model.inputUID.isEmpty && model.selectedInput == nil {
                        Text("\(model.inputSelection.displayName) (unavailable)").tag(model.inputUID).disabled(true)
                    }
                    ForEach(model.inputs) { Text($0.name).tag($0.uid) }
                }.help("Pinned to this device. Connecting headphones will not select a different input.")
                if let input = model.selectedInput, input.inputs > 1 {
                    Picker("Input channel", selection: $model.channel) {
                        ForEach(0..<input.inputs, id: \.self) { Text("Channel \($0 + 1)").tag($0) }
                    }
                }
                Picker("Virtual output", selection: $model.outputUID) {
                    if model.outputs.isEmpty { Text("BlackHole 2ch unavailable").tag("") }
                    ForEach(model.outputs) { Text($0.name).tag($0.uid) }
                }
                HStack {
                    if let input = model.selectedInput, let output = model.selectedOutput {
                        Text("\(Int(input.rate)) Hz → 48 kHz mono → \(Int(output.rate)) Hz")
                            .font(.caption2).foregroundStyle(.secondary)
                    }
                    Spacer()
                    Button("Refresh") { model.refreshDevices() }.controlSize(.small)
                }
            }.disabled(model.running || model.starting)
            if !model.inputUID.isEmpty && model.selectedInput == nil {
                Text("Your selected input is unavailable. Reconnect it or choose another input device.")
                    .font(.caption).foregroundStyle(.orange)
            }
            VStack(alignment: .leading, spacing: 5) {
                Toggle("Use ClearMic as system microphone", isOn: $model.useSystemMicrophone)
                    .disabled(model.starting || model.needsSystemRestore)
                Text("While processing, keeps the Mac’s input on BlackHole, even when headphones connect. Restores the previous input on Stop. Apps with their own microphone selection must use BlackHole.")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                Text("Mac microphone: \(model.systemInputName)")
                    .font(.caption).foregroundStyle(.secondary)
                if model.needsSystemRestore {
                    Button("Retry restoring previous microphone") { model.restoreSystemInput() }.font(.caption)
                }
            }
            Divider()
            LevelMeter(title: "Microphone input", level: model.inputDB)
            HStack {
                Text(model.inputPeakDB < -99 ? "Input peak: −∞ dBFS" : String(format: "Input peak: %.1f dBFS", model.inputPeakDB))
                Spacer()
                if model.inputClippedSamples > 0 {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                        .help("The input reached full scale during this session. Lower the interface gain if speech distorts.")
                }
            }.font(.caption).foregroundStyle(.secondary)
            if model.showClippingWarning {
                Label("Input near clipping — lower your interface gain.", systemImage: "exclamationmark.triangle.fill")
                    .font(.caption).foregroundStyle(.orange)
            }
            LevelMeter(title: "BlackHole output", level: model.outputDB)
            VStack(alignment: .leading, spacing: 8) {
                Toggle("Low rumble filter · 80 Hz high-pass", isOn: $model.highPassEnabled)
                    .disabled(model.isCalibrating)
                Toggle("Voice volume leveling", isOn: $model.levelingEnabled)
                if model.levelingEnabled && !model.bypass {
                    Text(String(format: "Voice gain adjustment: %+.1f dB · peak limiting enabled", model.levelGainDB))
                        .font(.caption).foregroundStyle(.secondary)
                }
                Toggle("Noise gate · reduce quiet breathing", isOn: $model.gateEnabled)
                HStack {
                    Text("Threshold").foregroundStyle(.secondary)
                    Slider(value: $model.threshold, in: -80 ... -10, step: 1)
                        .accessibilityLabel("Noise gate threshold")
                    Text("\(Int(model.threshold)) dB").monospacedDigit().frame(width: 55, alignment: .trailing)
                }.disabled(!model.gateEnabled || model.bypass)
                Toggle("Bypass all filters", isOn: $model.bypass).disabled(model.isCalibrating)
                Text(model.bypass ? "Bypass sends the original microphone signal. Mute still applies." : "RNNoise runs offline. The optional high-pass filter reduces low rumble; raise the gate gently to preserve soft speech.")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }.disabled(model.isCalibrating || model.isSoundRecording)
            VStack(alignment: .leading, spacing: 7) {
                HStack {
                    Button(model.isCalibrating ? "Cancel calibration" : "Calibrate room noise") {
                        if model.isCalibrating { model.cancelCalibration() } else { model.beginCalibration() }
                    }.disabled(!model.running || model.bypass || model.isSoundRecording)
                    if model.isCalibrating {
                        ProgressView(value: Double(model.calibration.frames), total: 500).frame(width: 80)
                    }
                }
                Text(model.calibrationStatus).font(.caption).foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                if model.calibration.state == CMCalibrationReady {
                    Button("Apply suggested \(Int(model.calibration.suggested_gate_db)) dB gate") { model.applyCalibration() }
                        .disabled(!model.running || model.bypass || model.isSoundRecording)
                }
            }
            Divider()
            SoundCheckControls()
            Text(model.message).font(.caption).foregroundStyle(.secondary)
            if model.running {
                Text("Queue \(Int(model.queuedMS)) ms · dropped \(model.dropped) · underrun \(model.underruns) samples")
                    .font(.caption2).monospacedDigit().foregroundStyle(.secondary)
            }
            if let error = model.errorMessage {
                Text(error).font(.caption).foregroundStyle(.red).textSelection(.enabled)
                if AVCaptureDevice.authorizationStatus(for: .audio) != .authorized {
                    Button("Microphone Privacy Settings") { model.openPrivacySettings() }.font(.caption)
                }
            }
            if model.inputs.isEmpty || model.outputs.isEmpty {
                Text("Connect your microphone interface and confirm BlackHole 2ch appears in Audio MIDI Setup. Refresh after installing a driver or restarting the Mac.")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            Text("In your meeting app, choose BlackHole 2ch as its microphone.")
                .font(.caption).foregroundStyle(.secondary)
        }
        .padding(20).frame(width: 440)
    }
}

@main
struct ClearMicApp: App {
    @StateObject private var model = AppModel()
    var body: some Scene {
        MenuBarExtra {
            ClearMicPanel().environmentObject(model)
        } label: {
            Image(systemName: model.muted ? "mic.slash.fill" : (model.running ? "waveform" : "mic"))
                .accessibilityLabel("ClearMic")
        }.menuBarExtraStyle(.window)
        Window("ClearMic", id: "dashboard") {
            ClearMicPanel().environmentObject(model)
        }.windowResizability(.contentSize)
            .commands {
                CommandGroup(replacing: .appTermination) {
                    Button("Quit ClearMic") { model.quit() }.keyboardShortcut("q")
                }
            }
    }
}
