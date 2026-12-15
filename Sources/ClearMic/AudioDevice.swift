import Foundation

struct AudioDevice: Identifiable, Equatable {
    let id: UInt32
    let uid: String
    let name: String
    let inputs: Int
    let outputs: Int
    let rate: Double
    let isHardware: Bool
    let isBlackHole: Bool
    let isHardwareOutput: Bool

    init(id: UInt32, uid: String, name: String, inputs: Int, outputs: Int, rate: Double,
         isHardware: Bool, isBlackHole: Bool, isHardwareOutput: Bool = false) {
        self.id = id; self.uid = uid; self.name = name
        self.inputs = inputs; self.outputs = outputs; self.rate = rate
        self.isHardware = isHardware; self.isBlackHole = isBlackHole
        self.isHardwareOutput = isHardwareOutput
    }
}

// An explicit selection survives device-list changes, including an empty list
// during startup or Bluetooth reconfiguration. Discovery never chooses a mic.
struct InputSelection: Equatable {
    private(set) var uid: String
    private(set) var name: String
    var channel: Int

    init(uid: String = "", name: String = "", channel: Int = 0) {
        self.uid = uid
        self.name = name
        self.channel = max(0, channel)
    }

    func device(in devices: [AudioDevice]) -> AudioDevice? {
        devices.first { $0.isHardware && $0.uid == uid }
    }

    mutating func choose(uid: String, from devices: [AudioDevice]) {
        guard let device = devices.first(where: { $0.isHardware && $0.uid == uid }) else { return }
        if self.uid != device.uid { channel = 0 }
        self.uid = device.uid
        name = device.name
    }

    mutating func refresh(from devices: [AudioDevice]) {
        guard let device = device(in: devices) else { return }
        name = device.name
        if channel >= device.inputs { channel = 0 }
    }

    var displayName: String { name.isEmpty ? "Saved microphone" : name }
}
