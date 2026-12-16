import CSimpleIDevice
import Foundation

/// `com.apple.debugserver`: debug server and GDB remote commands.
public final class DebugserverService: ClosedByDevice {
    private var handle: OpaquePointer?

    /// Opens the debug server, trying the secure service first.
    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_debugserver_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    /// Opens a specific debug service name.
    public init(device: Device, serviceName: String) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_debugserver_new_service(try device.rawHandle, serviceName, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "DebugserverService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_debugserver_free(handle)
            self.handle = nil
        }
    }

    public func closeForDevice() {
        close()
    }

    /// Sends one command and returns the reply, or nil when there is no reply.
    public func sendCommand(_ name: String, arguments: [String] = []) throws -> String? {
        let service = try rawHandle
        var response: UnsafeMutablePointer<CChar>? = nil
        try withCStringArray(arguments) { argv in
            try sidCheck(sid_debugserver_send_command(service,
                                                       name,
                                                       argv,
                                                       arguments.count,
                                                       &response))
        }
        guard let response else { return nil }
        return takeSIDString(response)
    }

    /// Sets the argv used to launch a process.
    public func setArgv(_ arguments: [String]) throws -> String? {
        let service = try rawHandle
        var response: UnsafeMutablePointer<CChar>? = nil
        try withCStringArray(arguments) { argv in
            try sidCheck(sid_debugserver_set_argv(service, argv, arguments.count, &response))
        }
        guard let response else { return nil }
        return takeSIDString(response)
    }

    /// Sets one environment variable in `"KEY=VALUE"` form.
    public func setEnvironment(_ value: String) throws -> String? {
        let service = try rawHandle
        var response: UnsafeMutablePointer<CChar>? = nil
        try sidCheck(sid_debugserver_set_environment(service, value, &response))
        guard let response else { return nil }
        return takeSIDString(response)
    }

    /// Enables or disables packet acknowledgement mode.
    public func setAckMode(_ enabled: Bool) throws {
        try sidCheck(sid_debugserver_set_ack_mode(try rawHandle, enabled ? 1 : 0))
    }
}
