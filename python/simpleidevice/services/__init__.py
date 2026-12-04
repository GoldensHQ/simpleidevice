"""Typed service wrappers, named like their pymobiledevice3 counterparts."""

from __future__ import annotations

from .afc import AfcError, AfcFileInfo, AfcService
from .diagnostics import DiagnosticsService
from .house_arrest import HouseArrestService
from .installation_proxy import InstallationProxyService
from .mobile_config import MobileConfigService
from .notification_proxy import NotificationProxyService
from .screenshot import ScreenshotService
from .springboard import SpringBoardService, SpringBoardServicesService
from .syslog import SyslogService
from .impl import _Service

__all__ = [
    "AfcError",
    "AfcFileInfo",
    "AfcService",
    "DiagnosticsService",
    "HouseArrestService",
    "InstallationProxyService",
    "MobileConfigService",
    "NotificationProxyService",
    "ScreenshotService",
    "SpringBoardService",
    "SpringBoardServicesService",
    "SyslogService",
    "_Service",
]
