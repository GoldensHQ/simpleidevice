"""Typed service wrappers, named like their pymobiledevice3 counterparts."""

from __future__ import annotations

from .afc import AfcError, AfcFileInfo, AfcService
from .debugserver import DebugserverService
from .diagnostics import DiagnosticsService
from .heartbeat import HeartbeatService
from .house_arrest import HouseArrestService
from .installation_proxy import InstallationProxyService
from .misagent import MisagentService
from .mobile_config import MobileConfigService
from .mounter import MobileImageMounterService, MounterService
from .notification_proxy import NotificationProxyService
from .screenshot import ScreenshotService
from .springboard import SpringBoardService, SpringBoardServicesService
from .syslog import SyslogService
from .impl import (
    _Service,
    CompanionProxyService,
    FileRelayService,
    MobileactivationService,
    PreboardService,
    RestoreService,
    ReverseProxyService,
)

__all__ = [
    "AfcError",
    "AfcFileInfo",
    "AfcService",
    "DebugserverService",
    "DiagnosticsService",
    "HeartbeatService",
    "HouseArrestService",
    "InstallationProxyService",
    "CompanionProxyService",
    "FileRelayService",
    "MisagentService",
    "MobileactivationService",
    "PreboardService",
    "RestoreService",
    "ReverseProxyService",
    "MobileConfigService",
    "MobileImageMounterService",
    "MounterService",
    "NotificationProxyService",
    "ScreenshotService",
    "SpringBoardService",
    "SpringBoardServicesService",
    "SyslogService",
    "_Service",
]
