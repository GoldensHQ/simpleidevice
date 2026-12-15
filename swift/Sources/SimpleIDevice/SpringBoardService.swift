import CSimpleIDevice
import Foundation

/// `com.apple.springboardservices`.
public final class SpringBoardService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_springboard_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "SpringBoardService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_springboard_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    public func getIconState(formatVersion: String? = nil) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_springboard_get_icon_state(try rawHandle, formatVersion, &node))
        return try PlistValue.take(node)
    }

    public func setIconState(_ state: PlistValue) throws {
        let node = try state.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_springboard_set_icon_state(try rawHandle, node))
    }

    public func getIconPNG(bundleID: String) throws -> Data {
        var data: UnsafeMutableRawPointer? = nil
        var size: UInt64 = 0
        try sidCheck(sid_springboard_get_icon_png(try rawHandle, bundleID, &data, &size))
        return takeSIDData(data, size: size)
    }

    public func getWallpaperPNG() throws -> Data {
        var data: UnsafeMutableRawPointer? = nil
        var size: UInt64 = 0
        try sidCheck(sid_springboard_get_wallpaper_png(try rawHandle, &data, &size))
        return takeSIDData(data, size: size)
    }
}
