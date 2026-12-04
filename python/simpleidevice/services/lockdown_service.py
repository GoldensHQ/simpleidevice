"""pymobiledevice3-shaped lockdown service wrapper."""

from __future__ import annotations

from typing import Any


class LockdownService:
    """Lockdown service wrapper (native backend drives its own services)."""

    SERVICE_NAME = "com.apple.lockdown"

    def __init__(self, *args: Any, **kwargs: Any) -> None:
        raise RuntimeError(
            "simpleidevice: LockdownService is not implemented over the native backend"
        )


__all__ = ["LockdownService"]
