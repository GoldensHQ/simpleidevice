"""pymobiledevice3-shaped diagnostics service.

A native device gets the synchronous ``sid_diagnostics_*`` class; a
pymobiledevice3-shaped client gets the async native wrapper
(``get_battery``, ``ioregistry``, ...).
"""

from ._dispatch import dispatcher as _dispatcher
from ._native_async import NativeDiagnosticsService as _Async
from .impl import DiagnosticsService as _Native

DiagnosticsService = _dispatcher(_Native, _Async)

__all__ = ["DiagnosticsService"]
