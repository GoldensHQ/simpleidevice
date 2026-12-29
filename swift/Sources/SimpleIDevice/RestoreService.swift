import CSimpleIDevice
import Foundation

/// `com.apple.mobile.restored`: firmware restore protocol.
public final class RestoreService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_restore_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit { close() }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "RestoreService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_restore_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() { close() }

    public func queryType() throws -> (type: String, version: UInt64) {
        var type: UnsafeMutablePointer<CChar>? = nil
        var version: UInt64 = 0
        try sidCheck(sid_restore_query_type(try rawHandle, &type, &version))
        return (takeSIDString(type), version)
    }

    public func queryValue(key: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_restore_query_value(try rawHandle, key, &node))
        return try PlistValue.take(node)
    }

    public func send(_ value: PlistValue) throws {
        let node = try value.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_restore_send(try rawHandle, node))
    }

    public func receive() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_restore_receive(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func startRestore(options: PlistValue, version: UInt64) throws {
        let node = try options.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_restore_start_restore(try rawHandle, node, version))
    }

    public func reboot() throws {
        try sidCheck(sid_restore_reboot(try rawHandle))
    }

    public func goodbye() throws {
        try sidCheck(sid_restore_goodbye(try rawHandle))
    }
}
