import CSimpleIDevice
import Foundation

/// `com.apple.mobile.heartbeat`: keeps a service connection alive.
public final class HeartbeatService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_heartbeat_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "HeartbeatService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_heartbeat_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Sends a raw plist to the heartbeat service.
    public func send(_ value: PlistValue) throws {
        let service = try rawHandle
        let node = try value.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_heartbeat_send(service, node))
    }

    /// Receives a raw plist from the heartbeat service.
    public func receive(timeoutMs: UInt32 = 1000) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_heartbeat_receive(try rawHandle, timeoutMs, &node))
        return try PlistValue.take(node)
    }

    /// Waits for a Marco message and returns its interval.
    public func getMarco(timeoutMs: UInt32 = 1000) throws -> UInt64 {
        var interval: UInt64 = 0
        try sidCheck(sid_heartbeat_get_marco(try rawHandle, timeoutMs, &interval))
        return interval
    }

    /// Sends the Polo reply.
    public func sendPolo() throws {
        try sidCheck(sid_heartbeat_send_polo(try rawHandle))
    }

    /// Performs one full Marco/Polo exchange and returns the interval.
    public func perform(timeoutMs: UInt32 = 1000) throws -> UInt64 {
        var interval: UInt64 = 0
        try sidCheck(sid_heartbeat_perform(try rawHandle, timeoutMs, &interval))
        return interval
    }
}
