"""Typed service wrappers, named like their pymobiledevice3 counterparts."""

from __future__ import annotations

import ctypes
import os
from typing import Any, Callable, Optional

from .. import errors
from .._api import (
    LOG_CB,
    NOTIFICATION_CB,
    TEXT_CB,
    c_handle,
    c_int,
    c_uint32,
    c_uint64,
    lib,
)
from .._plist import c_plist, string_array, to_python
from .afc import _NativeAfcService as AfcService


class _Service:
    """Shared handle lifetime for the plist-based services."""

    _free = ""  # name of the C destructor

    def __init__(self, device: Any):
        self._handle = c_handle()
        self._open(device)

    def _open(self, device: Any) -> None:  # pragma: no cover - overridden
        raise NotImplementedError

    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, f"{type(self).__name__} is closed"
            )
        return self._handle

    def close(self) -> None:
        if self._handle:
            getattr(lib(), self._free)(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "_Service":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass


class InstallationProxyService(_Service):
    """``com.apple.mobile.installation_proxy``."""

    _free = "sid_instproxy_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_instproxy_new(device.handle, ctypes.byref(self._handle)))

    def list_apps(self) -> list[dict[str, Any]]:
        node = c_plist()
        errors.check(lib().sid_instproxy_list_apps(self.handle, ctypes.byref(node)))
        apps = to_python(node)
        return apps if isinstance(apps, list) else []

    browse = list_apps

    def lookup(self, bundle_ids: list[str]) -> list[dict[str, Any]]:
        array = string_array(bundle_ids)
        node = c_plist()
        errors.check(
            lib().sid_instproxy_lookup(self.handle, array, ctypes.byref(node))
        )
        result = to_python(node)
        return result if isinstance(result, list) else []

    def install(self, package_path: str, log: Optional[Callable[[str], None]] = None) -> None:
        callback, user, keep = _log_bridge(log)
        errors.check(
            lib().sid_instproxy_install(
                self.handle, package_path.encode("utf-8"), callback, user
            )
        )
        del keep

    def upgrade(self, package_path: str, log: Optional[Callable[[str], None]] = None) -> None:
        callback, user, keep = _log_bridge(log)
        errors.check(
            lib().sid_instproxy_upgrade(
                self.handle, package_path.encode("utf-8"), callback, user
            )
        )
        del keep

    def install_package(
        self, package_path: str, log: Optional[Callable[[str], None]] = None
    ) -> None:
        """Stage and install a host-side ``.ipa`` or ``.app`` package."""
        callback, user, keep = _log_bridge(log)
        errors.check(
            lib().sid_instproxy_install_package(
                self.handle, os.fspath(package_path).encode("utf-8"), callback, user
            )
        )
        del keep

    install_from_local = install_package

    def upgrade_package(
        self, package_path: str, log: Optional[Callable[[str], None]] = None
    ) -> None:
        callback, user, keep = _log_bridge(log)
        errors.check(
            lib().sid_instproxy_upgrade_package(
                self.handle, os.fspath(package_path).encode("utf-8"), callback, user
            )
        )
        del keep

    def uninstall(self, bundle_id: str, log: Optional[Callable[[str], None]] = None) -> None:
        callback, user, keep = _log_bridge(log)
        errors.check(
            lib().sid_instproxy_uninstall(
                self.handle, bundle_id.encode("utf-8"), callback, user
            )
        )
        del keep

    def get_path(self, bundle_id: str) -> str:
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_instproxy_get_path(
                self.handle, bundle_id.encode("utf-8"), ctypes.byref(raw)
            )
        )
        try:
            return raw.value.decode("utf-8", "replace") if raw.value else ""
        finally:
            if raw.value:
                lib().sid_free(raw)

    def check_capabilities(self, capabilities: list[str]) -> Any:
        array = string_array(capabilities)
        node = c_plist()
        errors.check(
            lib().sid_instproxy_check_capabilities(
                self.handle, array, ctypes.byref(node)
            )
        )
        return to_python(node)


class HouseArrestService(AfcService):
    """AFC rooted at an app container (``VendContainer`` by default).

    The returned object *is* an :class:`AfcService`: the container file API is
    the AFC API, exactly as in pymobiledevice3.
    """

    def __init__(self, device: Any, bundle_id: str, *, documents: bool = False):
        self.bundle_id = bundle_id
        self.documents = documents
        self._handle = c_handle()
        function = (
            lib().sid_house_arrest_vend_documents
            if documents
            else lib().sid_house_arrest_vend_container
        )
        errors.check(
            function(device.handle, bundle_id.encode("utf-8"), ctypes.byref(self._handle))
        )
        self.service_name = "com.apple.mobile.house_arrest"


class DiagnosticsService(_Service):
    """``com.apple.diagnostics_relay``."""

    _free = "sid_diagnostics_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_diagnostics_new(device.handle, ctypes.byref(self._handle)))

    def request(self, name: str) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_diagnostics_request(
                self.handle, name.encode("utf-8"), ctypes.byref(node)
            )
        )
        return to_python(node)

    def battery(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_diagnostics_battery(self.handle, ctypes.byref(node)))
        return to_python(node)

    def mobilegestalt(self, keys: list[str]) -> Any:
        array = string_array(keys)
        node = c_plist()
        errors.check(
            lib().sid_diagnostics_mobilegestalt(
                self.handle, array, ctypes.byref(node)
            )
        )
        return to_python(node)

    def ioregistry_entry(self, entry: str, plane: Optional[str] = None) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_diagnostics_ioregistry_entry(
                self.handle,
                entry.encode("utf-8"),
                plane.encode("utf-8") if plane else None,
                ctypes.byref(node),
            )
        )
        return to_python(node)

    def ioregistry_plane(self, plane: str) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_diagnostics_ioregistry_plane(
                self.handle, plane.encode("utf-8"), ctypes.byref(node)
            )
        )
        return to_python(node)

    def restart(self, *, userspace: bool = False) -> None:
        errors.check(lib().sid_diagnostics_restart(self.handle, int(userspace)))

    def shutdown(self) -> None:
        errors.check(lib().sid_diagnostics_shutdown(self.handle))

    def sleep(self) -> None:
        errors.check(lib().sid_diagnostics_sleep(self.handle))

    def goodbye(self) -> None:
        errors.check(lib().sid_diagnostics_goodbye(self.handle))


class SpringBoardService(_Service):
    """``com.apple.springboardservices``."""

    _free = "sid_springboard_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_springboard_new(device.handle, ctypes.byref(self._handle)))

    def get_icon_state(self, format_version: Optional[str] = None) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_springboard_get_icon_state(
                self.handle,
                format_version.encode("utf-8") if format_version else None,
                ctypes.byref(node),
            )
        )
        return to_python(node)

    def set_icon_state(self, state: Any) -> None:
        from ._plist import from_python

        owner = from_python(state)
        try:
            errors.check(
                lib().sid_springboard_set_icon_state(self.handle, owner.node)
            )
        finally:
            owner.close()

    def get_icon_png(self, bundle_id: str) -> bytes:
        return _take_buffer(
            lib().sid_springboard_get_icon_png, self.handle, bundle_id
        )

    def get_wallpaper_png(self) -> bytes:
        data = ctypes.c_void_p()
        size = c_uint64()
        errors.check(
            lib().sid_springboard_get_wallpaper_png(
                self.handle, ctypes.byref(data), ctypes.byref(size)
            )
        )
        return _consume_buffer(data, size)


class ScreenshotService(_Service):
    """``com.apple.screenshotr``."""

    _free = "sid_screenshot_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_screenshot_new(device.handle, ctypes.byref(self._handle)))

    def take(self) -> bytes:
        data = ctypes.c_void_p()
        size = c_uint64()
        errors.check(
            lib().sid_screenshot_take(
                self.handle, ctypes.byref(data), ctypes.byref(size)
            )
        )
        return _consume_buffer(data, size)

    def save(self, local_path: str) -> None:
        errors.check(
            lib().sid_screenshot_save(self.handle, local_path.encode("utf-8"))
        )


class SyslogService(_Service):
    """``com.apple.syslog_relay``."""

    _free = "sid_syslog_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_syslog_new(device.handle, ctypes.byref(self._handle)))

    def start(self, callback: Callable[[str], None]) -> None:
        def bridge(text: Optional[bytes], _user: Any) -> None:
            callback(text.decode("utf-8", "replace") if text else "")

        self._callback = TEXT_CB(bridge)
        errors.check(lib().sid_syslog_start(self.handle, self._callback, None))

    def stop(self) -> None:
        errors.check(lib().sid_syslog_stop(self.handle))

    def receive(self, size: int = 4096, timeout_ms: int = 1000) -> bytes:
        buffer = ctypes.create_string_buffer(size)
        received = c_uint32()
        errors.check(
            lib().sid_syslog_receive(
                self.handle, buffer, size, ctypes.byref(received), timeout_ms
            )
        )
        return buffer.raw[: received.value]

    def close(self) -> None:
        try:
            lib().sid_syslog_stop(self.handle)
        except Exception:
            pass
        super().close()


class NotificationProxyService(_Service):
    """``com.apple.mobile.notification_proxy``."""

    _free = "sid_notification_proxy_free"

    def _open(self, device: Any) -> None:
        errors.check(
            lib().sid_notification_proxy_new(device.handle, ctypes.byref(self._handle))
        )

    def set_callback(self, callback: Callable[[str], None]) -> None:
        def bridge(name: Optional[bytes], _user: Any) -> None:
            callback(name.decode("utf-8", "replace") if name else "")

        self._callback = NOTIFICATION_CB(bridge)
        errors.check(
            lib().sid_notification_proxy_set_callback(
                self.handle, self._callback, None
            )
        )

    def observe(self, notification: str) -> None:
        errors.check(
            lib().sid_notification_proxy_observe(
                self.handle, notification.encode("utf-8")
            )
        )

    def observe_many(self, notifications: list[str]) -> None:
        array = string_array(notifications)
        errors.check(lib().sid_notification_proxy_observe_many(self.handle, array))

    def post(self, notification: str) -> None:
        errors.check(
            lib().sid_notification_proxy_post(
                self.handle, notification.encode("utf-8")
            )
        )


def _take_buffer(function: Any, handle: c_handle, argument: str) -> bytes:
    data = ctypes.c_void_p()
    size = c_uint64()
    errors.check(
        function(
            handle, argument.encode("utf-8"), ctypes.byref(data), ctypes.byref(size)
        )
    )
    return _consume_buffer(data, size)


def _consume_buffer(data: ctypes.c_void_p, size: c_uint64) -> bytes:
    if not data.value:
        return b""
    try:
        return ctypes.string_at(data, size.value)
    finally:
        lib().sid_free(data)


def _log_bridge(callback: Optional[Callable[[str], None]]):
    if callback is None:
        return LOG_CB(), None, None

    def bridge(_level: int, message: Optional[bytes], _user: Any) -> None:
        callback(message.decode("utf-8", "replace") if message else "")

    c_callback = LOG_CB(bridge)
    return c_callback, None, c_callback


__all__ = [
    "DiagnosticsService",
    "HouseArrestService",
    "InstallationProxyService",
    "NotificationProxyService",
    "ScreenshotService",
    "SpringBoardService",
    "SyslogService",
]
