import CSimpleIDevice
import Foundation

/// Process-wide reverse proxy helper.
public enum ReverseProxy {
    /// Starts the reverse proxy for `device` on `port`.
    public static func start(device: Device, port: Int32 = 0) throws {
        try sidCheck(sid_reverse_proxy_start(try device.rawHandle, port))
    }

    /// Stops the reverse proxy.
    public static func stop() throws {
        try sidCheck(sid_reverse_proxy_stop())
    }
}
