import Foundation
import CSimpleIDevice

/// `com.apple.syslog_relay`.
public final class SyslogService: ClosedByDevice {
    private var handle: OpaquePointer?
    private var callbackBox: CallbackBox<TextHandler>?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_syslog_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "SyslogService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            _ = try? sidCheck(sid_syslog_stop(handle))
            sid_syslog_free(handle)
            self.handle = nil
        }
        callbackBox = nil
    }

    public func closeForDevice() {
        close()
    }

    /// Starts capture on an internal thread.
    public func start(_ callback: @escaping (String) -> Void) throws {
        callbackBox = CallbackBox(callback)
        try sidCheck(sid_syslog_start(try rawHandle, syslogTrampoline, callbackUserPointer(callbackBox!)))
    }

    public func stop() throws {
        try sidCheck(sid_syslog_stop(try rawHandle))
    }

    /// Receives raw bytes with a timeout (no internal thread).
    public func receive(size: Int = 4096, timeoutMs: UInt32 = 1000) throws -> Data {
        var buffer = [CChar](repeating: 0, count: max(size, 1))
        var received: UInt32 = 0
        try sidCheck(sid_syslog_receive(try rawHandle, &buffer, UInt32(buffer.count), &received, timeoutMs))
        return Data(bytes: buffer, count: Int(received))
    }
}
