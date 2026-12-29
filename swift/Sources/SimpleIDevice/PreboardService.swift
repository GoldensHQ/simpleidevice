import CSimpleIDevice
import Foundation

/// `com.apple.preboard`.
public final class PreboardService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_preboard_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit { close() }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "PreboardService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_preboard_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() { close() }

    public func createStashbag(manifest: PlistValue) throws {
        let node = try manifest.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_preboard_create_stashbag(try rawHandle, node))
    }

    public func commitStashbag(manifest: PlistValue) throws {
        let node = try manifest.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_preboard_commit_stashbag(try rawHandle, node))
    }
}
