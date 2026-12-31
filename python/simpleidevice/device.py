"""Device discovery and lockdown, shaped like pymobiledevice3."""

from __future__ import annotations

import ctypes
import functools
import threading
from dataclasses import dataclass
from enum import IntEnum
from typing import Any, Optional

from . import errors
from ._api import c_connection, c_handle, c_int, c_uint8, c_uint16, lib
from ._plist import PlistOwner, c_plist, from_python, to_python


class Connection(IntEnum):
    """Transport preference, mirroring ``sid_connection_t``."""

    ANY = 0
    USB = 1
    NETWORK = 2


@dataclass(frozen=True)
class DeviceEntry:
    """One device from :func:`list_devices`."""

    serial: str
    connection: Connection

    @property
    def connection_type(self) -> str:
        return "Network" if self.connection == Connection.NETWORK else "USB"

    @property
    def is_usb(self) -> bool:
        return self.connection == Connection.USB

    @property
    def is_network(self) -> bool:
        return self.connection == Connection.NETWORK

    @property
    def udid(self) -> str:
        return self.serial


def _encode(value: Optional[str]) -> Optional[bytes]:
    return None if value is None else value.encode("utf-8")


def list_devices() -> list[DeviceEntry]:
    """Devices usbmuxd reports right now (USB and network)."""
    handle = c_handle()
    errors.check(lib().sid_device_list_new(ctypes.byref(handle)))
    try:
        count = lib().sid_device_list_count(handle)
        entries: list[DeviceEntry] = []
        for index in range(count):
            udid = ctypes.c_char_p()
            connection = c_connection()
            errors.check(
                lib().sid_device_list_get(
                    handle, index, ctypes.byref(udid), ctypes.byref(connection)
                )
            )
            if udid.value:
                entries.append(
                    DeviceEntry(
                        udid.value.decode("utf-8", "replace"),
                        Connection(connection.value),
                    )
                )
        return entries
    finally:
        lib().sid_device_list_free(handle)


def device_list() -> list[DeviceEntry]:
    """Alias kept for pymobiledevice3's ``usbmux.list_devices``."""
    return list_devices()


def _synchronized(method):
    """Serialize native calls and ``close()`` on one ``Device``.

    A native call can run on a worker thread while another thread closes the
    device (a cancelled ``asyncio.to_thread`` keeps running, and its cleanup
    calls ``close()`` right away). Freeing the native handle under an active
    call corrupts the connection and ends in a segfault, so ``close()`` waits
    for the in-flight call to finish.
    """

    @functools.wraps(method)
    def wrapper(self, *args, **kwargs):
        with self._lock:
            return method(self, *args, **kwargs)

    return wrapper


class Device:
    """A connected device with a lazy lockdown session.

    ``serial`` may be omitted to take the first device that matches the
    transport preference.  Pairing is never implicit: call :meth:`pair` when
    :meth:`is_paired` is false.
    """

    def __init__(
        self,
        serial: Optional[str] = None,
        connection: Connection = Connection.ANY,
        *,
        udid: Optional[str] = None,
    ):
        self._lock = threading.RLock()
        self._handle = c_handle()
        target = serial if serial is not None else udid
        errors.check(
            lib().sid_device_new(
                ctypes.byref(self._handle),
                _encode(target),
                int(connection),
            )
        )
        self._connection = connection
        self._services: list[Any] = []

    @classmethod
    def _from_handle(cls, handle: c_handle, connection: Connection) -> "Device":
        device = cls.__new__(cls)
        device._lock = threading.RLock()
        device._handle = handle
        device._connection = connection
        device._services = []
        return device

    @classmethod
    def from_rsd(cls, tunnel: Any) -> "Device":
        """Opens a device through a RemotePairing tunnel (iOS 17+).

        The tunnel is consumed whether the call succeeds or fails.
        """
        handle = tunnel.detach() if hasattr(tunnel, "detach") else tunnel
        device_handle = c_handle()
        errors.check(lib().sid_device_new_rsd(handle, ctypes.byref(device_handle)))
        return cls._from_handle(device_handle, Connection.ANY)

    @classmethod
    def from_tcp(
        cls,
        host: str,
        port: int,
        pair_record: Any,
        *,
        pair_record_handle: Optional[c_handle] = None,
    ) -> "Device":
        """Opens a network device with classic lockdownd over TCP."""
        record = pair_record_handle if pair_record_handle is not None else pair_record.handle
        device_handle = c_handle()
        errors.check(
            lib().sid_device_new_tcp(
                host.encode("utf-8"), port, record, ctypes.byref(device_handle)
            )
        )
        return cls._from_handle(device_handle, Connection.NETWORK)

    # -- lifecycle ---------------------------------------------------------
    @_synchronized
    def close(self) -> None:
        for service in reversed(self._services):
            try:
                service.close()
            except Exception:
                pass
        self._services.clear()
        if self._handle:
            lib().sid_device_free(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "Device":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    async def __aenter__(self) -> "Device":
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        self.close()
        return False

    def __del__(self) -> None:  # best effort; explicit close wins
        try:
            self.close()
        except Exception:
            pass

    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.SimpleIDeviceError(errors.SID_E_INVALID_ARG, "device is closed")
        return self._handle

    def _track(self, service: Any) -> Any:
        self._services.append(service)
        return service

    # -- identity ----------------------------------------------------------
    @property
    @_synchronized
    def udid(self) -> str:
        raw = lib().sid_device_udid(self.handle)
        return raw.decode("utf-8", "replace") if raw else ""

    @property
    def serial(self) -> str:
        return self.udid

    @property
    @_synchronized
    def connection(self) -> Connection:
        return Connection(lib().sid_device_connection(self.handle))

    # -- lockdown ----------------------------------------------------------
    @_synchronized
    def get_value(
        self,
        domain: Optional[str] = None,
        key: Optional[str] = None,
        *,
        value_only: bool = True,
    ) -> Any:
        """Reads a lockdown value (``key=None`` reads the whole domain).

        Like pymobiledevice3, ``key`` is returned directly; when ``key`` is
        None the domain dictionary comes back.
        """
        node = c_plist()
        errors.check(
            lib().sid_device_get_value(
                self.handle, _encode(domain), _encode(key), ctypes.byref(node)
            )
        )
        return to_python(node)

    @_synchronized
    def get_info(self) -> dict[str, Any]:
        node = c_plist()
        errors.check(lib().sid_device_get_info(self.handle, ctypes.byref(node)))
        info = to_python(node)
        return info if isinstance(info, dict) else {}

    def all_values(self) -> dict[str, Any]:
        return self.get_info()

    @_synchronized
    def set_value(
        self,
        value: Any,
        domain: Optional[str] = None,
        key: Optional[str] = None,
    ) -> None:
        owner = from_python(value)
        try:
            errors.check(
                lib().sid_device_set_value(
                    self.handle, _encode(domain), _encode(key), owner.node
                )
            )
        finally:
            owner.close()

    @_synchronized
    def remove_value(self, domain: Optional[str] = None, key: Optional[str] = None) -> None:
        errors.check(
            lib().sid_device_remove_value(
                self.handle, _encode(domain), _encode(key)
            )
        )

    @_synchronized
    def query_type(self) -> str:
        raw = ctypes.c_char_p()
        errors.check(lib().sid_device_query_type(self.handle, ctypes.byref(raw)))
        try:
            return raw.value.decode("utf-8", "replace") if raw.value else ""
        finally:
            if raw.value:
                lib().sid_free(raw)

    @_synchronized
    def is_paired(self) -> bool:
        paired = c_int()
        errors.check(lib().sid_device_is_paired(self.handle, ctypes.byref(paired)))
        return bool(paired.value)

    @property
    def paired(self) -> bool:
        return self.is_paired()

    def is_locked(self) -> bool:
        """Whether the device refuses services until it is unlocked.

        A paired device answers the lockdown handshake while it sits on the
        lock screen (or on its way through boot), so pairing alone says nothing
        about whether a restore can run. Only ``StartService`` reveals the lock:
        ``com.apple.afc`` is the cheapest probe because lockdownd just reserves
        the port — no socket is opened and nothing on the device changes. Any
        other failure is reported as "not locked", so an unrelated service
        problem can never be mistaken for a locked screen.
        """
        try:
            self.start_service("com.apple.afc")
        except (errors.DeviceLockedError, errors.PasswordRequiredError):
            return True
        except errors.SimpleIDeviceError:
            return False
        return False

    @property
    def locked(self) -> bool:
        return self.is_locked()

    @_synchronized
    def pair(self) -> None:
        errors.check(lib().sid_device_pair(self.handle))

    @_synchronized
    def validate_pair(self) -> None:
        errors.check(lib().sid_device_validate_pair(self.handle))

    @_synchronized
    def unpair(self) -> None:
        errors.check(lib().sid_device_unpair(self.handle))

    @_synchronized
    def rp_pair_lockdown(self, host_name: str, pairing, timeout_ms: int = 30000):
        """RemotePairing pair-verify/setup over the lockdown channel.

        See :func:`simpleidevice.pairing.pair_lockdown`: promptless, because
        lockdownd only lends ``remotepairingdeviced.lockdown`` to an
        already-paired host. Returns the peer device identity.
        """
        from .pairing import pair_lockdown

        return pair_lockdown(self, host_name, pairing, timeout_ms)

    @_synchronized
    def start_service(
        self, identifier: str, *, escrow_bag: bool = False
    ) -> tuple[int, bool]:
        """Starts a lockdown service; returns ``(port, ssl_enabled)``."""
        port = c_uint16()
        ssl_enabled = c_uint8()
        function = (
            lib().sid_device_start_service_with_escrow_bag
            if escrow_bag
            else lib().sid_device_start_service
        )
        errors.check(
            function(
                self.handle,
                _encode(identifier),
                ctypes.byref(port),
                ctypes.byref(ssl_enabled),
            )
        )
        return int(port.value), bool(ssl_enabled.value)

    @_synchronized
    def start_session(self, host_id: Optional[str] = None) -> tuple[str, bool]:
        """Starts a lockdown session; returns ``(session_id, ssl_enabled)``."""
        session_id = ctypes.c_char_p()
        ssl_enabled = c_int()
        errors.check(
            lib().sid_device_start_session(
                self.handle,
                _encode(host_id),
                ctypes.byref(session_id),
                ctypes.byref(ssl_enabled),
            )
        )
        try:
            value = session_id.value.decode("utf-8", "replace") if session_id.value else ""
        finally:
            if session_id.value:
                lib().sid_free(session_id)
        return value, bool(ssl_enabled.value)

    @_synchronized
    def stop_session(self, session_id: str) -> None:
        errors.check(lib().sid_device_stop_session(self.handle, _encode(session_id)))

    # -- typed services ----------------------------------------------------
    def afc(self):
        from .afc import AfcService

        return self._track(AfcService(self))

    def installation_proxy(self):
        from .services import InstallationProxyService

        return self._track(InstallationProxyService(self))

    def house_arrest(self, bundle_id: str, *, documents: bool = False):
        from .services import HouseArrestService

        return self._track(HouseArrestService(self, bundle_id, documents=documents))

    def diagnostics(self):
        from .services import DiagnosticsService

        return self._track(DiagnosticsService(self))

    def springboard(self):
        from .services import SpringBoardService

        return self._track(SpringBoardService(self))

    def screenshot(self):
        from .services import ScreenshotService

        return self._track(ScreenshotService(self))

    def syslog(self):
        from .services import SyslogService

        return self._track(SyslogService(self))

    def notification_proxy(self):
        from .services import NotificationProxyService

        return self._track(NotificationProxyService(self))

    def misagent(self):
        from .services import MisagentService

        return self._track(MisagentService(self))

    def mounter(self):
        from .services import MounterService

        return self._track(MounterService(self))

    mobile_image_mounter = mounter

    def heartbeat(self):
        from .services import HeartbeatService

        return self._track(HeartbeatService(self))

    def debugserver(self, service_name=None):
        from .services import DebugserverService

        return self._track(DebugserverService(self, service_name=service_name))

    def backup2(self):
        from .backup2 import Mobilebackup2Service

        return self._track(Mobilebackup2Service(self))

    def restore(self):
        from .services import RestoreService

        return self._track(RestoreService(self))

    def file_relay(self):
        from .services import FileRelayService

        return self._track(FileRelayService(self))

    def mobileactivation(self):
        from .services import MobileactivationService

        return self._track(MobileactivationService(self))

    def companion_proxy(self):
        from .services import CompanionProxyService

        return self._track(CompanionProxyService(self))

    def preboard(self):
        from .services import PreboardService

        return self._track(PreboardService(self))


# pymobiledevice3 calls the same object LockdownClient.
LockdownClient = Device


def _free_native(handle: c_handle) -> None:
    lib().sid_free(handle)


__all__ = [
    "Connection",
    "Device",
    "DeviceEntry",
    "LockdownClient",
    "PlistOwner",
    "device_list",
    "list_devices",
]
