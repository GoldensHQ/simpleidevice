import CSimpleIDevice

/// `com.apple.mobile.diagnostics_relay`.
public final class DiagnosticsService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_diagnostics_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "DiagnosticsService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_diagnostics_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Requests a diagnostics blob, for example `"All"`, `"Battery"`, `"NAND"`.
    public func request(_ type: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_diagnostics_request(try rawHandle, type, &node))
        return try PlistValue.take(node)
    }

    public func battery() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_diagnostics_battery(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    public func mobilegestalt(keys: [String]? = nil) throws -> PlistValue {
        var node: plist_t? = nil
        let handle = try rawHandle
        if let keys {
            try withCStringArray(keys) { array in
                let keyList = try PlistValue.array(keys.map { .string($0) }).toPlist()
                defer { plist_free(keyList) }
                try sidCheck(sid_diagnostics_mobilegestalt(handle, keyList, &node))
            }
        } else {
            try sidCheck(sid_diagnostics_mobilegestalt(handle, nil, &node))
        }
        return try PlistValue.take(node)
    }

    public func ioregistryEntry(_ entry: String, entryClass: String? = nil) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_diagnostics_ioregistry_entry(try rawHandle, entry, entryClass, &node))
        return try PlistValue.take(node)
    }

    public func ioregistryPlane(_ plane: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_diagnostics_ioregistry_plane(try rawHandle, plane, &node))
        return try PlistValue.take(node)
    }

    public func restart(displayMessage: Bool = false) throws {
        try sidCheck(sid_diagnostics_restart(try rawHandle, displayMessage ? 1 : 0))
    }

    public func shutdown(displayMessage: Bool = false) throws {
        try sidCheck(sid_diagnostics_shutdown(try rawHandle, displayMessage ? 1 : 0))
    }

    public func sleep() throws {
        try sidCheck(sid_diagnostics_sleep(try rawHandle))
    }

    public func goodbye() throws {
        try sidCheck(sid_diagnostics_goodbye(try rawHandle))
    }
}
