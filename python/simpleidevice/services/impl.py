"""Typed service wrappers, named like their pymobiledevice3 counterparts."""

from __future__ import annotations

import ctypes
import os
from contextlib import ExitStack
from typing import Any, Callable, Optional

from .. import errors
from .._api import (
    LOG_CB,
    NOTIFICATION_CB,
    PROGRESS_CB,
    TEXT_CB,
    c_handle,
    c_int,
    c_size,
    c_uint32,
    c_uint64,
    lib,
)
from .._plist import c_plist, from_python, string_array, to_python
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


class MisagentService(_Service):
    """``com.apple.misagent``: provisioning profile management."""

    _free = "sid_misagent_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_misagent_new(device.handle, ctypes.byref(self._handle)))

    def install(self, profile: bytes) -> None:
        data = bytes(profile)
        buffer = ctypes.create_string_buffer(data, len(data))
        errors.check(lib().sid_misagent_install(self.handle, buffer, len(data)))

    install_profile = install

    def remove(self, profile_id: str) -> None:
        errors.check(
            lib().sid_misagent_remove(self.handle, profile_id.encode("utf-8"))
        )

    remove_profile = remove

    def copy_all(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_misagent_copy_all(self.handle, ctypes.byref(node)))
        return to_python(node)

    def copy(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_misagent_copy(self.handle, ctypes.byref(node)))
        return to_python(node)

    @property
    def status(self) -> int:
        return int(lib().sid_misagent_status(self.handle))


class MounterService(_Service):
    """``com.apple.mobile.mobile_image_mounter``: disk image mounting."""

    _free = "sid_mounter_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_mounter_new(device.handle, ctypes.byref(self._handle)))

    def copy_devices(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_mounter_copy_devices(self.handle, ctypes.byref(node)))
        return to_python(node)

    devices = copy_devices

    def lookup_image(self, image_type: str) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_mounter_lookup_image(
                self.handle, image_type.encode("utf-8"), ctypes.byref(node)
            )
        )
        return to_python(node)

    def is_image_mounted(self, image_type: str) -> bool:
        mounted = c_int()
        errors.check(
            lib().sid_mounter_is_image_mounted(
                self.handle, image_type.encode("utf-8"), ctypes.byref(mounted)
            )
        )
        return bool(mounted.value)

    def upload_image(
        self,
        image_type: str,
        image: bytes,
        signature: bytes = b"",
        progress: Optional[Callable[[int, int], None]] = None,
    ) -> None:
        image_data = bytes(image)
        signature_data = bytes(signature)
        image_buffer = ctypes.create_string_buffer(image_data, len(image_data))
        if signature_data:
            signature_buffer = ctypes.create_string_buffer(
                signature_data, len(signature_data)
            )
            signature_ptr: Any = signature_buffer
        else:
            signature_buffer = None
            signature_ptr = None
        callback: Any = None
        if progress is not None:
            def bridge(done: int, total: int, _user: Any) -> None:
                progress(done, total)

            callback = PROGRESS_CB(bridge)
        errors.check(
            lib().sid_mounter_upload_image(
                self.handle,
                image_type.encode("utf-8"),
                image_buffer,
                len(image_data),
                signature_ptr,
                len(signature_data),
                callback,
                None,
            )
        )
        del signature_buffer, callback

    def mount_image(
        self,
        image_type: str,
        signature: bytes = b"",
        trust_cache: Optional[bytes] = None,
        info_plist: Any = None,
        options: Any = None,
    ) -> Any:
        signature_data = bytes(signature)
        signature_buffer = (
            ctypes.create_string_buffer(signature_data, len(signature_data))
            if signature_data
            else None
        )
        trust_data = bytes(trust_cache) if trust_cache else b""
        trust_buffer = (
            ctypes.create_string_buffer(trust_data, len(trust_data))
            if trust_data
            else None
        )
        result = c_plist()
        with ExitStack() as stack:
            info_owner = (
                stack.enter_context(from_python(info_plist))
                if info_plist is not None
                else None
            )
            options_owner = (
                stack.enter_context(from_python(options))
                if options is not None
                else None
            )
            errors.check(
                lib().sid_mounter_mount_image(
                    self.handle,
                    image_type.encode("utf-8"),
                    signature_buffer if signature_buffer is not None else None,
                    len(signature_data),
                    trust_buffer if trust_buffer is not None else None,
                    len(trust_data),
                    info_owner.node if info_owner is not None else None,
                    options_owner.node if options_owner is not None else None,
                    ctypes.byref(result),
                )
            )
        del signature_buffer, trust_buffer
        return to_python(result) if result.value else None

    def mount_path(
        self,
        image_path: str,
        image_type: str,
        signature: bytes = b"",
        options: Any = None,
    ) -> Any:
        signature_data = bytes(signature)
        signature_buffer = (
            ctypes.create_string_buffer(signature_data, len(signature_data))
            if signature_data
            else None
        )
        result = c_plist()
        with ExitStack() as stack:
            options_owner = (
                stack.enter_context(from_python(options))
                if options is not None
                else None
            )
            errors.check(
                lib().sid_mounter_mount_path(
                    self.handle,
                    image_path.encode("utf-8"),
                    image_type.encode("utf-8"),
                    signature_buffer if signature_buffer is not None else None,
                    len(signature_data),
                    options_owner.node if options_owner is not None else None,
                    ctypes.byref(result),
                )
            )
        del signature_buffer
        return to_python(result) if result.value else None

    def unmount_image(self, mount_path: str) -> None:
        errors.check(
            lib().sid_mounter_unmount_image(
                self.handle, mount_path.encode("utf-8")
            )
        )

    def hangup(self) -> None:
        errors.check(lib().sid_mounter_hangup(self.handle))

    def query_developer_mode(self) -> bool:
        enabled = c_int()
        errors.check(
            lib().sid_mounter_query_developer_mode(self.handle, ctypes.byref(enabled))
        )
        return bool(enabled.value)

    def query_nonce(self, image_type: Optional[str] = None) -> bytes:
        pointer = ctypes.c_void_p()
        size = c_size()
        errors.check(
            lib().sid_mounter_query_nonce(
                self.handle,
                image_type.encode("utf-8") if image_type is not None else None,
                ctypes.byref(pointer),
                ctypes.byref(size),
            )
        )
        return _consume_buffer(pointer, c_uint64(size.value))

    def query_personalization_identifiers(self, image_type: Optional[str] = None) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_mounter_query_personalization_identifiers(
                self.handle,
                image_type.encode("utf-8") if image_type is not None else None,
                ctypes.byref(node),
            )
        )
        return to_python(node)

    def query_personalization_manifest(
        self, image_type: str, signature: bytes
    ) -> bytes:
        data = bytes(signature)
        buffer = ctypes.create_string_buffer(data, len(data))
        pointer = ctypes.c_void_p()
        size = c_size()
        errors.check(
            lib().sid_mounter_query_personalization_manifest(
                self.handle,
                image_type.encode("utf-8"),
                buffer,
                len(data),
                ctypes.byref(pointer),
                ctypes.byref(size),
            )
        )
        del buffer
        return _consume_buffer(pointer, c_uint64(size.value))

    def roll_personalization_nonce(self) -> None:
        errors.check(lib().sid_mounter_roll_personalization_nonce(self.handle))

    def roll_cryptex_nonce(self) -> None:
        errors.check(lib().sid_mounter_roll_cryptex_nonce(self.handle))

    def mount_personalized(
        self,
        image: bytes,
        trust_cache: bytes = b"",
        build_manifest: bytes = b"",
        info_plist: Any = None,
        unique_chip_id: int = 0,
        progress: Optional[Callable[[int, int], None]] = None,
    ) -> None:
        """Mounts a personalized Developer Disk Image (queries TSS if needed)."""
        image_data = bytes(image)
        trust_data = bytes(trust_cache)
        manifest_data = bytes(build_manifest)
        image_buffer = ctypes.create_string_buffer(image_data, len(image_data))
        trust_buffer = (
            ctypes.create_string_buffer(trust_data, len(trust_data))
            if trust_data
            else None
        )
        manifest_buffer = (
            ctypes.create_string_buffer(manifest_data, len(manifest_data))
            if manifest_data
            else None
        )
        callback: Any = None
        if progress is not None:
            def bridge(done: int, total: int, _user: Any) -> None:
                progress(done, total)

            callback = PROGRESS_CB(bridge)
        with ExitStack() as stack:
            info_owner = (
                stack.enter_context(from_python(info_plist))
                if info_plist is not None
                else None
            )
            errors.check(
                lib().sid_mounter_mount_personalized(
                    self.handle,
                    image_buffer,
                    len(image_data),
                    trust_buffer if trust_buffer is not None else None,
                    len(trust_data),
                    manifest_buffer if manifest_buffer is not None else None,
                    len(manifest_data),
                    info_owner.node if info_owner is not None else None,
                    unique_chip_id,
                    callback,
                    None,
                )
            )
        del image_buffer, trust_buffer, manifest_buffer, callback


# pymobiledevice3 name.
MobileImageMounterService = MounterService


class HeartbeatService(_Service):
    """``com.apple.mobile.heartbeat``: connection keep-alive."""

    _free = "sid_heartbeat_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_heartbeat_new(device.handle, ctypes.byref(self._handle)))

    def send(self, value: Any) -> None:
        with from_python(value) as owner:
            errors.check(lib().sid_heartbeat_send(self.handle, owner.node))

    def receive(self, timeout_ms: int = 1000) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_heartbeat_receive(self.handle, timeout_ms, ctypes.byref(node))
        )
        return to_python(node)

    def get_marco(self, timeout_ms: int = 1000) -> int:
        interval = c_uint64()
        errors.check(
            lib().sid_heartbeat_get_marco(
                self.handle, timeout_ms, ctypes.byref(interval)
            )
        )
        return int(interval.value)

    def send_polo(self) -> None:
        errors.check(lib().sid_heartbeat_send_polo(self.handle))

    def perform(self, timeout_ms: int = 1000) -> int:
        interval = c_uint64()
        errors.check(
            lib().sid_heartbeat_perform(
                self.handle, timeout_ms, ctypes.byref(interval)
            )
        )
        return int(interval.value)


class DebugserverService(_Service):
    """``com.apple.debugserver``: debug server and GDB remote commands."""

    _free = "sid_debugserver_free"

    def __init__(self, device: Any, service_name: Optional[str] = None):
        self._service_name = service_name
        super().__init__(device)

    def _open(self, device: Any) -> None:
        if self._service_name is not None:
            errors.check(
                lib().sid_debugserver_new_service(
                    device.handle,
                    self._service_name.encode("utf-8"),
                    ctypes.byref(self._handle),
                )
            )
        else:
            errors.check(
                lib().sid_debugserver_new(device.handle, ctypes.byref(self._handle))
            )

    @staticmethod
    def _argv(arguments: Any):
        items = [
            arg.encode("utf-8") if isinstance(arg, str) else bytes(arg)
            for arg in arguments
        ]
        if not items:
            return None, 0
        return (ctypes.c_char_p * len(items))(*items), len(items)

    @staticmethod
    def _take_response(raw: ctypes.c_char_p) -> Optional[str]:
        try:
            return raw.value.decode("utf-8", "replace") if raw.value else None
        finally:
            if raw.value:
                lib().sid_free(raw)

    def send_command(self, name: str, argv: Any = ()) -> Optional[str]:
        array, count = self._argv(argv)
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_debugserver_send_command(
                self.handle,
                name.encode("utf-8"),
                array,
                count,
                ctypes.byref(raw),
            )
        )
        del array
        return self._take_response(raw)

    def set_argv(self, argv: Any) -> Optional[str]:
        array, count = self._argv(argv)
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_debugserver_set_argv(
                self.handle, array, count, ctypes.byref(raw)
            )
        )
        del array
        return self._take_response(raw)

    def set_environment(self, env: str) -> Optional[str]:
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_debugserver_set_environment(
                self.handle, env.encode("utf-8"), ctypes.byref(raw)
            )
        )
        return self._take_response(raw)

    def set_ack_mode(self, enabled: bool) -> None:
        errors.check(
            lib().sid_debugserver_set_ack_mode(self.handle, 1 if enabled else 0)
        )


class RestoreService(_Service):
    """``com.apple.mobile.restored``: firmware restore protocol."""

    _free = "sid_restore_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_restore_new(device.handle, ctypes.byref(self._handle)))

    def query_type(self) -> tuple[str, int]:
        raw = ctypes.c_char_p()
        version = c_uint64()
        errors.check(
            lib().sid_restore_query_type(
                self.handle, ctypes.byref(raw), ctypes.byref(version)
            )
        )
        try:
            return (raw.value.decode("utf-8", "replace") if raw.value else "", int(version.value))
        finally:
            if raw.value:
                lib().sid_free(raw)

    def query_value(self, key: str) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_restore_query_value(
                self.handle, key.encode("utf-8"), ctypes.byref(node)
            )
        )
        return to_python(node)

    def send(self, value: Any) -> None:
        with from_python(value) as owner:
            errors.check(lib().sid_restore_send(self.handle, owner.node))

    def receive(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_restore_receive(self.handle, ctypes.byref(node)))
        return to_python(node)

    def start_restore(self, options: Any, version: int) -> None:
        with from_python(options) as owner:
            errors.check(
                lib().sid_restore_start_restore(self.handle, owner.node, int(version))
            )

    def reboot(self) -> None:
        errors.check(lib().sid_restore_reboot(self.handle))

    def goodbye(self) -> None:
        errors.check(lib().sid_restore_goodbye(self.handle))


class FileRelayService(_Service):
    """``com.apple.mobile.file_relay``."""

    _free = "sid_file_relay_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_file_relay_new(device.handle, ctypes.byref(self._handle)))

    def request_sources(self, sources: list[str], timeout_ms: int = 0) -> int:
        from .._plist import string_array

        array = string_array(sources)
        connection = ctypes.c_void_p()
        errors.check(
            lib().sid_file_relay_request_sources(
                self.handle, array, ctypes.byref(connection), int(timeout_ms)
            )
        )
        del array
        return int(connection.value or 0)


class MobileactivationService(_Service):
    """``com.apple.mobileactivation``."""

    _free = "sid_mobileactivation_free"

    def _open(self, device: Any) -> None:
        errors.check(
            lib().sid_mobileactivation_new(device.handle, ctypes.byref(self._handle))
        )

    def get_activation_state(self) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_mobileactivation_get_activation_state(
                self.handle, ctypes.byref(node)
            )
        )
        return to_python(node)

    def create_activation_session_info(self) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_mobileactivation_create_activation_session_info(
                self.handle, ctypes.byref(node)
            )
        )
        return to_python(node)

    def create_activation_info(self) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_mobileactivation_create_activation_info(
                self.handle, ctypes.byref(node)
            )
        )
        return to_python(node)

    def activate(self, activation_record: Any) -> None:
        with from_python(activation_record) as owner:
            errors.check(
                lib().sid_mobileactivation_activate(self.handle, owner.node)
            )

    def deactivate(self) -> None:
        errors.check(lib().sid_mobileactivation_deactivate(self.handle))


class CompanionProxyService(_Service):
    """``com.apple.companion_proxy``."""

    _free = "sid_companion_proxy_free"

    def _open(self, device: Any) -> None:
        errors.check(
            lib().sid_companion_proxy_new(device.handle, ctypes.byref(self._handle))
        )

    def get_device_registry(self) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_companion_proxy_get_device_registry(
                self.handle, ctypes.byref(node)
            )
        )
        return to_python(node)

    def get_value_from_registry(
        self, companion_udid: str, key: str
    ) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_companion_proxy_get_value_from_registry(
                self.handle,
                companion_udid.encode("utf-8"),
                key.encode("utf-8"),
                ctypes.byref(node),
            )
        )
        return to_python(node)


class PreboardService(_Service):
    """``com.apple.preboard``."""

    _free = "sid_preboard_free"

    def _open(self, device: Any) -> None:
        errors.check(lib().sid_preboard_new(device.handle, ctypes.byref(self._handle)))

    def create_stashbag(self, manifest: Any) -> None:
        with from_python(manifest) as owner:
            errors.check(
                lib().sid_preboard_create_stashbag(self.handle, owner.node)
            )

    def commit_stashbag(self, manifest: Any) -> None:
        with from_python(manifest) as owner:
            errors.check(
                lib().sid_preboard_commit_stashbag(self.handle, owner.node)
            )


class ReverseProxyService:
    """Reverse proxy helper (process-wide)."""

    def __init__(self, device: Any):
        self.device = device

    @staticmethod
    def start(device: Any, port: int = 0) -> None:
        errors.check(
            lib().sid_reverse_proxy_start(device.handle, int(port))
        )

    @staticmethod
    def stop() -> None:
        errors.check(lib().sid_reverse_proxy_stop())


__all__ = [
    "DebugserverService",
    "DiagnosticsService",
    "HeartbeatService",
    "HouseArrestService",
    "InstallationProxyService",
    "MisagentService",
    "MobileImageMounterService",
    "MounterService",
    "NotificationProxyService",
    "ScreenshotService",
    "SpringBoardService",
    "SyslogService",
]
