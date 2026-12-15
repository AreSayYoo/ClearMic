import Foundation

private var checks = 0
private func expect(_ condition: @autoclosure () -> Bool, _ message: String) {
    checks += 1
    guard condition() else { fatalError("FAIL: \(message)") }
}
private func expectFailure(_ message: String, _ action: () throws -> Void) {
    do { try action(); fatalError("FAIL: \(message)") }
    catch { checks += 1 }
}

private let interface = AudioDevice(id: 10, uid: "interface", name: "NT1 Interface", inputs: 2,
                                    outputs: 2, rate: 48000, isHardware: true, isBlackHole: false)
private let headphones = AudioDevice(id: 20, uid: "apm", name: "APM", inputs: 1,
                                     outputs: 2, rate: 48000, isHardware: true, isBlackHole: false)
private let blackHole = AudioDevice(id: 30, uid: "BlackHole2ch_UID", name: "BlackHole 2ch", inputs: 2,
                                    outputs: 2, rate: 48000, isHardware: false, isBlackHole: true)

private final class FakeSystemInput: SystemInputBackend {
    var current = SystemInputDevice(uid: interface.uid, name: interface.name)
    var available = [interface.uid: interface.name, headphones.uid: headphones.name, blackHole.uid: blackHole.name]
    var writes: [String] = []
    var pending: [String] = []
    var asynchronous = false
    var ignoreWrites = false
    var failReads = false
    var failWrites = false
    func currentInput() throws -> SystemInputDevice {
        if failReads { throw MicrophoneRoutingError(message: "Read failed") }
        return current
    }
    func isAvailable(uid: String) throws -> Bool { available[uid] != nil }
    func setDefaultInput(uid: String) throws {
        if failWrites { throw MicrophoneRoutingError(message: "Write failed") }
        guard let name = available[uid] else { throw MicrophoneRoutingError(message: "Unavailable") }
        writes.append(uid)
        if ignoreWrites { return }
        if asynchronous { pending.append(uid) }
        else { current = SystemInputDevice(uid: uid, name: name) }
    }
    func flush() {
        for uid in pending { current = SystemInputDevice(uid: uid, name: available[uid] ?? uid) }
        pending.removeAll()
    }
}

private func inputSelectionTests() {
    var selection = InputSelection()
    selection.refresh(from: [headphones, interface])
    expect(selection.uid.isEmpty, "first launch requires an explicit microphone choice")
    selection.choose(uid: interface.uid, from: [headphones, interface])
    selection.channel = 1
    selection.refresh(from: [headphones, interface])
    expect(selection.device(in: [headphones, interface]) == interface, "APM arrival cannot replace selected input")
    selection.refresh(from: [])
    selection.refresh(from: [headphones])
    expect(selection.uid == interface.uid && selection.channel == 1, "empty/transient device lists preserve UID and channel")
    expect(selection.device(in: [headphones]) == nil, "missing selected mic is unavailable, never substituted")
    var relaunched = InputSelection(uid: selection.uid, name: selection.name, channel: selection.channel)
    relaunched.refresh(from: [headphones])
    expect(relaunched.uid == interface.uid && relaunched.channel == 1, "saved input survives relaunch without the device")
    let reconnected = AudioDevice(id: 99, uid: interface.uid, name: "Renamed Interface", inputs: 2,
                                  outputs: 2, rate: 48000, isHardware: true, isBlackHole: false)
    selection.refresh(from: [headphones, reconnected])
    expect(selection.device(in: [headphones, reconnected])?.id == 99, "reconnect resolves stable UID to new device ID")
    expect(selection.name == "Renamed Interface" && selection.channel == 1, "reconnect refreshes name without losing channel")
    selection.choose(uid: blackHole.uid, from: [blackHole, interface])
    expect(selection.uid == interface.uid, "virtual output cannot become hardware capture source")
    selection.choose(uid: headphones.uid, from: [headphones, interface])
    expect(selection.uid == headphones.uid && selection.channel == 0, "user can explicitly choose a different input")
    let fewerChannels = AudioDevice(id: 21, uid: headphones.uid, name: headphones.name, inputs: 1,
                                    outputs: 2, rate: 48000, isHardware: true, isBlackHole: false)
    selection.channel = 7
    selection.refresh(from: [fewerChannels])
    expect(selection.channel == 0, "invalid channel is corrected without changing the chosen device")
}

private func routingTests() throws {
    let backend = FakeSystemInput()
    let routing = SystemMicrophoneRouting(backend: backend)
    _ = try routing.currentInput()
    try routing.reconcile()
    try routing.disable()
    expect(backend.writes.isEmpty && !routing.isEnabled, "creating, reading and stopping while opted out never changes defaults")
    expectFailure("physical input rejected as system processing destination") { try routing.enable(blackHole: interface) }
    expect(backend.writes.isEmpty, "invalid target does not change any default")

    try routing.enable(blackHole: blackHole)
    expect(backend.current.uid == blackHole.uid && routing.isEnabled, "explicit opt-in selects BlackHole")
    try routing.enable(blackHole: blackHole)
    expect(backend.writes.count == 1, "repeated enable does not overwrite original snapshot or repeat write")
    backend.current = SystemInputDevice(uid: headphones.uid, name: headphones.name)
    try routing.reconcile()
    expect(backend.current.uid == blackHole.uid, "APM taking the default is corrected while enabled")
    try routing.reconcile()
    try routing.disable()
    expect(backend.current.uid == interface.uid && !routing.isEnabled, "Stop requests previous input restoration")
    expect(routing.needsRestore, "restore is not confirmed in same call as request")
    try routing.disable()
    expect(!routing.needsRestore, "subsequent read confirms restoration")
    let writeCount = backend.writes.count
    try routing.reconcile(); try routing.disable()
    expect(backend.writes.count == writeCount, "disabled controller stops reasserting and repeated Stop is safe")

    try routing.enable(blackHole: blackHole)
    backend.current = SystemInputDevice(uid: headphones.uid, name: headphones.name)
    try routing.disable()
    expect(backend.current.uid == headphones.uid && !routing.needsRestore, "Stop preserves external choice when ClearMic no longer owns default")

    backend.current = SystemInputDevice(uid: interface.uid, name: interface.name)
    try routing.enable(blackHole: blackHole)
    backend.available.removeValue(forKey: interface.uid)
    expectFailure("unavailable previous mic reports restore failure") { try routing.disable() }
    expect(routing.needsRestore && !routing.isEnabled, "restore failure retains snapshot but disables lock")
    expectFailure("pending restoration cannot be overwritten by a new opt-in") { try routing.enable(blackHole: blackHole) }
    backend.available[interface.uid] = interface.name
    try routing.retryRestore(); try routing.disable()
    expect(!routing.needsRestore && backend.current.uid == interface.uid, "reconnected previous mic can be restored")

    backend.failWrites = true
    expectFailure("failed enable is surfaced") { try routing.enable(blackHole: blackHole) }
    expect(!routing.isEnabled && !routing.needsRestore, "failed enable does not claim ownership")
    backend.failWrites = false
    backend.failReads = true
    let beforeReadFailure = backend.writes.count
    expectFailure("unknown previous default prevents enable") { try routing.enable(blackHole: blackHole) }
    expect(backend.writes.count == beforeReadFailure, "never changes default without a restore snapshot")
    backend.failReads = false

    try routing.enable(blackHole: blackHole)
    backend.failWrites = true
    expectFailure("failed restore is surfaced") { try routing.disable() }
    expect(routing.needsRestore, "restore snapshot survives write failure")
    backend.failWrites = false
    try routing.retryRestore(); try routing.disable()

    backend.current = SystemInputDevice(uid: blackHole.uid, name: blackHole.name)
    let beforeAlreadyDefault = backend.writes.count
    try routing.enable(blackHole: blackHole); try routing.disable()
    expect(backend.writes.count == beforeAlreadyDefault, "preexisting BlackHole default is retained without writes")

    backend.current = SystemInputDevice(uid: interface.uid, name: interface.name)
    backend.ignoreWrites = true
    try routing.enable(blackHole: blackHole)
    for _ in 0..<3 { try routing.reconcile() }
    let beforeLimit = backend.writes.count
    expectFailure("repeatedly rejected route changes stop rather than fight forever") { try routing.reconcile() }
    expect(backend.writes.count == beforeLimit, "failed verification has a bounded write limit")
    backend.ignoreWrites = false
    try routing.disable(); try routing.disable()

    try routing.enable(blackHole: blackHole)
    backend.available.removeValue(forKey: blackHole.uid)
    expectFailure("BlackHole disconnect is surfaced") { try routing.reconcile() }
    try routing.disable(); try routing.disable()
    expect(backend.current.uid == interface.uid, "lost BlackHole triggers restore without needing it to be available")
}

private func asynchronousRoutingTests() throws {
    let backend = FakeSystemInput()
    backend.asynchronous = true
    let routing = SystemMicrophoneRouting(backend: backend)
    try routing.enable(blackHole: blackHole)
    expect(backend.current.uid == interface.uid, "asynchronous enable is not mistaken for observed default")
    try routing.disable()
    expect(backend.pending == [blackHole.uid, interface.uid], "immediate opt-out supersedes pending enable with restoration")
    backend.flush()
    try routing.disable()
    expect(!routing.needsRestore && backend.current.uid == interface.uid, "pending enable cannot leave BlackHole selected after opt-out")

    try routing.enable(blackHole: blackHole)
    backend.flush()
    try routing.reconcile()
    try routing.disable()
    expect(routing.needsRestore && backend.current.uid == blackHole.uid, "asynchronous restore stays pending until observed")
    backend.flush()
    try routing.disable()
    expect(!routing.needsRestore && backend.current.uid == interface.uid, "asynchronous restore confirmation clears snapshot")

    try routing.enable(blackHole: blackHole)
    backend.flush()
    backend.ignoreWrites = true
    for _ in 0..<3 { try routing.disable() }
    expectFailure("failed restoration retains recovery state after bounded retries") { try routing.disable() }
    expect(routing.needsRestore && !routing.isEnabled, "bounded restore failure leaves retry available")
    backend.ignoreWrites = false
    try routing.retryRestore(); backend.flush(); try routing.disable()
    expect(!routing.needsRestore, "explicit retry recovers after failed asynchronous restoration")

    try routing.enable(blackHole: blackHole)
    backend.current = SystemInputDevice(uid: headphones.uid, name: headphones.name)
    try routing.disable()
    backend.flush()
    try routing.disable()
    expect(backend.current.uid == headphones.uid && !routing.needsRestore,
           "external choice during pending enable is preserved after queued writes finish")

    backend.current = SystemInputDevice(uid: interface.uid, name: interface.name)
    try routing.enable(blackHole: blackHole); backend.flush()
    try routing.disable()
    backend.current = SystemInputDevice(uid: headphones.uid, name: headphones.name)
    try routing.disable(); backend.flush(); try routing.disable()
    expect(backend.current.uid == headphones.uid && !routing.needsRestore,
           "external choice during pending restoration supersedes the older restore request")
}

private final class FakeMuteShortcut: MuteShortcutBackend {
    var action: (() -> Void)?
    var registrations = 0
    var unregistrations = 0
    var fail = false
    func register(action: @escaping () -> Void) throws {
        registrations += 1
        self.action = action
        if fail { throw MicrophoneRoutingError(message: "Shortcut unavailable") }
    }
    func unregister() { unregistrations += 1; action = nil }
}

private func shortcutTests() throws {
    var latch = ShortcutPressLatch()
    expect(latch.receive(pressed: true), "first shortcut press fires")
    expect(!latch.receive(pressed: true), "held key autorepeat cannot toggle mute repeatedly")
    expect(!latch.receive(pressed: false) && latch.receive(pressed: true), "release permits the next deliberate press")
    let backend = FakeMuteShortcut()
    let shortcut = GlobalMuteShortcut(backend: backend)
    var presses = 0
    expect(!shortcut.isEnabled && backend.registrations == 0, "shortcut is not registered until opted in")
    try shortcut.enable { presses += 1 }
    backend.action?()
    expect(shortcut.isEnabled && presses == 1, "enabled shortcut delivers a mute action")
    let late = backend.action
    try shortcut.enable { presses += 100 }
    expect(backend.registrations == 1, "repeated enable does not install duplicate hotkeys")
    shortcut.disable(); late?()
    expect(!shortcut.isEnabled && presses == 1 && backend.action == nil, "disable unregisters and ignores queued actions")
    try shortcut.enable { presses += 1 }
    late?()
    expect(presses == 1, "stale shortcut callback cannot fire after re-enable")
    backend.action?()
    expect(presses == 2, "newly enabled shortcut action works")
    shortcut.disable(); backend.fail = true
    expectFailure("shortcut conflicts are reported") { try shortcut.enable { presses += 1 } }
    expect(!shortcut.isEnabled && backend.action == nil, "failed registration cleans up without claiming to be enabled")
}

@main
struct DeviceRoutingTests {
    static func main() throws {
        inputSelectionTests()
        try routingTests()
        try asynchronousRoutingTests()
        try shortcutTests()
        print("PASS: \(checks) device/routing/shortcut checks (mock backends; no real defaults or hotkeys changed).")
    }
}
