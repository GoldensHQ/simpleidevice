import CSimpleIDevice
import Foundation

/// `com.apple.companion_proxy`.
public final class CompanionProxyService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_companion_proxy_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit { close() }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "CompanionProxyService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_companion_proxy_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() { close() }

    public func getDeviceRegistry() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_companion_proxy_get_device_registry(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func getValueFromRegistry(companionUDID: String, key: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_companion_proxy_get_value_from_registry(try rawHandle, companionUDID, key, &node))
        return try PlistValue.take(node)
    }
}
