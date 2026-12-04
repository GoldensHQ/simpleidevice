"""usbmuxd device enumeration, change notifications and reboot waits.

Shaped like ``pymobiledevice3.usbmux`` so callers migrate by changing only the
import: ``create_mux()`` returns a connection whose ``devices`` list is the
current usbmuxd snapshot, ``receive_device_state_update()`` resolves on every
attach/detach edge, and ``wait_for_reboot()`` waits out a restart the device was
just asked to perform.

The native library exposes a *snapshot* of the attached devices rather than a
long-lived usbmuxd notification socket, so the mux polls that snapshot in a
worker thread. Polling a snapshot is what keeps the semantics identical across
hosts: an edge is a difference between two consecutive snapshots.
"""

from __future__ import annotations

import asyncio
import time

from .device import Connection, DeviceEntry, device_list, list_devices

ConnectionType = Connection

#: How often the mux re-reads the attached-device snapshot.
DEFAULT_POLL_INTERVAL = 0.4


def _signature(devices) -> frozenset:
    """Identity of one snapshot: serial + transport per device."""
    return frozenset((device.serial, device.connection_type) for device in devices)


async def _attached(serial: str) -> bool:
    """Whether ``serial`` is on usbmuxd right now.

    An enumeration failure counts as "not attached": while a device is
    rebooting, or while usbmuxd is restarting, the honest answer is that it
    cannot be reached.
    """
    try:
        entries = await asyncio.to_thread(list_devices)
    except Exception:
        return False
    return any(serial in (entry.udid, entry.serial) for entry in entries)


class PlistMuxConnection:
    """Live attached-device view with pymobiledevice3's mux surface.

    ``devices`` always holds the latest snapshot; it is replaced (never mutated
    in place) whenever a new snapshot is taken, so a caller may keep a
    reference to an old list and compare signatures safely.
    """

    def __init__(self, poll_interval: float = DEFAULT_POLL_INTERVAL):
        self.poll_interval = poll_interval
        self.devices: list[DeviceEntry] = []
        self._closed = False

    async def get_device_list(self, timeout: float | None = None) -> list[DeviceEntry]:
        """Read the attached devices once. ``timeout`` is accepted for parity."""
        del timeout
        self.devices = await asyncio.to_thread(list_devices)
        return self.devices

    async def listen(self) -> None:
        """Begin watching; a snapshot is taken first if none was read yet."""
        if not self.devices:
            await self.get_device_list()

    async def receive_device_state_update(self):
        """Resolve once the attached-device set differs from ``devices``.

        Returns ``"attached"`` or ``"detached"`` after updating ``devices``.
        Polling continues until then, so callers normally wrap this in a
        timeout (``asyncio.wait_for``) rather than relying on an internal one.
        """
        before = _signature(self.devices)
        while not self._closed:
            await asyncio.sleep(self.poll_interval)
            devices = await asyncio.to_thread(list_devices)
            if _signature(devices) == before:
                continue
            attached = len(devices) > len(self.devices)
            self.devices = devices
            return "attached" if attached else "detached"
        raise asyncio.CancelledError("the mux connection was closed")

    async def close(self) -> None:
        self._closed = True


async def create_mux(usbmux_address: str | None = None,
                     timeout: float | None = None,
                     poll_interval: float = DEFAULT_POLL_INTERVAL) -> PlistMuxConnection:
    """Open the attached-device view.

    ``usbmux_address``/``timeout`` are pymobiledevice3 knobs; the native
    backend always talks to the host's usbmuxd and never holds a connection
    open, so they are accepted and ignored.
    """
    del usbmux_address, timeout
    mux = PlistMuxConnection(poll_interval)
    await mux.get_device_list()
    return mux


async def wait_for_reboot(serial: str, *,
                          timeout: float = 180.0,
                          poll_interval: float = 0.5,
                          progress=None) -> bool:
    """Wait for a device that was just asked to restart to leave and return.

    A restore hands the restart to the device and returns before it happens:
    usbmuxd keeps enumerating the device for a few seconds afterwards, so a
    reconnect made immediately hands back the session that is about to die and
    every following step fails against a powering-off phone. This waits for the
    detach edge first, then for the device to be enumerated again.

    Returns ``True`` once the device is back, ``False`` when it never left
    usbmuxd within ``timeout`` (the restart was refused or lost) — callers
    should then continue with their normal reconnect path instead of failing.
    """
    started = time.monotonic()
    deadline = started + timeout
    if progress is not None:
        progress("Waiting for the device to power off...")
    while time.monotonic() < deadline:
        if not await _attached(serial):
            if progress is not None:
                progress("Waiting for the device to come back...")
            while time.monotonic() < deadline:
                if await _attached(serial):
                    return True
                await asyncio.sleep(poll_interval)
            return False
        await asyncio.sleep(poll_interval)
    return False


__all__ = [
    "Connection",
    "ConnectionType",
    "DeviceEntry",
    "PlistMuxConnection",
    "create_mux",
    "device_list",
    "list_devices",
    "wait_for_reboot",
]
