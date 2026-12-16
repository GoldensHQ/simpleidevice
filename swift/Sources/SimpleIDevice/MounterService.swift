import CSimpleIDevice
import Foundation

/// `com.apple.mobile.mobile_image_mounter`: disk image mounting.
public final class MounterService: ClosedByDevice {
    private var handle: OpaquePointer?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_mounter_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "MounterService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_mounter_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    private func withOptionalPlist<T>(_ value: PlistValue?, _ body: (plist_t?) throws -> T) throws -> T {
        guard let value else {
            return try body(nil)
        }
        let node = try value.toPlist()
        defer { plist_free(node) }
        return try body(node)
    }

    /// Lists the mounted images.
    public func devices() throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mounter_copy_devices(try rawHandle, &node))
        return try PlistValue.take(node)
    }

    /// Looks up an image by type, for example `"Developer"` or `"Personalized"`.
    public func lookupImage(_ imageType: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mounter_lookup_image(try rawHandle, imageType, &node))
        return try PlistValue.take(node)
    }

    /// Returns true when an image of `imageType` is mounted.
    public func isImageMounted(_ imageType: String) throws -> Bool {
        var mounted: Int32 = 0
        try sidCheck(sid_mounter_is_image_mounted(try rawHandle, imageType, &mounted))
        return mounted != 0
    }

    /// Uploads an image from memory.
    public func uploadImage(imageType: String,
                            image: Data,
                            signature: Data = Data(),
                            progress: ProgressHandler? = nil) throws {
        let service = try rawHandle
        var box: CallbackBox<ProgressHandler>? = nil
        var callback: sid_progress_cb_t? = nil
        var user: UnsafeMutableRawPointer? = nil
        if let progress {
            let created = CallbackBox(progress)
            box = created
            callback = progressTrampoline
            user = callbackUserPointer(created)
        }

        _ = try image.withUnsafeBytes { imageBuffer in
            try signature.withUnsafeBytes { signatureBuffer in
                try sidCheck(sid_mounter_upload_image(service,
                                                       imageType,
                                                       imageBuffer.baseAddress,
                                                       imageBuffer.count,
                                                       signatureBuffer.baseAddress,
                                                       signatureBuffer.count,
                                                       callback,
                                                       user))
            }
        }
        withExtendedLifetime(box) {}
    }

    /// Mounts an image that was uploaded with `uploadImage(imageType:image:signature:)`.
    @discardableResult
    public func mountImage(imageType: String,
                           signature: Data,
                           trustCache: Data? = nil,
                           infoPlist: PlistValue? = nil,
                           options: PlistValue? = nil) throws -> PlistValue? {
        let service = try rawHandle
        var node: plist_t? = nil
        _ = try withOptionalPlist(infoPlist) { infoNode in
            try withOptionalPlist(options) { optionsNode in
                try signature.withUnsafeBytes { signatureBuffer in
                    func perform(_ trustBuffer: UnsafeRawBufferPointer) throws -> sid_error_t {
                        try sidCheck(sid_mounter_mount_image(service,
                                                              imageType,
                                                              signatureBuffer.baseAddress,
                                                              signatureBuffer.count,
                                                              trustBuffer.baseAddress,
                                                              trustBuffer.count,
                                                              infoNode,
                                                              optionsNode,
                                                              &node))
                    }
                    if let trustCache {
                        return try trustCache.withUnsafeBytes(perform)
                    }
                    return try perform(UnsafeRawBufferPointer(start: nil, count: 0))
                }
            }
        }
        return try PlistValue.take(node)
    }

    /// Mounts an image from a path on the device (legacy MountImage format).
    @discardableResult
    public func mountPath(_ imagePath: String,
                          imageType: String,
                          signature: Data,
                          options: PlistValue? = nil) throws -> PlistValue? {
        let service = try rawHandle
        var node: plist_t? = nil
        _ = try withOptionalPlist(options) { optionsNode in
            try signature.withUnsafeBytes { signatureBuffer in
                try sidCheck(sid_mounter_mount_path(service,
                                                     imagePath,
                                                     imageType,
                                                     signatureBuffer.baseAddress,
                                                     signatureBuffer.count,
                                                     optionsNode,
                                                     &node))
            }
        }
        return try PlistValue.take(node)
    }

    /// Unmounts the image at `mountPath`.
    public func unmountImage(mountPath: String) throws {
        try sidCheck(sid_mounter_unmount_image(try rawHandle, mountPath))
    }

    /// Hangs up the connection. Call this before closing the service.
    public func hangup() throws {
        try sidCheck(sid_mounter_hangup(try rawHandle))
    }

    /// Returns true when Developer Mode is enabled on the device.
    public func queryDeveloperMode() throws -> Bool {
        var enabled: Int32 = 0
        try sidCheck(sid_mounter_query_developer_mode(try rawHandle, &enabled))
        return enabled != 0
    }

    /// Reads the personalization nonce for the given image type.
    public func queryNonce(imageType: String? = nil) throws -> Data {
        var pointer: UnsafeMutableRawPointer? = nil
        var size = 0
        try sidCheck(sid_mounter_query_nonce(try rawHandle, imageType, &pointer, &size))
        return takeSIDData(pointer, size: UInt64(size))
    }

    /// Reads the personalization identifiers.
    public func personalizationIdentifiers(imageType: String? = nil) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_mounter_query_personalization_identifiers(try rawHandle, imageType, &node))
        return try PlistValue.take(node)
    }

    /// Reads the personalization manifest for an image signature.
    public func personalizationManifest(imageType: String, signature: Data) throws -> Data {
        let service = try rawHandle
        var pointer: UnsafeMutableRawPointer? = nil
        var size = 0
        _ = try signature.withUnsafeBytes { buffer in
            try sidCheck(sid_mounter_query_personalization_manifest(service,
                                                                     imageType,
                                                                     buffer.baseAddress,
                                                                     buffer.count,
                                                                     &pointer,
                                                                     &size))
        }
        return takeSIDData(pointer, size: UInt64(size))
    }

    /// Rolls the personalization nonce on the device.
    public func rollPersonalizationNonce() throws {
        try sidCheck(sid_mounter_roll_personalization_nonce(try rawHandle))
    }

    /// Rolls the cryptex nonce on the device.
    public func rollCryptexNonce() throws {
        try sidCheck(sid_mounter_roll_cryptex_nonce(try rawHandle))
    }

    /// Mounts a personalized Developer Disk Image.
    ///
    /// Queries the personalization manifest from the device; when the device has
    /// none, the mounter reconnects and requests an ApImg4Ticket from Apple's TSS
    /// server using `buildManifest` and `uniqueChipID`. The manifest is uploaded
    /// as ImageSignature and used to mount `image` with `trustCache` and the
    /// optional `infoPlist`.
    public func mountPersonalized(image: Data,
                                  trustCache: Data = Data(),
                                  buildManifest: Data = Data(),
                                  infoPlist: PlistValue? = nil,
                                  uniqueChipID: UInt64 = 0,
                                  progress: ProgressHandler? = nil) throws {
        let service = try rawHandle
        var box: CallbackBox<ProgressHandler>? = nil
        var callback: sid_progress_cb_t? = nil
        var user: UnsafeMutableRawPointer? = nil
        if let progress {
            let created = CallbackBox(progress)
            box = created
            callback = progressTrampoline
            user = callbackUserPointer(created)
        }
        try withOptionalPlist(infoPlist) { infoNode in
            try withExtendedLifetime(box) {
                _ = try image.withUnsafeBytes { imageBuffer in
                    try trustCache.withUnsafeBytes { trustBuffer in
                        try buildManifest.withUnsafeBytes { manifestBuffer in
                            try sidCheck(sid_mounter_mount_personalized(
                                service,
                                imageBuffer.baseAddress,
                                imageBuffer.count,
                                trustBuffer.baseAddress,
                                trustBuffer.count,
                                manifestBuffer.baseAddress,
                                manifestBuffer.count,
                                infoNode,
                                uniqueChipID,
                                callback,
                                user))
                        }
                    }
                }
            }
        }
    }
}
