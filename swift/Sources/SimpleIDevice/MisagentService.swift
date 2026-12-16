import CSimpleIDevice
import Foundation

/// `com.apple.misagent`: provisioning profile management.
public final class MisagentService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_misagent_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "MisagentService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_misagent_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Installs a `.mobileprovision` profile from memory.
    public func installProfile(_ profile: Data) throws {
        let service = try rawHandle
        try profile.withUnsafeBytes { buffer in
            try sidCheck(sid_misagent_install(service, buffer.baseAddress, buffer.count))
        }
    }

    /// Removes the profile with the given UUID.
    public func removeProfile(id: String) throws {
        try sidCheck(sid_misagent_remove(try rawHandle, id))
    }

    /// Reads all installed profiles (iOS 9.3 or later).
    public func copyAll() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_misagent_copy_all(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Reads all installed profiles (iOS 9.2.1 or earlier).
    public func copy() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_misagent_copy(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Status code from the last request.
    public var status: Int32 {
        guard let handle else { return -1 }
        return sid_misagent_status(handle)
    }
}
