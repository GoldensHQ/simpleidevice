import CSimpleIDevice
import Foundation

// MARK: - Classic pair record

/// A classic lockdownd pair record (the plist stored by usbmuxd/iTunes).
public final class PairRecord {
    private var handle: OpaquePointer?

    fileprivate init(handle: OpaquePointer?) {
        self.handle = handle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "PairRecord is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_pair_record_free(handle)
            self.handle = nil
        }
    }

    /// Parses a lockdownd pair record from plist bytes (XML or binary).
    public static func fromBytes(_ data: Data) throws -> PairRecord {
        var newHandle: OpaquePointer? = nil
        _ = try data.withUnsafeBytes { buffer in
            try sidCheck(sid_pair_record_from_bytes(buffer.baseAddress, buffer.count, &newHandle))
        }
        guard let newHandle else {
            throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "could not parse pair record")
        }
        return PairRecord(handle: newHandle)
    }

    /// Reads a lockdownd pair record from a file.
    public static func read(path: String) throws -> PairRecord {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_pair_record_read(path, &newHandle))
        guard let newHandle else {
            throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "could not read pair record")
        }
        return PairRecord(handle: newHandle)
    }

    /// Serialises the pair record to plist bytes.
    public func toBytes() throws -> Data {
        var pointer: UnsafeMutableRawPointer? = nil
        var size = 0
        try sidCheck(sid_pair_record_to_bytes(try rawHandle, &pointer, &size))
        return takeSIDData(pointer, size: UInt64(size))
    }

    /// Writes the pair record to a file.
    public func write(to path: String) throws {
        try sidCheck(sid_pair_record_write(try rawHandle, path))
    }

    /// Reads a string value by key (for example `"UDID"` or `"HostID"`).
    public func string(forKey key: String) throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_pair_record_get_string(try rawHandle, key, &raw))
        return takeSIDString(raw)
    }
}

// MARK: - RemotePairing pairing file

/// A RemotePairing pairing file (Ed25519 key + host identifier).
public final class RemotePairingPairing {
    private var handle: OpaquePointer?

    fileprivate init(handle: OpaquePointer?) {
        self.handle = handle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG,
                                         message: "RemotePairingPairing is closed")
            }
            return handle
        }
    }

    /// The pairing identifier (owned by the handle).
    public var identifier: String {
        guard let handle, let raw = sid_rp_pairing_identifier(handle) else { return "" }
        return String(cString: raw)
    }

    public func close() {
        if let handle {
            sid_rp_pairing_free(handle)
            self.handle = nil
        }
    }

    /// Parses a RemotePairing pairing file from plist bytes.
    public static func fromBytes(_ data: Data) throws -> RemotePairingPairing {
        var newHandle: OpaquePointer? = nil
        _ = try data.withUnsafeBytes { buffer in
            try sidCheck(sid_rp_pairing_from_bytes(buffer.baseAddress, buffer.count, &newHandle))
        }
        guard let newHandle else {
            throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "could not parse pairing file")
        }
        return RemotePairingPairing(handle: newHandle)
    }

    /// Reads a RemotePairing pairing file from disk.
    public static func read(path: String) throws -> RemotePairingPairing {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_rp_pairing_read(path, &newHandle))
        guard let newHandle else {
            throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "could not read pairing file")
        }
        return RemotePairingPairing(handle: newHandle)
    }

    /// Generates a new pairing file for a host name (UUIDv3 identifier).
    public static func generate(hostname: String = "simpleidevice") throws -> RemotePairingPairing {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_rp_pairing_generate(hostname, &newHandle))
        guard let newHandle else {
            throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "could not generate pairing file")
        }
        return RemotePairingPairing(handle: newHandle)
    }

    /// Serialises the pairing file to XML plist bytes.
    public func toBytes() throws -> Data {
        var pointer: UnsafeMutableRawPointer? = nil
        var size = 0
        try sidCheck(sid_rp_pairing_to_bytes(try rawHandle, &pointer, &size))
        return takeSIDData(pointer, size: UInt64(size))
    }

    /// Writes the pairing file to disk.
    public func write(to path: String) throws {
        try sidCheck(sid_rp_pairing_write(try rawHandle, path))
    }

    /// Sets the 16-byte altIRK returned by a wireless pairing exchange.
    public func setAltIRK(_ data: Data) throws {
        guard data.count == 16 else {
            throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "alt_irk must be 16 bytes")
        }
        _ = try data.withUnsafeBytes { buffer in
            try sidCheck(sid_rp_pairing_set_alt_irk(try rawHandle, buffer.baseAddress, 16))
        }
    }

    /// Clears any stored altIRK before a fresh pairing exchange.
    public func clearAltIRK() throws {
        try sidCheck(sid_rp_pairing_clear_alt_irk(try rawHandle))
    }
}

// MARK: - Wireless pairing exchanges

/// Device identity returned by a RemotePairing pairing exchange.
public struct RemotePairingPeerDevice: Sendable, Equatable {
    public let name: String?
    public let model: String?
    public let udid: String?
    public let accountID: String?
    public let altIRK: Data

    public init(name: String?, model: String?, udid: String?,
                accountID: String?, altIRK: Data) {
        self.name = name
        self.model = model
        self.udid = udid
        self.accountID = accountID
        self.altIRK = altIRK
    }
}

private func takePeer(_ pointer: UnsafeMutablePointer<sid_rp_peer_device_t>?) -> RemotePairingPeerDevice? {
    guard let pointer else { return nil }
    defer { sid_rp_peer_device_free(pointer) }
    let raw = pointer.pointee
    let altIRK = withUnsafeBytes(of: raw.alt_irk) { Data($0) }
    return RemotePairingPeerDevice(
        name: raw.name.map { String(cString: $0) },
        model: raw.model.map { String(cString: $0) },
        udid: raw.udid.map { String(cString: $0) },
        accountID: raw.account_id.map { String(cString: $0) },
        altIRK: altIRK
    )
}

let rpPinRequestTrampoline: sid_rp_pin_request_cb_t = { user in
    guard let handler = callbackBox(user, as: (() -> String?).self)?.handler else {
        return nil
    }
    guard let pin = handler() else { return nil }
    return strdup(pin)
}

/// Pairs with a device that listens for host-initiated RemotePairing.
///
/// Performs pair-verify, and when the device does not know `pairing` yet runs
/// the SRP pair-setup (M1-M6). The pairing file is updated in place and the
/// device identity is returned. Persist `pairing` with `write(to:)`.
public func pairNetwork(host: String,
                        port: UInt16 = 49152,
                        hostName: String,
                        pairing: RemotePairingPairing,
                        pinProvider: (() -> String?)? = nil,
                        timeoutMs: Int = 10000) throws -> RemotePairingPeerDevice? {
    var callback: sid_rp_pin_request_cb_t? = nil
    var user: UnsafeMutableRawPointer? = nil
    var box: CallbackBox<() -> String?>? = nil
    if let pinProvider {
        let created = CallbackBox(pinProvider)
        box = created
        callback = rpPinRequestTrampoline
        user = callbackUserPointer(created)
    }
    var peerPointer: UnsafeMutablePointer<sid_rp_peer_device_t>? = nil
    try withExtendedLifetime(box) {
        try sidCheck(sid_rp_pair_network(host,
                                         port,
                                         hostName,
                                         try pairing.rawHandle,
                                         callback,
                                         user,
                                         Int32(timeoutMs),
                                         &peerPointer))
    }
    return takePeer(peerPointer)
}

/// Pairs with a device over its lockdown RemotePairing control channel.
///
/// Promptless: `com.apple.dt.remotepairingdeviced.lockdown` only lends itself
/// to an already-paired host, so pair-setup needs no on-device consent and
/// no PIN. The pairing file is updated in place; persist it with
/// `write(to:)`.
public func pairLockdown(device: Device,
                         hostName: String,
                         pairing: RemotePairingPairing,
                         timeoutMs: Int = 30000) throws -> RemotePairingPeerDevice? {
    var peerPointer: UnsafeMutablePointer<sid_rp_peer_device_t>? = nil
    try sidCheck(sid_rp_pair_lockdown(try device.rawHandle,
                                      hostName,
                                      try pairing.rawHandle,
                                      Int32(timeoutMs),
                                      &peerPointer))
    return takePeer(peerPointer)
}

/// Bonjour details reported once a pairable host is listening.
public struct PairableHostReady: Sendable, Equatable {
    /// Stable pairing identifier; also the mDNS service instance name.
    public let serviceIdentifier: String
    /// The TCP port the pairable host is listening on.
    public let port: UInt16
    /// Full `_remotepairing-pairable-host._tcp` TXT record key/value pairs,
    /// including `authTag`, `flags`, `ver` and `minVer`.
    public let txt: [String: String]

    public init(serviceIdentifier: String, port: UInt16, txt: [String: String]) {
        self.serviceIdentifier = serviceIdentifier
        self.port = port
        self.txt = txt
    }
}

private final class PairableHostContext {
    let onReady: ((PairableHostReady) -> Void)?
    let onPin: (String) -> Void

    init(onReady: ((PairableHostReady) -> Void)?, onPin: @escaping (String) -> Void) {
        self.onReady = onReady
        self.onPin = onPin
    }
}

let pairableHostReadyTrampoline: sid_pairable_host_ready_cb_t = {
    serviceIdentifier, port, keys, values, count, user in
    guard let user else { return }
    let context = Unmanaged<PairableHostContext>.fromOpaque(user).takeUnretainedValue()
    guard let onReady = context.onReady else { return }
    var txt: [String: String] = [:]
    if let keys, let values {
        for index in 0..<Int(count) {
            guard let key = keys[index], let value = values[index] else { continue }
            txt[String(cString: key)] = String(cString: value)
        }
    }
    let identifier = serviceIdentifier.map { String(cString: $0) } ?? ""
    onReady(PairableHostReady(serviceIdentifier: identifier, port: port, txt: txt))
}

let pairableHostPinTrampoline: sid_pairable_host_pin_cb_t = { pin, user in
    guard let user else { return }
    let context = Unmanaged<PairableHostContext>.fromOpaque(user).takeUnretainedValue()
    let value = pin.map { String(cString: $0) } ?? ""
    context.onPin(value)
}

/// Result of a device-initiated pairing on a pairable host.
public struct PairableHostResult {
    public let pairing: RemotePairingPairing
    public let peer: RemotePairingPeerDevice?
    public let hostAltIRK: Data
    public let actualPort: UInt16
    /// Stable pairing identifier / mDNS service name.
    public let serviceIdentifier: String
}

/// Accepts one device-initiated pairing (iOS 27+ "pairable host").
///
/// Listens on `port` (0 selects a free port) and blocks until a device connects
/// and completes pair-setup. When `onReady` is supplied it is called after the
/// listener is bound, with the service identifier, the actual port and the full
/// `_remotepairing-pairable-host._tcp` TXT records (including `authTag`). The
/// caller advertises that service over Bonjour (`NetService` on iOS) so the
/// device's RemotePairing daemon can discover it.
///
/// - Parameters:
///   - pairingPath: if this names an existing pairing file, its host key pair
///     and identifier are reused; on success the updated pairing file is
///     written there. Omit to keep the pairing in memory only.
///   - hostAltIRK: the 16-byte host altIRK returned by a previous run; reuse it
///     so a device that already paired recognises this host. Omit to generate a
///     fresh one.
///   - bindAddress: IPv4 address to bind; defaults to `0.0.0.0`.
public func acceptPairableHost(name: String,
                               model: String,
                               port: UInt16 = 0,
                               pairingPath: String? = nil,
                               hostAltIRK: Data? = nil,
                               bindAddress: String? = nil,
                               onReady: ((PairableHostReady) -> Void)? = nil,
                               onPin: @escaping (String) -> Void) throws -> PairableHostResult {
    if let hostAltIRK, hostAltIRK.count != 16 {
        throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "alt_irk must be 16 bytes")
    }

    let context = PairableHostContext(onReady: onReady, onPin: onPin)
    let user = Unmanaged.passUnretained(context).toOpaque()
    let strings = CStringPool()

    var options = sid_pairable_host_options_t()
    options.name = strings.add(name)
    options.model = strings.add(model)
    options.bind_address = strings.add(bindAddress)
    options.port = port
    options.pairing_path = strings.add(pairingPath)
    options.ready_callback = onReady == nil ? nil : pairableHostReadyTrampoline
    options.pin_callback = pairableHostPinTrampoline
    options.user = user

    var actualPort: UInt16 = 0
    var hostAltIRKOut = [UInt8](repeating: 0, count: 16)
    var peerPointer: UnsafeMutablePointer<sid_rp_peer_device_t>? = nil
    var pairingHandle: OpaquePointer? = nil

    func run(hostAltIRKPointer: UnsafePointer<UInt8>?) throws {
        options.host_alt_irk = hostAltIRKPointer
        try hostAltIRKOut.withUnsafeMutableBufferPointer { altIRKBuffer in
            try sidCheck(sid_pairable_host_accept_with_options(&options,
                                                               &actualPort,
                                                               altIRKBuffer.baseAddress,
                                                               &peerPointer,
                                                               &pairingHandle))
        }
    }

    try withExtendedLifetime(context) {
        try withExtendedLifetime(strings) {
            if let hostAltIRK {
                try hostAltIRK.withUnsafeBytes { raw in
                    try run(hostAltIRKPointer: raw.bindMemory(to: UInt8.self).baseAddress)
                }
            } else {
                try run(hostAltIRKPointer: nil)
            }
        }
    }

    guard let pairingHandle else {
        throw SimpleIDeviceError(code: SID_E_PROTOCOL, message: "pairing was not returned")
    }
    let pairing = RemotePairingPairing(handle: pairingHandle)
    return PairableHostResult(pairing: pairing,
                              peer: takePeer(peerPointer),
                              hostAltIRK: Data(hostAltIRKOut),
                              actualPort: actualPort,
                              serviceIdentifier: pairing.identifier)
}

/// Computes the 6-byte mDNS authTag for an altIRK and service identifier.
public func authTag(altIRK: Data, serviceIdentifier: String) throws -> Data {
    guard altIRK.count == 16 else {
        throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "alt_irk must be 16 bytes")
    }
    var tag = [UInt8](repeating: 0, count: 6)
    let code: sid_error_t = altIRK.withUnsafeBytes { irkBuffer in
        tag.withUnsafeMutableBufferPointer { tagBuffer in
            sid_rp_auth_tag(irkBuffer.bindMemory(to: UInt8.self).baseAddress,
                            serviceIdentifier,
                            tagBuffer.baseAddress)
        }
    }
    try sidCheck(code)
    return Data(tag)
}

// MARK: - Tunnel

/// An established RemotePairing tunnel (TLS-PSK CDTunnel) to RSD.
public final class RemotePairingTunnel {
    private var handle: OpaquePointer?

    public init(host: String,
                port: UInt16 = 49152,
                pairing: RemotePairingPairing,
                timeoutMs: Int = 10000) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_tunnel_create_rppairing(host,
                                                 port,
                                                 try pairing.rawHandle,
                                                 Int32(timeoutMs),
                                                 &newHandle))
        self.handle = newHandle
    }

    fileprivate init(handle: OpaquePointer?) {
        self.handle = handle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "tunnel is closed")
            }
            return handle
        }
    }

    /// RSD port reported by the device's CDTunnel handshake.
    public var rsdPort: UInt16 {
        guard let handle else { return 0 }
        return sid_tunnel_rsd_port(handle)
    }

    /// Transfers ownership to `Device(tunnel:)`.
    func consumeHandle() throws -> OpaquePointer {
        let current = try rawHandle
        handle = nil
        return current
    }

    public func close() {
        if let handle {
            sid_tunnel_free(handle)
            self.handle = nil
        }
    }
}

// MARK: - Device extension

extension Device {
    /// Opens a device through a RemotePairing tunnel (iOS 17+).
    ///
    /// The tunnel is consumed whether this call succeeds or fails.
    public convenience init(tunnel: RemotePairingTunnel) throws {
        var newHandle: OpaquePointer? = nil
        let tunnelHandle = try tunnel.consumeHandle()
        try sidCheck(sid_device_new_rsd(tunnelHandle, &newHandle))
        self.init(taking: newHandle)
    }

    /// Opens a network device using classic lockdownd over TCP.
    public convenience init(host: String,
                            port: UInt16 = 62078,
                            pairRecord: PairRecord) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_device_new_tcp(host, port, try pairRecord.rawHandle, &newHandle))
        self.init(taking: newHandle)
    }
}
