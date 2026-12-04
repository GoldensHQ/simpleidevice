"""pymobiledevice3-shaped installation proxy service.

A native device gets the synchronous ``sid_instproxy_*`` class; a
pymobiledevice3-shaped client gets the async native wrapper, which exposes
``get_apps``/``install_from_local`` as GoldenNugget calls them.
"""

from ._dispatch import dispatcher as _dispatcher
from ._native_async import NativeInstallationProxyService as _Async
from .impl import InstallationProxyService as _Native

InstallationProxyService = _dispatcher(_Native, _Async)

__all__ = ["InstallationProxyService"]
