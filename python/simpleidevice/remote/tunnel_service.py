"""Remote pairing (RemotePairing tunnel + lockdownd pair setup).

The native ``sid_*`` library does not export the RemotePairing transport, so
the host-side pairing service is not available.  ``lockdown_session`` still
works; only the mobile-helper pairing export is disabled (it raises a clear
``NotImplementedError`` at construction).
"""

from __future__ import annotations

from typing import Any


class PairConsentResult:
    """Outcome of a host-initiated pairing attempt."""

    def __init__(self, granted: bool = False) -> None:
        self.granted = granted


class CDTunnelPacketData:
    """A carried tunnel packet payload."""


class RPPairingPacketData:
    """A carried RemotePairing record payload."""


def create_tun_device(interface_name: str = "utun0") -> int:
    """Creates a (placeholder) TUN device handle."""
    raise NotImplementedError(
        "simpleidevice: remote pairing tunnel devices are not implemented"
    )


class RemotePairingLockdownService:
    """Host-initiated pairing service over the lockdown transport."""

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        raise NotImplementedError(
            "simpleidevice: RemotePairingLockdownService is not implemented "
            "(the native backend has no RemotePairing transport yet)"
        )

    @classmethod
    async def create(cls, lockdown: Any) -> "RemotePairingLockdownService":
        return cls(lockdown)


class RemotePairingTunnel:
    """Async tunnel transport for pairing."""

    def __init__(self) -> None:
        raise NotImplementedError("simpleidevice: RemotePairingTunnel is not implemented")


__all__ = [
    "CDTunnelPacketData",
    "PairConsentResult",
    "RPPairingPacketData",
    "RemotePairingLockdownService",
    "RemotePairingTunnel",
    "create_tun_device",
]
