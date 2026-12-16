"""RemotePairing tunnel to a device's Remote Service Discovery network."""

from __future__ import annotations

import ctypes
from typing import Optional

from . import errors
from ._api import c_handle, lib
from .pairing import RemotePairingPairing, _take_peer, PeerDevice


class Tunnel:
    """An established RemotePairing tunnel (TLS-PSK CDTunnel)."""

    def __init__(self, handle: c_handle):
        self._handle = handle

    @classmethod
    def create_rppairing(
        cls,
        host: str,
        port: int,
        pairing: RemotePairingPairing,
        timeout_ms: int = 10000,
    ) -> "Tunnel":
        handle = c_handle()
        errors.check(
            lib().sid_tunnel_create_rppairing(
                host.encode("utf-8"),
                port,
                pairing.handle,
                timeout_ms,
                ctypes.byref(handle),
            )
        )
        return cls(handle)

    @property
    def handle(self) -> c_handle:
        if not self._handle or not self._handle.value:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, "Tunnel is closed"
            )
        return self._handle

    @property
    def rsd_port(self) -> int:
        return int(lib().sid_tunnel_rsd_port(self.handle))

    def detach(self) -> c_handle:
        """Transfers ownership (used by Device.from_rsd)."""
        handle = self.handle
        self._handle = c_handle()
        return handle

    def close(self) -> None:
        if self._handle and self._handle.value:
            lib().sid_tunnel_free(self._handle)
        self._handle = c_handle()

    def __enter__(self) -> "Tunnel":
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass


__all__ = ["Tunnel", "PeerDevice", "RemotePairingPairing", "_take_peer"]
