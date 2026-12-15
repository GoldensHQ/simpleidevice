import CSimpleIDevice

/// Optional system keyring storage for secrets (libsecret, Keychain or WinCred).
public enum Keyring {
    /// Conventional service name used by the CLI and sideloading helpers.
    public static let defaultService = "simpleidevice.appleid"

    /// True when this build has a usable system keyring backend.
    public static func available() -> Bool {
        sid_keyring_available() != 0
    }

    /// Backend name ("libsecret", "keychain", "wincred"), or nil when unavailable.
    public static func backend() -> String? {
        guard let raw = sid_keyring_backend() else { return nil }
        return String(cString: raw)
    }

    /// Stores (or replaces) a secret under (service, account).
    public static func setSecret(account: String, secret: String, service: String = defaultService) throws {
        try sidCheck(sid_keyring_set(service, account, secret))
    }

    /// Retrieves a stored secret.
    public static func getSecret(account: String, service: String = defaultService) throws -> String {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_keyring_get(service, account, &raw))
        return takeCString(raw) { sid_keyring_free_string($0) }
    }

    /// Removes a secret. Throws SID_E_NOT_FOUND when the item does not exist.
    public static func deleteSecret(account: String, service: String = defaultService) throws {
        try sidCheck(sid_keyring_delete(service, account))
    }
}
