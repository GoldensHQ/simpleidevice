import CSimpleIDevice
import Foundation

/// Configures the simpleidevice C library log sinks.
///
/// Levels: 0 = off, 1 = error, 2 = warning, 3 = info, 4 = debug, 5 = trace.
public func configureLogging(consoleLevel: Int32 = 0,
                             fileLevel: Int32 = 0,
                             path: String? = nil) throws {
    try sidCheck(sid_log_configure(consoleLevel, fileLevel, path))
}
