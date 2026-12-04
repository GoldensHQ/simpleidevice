"""Lockdown client, shaped like pymobiledevice3's ``LockdownClient``."""

from __future__ import annotations

from typing import Any, Optional

from .device import Connection, Device, LockdownClient, device_list, list_devices
from .errors import DeviceNotFoundError, SimpleIDeviceError

__all__ = [
    "Connection",
    "Device",
    "LockdownClient",
    "create_using_usbmux",
    "device_list",
    "list_devices",
]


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
