"""Remote pairing (RemotePairing tunnel + wireless pairing).

The native backend implements the RemotePairing transport (pair-verify,
SRP pair-setup, TLS-PSK CDTunnel and the user-space TCP stack).  Use
:mod:`simpleidevice.pairing` for pairing exchanges and
:class:`RemotePairingTunnel` for an established tunnel.
"""

from __future__ import annotations

from typing import Any, Optional

from ..pairing import RemotePairingPairing
from ..tunnel import Tunnel


class PairConsentResult:
    """Outcome of a host-initiated pairing attempt."""

    def __init__(self, granted: bool = False) -> None:
        self.granted = granted


class CDTunnelPacketData:
    """A carried tunnel packet payload."""


class RPPairingPacketData:
    """A carried RemotePairing record payload."""


def create_tun_device(interface_name: str = "utun0") -> int:
    """The native backend uses a user-space TCP stack, not a TUN device."""
    raise NotImplementedError(
        "simpleidevice: tunnels are user-space; use RemotePairingTunnel"
    )


class RemotePairingLockdownService:
    """Host-initiated pairing service over the lockdown transport."""

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        raise NotImplementedError(
            "simpleidevice: use simpleidevice.pairing.pair_network or "
            "pairable_host_accept for wireless pairing"
        )

    @classmethod
    async def create(cls, lockdown: Any) -> "RemotePairingLockdownService":
        return cls(lockdown)


class RemotePairingTunnel:
    """RemotePairing tunnel to a device's RSD network."""

    def __init__(
        self,
        host: Any = None,
        port: int = 49152,
        pairing: Optional[RemotePairingPairing] = None,
        timeout_ms: int = 10000,
    ) -> None:
        if isinstance(host, Tunnel):
            self._tunnel = host
        elif host is None:
            raise ValueError("host is required")
        elif pairing is None:
            raise ValueError("pairing is required")
        else:
            self._tunnel = Tunnel.create_rppairing(host, port, pairing, timeout_ms)

    @property
    def rsd_port(self) -> int:
        return self._tunnel.rsd_port

    @property
    def handle(self) -> Any:
        return self._tunnel.handle

    def close(self) -> None:
        self._tunnel.close()

    def __enter__(self) -> "RemotePairingTunnel":
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()


__all__ = [
    "CDTunnelPacketData",
    "PairConsentResult",
    "RPPairingPacketData",
    "RemotePairingLockdownService",
    "RemotePairingTunnel",
    "create_tun_device",
]
