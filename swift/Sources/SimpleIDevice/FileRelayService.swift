import CSimpleIDevice
import Foundation

/// `com.apple.mobile.file_relay`.
public final class FileRelayService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_file_relay_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit { close() }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "FileRelayService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_file_relay_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() { close() }

    /// Requests file sources from the device. Returns the native connection handle.
    public func requestSources(_ sources: [String], timeoutMs: UInt32 = 0) throws -> OpaquePointer {
        var connection: UnsafeMutableRawPointer? = nil
        try withCStringArray(sources) { array in
            try sidCheck(sid_file_relay_request_sources(try rawHandle, array, &connection, timeoutMs))
        }
        guard let connection else {
            throw SimpleIDeviceError(code: SID_E_UNKNOWN_ERROR, message: "file relay returned no connection")
        }
        return OpaquePointer(connection)
    }
}
