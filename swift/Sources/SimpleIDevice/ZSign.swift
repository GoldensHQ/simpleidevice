import CSimpleIDevice

/// Signing options for `ZSign.sign(inputPath:outputPath:options:)`.
public struct ZSignOptions {
    /// Certificate file (PEM or DER).
    public var certFile: String?
    /// Private key file or PKCS#12 bundle.
    public var pkeyFile: String?
    /// Mobile provisioning profile.
    public var provFile: String?
    /// Password for the private key or PKCS#12 bundle.
    public var password: String?
    /// Perform ad-hoc signing only.
    public var adhoc: Bool = false
    /// Override the bundle identifier.
    public var bundleID: String?
    /// Override the bundle version.
    public var bundleVersion: String?
    /// Override the display name.
    public var displayName: String?
    /// Override the entitlements file.
    public var entitlementsFile: String?
    /// Scratch space; nil uses the system temporary directory.
    public var tempFolder: String?
    /// Emit a SHA256 code directory (the default).
    public var sha256Only: Bool = true
    /// Also emit SHA1 for old iOS versions.
    public var legacySHA1: Bool = false

    public init() {}
}

/// IPA signing through the vendored zsign engine.
public enum ZSign {
    /// Signs an .ipa archive or extracted .app directory.
    public static func sign(inputPath: String, outputPath: String, options: ZSignOptions = ZSignOptions()) throws {
        var c = sid_zsign_options_t()
        let pool = CStringPool()
        c.cert_file = pool.add(options.certFile)
        c.pkey_file = pool.add(options.pkeyFile)
        c.prov_file = pool.add(options.provFile)
        c.password = pool.add(options.password)
        c.adhoc = options.adhoc ? 1 : 0
        c.bundle_id = pool.add(options.bundleID)
        c.bundle_version = pool.add(options.bundleVersion)
        c.display_name = pool.add(options.displayName)
        c.entitlements_file = pool.add(options.entitlementsFile)
        c.temp_folder = pool.add(options.tempFolder)
        c.sha256_only = options.sha256Only ? 1 : 0
        c.legacy_sha1 = options.legacySHA1 ? 1 : 0
        try withExtendedLifetime(pool) {
            _ = try sidCheck(sid_zsign_sign(inputPath, outputPath, &c))
        }
    }
}
