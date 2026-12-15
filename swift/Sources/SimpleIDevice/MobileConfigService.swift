import CSimpleIDevice

/// `com.apple.mobile.MCInstall` (cloud configuration, profiles).
public final class MobileConfigService: ClosedByDevice {
    public static let serviceName = "com.apple.mobile.MCInstall"

    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_mobileconfig_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "MobileConfigService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_mobileconfig_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Sends one MCInstall request dictionary and returns the device's reply.
    public func request(_ request: PlistValue) throws -> PlistValue {
        let requestNode = try request.toPlist()
        defer { plist_free(requestNode) }
        var response: plist_t? = nil
        try sidCheck(sid_mobileconfig_request(try rawHandle, requestNode, &response))
        return try PlistValue.take(response)
    }

    /// Reads the cloud (supervision) configuration, or nil when none is set.
    public func getCloudConfiguration() throws -> PlistValue? {
        var node: plist_t? = nil
        try sidCheck(sid_mobileconfig_get_cloud_configuration(try rawHandle, &node))
        guard let node else { return nil }
        return try PlistValue.take(node)
    }

    /// Writes the cloud (supervision) configuration dictionary.
    public func setCloudConfiguration(_ configuration: PlistValue) throws {
        let node = try configuration.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_mobileconfig_set_cloud_configuration(try rawHandle, node))
    }
}
