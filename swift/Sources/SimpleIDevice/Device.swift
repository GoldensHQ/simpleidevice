import CSimpleIDevice

/// Transport preference, mirroring `sid_connection_t`.
public enum Connection: Int32, Sendable {
    case any = 0
    case usb = 1
    case network = 2

    var cValue: sid_connection_t {
        switch self {
        case .any: return SID_CONNECTION_ANY
        case .usb: return SID_CONNECTION_USB
        case .network: return SID_CONNECTION_NETWORK
        }
    }

    init(_ value: sid_connection_t) {
        switch value {
        case SID_CONNECTION_USB: self = .usb
        case SID_CONNECTION_NETWORK: self = .network
        default: self = .any
        }
    }
}

/// One device from `listDevices()`.
public struct DeviceEntry: Equatable, Sendable {
    public let udid: String
    public let connection: Connection

    public init(udid: String, connection: Connection) {
        self.udid = udid
        self.connection = connection
    }

    public var serial: String { udid }
    public var isUSB: Bool { connection == .usb }
    public var isNetwork: Bool { connection == .network }
    public var connectionType: String { connection == .network ? "Network" : "USB" }
}

/// Takes a snapshot of the devices known to usbmuxd.
public func listDevices() throws -> [DeviceEntry] {
    var list: OpaquePointer? = nil
    try sidCheck(sid_device_list_new(&list))
    guard let list else { return [] }
    defer { sid_device_list_free(list) }
    let count = sid_device_list_count(list)
    var entries: [DeviceEntry] = []
    entries.reserveCapacity(count)
    for index in 0..<count {
        var udid: UnsafePointer<CChar>? = nil
        var connection: sid_connection_t = SID_CONNECTION_ANY
        try sidCheck(sid_device_list_get(list, index, &udid, &connection))
        if let udid {
            entries.append(DeviceEntry(udid: String(cString: udid), connection: Connection(connection)))
        }
    }
    return entries
}

/// Alias kept for symmetry with the Python package.
public func deviceList() throws -> [DeviceEntry] {
    try listDevices()
}

/// A connected device with a lazily opened lockdownd session.
public final class Device {
    private var handle: OpaquePointer?
    private var services: [AnyObject] = []

    public init(udid: String? = nil, connection: Connection = .any) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_device_new(&newHandle, udid, connection.cValue))
        self.handle = newHandle
    }

    init(taking handle: OpaquePointer?) {
        self.handle = handle
    }

    deinit {
        close()
    }

    public var isClosed: Bool { handle == nil }

    /// Closes all services opened from this device and frees the device.
    public func close() {
        for service in services.reversed() {
            if let closable = service as? ClosedByDevice {
                closable.closeForDevice()
            }
        }
        services.removeAll()
        if let handle {
            sid_device_free(handle)
            self.handle = nil
        }
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "device is closed")
            }
            return handle
        }
    }

    private func track<T: AnyObject>(_ service: T) -> T {
        services.append(service)
        return service
    }

    public var udid: String {
        guard let handle, let raw = sid_device_udid(handle) else { return "" }
        return String(cString: raw)
    }

    public var serial: String { udid }

    public var connection: Connection {
        guard let handle else { return .any }
        return Connection(sid_device_connection(handle))
    }

    // MARK: - Lockdown values

    public func getValue(domain: String? = nil, key: String? = nil) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_device_get_value(try rawHandle, domain, key, &node))
        return try PlistValue.take(node)
    }

    public func getInfo() throws -> [String: PlistValue] {
        var node: plist_t? = nil
        try sidCheck(sid_device_get_info(try rawHandle, &node))
        let value = try PlistValue.take(node)
        return value.dictionaryValue ?? [:]
    }

    public func allValues() throws -> [String: PlistValue] {
        try getInfo()
    }

    public func setValue(_ value: PlistValue, domain: String? = nil, key: String? = nil) throws {
        let node = try value.toPlist()
        defer { plist_free(node) }
        try sidCheck(sid_device_set_value(try rawHandle, domain, key, node))
    }

    public func removeValue(domain: String? = nil, key: String? = nil) throws {
        try sidCheck(sid_device_remove_value(try rawHandle, domain, key))
    }

    public func queryType() throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_device_query_type(try rawHandle, &raw))
        return takeSIDString(raw)
    }

    // MARK: - Pairing and sessions

    public func isPaired() throws -> Bool {
        var paired: Int32 = 0
        try sidCheck(sid_device_is_paired(try rawHandle, &paired))
        return paired != 0
    }

    public var paired: Bool {
        (try? isPaired()) ?? false
    }

    public func pair() throws {
        try sidCheck(sid_device_pair(try rawHandle))
    }

    public func validatePair() throws {
        try sidCheck(sid_device_validate_pair(try rawHandle))
    }

    public func unpair() throws {
        try sidCheck(sid_device_unpair(try rawHandle))
    }

    public func startService(identifier: String, escrowBag: Bool = false) throws -> (port: UInt16, sslEnabled: Bool) {
        var port: UInt16 = 0
        var ssl: UInt8 = 0
        let handle = try rawHandle
        if escrowBag {
            try sidCheck(sid_device_start_service_with_escrow_bag(handle, identifier, &port, &ssl))
        } else {
            try sidCheck(sid_device_start_service(handle, identifier, &port, &ssl))
        }
        return (port, ssl != 0)
    }

    public func startSession(hostID: String? = nil) throws -> (sessionID: String, sslEnabled: Bool) {
        var raw: UnsafeMutablePointer<CChar>? = nil
        var ssl: Int32 = 0
        try sidCheck(sid_device_start_session(try rawHandle, hostID, &raw, &ssl))
        return (takeSIDString(raw), ssl != 0)
    }

    public func stopSession(sessionID: String) throws {
        try sidCheck(sid_device_stop_session(try rawHandle, sessionID))
    }

    // MARK: - Typed services

    public func afc() throws -> AfcService {
        try track(AfcService(device: self))
    }

    public func installationProxy() throws -> InstallationProxyService {
        try track(InstallationProxyService(device: self))
    }

    public func houseArrest(bundleID: String, documents: Bool = false) throws -> HouseArrestService {
        try track(HouseArrestService(device: self, bundleID: bundleID, documents: documents))
    }

    public func diagnostics() throws -> DiagnosticsService {
        try track(DiagnosticsService(device: self))
    }

    public func springboard() throws -> SpringBoardService {
        try track(SpringBoardService(device: self))
    }

    public func screenshot() throws -> ScreenshotService {
        try track(ScreenshotService(device: self))
    }

    public func syslog() throws -> SyslogService {
        try track(SyslogService(device: self))
    }

    public func notificationProxy() throws -> NotificationProxyService {
        try track(NotificationProxyService(device: self))
    }

    public func mobileConfig() throws -> MobileConfigService {
        try track(MobileConfigService(device: self))
    }

    public func misagent() throws -> MisagentService {
        try track(MisagentService(device: self))
    }

    public func mounter() throws -> MounterService {
        try track(MounterService(device: self))
    }

    public func heartbeat() throws -> HeartbeatService {
        try track(HeartbeatService(device: self))
    }

    public func debugserver() throws -> DebugserverService {
        try track(DebugserverService(device: self))
    }

    public func debugserver(serviceName: String) throws -> DebugserverService {
        try track(DebugserverService(device: self, serviceName: serviceName))
    }

    public func restore() throws -> RestoreService {
        try track(RestoreService(device: self))
    }

    public func fileRelay() throws -> FileRelayService {
        try track(FileRelayService(device: self))
    }

    public func mobileactivation() throws -> MobileactivationService {
        try track(MobileactivationService(device: self))
    }

    public func companionProxy() throws -> CompanionProxyService {
        try track(CompanionProxyService(device: self))
    }

    public func preboard() throws -> PreboardService {
        try track(PreboardService(device: self))
    }
}

/// Alias for callers used to pymobiledevice3's name.
public typealias LockdownClient = Device

protocol ClosedByDevice: AnyObject {
    func closeForDevice()
}
