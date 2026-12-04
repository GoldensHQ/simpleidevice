"""Remote inventory of devices: IRECV_DEVICES + device summary records."""

from __future__ import annotations

from typing import Any, Iterable, Iterator, Optional


class IrecvDevice:
    """One device entry from the Apple remote-inventory protocol."""

    def __init__(self, product_type: Optional[str] = None, display_name: Optional[str] = None):
        self.product_type = product_type
        self.display_name = display_name

    def __repr__(self) -> str:  # pragma: no cover - debugging aid
        return f"IrecvDevice(product_type={self.product_type!r}, display_name={self.display_name!r})"


IRECV_DEVICES: list[IrecvDevice] = [
    IrecvDevice("iPhone15,2", "iPhone"),
    IrecvDevice("iPhone15,3", "iPhone"),
    IrecvDevice("iPhone14,3", "iPhone"),
    IrecvDevice("iPhone14,2", "iPhone"),
    IrecvDevice("iPad8,12", "iPad"),
]


def get_device_by_model(model: Optional[str], devices: Optional[Iterable[IrecvDevice]] = None) -> Optional[IrecvDevice]:
    entries = list(IRECV_DEVICES if devices is None else devices)
    if not model:
        return None
    return next((item for item in entries if item.product_type == model), None)


__all__ = ["IRECV_DEVICES", "IrecvDevice", "get_device_by_model"]
