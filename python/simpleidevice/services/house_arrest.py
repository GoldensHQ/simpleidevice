"""pymobiledevice3-shaped house-arrest service.

A native device gets the synchronous native AFC-rooted class; a
pymobiledevice3-shaped client gets the async wrapper that supports
``send_command(bundle, "VendContainer")`` followed by AFC calls.
"""

from ._dispatch import dispatcher as _dispatcher
from ._native_async import NativeHouseArrestService as _Async
from .impl import HouseArrestService as _Native

HouseArrestService = _dispatcher(_Native, _Async)

__all__ = ["HouseArrestService"]
