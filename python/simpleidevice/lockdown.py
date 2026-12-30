"""Lockdown client, shaped like pymobiledevice3's ``LockdownClient``.

Includes the async session surface (``lockdown_session`` / ``LockdownAdapter``)
that GoldenNugget and other async callers use: the native ``Device`` is
synchronous, so every lockdown call is dispatched to a worker thread and
closed safely on exit.
"""

from __future__ import annotations

import asyncio
from contextlib import asynccontextmanager
from typing import Any, Dict, Optional

from .device import Connection, Device, LockdownClient, device_list, list_devices
from .errors import DeviceNotFoundError, OperationNotSupported, SimpleIDeviceError

#: Lockdown keys read through ``LockdownAdapter.all_values`` when the device
#: does not answer the full ``get_info()`` snapshot.
_ALL_VALUES_KEYS = (
    "BuildVersion", "CPUArchitecture", "DeviceClass", "DeviceName",
    "HardwareModel", "HardwarePlatform", "ModelNumber", "ProductName",
    "ProductType", "ProductVersion", "RegionInfo", "SerialNumber",
    "TimeIntervalSince1970", "UniqueDeviceID", "WiFiAddress",
)


class LockdownAdapter:
    """Async-shaped wrapper around a synchronous :class:`~simpleidevice.device.Device`.

    Mirrors the ``LockdownClient`` surface async callers use: ``get_value``,
    ``set_value``, ``remove_value``, ``query_type``, ``all_values``,
    ``paired``, ``udid``, ``device_name``, ``get_locale``, ``pair``,
    ``unpair`` and ``close``.
    """

    paired = True

    def __init__(self, device: Device) -> None:
        # ``_device`` is also what ``Mobilebackup2Service._coerce`` unwraps,
        # so the native session is reused instead of opening a second one.
        self._device = device
        self._values: Optional[Dict[str, Any]] = None

    @property
    def udid(self) -> str:
        return self._device.udid

    @property
    def native_device(self) -> Device:
        """The underlying :class:`~simpleidevice.device.Device` of this session."""
        return self._device

    @property
    def device_name(self) -> Optional[str]:
        return getattr(self._device, "device_name", None) or self._device.udid

    @property
    def product_version(self) -> Optional[str]:
        try:
            return self.all_values.get("ProductVersion")
        except Exception:
            return None

    @property
    def product_type(self) -> Optional[str]:
        try:
            return self.all_values.get("ProductType")
        except Exception:
            return None

    @property
    def all_values(self) -> Dict[str, Any]:
        if self._values is None:
            values: Dict[str, Any] = {}
            try:
                info = self._device.get_info()
            except Exception:
                info = None
            if isinstance(info, dict) and info:
                values = dict(info)
            else:
                for key in _ALL_VALUES_KEYS:
                    try:
                        value = self._device.get_value(None, key)
                    except Exception:
                        continue
                    if value is not None:
                        values[key] = value
            self._values = values
        return self._values

    async def get_value(self, domain: Optional[str] = None,
                        key: Optional[str] = None) -> Any:
        return await asyncio.to_thread(self._device.get_value, domain, key)

    async def set_value(self, value: Any, domain: Optional[str] = None,
                        key: Optional[str] = None) -> None:
        await asyncio.to_thread(self._device.set_value, value, domain, key)
        self._values = None

    async def remove_value(self, domain: Optional[str] = None,
                           key: Optional[str] = None) -> None:
        await asyncio.to_thread(self._device.remove_value, domain, key)
        self._values = None

    async def query_type(self) -> Optional[str]:
        return await asyncio.to_thread(self._device.query_type)

    async def get_locale(self) -> Optional[str]:
        try:
            domain = await asyncio.to_thread(
                self._device.get_value, "com.apple.international", None)
        except Exception:
            return None
        if isinstance(domain, dict):
            return (domain.get("Locale")
                    or domain.get("AppleLocale")
                    or domain.get("Language"))
        return None

    async def pair(self) -> None:
        await asyncio.to_thread(self._device.pair)

    async def unpair(self) -> None:
        await asyncio.to_thread(self._device.unpair)

    def start_lockdown_service(self, *args, **kwargs):
        raise OperationNotSupported(
            "start_lockdown_service() needs a pymobiledevice3 LockdownClient")

    async def close(self) -> None:
        try:
            await asyncio.to_thread(self._device.close)
        except Exception:
            pass


@asynccontextmanager
async def lockdown_session(serial: Optional[str] = None, *,
                           autopair: bool = True,
                           pair_timeout: Optional[float] = 120.0,
                           connection_type: Optional[str] = None,
                           usbmux_address: Optional[str] = None):
    """Open a lockdown connection to the device and close it safely on exit."""
    device: Optional[Device] = None
    try:
        device = await create_using_usbmux(
            serial=serial, autopair=False,
            pair_timeout=pair_timeout if pair_timeout is not None else 120.0,
            connection_type=connection_type, usbmux_address=usbmux_address)
    except Exception:
        # Fall back to manual enumeration if create_using_usbmux failed.
        entries = await asyncio.to_thread(list_devices)
        for entry in entries:
            if serial is None or entry.udid == serial or entry.serial == serial:
                device = Device(serial=entry.udid)
                break
        if device is None:
            raise DeviceNotFoundError(f"no device found for serial {serial!r}")

    if autopair and not getattr(device, "is_paired", lambda: True)():
        try:
            await asyncio.to_thread(device.pair)
        except Exception:
            pass

    adapter = LockdownAdapter(device)
    try:
        yield adapter
    finally:
        await adapter.close()


async def create_using_usbmux(
    serial: Optional[str] = None,
    autopair: bool = False,
    pair_timeout: float = 120.0,
    connection_type: Optional[str] = None,
    usbmux_address: Optional[str] = None,
) -> LockdownClient:
    """Opens a native device session (lockdown-equivalent).

    The native backend owns its own connection lifecycle through
    :class:`~simpleidevice.device.Device`; the pymobiledevice3-style keyword
    surface is kept so callers only change the import.
    """
    device: Optional[Device] = None
    for entry in list_devices():
        if serial is None or entry.udid == serial or entry.serial == serial:
            device = Device(serial=entry.udid)
            break
    if device is None:
        raise DeviceNotFoundError(f"no device found for serial {serial!r}")

    if autopair and not device.is_paired():
        device.pair()
    return device


__all__ = [
    "Connection",
    "Device",
    "LockdownAdapter",
    "LockdownClient",
    "create_using_usbmux",
    "device_list",
    "list_devices",
    "lockdown_session",
]
