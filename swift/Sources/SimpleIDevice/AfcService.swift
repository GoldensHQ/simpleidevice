import CSimpleIDevice
import Foundation

/// Metadata for one device file.
public struct AfcDeviceInfo: Equatable, Sendable {
    public let model: String
    public let totalBytes: UInt64
    public let freeBytes: UInt64
    public let blockSize: UInt64

    public init(model: String, totalBytes: UInt64, freeBytes: UInt64, blockSize: UInt64) {
        self.model = model
        self.totalBytes = totalBytes
        self.freeBytes = freeBytes
        self.blockSize = blockSize
    }
}

/// Metadata for one device file.
public struct AfcFileInfo: Equatable, Sendable {
    public let isDir: Bool
    public let size: UInt64
    public let mtime: UInt64
    public let mode: UInt32

    public init(isDir: Bool, size: UInt64, mtime: UInt64, mode: UInt32) {
        self.isDir = isDir
        self.size = size
        self.mtime = mtime
        self.mode = mode
    }

    public var stSize: UInt64 { size }
    public var stMtime: UInt64 { mtime }
}

/// An open AFC connection (`com.apple.afc`).
open class AfcService: ClosedByDevice {
    private var handle: OpaquePointer?
    public let serviceName: String

    public convenience init(device: Device, service: String = "com.apple.afc") throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_afc_new(try device.rawHandle, &newHandle))
        self.init(handle: newHandle, service: service)
    }

    init(handle: OpaquePointer?, service: String) {
        self.handle = newHandleOrEmpty(handle)
        self.serviceName = service
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "AFC connection is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_afc_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    // MARK: - Directory operations

    public func listdir(_ path: String) throws -> [String] {
        var entries: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>? = nil
        try sidCheck(sid_afc_listdir(try rawHandle, path, &entries))
        guard let entries else { return [] }
        defer { sid_free_string_list(entries) }
        var names: [String] = []
        var index = 0
        while let entry = entries[index] {
            names.append(String(cString: entry))
            index += 1
        }
        return names
    }

    public func mkdir(_ path: String) throws {
        try sidCheck(sid_afc_mkdir(try rawHandle, path))
    }

    public func mkdirP(_ path: String) throws {
        try sidCheck(sid_afc_mkdir_p(try rawHandle, path))
    }

    public func rename(_ source: String, to destination: String) throws {
        try sidCheck(sid_afc_rename(try rawHandle, source, destination))
    }

    public func remove(_ path: String) throws {
        try sidCheck(sid_afc_remove(try rawHandle, path))
    }

    public func removeRecursive(_ path: String) throws {
        try sidCheck(sid_afc_remove_recursive(try rawHandle, path))
    }

    public func rm(_ path: String) throws {
        try removeRecursive(path)
    }

    // MARK: - Files

    public func readFile(_ path: String) throws -> Data {
        var data: UnsafeMutableRawPointer? = nil
        var size: UInt64 = 0
        try sidCheck(sid_afc_read_file(try rawHandle, path, &data, &size))
        return takeSIDData(data, size: size)
    }

    public func getFileContents(_ path: String) throws -> Data {
        try readFile(path)
    }

    public func writeFile(_ path: String, data: Data) throws {
        let handle = try rawHandle
        try data.withUnsafeBytes { raw in
            _ = try sidCheck(sid_afc_write_file(handle, path, raw.baseAddress, UInt64(data.count)))
        }
    }

    public func setFileContents(_ path: String, data: Data) throws {
        try writeFile(path, data: data)
    }

    public func readToFile(remotePath: String, localPath: String) throws {
        try sidCheck(sid_afc_read_to_file(try rawHandle, remotePath, localPath))
    }

    public func writeFromFile(remotePath: String, localPath: String) throws {
        try sidCheck(sid_afc_write_from_file(try rawHandle, remotePath, localPath))
    }

    public func getSize(_ path: String) throws -> UInt64 {
        var size: UInt64 = 0
        try sidCheck(sid_afc_get_size(try rawHandle, path, &size))
        return size
    }

    public func stat(_ path: String) throws -> AfcFileInfo {
        var info = sid_afc_file_info_t()
        try sidCheck(sid_afc_stat(try rawHandle, path, &info))
        return AfcFileInfo(
            isDir: info.is_dir != 0,
            size: info.size,
            mtime: info.mtime,
            mode: info.mode
        )
    }

    public func exists(_ path: String) throws -> Bool {
        var exists: Int32 = 0
        try sidCheck(sid_afc_exists(try rawHandle, path, &exists))
        return exists != 0
    }

    /// Reads the symlink target for a path, or nil when it is not a link.
    public func linkTarget(_ path: String) throws -> String? {
        var raw: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_afc_get_link_target(try rawHandle, path, &raw))
        guard let raw else { return nil }
        return takeSIDString(raw)
    }

    /// Reads volume information (Model, FSTotalBytes, FSFreeBytes, FSBlockSize).
    public func deviceInfo() throws -> AfcDeviceInfo {
        var info = sid_afc_device_info_t()
        try sidCheck(sid_afc_get_device_info(try rawHandle, &info))
        defer { sid_afc_device_info_free(&info) }
        return AfcDeviceInfo(
            model: info.model.map { String(cString: $0) } ?? "",
            totalBytes: info.total_bytes,
            freeBytes: info.free_bytes,
            blockSize: info.block_size
        )
    }

    // MARK: - Streaming files

    /// Opens a streaming file handle. mode 1 = read, 4 = write/truncate.
    public func streamOpen(_ path: String, writable: Bool) throws -> UInt64 {
        var handle: UInt64 = 0
        try sidCheck(sid_afc_stream_open(try rawHandle, path, writable ? 4 : 1, &handle))
        return handle
    }

    /// Reads one chunk from an open streaming handle; empty Data means EOF.
    public func streamRead(_ handle: UInt64, maxLength: Int) throws -> Data {
        guard maxLength > 0 else { return Data() }
        let service = try rawHandle
        var buffer = [UInt8](repeating: 0, count: maxLength)
        var received: UInt32 = 0
        try buffer.withUnsafeMutableBytes { raw in
            try sidCheck(sid_afc_stream_read(service, handle, raw.baseAddress, UInt32(maxLength), &received))
        }
        return Data(buffer.prefix(Int(received)))
    }

    /// Writes all bytes of `data` to an open streaming handle.
    public func streamWrite(_ handle: UInt64, data: Data) throws -> Int {
        guard !data.isEmpty else { return 0 }
        let service = try rawHandle
        var offset = 0
        while offset < data.count {
            let chunkLength = min(data.count - offset, 1 << 20)
            var written: UInt32 = 0
            try data.withUnsafeBytes { raw in
                guard let base = raw.baseAddress else { return }
                try sidCheck(sid_afc_stream_write(service, handle,
                                                  base.advanced(by: offset),
                                                  UInt32(chunkLength), &written))
            }
            guard written > 0 else {
                throw SimpleIDeviceError(code: SID_E_IO, message: "short write to AFC stream")
            }
            offset += Int(written)
        }
        return offset
    }

    public func streamClose(_ handle: UInt64) throws {
        try sidCheck(sid_afc_stream_close(try rawHandle, handle))
    }

    // MARK: - Recursive transfers

    public func push(localPath: String, remotePath: String, progress: ProgressHandler? = nil) throws {
        let handle = try rawHandle
        guard let progress else {
            try sidCheck(sid_afc_push(handle, localPath, remotePath, nil, nil))
            return
        }
        let box = CallbackBox(progress)
        try sidCheck(sid_afc_push(handle, localPath, remotePath, progressTrampoline, callbackUserPointer(box)))
        withExtendedLifetime(box) {}
    }

    public func pull(remotePath: String, localPath: String, progress: ProgressHandler? = nil) throws {
        let handle = try rawHandle
        guard let progress else {
            try sidCheck(sid_afc_pull(handle, remotePath, localPath, nil, nil))
            return
        }
        let box = CallbackBox(progress)
        try sidCheck(sid_afc_pull(handle, remotePath, localPath, progressTrampoline, callbackUserPointer(box)))
        withExtendedLifetime(box) {}
    }
}

/// AFC rooted at an app container (`VendContainer` by default).
public final class HouseArrestService: AfcService {
    public let bundleID: String
    public let documents: Bool

    public init(device: Device, bundleID: String, documents: Bool = false) throws {
        self.bundleID = bundleID
        self.documents = documents
        var newHandle: OpaquePointer? = nil
        if documents {
            try sidCheck(sid_house_arrest_vend_documents(try device.rawHandle, bundleID, &newHandle))
        } else {
            try sidCheck(sid_house_arrest_vend_container(try device.rawHandle, bundleID, &newHandle))
        }
        super.init(handle: newHandle, service: "com.apple.mobile.house_arrest")
    }
}

/// Copies a pointer out of an optional C handle slot.
func newHandleOrEmpty(_ handle: OpaquePointer?) -> OpaquePointer? {
    handle
}
