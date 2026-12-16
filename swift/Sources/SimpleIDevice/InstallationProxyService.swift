import CSimpleIDevice

/// `com.apple.mobile.installation_proxy`.
public final class InstallationProxyService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_instproxy_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "InstallationProxyService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_instproxy_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Lists installed applications as plist dictionaries.
    public func listApps() throws -> [PlistValue] {
        var node: plist_t? = nil
        try sidCheck(sid_instproxy_list_apps(try rawHandle, &node))
        return try PlistValue.take(node).arrayValue ?? []
    }

    public func browse() throws -> [PlistValue] {
        try listApps()
    }

    /// Looks up specific bundles.
    public func lookup(bundleIDs: [String]) throws -> [PlistValue] {
        var node: plist_t? = nil
        let handle = try rawHandle
        try withCStringArray(bundleIDs) { array in
            _ = try sidCheck(sid_instproxy_lookup(handle, array, &node))
        }
        return try PlistValue.take(node).arrayValue ?? []
    }

    private func runWithLog(_ log: LogHandler?, _ body: (sid_log_cb_t?, UnsafeMutableRawPointer?) throws -> Void) throws {
        guard let log else {
            try body(nil, nil)
            return
        }
        let box = CallbackBox(log)
        try body(logTrampoline, callbackUserPointer(box))
        withExtendedLifetime(box) {}
    }

    public func install(packagePath: String, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_install(handle, packagePath, callback, user))
        }
    }

    /// Installs a device-side package path with explicit ClientOptions.
    public func install(packagePath: String, options: PlistValue?, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        var node: plist_t? = nil
        if let options {
            node = try options.toPlist()
        }
        defer { if let node { plist_free(node) } }
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_install_with_options(handle, packagePath, node, callback, user))
        }
    }

    public func upgrade(packagePath: String, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_upgrade(handle, packagePath, callback, user))
        }
    }

    /// Stages and installs a host-side `.ipa` or `.app` package.
    public func installPackage(_ packagePath: String, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_install_package(handle, packagePath, callback, user))
        }
    }

    public func installFromLocal(_ packagePath: String, log: LogHandler? = nil) throws {
        try installPackage(packagePath, log: log)
    }

    public func upgradePackage(_ packagePath: String, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_upgrade_package(handle, packagePath, callback, user))
        }
    }

    public func uninstall(bundleID: String, log: LogHandler? = nil) throws {
        let handle = try rawHandle
        try runWithLog(log) { callback, user in
            try sidCheck(sid_instproxy_uninstall(handle, bundleID, callback, user))
        }
    }

    public func getPath(bundleID: String) throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_instproxy_get_path(try rawHandle, bundleID, &raw))
        return takeSIDString(raw)
    }

    public func checkCapabilities(_ capabilities: [String]) throws -> PlistValue {
        var node: plist_t? = nil
        let handle = try rawHandle
        try withCStringArray(capabilities) { array in
            _ = try sidCheck(sid_instproxy_check_capabilities(handle, array, &node))
        }
        return try PlistValue.take(node)
    }
}
