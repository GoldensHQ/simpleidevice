import CSimpleIDevice
import Foundation

/// `com.apple.mobile.screenshotr`.
public final class ScreenshotService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_screenshot_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "ScreenshotService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_screenshot_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Takes a screenshot and returns PNG data.
    public func take() throws -> Data {
        var data: UnsafeMutableRawPointer? = nil
        var size: UInt64 = 0
        try sidCheck(sid_screenshot_take(try rawHandle, &data, &size))
        return takeSIDData(data, size: size)
    }

    /// Takes a screenshot and writes it to a local file.
    public func save(localPath: String) throws {
        try sidCheck(sid_screenshot_save(try rawHandle, localPath))
    }
}
