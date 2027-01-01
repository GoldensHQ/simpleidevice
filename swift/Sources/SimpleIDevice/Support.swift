import CSimpleIDevice
import Foundation

/// Receives transfer progress: units completed and the total (0 when unknown).
public typealias ProgressHandler = (_ done: UInt64, _ total: UInt64) -> Void

/// Receives diagnostic log messages: level (0 error .. 3 debug) and the text.
public typealias LogHandler = (_ level: Int32, _ message: String) -> Void

/// Receives a text message.
public typealias TextHandler = (String) -> Void

/// Converts a C string allocated by the library into a Swift string and frees it.
func takeCString(_ pointer: UnsafeMutablePointer<CChar>?, free: (UnsafeMutablePointer<CChar>?) -> Void) -> String {
    guard let pointer else { return "" }
    let value = String(cString: pointer)
    free(pointer)
    return value
}

/// Converts a C string allocated by the library into a Swift string and frees it with sid_free().
func takeSIDString(_ pointer: UnsafeMutablePointer<CChar>?) -> String {
    guard let pointer else { return "" }
    let value = String(cString: pointer)
    sid_free(UnsafeMutableRawPointer(pointer))
    return value
}

/// Copies a malloc'd byte buffer into Data and frees it with sid_free().
func takeSIDData(_ pointer: UnsafeMutableRawPointer?, size: UInt64) -> Data {
    guard let pointer, size > 0 else {
        if let pointer { sid_free(pointer) }
        return Data()
    }
    defer { sid_free(pointer) }
    return Data(bytes: pointer, count: Int(size))
}

/// Builds a NULL-terminated C string array for the duration of `body`.
func withCStringArray<T>(_ values: [String], _ body: (UnsafeMutablePointer<UnsafePointer<CChar>?>?) throws -> T) rethrows -> T {
    var pointers: [UnsafeMutablePointer<CChar>?] = []
    pointers.reserveCapacity(values.count + 1)
    for value in values {
        pointers.append(strdup(value))
    }
    pointers.append(nil)
    defer {
        for pointer in pointers where pointer != nil {
            free(pointer)
        }
    }
    return try pointers.withUnsafeMutableBufferPointer { buffer in
        let base = buffer.baseAddress!.withMemoryRebound(to: UnsafePointer<CChar>?.self, capacity: values.count + 1) {
            $0
        }
        return try body(base)
    }
}

/// Holds a Swift closure for a C callback that carries a `void *user` pointer.
final class CallbackBox<Value> {
    let handler: Value
    init(_ handler: Value) { self.handler = handler }
}

func callbackUserPointer<Value>(_ box: CallbackBox<Value>) -> UnsafeMutableRawPointer {
    Unmanaged.passRetained(box).toOpaque()
}

func callbackBox<Value>(_ user: UnsafeMutableRawPointer?, as type: Value.Type) -> CallbackBox<Value>? {
    guard let user else { return nil }
    return Unmanaged<CallbackBox<Value>>.fromOpaque(user).takeUnretainedValue()
}

/// Keeps C strings alive while a struct with `const char *` fields is in use.
final class CStringPool {
    private var pointers: [UnsafeMutablePointer<CChar>] = []

    func add(_ value: String?) -> UnsafePointer<CChar>? {
        guard let value else { return nil }
        guard let pointer = strdup(value) else { return nil }
        pointers.append(pointer)
        return UnsafePointer(pointer)
    }

    deinit {
        for pointer in pointers {
            free(pointer)
        }
    }
}

// MARK: - C callback trampolines

let progressTrampoline: sid_progress_cb_t = { done, total, user in
    callbackBox(user, as: ProgressHandler.self)?.handler(done, total)
}

let logTrampoline: sid_log_cb_t = { level, message, user in
    let text = message.map { String(cString: $0) } ?? ""
    callbackBox(user, as: LogHandler.self)?.handler(level, text)
}

let syslogTrampoline: sid_syslog_cb_t = { data, user in
    let text = data.map { String(cString: $0) } ?? ""
    callbackBox(user, as: TextHandler.self)?.handler(text)
}

let notificationTrampoline: sid_notification_cb_t = { notification, user in
    let text = notification.map { String(cString: $0) } ?? ""
    callbackBox(user, as: TextHandler.self)?.handler(text)
}

typealias BackupFilterCFunction = @convention(c) (UnsafePointer<CChar>?, UnsafePointer<CChar>?, UnsafeMutableRawPointer?) -> Int32

let backupFilterTrampoline: BackupFilterCFunction = { fileName, deviceName, user in
    guard let handler = callbackBox(user, as: ((String, String) -> Bool).self)?.handler else {
        return 0
    }
    let name = fileName.map { String(cString: $0) } ?? ""
    let device = deviceName.map { String(cString: $0) } ?? ""
    return handler(name, device) ? 1 : 0
}
