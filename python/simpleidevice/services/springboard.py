"""pymobiledevice3-shaped springboard services service.

A native device gets the synchronous ``sid_springboard_*`` class; a
pymobiledevice3-shaped client gets the async native wrapper
(``get_icon_pngdata``, ...).
"""

from ._dispatch import dispatcher as _dispatcher
from ._native_async import NativeSpringBoardServicesService as _Async
from .impl import SpringBoardService as _Native

SpringBoardService = _dispatcher(_Native, _Async)
SpringBoardServicesService = SpringBoardService

__all__ = ["SpringBoardService", "SpringBoardServicesService"]
