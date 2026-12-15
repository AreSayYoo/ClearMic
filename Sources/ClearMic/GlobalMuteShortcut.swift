import Foundation
import Carbon

protocol MuteShortcutBackend: AnyObject {
    func register(action: @escaping () -> Void) throws
    func unregister()
}

struct ShortcutPressLatch {
    private var down = false
    mutating func receive(pressed: Bool) -> Bool {
        if !pressed { down = false; return false }
        if down { return false }
        down = true
        return true
    }
}

final class CarbonMuteShortcutBackend: MuteShortcutBackend {
    private var hotKey: EventHotKeyRef?
    private var handler: EventHandlerRef?
    private var action: (() -> Void)?
    private var pressLatch = ShortcutPressLatch()
    private static let signature: OSType = 0x434C4D43 // CLMC

    func register(action: @escaping () -> Void) throws {
        unregister()
        self.action = action
        let events = [
            EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed)),
            EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyReleased))
        ]
        let context = Unmanaged.passUnretained(self).toOpaque()
        let installed = events.withUnsafeBufferPointer { events in
            InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            guard let event, let context else { return OSStatus(eventNotHandledErr) }
            var identifier = EventHotKeyID()
            let status = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                           EventParamType(typeEventHotKeyID), nil,
                                           MemoryLayout<EventHotKeyID>.size, nil, &identifier)
            guard status == noErr, identifier.signature == CarbonMuteShortcutBackend.signature,
                  identifier.id == 1 else { return OSStatus(eventNotHandledErr) }
            let owner = Unmanaged<CarbonMuteShortcutBackend>.fromOpaque(context).takeUnretainedValue()
            guard owner.pressLatch.receive(pressed: GetEventKind(event) == UInt32(kEventHotKeyPressed)) else { return noErr }
            let action = owner.action // Capture this registration, not a later replacement.
            DispatchQueue.main.async { action?() }
            return noErr
            }, events.count, events.baseAddress, context, &handler)
        }
        guard installed == noErr else {
            unregister()
            throw MicrophoneRoutingError(message: "Could not install the mute shortcut (macOS \(installed)).")
        }
        let identifier = EventHotKeyID(signature: Self.signature, id: 1)
        let status = RegisterEventHotKey(UInt32(kVK_ANSI_M), UInt32(controlKey | optionKey | cmdKey),
                                         identifier, GetApplicationEventTarget(), 0, &hotKey)
        guard status == noErr else {
            unregister()
            throw MicrophoneRoutingError(message: "Control–Option–Command–M is unavailable (macOS \(status)). Turn off a conflicting shortcut and try again.")
        }
    }

    func unregister() {
        action = nil
        pressLatch = ShortcutPressLatch()
        if let hotKey { UnregisterEventHotKey(hotKey) }
        if let handler { RemoveEventHandler(handler) }
        hotKey = nil; handler = nil
    }
    deinit { unregister() }
}

// A backend can be replaced by a fake in tests. Disabled means no registration;
// no global keyboard monitoring, permissions prompt or registration occurs here.
final class GlobalMuteShortcut {
    private let backend: MuteShortcutBackend
    private(set) var isEnabled = false
    private var generation: UInt64 = 0
    init(backend: MuteShortcutBackend = CarbonMuteShortcutBackend()) { self.backend = backend }
    func enable(action: @escaping () -> Void) throws {
        if isEnabled { return }
        generation &+= 1
        let expected = generation
        do {
            try backend.register { [weak self] in
                guard let self, self.isEnabled, self.generation == expected else { return }
                action()
            }
            isEnabled = true
        } catch {
            backend.unregister()
            throw error
        }
    }
    func disable() {
        generation &+= 1
        isEnabled = false
        backend.unregister()
    }
    deinit { disable() }
}
