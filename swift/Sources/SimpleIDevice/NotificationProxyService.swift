import CSimpleIDevice

/// `com.apple.mobile.notification_proxy`.
public final class NotificationProxyService: ClosedByDevice {
    private var handle: OpaquePointer?
    private var callbackBox: CallbackBox<TextHandler>?

    public init(device: Device) throws {
        var newHandle: OpaquePointer? = nil
        try sidCheck(sid_notification_proxy_new(try device.rawHandle, &newHandle))
        self.handle = newHandle
    }

    deinit {
        close()
    }

    var rawHandle: OpaquePointer {
        get throws {
            guard let handle else {
                throw SimpleIDeviceError(code: SID_E_INVALID_ARG, message: "NotificationProxyService is closed")
            }
            return handle
        }
    }

    public func close() {
        if let handle {
            sid_notification_proxy_free(handle)
            self.handle = nil
        }
        callbackBox = nil
    }

    public func closeForDevice() {
        close()
    }

    /// Installs the receive callback and starts the internal receiver thread.
    public func setCallback(_ callback: @escaping (String) -> Void) throws {
        callbackBox = CallbackBox(callback)
        try sidCheck(sid_notification_proxy_set_callback(try rawHandle, notificationTrampoline, callbackUserPointer(callbackBox!)))
    }

    public func observe(_ notification: String) throws {
        try sidCheck(sid_notification_proxy_observe(try rawHandle, notification))
    }

    public func observeMany(_ notifications: [String]) throws {
        let handle = try rawHandle
        try withCStringArray(notifications) { array in
            _ = try sidCheck(sid_notification_proxy_observe_many(handle, array))
        }
    }

    public func post(_ notification: String) throws {
        try sidCheck(sid_notification_proxy_post(try rawHandle, notification))
    }
}
