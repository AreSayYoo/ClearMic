import Foundation
import CoreAudio

struct SystemInputDevice: Equatable {
    let uid: String
    let name: String
}

protocol SystemInputBackend: AnyObject {
    func currentInput() throws -> SystemInputDevice
    func isAvailable(uid: String) throws -> Bool
    func setDefaultInput(uid: String) throws
}

struct MicrophoneRoutingError: LocalizedError {
    let message: String
    var errorDescription: String? { message }
}

// Main/control-thread service only. This is never called by an audio callback.
final class CoreAudioSystemInputBackend: SystemInputBackend {
    private let systemObject = AudioObjectID(kAudioObjectSystemObject)
    private func address(_ selector: AudioObjectPropertySelector,
                         scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> AudioObjectPropertyAddress {
        AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
    }

    private func readUInt32(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector,
                            scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) throws -> UInt32 {
        var property = address(selector, scope: scope)
        var value: UInt32 = 0
        var size = UInt32(MemoryLayout<UInt32>.size)
        let status = AudioObjectGetPropertyData(id, &property, 0, nil, &size, &value)
        guard status == noErr else { throw failure("Read microphone settings", status) }
        return value
    }

    private func readString(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector) throws -> String {
        var property = address(selector)
        var value: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        let status = AudioObjectGetPropertyData(id, &property, 0, nil, &size, &value)
        guard status == noErr, let value else { throw failure("Read microphone name", status) }
        return value.takeRetainedValue() as String
    }

    private func deviceIDs() throws -> [AudioDeviceID] {
        var property = address(kAudioHardwarePropertyDevices)
        var size: UInt32 = 0
        var status = AudioObjectGetPropertyDataSize(systemObject, &property, 0, nil, &size)
        guard status == noErr else { throw failure("Find microphones", status) }
        var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
        guard !ids.isEmpty else { return [] }
        status = ids.withUnsafeMutableBytes {
            AudioObjectGetPropertyData(systemObject, &property, 0, nil, &size, $0.baseAddress!)
        }
        guard status == noErr else { throw failure("Find microphones", status) }
        return Array(ids.prefix(Int(size) / MemoryLayout<AudioDeviceID>.size))
    }

    private func deviceID(uid: String) throws -> AudioDeviceID? {
        for id in try deviceIDs() {
            guard (try? readString(id, kAudioDevicePropertyDeviceUID)) == uid,
                  (try? readUInt32(id, kAudioDevicePropertyDeviceIsAlive)) == 1,
                  (try? readUInt32(id, kAudioDevicePropertyDeviceCanBeDefaultDevice,
                                  scope: kAudioDevicePropertyScopeInput)) == 1 else { continue }
            return id
        }
        return nil
    }

    func currentInput() throws -> SystemInputDevice {
        let id = try readUInt32(systemObject, kAudioHardwarePropertyDefaultInputDevice)
        guard id != AudioObjectID(kAudioObjectUnknown) else {
            throw MicrophoneRoutingError(message: "The Mac has no available default microphone.")
        }
        return try SystemInputDevice(uid: readString(id, kAudioDevicePropertyDeviceUID),
                                     name: readString(id, kAudioObjectPropertyName))
    }

    func isAvailable(uid: String) throws -> Bool { try deviceID(uid: uid) != nil }

    func setDefaultInput(uid: String) throws {
        guard var id = try deviceID(uid: uid) else {
            throw MicrophoneRoutingError(message: "The requested system microphone is unavailable.")
        }
        var property = address(kAudioHardwarePropertyDefaultInputDevice)
        let status = AudioObjectSetPropertyData(systemObject, &property, 0, nil,
                                                UInt32(MemoryLayout<AudioDeviceID>.size), &id)
        guard status == noErr else { throw failure("Change the Mac’s microphone", status) }
        // Core Audio applies some changes asynchronously. The controller polls
        // the actual default later instead of treating acceptance as confirmation.
    }

    private func failure(_ action: String, _ status: OSStatus) -> MicrophoneRoutingError {
        MicrophoneRoutingError(message: "\(action) failed (Core Audio \(status)).")
    }
}

// Enabling this controller is an explicit user action in the UI, and is allowed
// only after the audio engine has started. Merely creating/polling it is read-only.
final class SystemMicrophoneRouting {
    private let backend: SystemInputBackend
    private var original: SystemInputDevice?
    private var targetUID: String?
    private var targetChangePending = false
    private var restoreChoice: SystemInputDevice?
    private var outstandingChanges = 0
    private var restorationRequests = 0
    private(set) var isEnabled = false
    var needsRestore: Bool { !isEnabled && original != nil }

    init(backend: SystemInputBackend = CoreAudioSystemInputBackend()) { self.backend = backend }
    deinit { try? disable() }

    func currentInput() throws -> SystemInputDevice {
        let current = try backend.currentInput()
        if isEnabled && current.uid == targetUID { targetChangePending = false }
        return current
    }

    func enable(blackHole: AudioDevice) throws {
        guard blackHole.isBlackHole, blackHole.inputs > 0 else {
            throw MicrophoneRoutingError(message: "BlackHole 2ch must be available as an input before it can be the system microphone.")
        }
        if isEnabled {
            guard targetUID == blackHole.uid else {
                throw MicrophoneRoutingError(message: "Turn off system microphone routing before changing its output.")
            }
            return // Never replace the original snapshot with BlackHole on re-enable.
        }
        guard !needsRestore else {
            throw MicrophoneRoutingError(message: "Wait for the previous microphone to be restored before enabling system routing again.")
        }
        guard try backend.isAvailable(uid: blackHole.uid) else {
            throw MicrophoneRoutingError(message: "BlackHole 2ch is unavailable as a system microphone.")
        }
        let previous = try backend.currentInput()
        if previous.uid != blackHole.uid { try backend.setDefaultInput(uid: blackHole.uid) }
        original = previous
        targetUID = blackHole.uid
        targetChangePending = (try? backend.currentInput().uid) != blackHole.uid
        outstandingChanges = 0
        restorationRequests = 0
        isEnabled = true
    }

    // Called once per second while opted in and processing. APM/Bluetooth/default
    // changes cannot alter the hardware input pinned in the separate audio unit.
    func reconcile() throws {
        guard isEnabled, let targetUID else { return }
        guard try backend.isAvailable(uid: targetUID) else {
            throw MicrophoneRoutingError(message: "BlackHole disconnected. System microphone routing has stopped.")
        }
        if try backend.currentInput().uid == targetUID {
            targetChangePending = false
            outstandingChanges = 0
            return
        }
        outstandingChanges += 1
        guard outstandingChanges <= 3 else {
            throw MicrophoneRoutingError(message: "The Mac’s microphone keeps changing. ClearMic stopped managing it; check other audio apps and try again.")
        }
        try backend.setDefaultInput(uid: targetUID)
        targetChangePending = (try? backend.currentInput().uid) != targetUID
    }

    func disable() throws {
        isEnabled = false // Stop reasserting immediately, even if restoration fails.
        guard let previous = original, let targetUID else { return }
        let current = try backend.currentInput()
        if current.uid != targetUID && current.uid != previous.uid && restoreChoice == nil {
            if !targetChangePending { clearSnapshot(); return }
            // An external choice arrived while an accepted BlackHole write is
            // still pending. Supersede that write so it cannot take effect later.
            restoreChoice = current
        }
        if let desired = restoreChoice, current.uid != targetUID && current.uid != desired.uid {
            restoreChoice = current // Preserve a newer choice during restoration.
            restorationRequests = 0
        }
        let desired = restoreChoice ?? previous
        if desired.uid != targetUID && (current.uid == targetUID || current.uid == desired.uid) {
            // Confirm on a subsequent poll, not in the same call as the write.
            // Also supersede an outstanding asynchronous enable request when
            // disabled before BlackHole has become the observed default.
            if current.uid == desired.uid && restorationRequests > 0 {
                clearSnapshot()
                return
            }
            guard try backend.isAvailable(uid: desired.uid) else {
                throw MicrophoneRoutingError(message: "The previous microphone, \(desired.name), is unavailable. Reconnect it or choose a microphone in System Settings → Sound → Input, then retry restoring.")
            }
            guard restorationRequests < 3 else {
                throw MicrophoneRoutingError(message: "The Mac has not restored \(desired.name). Choose it in System Settings → Sound → Input, or retry restoring here.")
            }
            try backend.setDefaultInput(uid: desired.uid)
            restoreChoice = desired
            targetChangePending = false
            restorationRequests += 1
            return
        }
        // Respect an external/manual choice made after our last poll rather
        // than overwriting it on Stop. Only restore while we still own the route.
        clearSnapshot()
    }

    func retryRestore() throws {
        restorationRequests = 0
        try disable()
    }

    private func clearSnapshot() {
        original = nil
        targetUID = nil
        targetChangePending = false
        restoreChoice = nil
        outstandingChanges = 0
        restorationRequests = 0
    }
}
