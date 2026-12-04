"""Dispatch helpers for the pymobiledevice3-shaped service surface.

GoldenNugget calls services the pymobiledevice3 way::

    async with InstallationProxyService(lockdown=ld) as ip:
        apps = await ip.get_apps(...)

``lockdown`` is whatever ``lockdown_session()`` yields.  With the default
backend that is a pymobiledevice3 ``LockdownClient``; with the
``libimobiledevice`` backend it is the adapter, and a native
:class:`simpleidevice.device.Device` may also be passed directly.

The native service classes in :mod:`.impl` drive ``sid_*`` handles and are
synchronous, so they are returned only for a native device.  For a
pymobiledevice3-shaped client the matching pymobiledevice3 service is returned,
which keeps GoldenNugget's async, exception and method-name expectations intact
while the native service layer grows.
"""

from __future__ import annotations

import ctypes
from typing import Any, Optional


def is_native(value: Any) -> bool:
    """True when ``value`` is a native device/handle the ``sid_*`` API accepts."""
    if value is None:
        return False
    from ..device import Device

    if isinstance(value, Device):
        return True
    if isinstance(value, (ctypes.c_void_p, int)):
        return True
    return hasattr(value, "handle") and value.__class__.__module__.startswith(
        "simpleidevice"
    )


def _target(args: tuple, kwargs: dict) -> Any:
    for key in ("lockdown", "device", "lockdown_client", "client"):
        if key in kwargs:
            return kwargs[key]
    return args[0] if args else None


def dispatcher(native_cls: type, async_cls: type) -> type:
    """Builds a class that picks the native or async-native implementation.

    Returning an instance of a *different* class from ``__new__`` makes Python
    skip this class's ``__init__``, so exactly one constructor runs.  A native
    device gets the synchronous ``sid_*`` class; a pymobiledevice3-shaped
    client (which only carries a UDID) gets the async wrapper that opens its
    own native device.
    """

    class _Dispatcher(native_cls):  # type: ignore[misc, valid-type]
        def __new__(cls, *args: Any, **kwargs: Any):  # noqa: D401
            if is_native(_target(args, kwargs)):
                return native_cls(*args, **kwargs)
            return async_cls(*args, **kwargs)

    _Dispatcher.__name__ = native_cls.__name__
    _Dispatcher.__qualname__ = native_cls.__name__
    _Dispatcher.__doc__ = native_cls.__doc__
    return _Dispatcher


__all__ = ["dispatcher", "is_native"]
