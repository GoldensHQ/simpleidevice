import CSimpleIDevice
import Foundation

/// `com.apple.mobileactivation`.
public final class MobileactivationService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_mobileactivation_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit { close() }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "MobileactivationService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_mobileactivation_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() { close() }

    public func getActivationState() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mobileactivation_get_activation_state(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func createActivationSessionInfo() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mobileactivation_create_activation_session_info(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func createActivationInfo() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mobileactivation_create_activation_info(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func activate(record: PlistValue) throws {
        let node = try record.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_mobileactivation_activate(try rawHandle, node))
    }

    public func deactivate() throws {
        try sidCheck(sid_mobileactivation_deactivate(try rawHandle))
    }
}
