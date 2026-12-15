import CSimpleIDevice
import Foundation

/// Apple Developer Portal session for free-account sideloading.
public final class Developer {
    private var handle: OpaquePointer?
    private let anisette: Anisette?

    public init(adsid: String, xcodeToken: String, anisette: Anisette) throws {
        self.anisette = anisette
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_developer_new(&newHandle, adsid, xcodeToken, try anisette.rawHandle))
        self.handle = newHandle
    }

    /// Creates a session from a signed-in Apple ID.
    public init(appleID: AppleID) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_developer_new_from_apple_id(&newHandle, try appleID.rawHandle))
        self.handle = newHandle
        self.anisette = nil
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "Developer is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_developer_free(handle)
            self.handle = nil
        }
    }

    /// Fetches the teams available to this account as a plist array.
    public func listTeams() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_developer_list_teams(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Registers a device (by UDID) with the given team.
    public func registerDevice(teamID: String, udid: String, name: String? = nil, platform: String? = nil) throws {
        try sidCheck(sid_developer_register_device(try rawHandle, teamID, udid, name, platform))
    }

    /// Creates (or re-issues) a free development certificate for `teamID`.
    public func createCertificate(teamID: String, machineName: String? = nil) throws -> (certificatePEM: String, privateKeyPEM: String) {
        var certificate: UnsafeMutablePointer<CChar>? = nil
        var key: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_developer_create_certificate(try rawHandle, teamID, machineName, &certificate, &key))
        let certPEM = takeCString(certificate) { sid_developer_free_string($0) }
        let keyPEM = takeCString(key) { sid_developer_free_string($0) }
        return (certPEM, keyPEM)
    }

    /// Makes sure the team has an explicit App ID for `identifier`.
    public func ensureAppID(teamID: String, identifier: String, name: String? = nil) throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_developer_ensure_app_id(try rawHandle, teamID, identifier, name, &raw))
        return takeCString(raw) { sid_developer_free_string($0) }
    }

    /// Downloads the team provisioning profile for `appIDID`.
    public func downloadProfile(teamID: String, appIDID: String) throws -> Data {
        var raw: UnsafeMutablePointer<CChar>? = nil
        var length: Int = 0
        try sidCheck(sid_developer_download_profile(try rawHandle, teamID, appIDID, &raw, &length))
        guard let raw, length > 0 else {
            if let raw { sid_developer_free_string(raw) }
            return Data()
        }
        defer { sid_developer_free_string(raw) }
        return Data(bytes: raw, count: length)
    }
}

/// Aliases matching the Python package.
public typealias DeveloperPortal = Developer
