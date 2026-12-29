import CSimpleIDevice
import Foundation

/// The operation `Backup2.run(options:)` performs.
public enum Backup2Command: Int32, Sendable {
    case backup = 0
    case restore
    case info
    case list
    case unback
    case encryptionEnable
    case encryptionDisable
    case changePassword
    case cloudEnable
    case cloudDisable

    var cValue: sid_backup2_command_t {
        switch self {
        case .backup: return SID_BACKUP2_BACKUP
        case .restore: return SID_BACKUP2_RESTORE
        case .info: return SID_BACKUP2_INFO
        case .list: return SID_BACKUP2_LIST
        case .unback: return SID_BACKUP2_UNBACK
        case .encryptionEnable: return SID_BACKUP2_ENCRYPTION_ENABLE
        case .encryptionDisable: return SID_BACKUP2_ENCRYPTION_DISABLE
        case .changePassword: return SID_BACKUP2_CHANGE_PASSWORD
        case .cloudEnable: return SID_BACKUP2_CLOUD_ENABLE
        case .cloudDisable: return SID_BACKUP2_CLOUD_DISABLE
        }
    }
}

/// A thread-safe flag that asks a running backup or restore to cancel.
public final class CancelToken {
    private let pointer: UnsafeMutablePointer<Int32>

    public init() {
        pointer = .allocate(capacity: 1)
        pointer.initialize(to: 0)
    }

    deinit {
        pointer.deinitialize(count: 1)
        pointer.deallocate()
    }

    public func cancel() {
        pointer.pointee = 1
    }

    public var isCancelled: Bool {
        pointer.pointee != 0
    }

    var rawPointer: UnsafeMutablePointer<Int32> {
        pointer
    }
}

/// Options for the in-process mobilebackup2 engine.
public struct Backup2Options {
    public var command: Backup2Command = .backup
    public var udid: String?
    public var sourceUDID: String?
    public var backupDirectory: String?
    public var password: String?
    public var newPassword: String?
    public var connection: Connection = .any
    public var device: Device?
    public var forceFull: Bool = false
    public var restoreSystemFiles: Bool = false
    public var noReboot: Bool = false
    public var copyBackup: Bool = false
    public var restoreSettings: Bool = false
    public var removeItems: Bool = false
    public var skipApps: Bool = false
    public var verbose: Bool = false
    /// Optional FactoryInfo dictionary for BACKUP; replaces the generated one.
    public var factoryInfo: PlistValue?
    /// Called once per payload; return true to store the file, false to drop it.
    public var filter: ((_ fileName: String, _ deviceName: String) -> Bool)?
    public var progress: ProgressHandler?
    public var log: LogHandler?
    public var cancel: CancelToken?

    public init() {}
}

/// Mobilebackup2 backup/restore engine.
public enum Backup2 {
    /// Runs one backup2 operation.
    public static func run(options: Backup2Options) throws {
        var c = sid_backup2_options_t()
        c.command = options.command.cValue
        let pool = CStringPool()
        c.udid = pool.add(options.udid)
        c.source_udid = pool.add(options.sourceUDID)
        c.backup_directory = pool.add(options.backupDirectory)
        c.password = pool.add(options.password)
        c.new_password = pool.add(options.newPassword)
        c.connection = options.connection.cValue
        if let device = options.device {
            c.device = try device.rawHandle
        }
        c.force_full = options.forceFull ? 1 : 0
        c.restore_system_files = options.restoreSystemFiles ? 1 : 0
        c.no_reboot = options.noReboot ? 1 : 0
        c.copy_backup = options.copyBackup ? 1 : 0
        c.restore_settings = options.restoreSettings ? 1 : 0
        c.remove_items = options.removeItems ? 1 : 0
        c.skip_apps = options.skipApps ? 1 : 0
        c.verbose = options.verbose ? 1 : 0
        c.cancel = options.cancel?.rawPointer
        var factoryNode: plist_t? = nil
        if let factoryInfo = options.factoryInfo {
            factoryNode = try factoryInfo.toPlist()
            c.factory_info = factoryNode
        }
        defer { if let factoryNode { plist_free(factoryNode) } }

        var keepAlive: [AnyObject] = []
        if let filter = options.filter {
            let box = CallbackBox(filter)
            keepAlive.append(box)
            c.filter = backupFilterTrampoline
            c.filter_user = Unmanaged.passUnretained(box).toOpaque()
        }
        // The C engine has a single `user` pointer shared by the progress and
        // log callbacks, so both must be boxed together.  Boxing them separately
        // and reusing `user` made one trampoline cast the other's box to the
        // wrong closure type (a segfault on the first log line during a backup).
        if options.progress != nil || options.log != nil {
            let box = CallbackBox(Backup2CallbackBox(progress: options.progress, log: options.log))
            keepAlive.append(box)
            let user = Unmanaged.passUnretained(box).toOpaque()
            if options.progress != nil {
                c.progress = backup2ProgressTrampoline
                c.user = user
            }
            if options.log != nil {
                c.log = backup2LogTrampoline
                c.user = user
            }
        }
        try withExtendedLifetime(pool) {
            try withExtendedLifetime(keepAlive) {
                _ = try sidCheck(sid_backup2_run(&c))
            }
        }
    }

    /// Reads the local Info.plist of a backup directory for `udid`.
    public static func readInfo(backupDirectory: String, udid: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_backup2_read_info(backupDirectory, udid, &node))
        return try PlistValue.take(node)
    }

    /// Reads the manifest of a backup.
    public static func readManifest(backupDirectory: String, udid: String) throws -> PlistValue {
        var node: plist_t? = nil
        try sidCheck(sid_backup2_read_manifest(backupDirectory, udid, &node))
        return try PlistValue.take(node)
    }
}

/// Holds both closure handlers because `sid_backup2_options_t` passes the same
/// `user` pointer to its `progress` and `log` callbacks.
private final class Backup2CallbackBox {
    let progress: ProgressHandler?
    let log: LogHandler?

    init(progress: ProgressHandler?, log: LogHandler?) {
        self.progress = progress
        self.log = log
    }
}

private let backup2ProgressTrampoline: sid_progress_cb_t = { done, total, user in
    callbackBox(user, as: Backup2CallbackBox.self)?.handler.progress?(done, total)
}

private let backup2LogTrampoline: sid_log_cb_t = { level, message, user in
    let text = message.map { String(cString: $0) } ?? ""
    callbackBox(user, as: Backup2CallbackBox.self)?.handler.log?(level, text)
}

/// Alias for symmetry with the Python service name.
public typealias Mobilebackup2Service = Backup2
