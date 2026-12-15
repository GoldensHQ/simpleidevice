import CSimpleIDevice

/// One entry of the SideStore anisette server list.
public struct AnisetteServerInfo: Equatable, Sendable {
    public let name: String
    public let address: String
    public let kind: Int32

    public init(name: String, address: String, kind: Int32) {
        self.name = name
        self.address = address
        self.kind = kind
    }
}

/// Fetches the SideStore anisette server list.
public func fetchAnisetteServers() throws -> [AnisetteServerInfo] {
    var serverPointer: UnsafeMutablePointer<sid_anisette_server_t>? = nil
    var count: Int = 0
    try sidCheck(sid_anisette_fetch_servers(&serverPointer, &count))
    guard let serverPointer, count > 0 else {
        if let serverPointer { sid_anisette_servers_free(serverPointer, count) }
        return []
    }
    defer { sid_anisette_servers_free(serverPointer, count) }
    var servers: [AnisetteServerInfo] = []
    servers.reserveCapacity(count)
    for index in 0..<count {
        let entry = serverPointer[index]
        let name = entry.name.map { String(cString: $0) } ?? ""
        let address = entry.address.map { String(cString: $0) } ?? ""
        servers.append(AnisetteServerInfo(name: name, address: address, kind: entry.kind))
    }
    return servers
}

/// Alias kept for symmetry with the Python package.
public func fetchServers() throws -> [AnisetteServerInfo] {
    try fetchAnisetteServers()
}

/// Remote Anisette V3 provider.
public final class Anisette {
    private var handle: OpaquePointer?

    public init(urls: [String]? = nil, statePath: String? = nil) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_anisette_new(&newHandle))
        self.handle = newHandle
        if let urls { try setURLs(urls) }
        if let statePath { try setStatePath(statePath) }
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "Anisette is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_anisette_free(handle)
            self.handle = nil
        }
    }

    /// Uses explicit server URLs instead of the SideStore list.
    public func setURLs(_ urls: [String]) throws {
        let handle = try rawHandle
        try withCStringArray(urls) { array in
            _ = try sidCheck(sid_anisette_set_urls(handle, array, urls.count))
        }
    }

    /// Loads the SideStore list into this provider.
    public func loadServers() throws {
        try sidCheck(sid_anisette_load_servers(try rawHandle))
    }

    /// Sets the provisioning state cache path.
    public func setStatePath(_ path: String) throws {
        try sidCheck(sid_anisette_set_state_path(try rawHandle, path))
    }

    /// GET /v3/client_info of the active server.
    public func getClientInfo() throws -> (clientInfo: String?, userAgent: String?) {
        var info: UnsafeMutablePointer<CChar>? = nil
        var agent: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_anisette_get_client_info(try rawHandle, &info, &agent))
        let infoText = info.map { String(cString: $0) }
        let agentText = agent.map { String(cString: $0) }
        if let info { sid_anisette_free_string(info) }
        if let agent { sid_anisette_free_string(agent) }
        return (infoText, agentText)
    }

    /// Obtains anisette headers as a plist dictionary.
    public func getHeaders() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_anisette_get_headers(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Builds the GrandSlam "client provided data" dictionary.
    public func getCPD() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_anisette_get_cpd(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Refreshes the machine data after Apple reports an anisette resync.
    public func resync(sim: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_anisette_resync(try rawHandle, sim, &node))
        return try PlistValue.take(node)
    }
}

/// Reason a two-factor prompt is shown.
public enum TwoFactorKind: Sendable {
    case device
    case sms
}

/// Details passed to a two-factor prompt.
public struct TwoFactorRequest: Sendable {
    public let kind: TwoFactorKind
    public let details: PlistValue

    public var isDevice: Bool { kind == .device }
    public var isSMS: Bool { kind == .sms }
}

private typealias TwoFactorHandler = (TwoFactorRequest) -> String?

private let twoFactorTrampoline: sid_two_factor_callback_t = { requestPointer, answer, answerLength, user in
    guard let requestPointer,
          let handler = callbackBox(user, as: TwoFactorHandler.self)?.handler else {
        return SID_E_CANCELLED
    }
    let request = requestPointer.pointee
    let kind: TwoFactorKind = request.kind == SID_2FA_DEVICE ? .device : .sms
    let details = (try? PlistValue.fromPlist(request.details)) ?? .null
    guard let response = handler(TwoFactorRequest(kind: kind, details: details)) else {
        return SID_E_CANCELLED
    }
    guard let answer, answerLength > 0 else {
        return SID_E_SUCCESS
    }
    let bytes = Array(response.utf8)
    let count = min(bytes.count, answerLength - 1)
    for index in 0..<count {
        answer[index] = CChar(bitPattern: bytes[index])
    }
    answer[count] = 0
    return SID_E_SUCCESS
}

/// A signed-in Apple ID, usable to request developer app tokens.
public final class AppleID {
    private var handle: OpaquePointer?
    private let anisette: Anisette
    private var twoFactorBox: CallbackBox<TwoFactorHandler>?

    public init(appleID: String,
                anisette: Anisette,
                twoFactor: ((TwoFactorRequest) -> String?)? = nil) throws {
        self.anisette = anisette
        var callback: sid_two_factor_callback_t? = nil
        var user: UnsafeMutableRawPointer? = nil
        if let twoFactor {
            let box = CallbackBox(twoFactor)
            self.twoFactorBox = box
            callback = twoFactorTrampoline
            user = callbackUserPointer(box)
        }
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_apple_id_new(&newHandle, appleID, try anisette.rawHandle, callback, user))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "AppleID is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_apple_id_free(handle)
            self.handle = nil
        }
        twoFactorBox = nil
    }

    /// Performs the GrandSlam login, including any two-factor challenge.
    public func login(password: String) throws {
        try sidCheck(sid_apple_id_login(try rawHandle, password))
    }

    /// Returns the App Store token used by the certificate flow.
    public func getAppToken(app: String) throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_apple_id_get_app_token(try rawHandle, app, &raw))
        return takeCString(raw) { sid_apple_id_free_string($0) }
    }

    /// Returns the signed-in personalisation data (plist dictionary).
    public func getSPD() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_apple_id_get_spd(try rawHandle, &node))
        return try PlistValue.take(node)
    }
}

/// Aliases matching the Python package.
public typealias AnisetteProvider = Anisette
public typealias AnisetteV3 = Anisette
public typealias AppleId = AppleID
