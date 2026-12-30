"""pymobiledevice3-shaped service connection (async)."""

from __future__ import annotations

from typing import Any, Mapping, Optional

#: pymobiledevice3 reads this when it hands a service its TLS socket; the
#: native backend negotiates TLS itself, so this value is only a compatibility
#: knob. The default matches the 60 s budget slow/post-reboot devices need.
DEFAULT_SSL_HANDSHAKE_TIMEOUT = 60


class ServiceConnection:
    """Async service connection; the native backend drives its own services."""

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        raise NotImplementedError(
            "simpleidevice: ServiceConnection is not used by the native backend"
        )


__all__ = ["DEFAULT_SSL_HANDSHAKE_TIMEOUT", "ServiceConnection"]
