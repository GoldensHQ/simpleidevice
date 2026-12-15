import CSimpleIDevice
import Foundation

/// An error reported by the simpleidevice C library.
public struct SimpleIDeviceError: Error, LocalizedError, CustomStringConvertible {
    /// The coarse `sid_error_t` code returned by the C call.
    public let code: sid_error_t
    /// The upstream error text (the thread-local `sid_last_error()` message).
    public let message: String

    public init(code: sid_error_t, message: String) {
        self.code = code
        self.message = message
    }

    public var errorDescription: String? { message }
    public var description: String { message }
}

/// Reads `sid_last_error()` for this thread.
public func lastErrorMessage() -> String {
    if let pointer = sid_last_error() {
        return String(cString: pointer)
    }
    return ""
}

/// Clears the thread-local last-error text.
public func clearError() {
    sid_clear_error()
}

/// Returns the static description of an error code.
public func errorName(_ code: sid_error_t) -> String {
    if let pointer = sid_strerror(code) {
        return String(cString: pointer)
    }
    return "error \(code.rawValue)"
}

/// Version of the loaded simpleidevice library, for example "1.4.0".
public var simpleIDeviceVersion: String {
    if let pointer = sid_version() {
        return String(cString: pointer)
    }
    return ""
}

@discardableResult
func sidCheck(_ code: sid_error_t) throws -> sid_error_t {
    if code == SID_E_SUCCESS {
        return code
    }
    var detail = lastErrorMessage()
    if detail.isEmpty {
        detail = errorName(code)
    }
    throw SimpleIDeviceError(code: code, message: detail)
}
