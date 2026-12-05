"""Python bindings for the simpleidevice C library.

The package is a thin ctypes layer over the ``sid_*`` API shipped by the
simpleidevice fork of libimobiledevice.  It is shaped like pymobiledevice3 so
existing code reads the same way::

    from simpleidevice import LockdownClient
    from simpleidevice.afc import AfcService
    from simpleidevice.backup2 import Mobilebackup2Service

    client = LockdownClient()
    print(client.get_value(key="ProductVersion"))

    afc = AfcService(client)
    print(afc.listdir("/"))

    backup = Mobilebackup2Service(client)
    backup.restore("/path/to/backup", system=True, no_reboot=True)

Nothing in this package spawns a subprocess: backup and restore run in-process
through the same engine the ``idevicebackup2`` tool drives.
"""

__version__ = "1.4.0"

from . import errors
from . import device  # noqa: F401  (binds device/errors before usbmux loads)
from . import usbmux
from .afc import AfcService, AfcFileInfo
from .backup2 import BackupFile, Command, Mobilebackup2Service
from .device import Connection, Device, LockdownClient, device_list, list_devices
from .errors import (
    AfcError,
    BackupError,
    DeviceLockedError,
    DeviceNotFoundError,
    NotPairedError,
    PasswordRequiredError,
    SimpleIDeviceError,
)
from .services import (
    DiagnosticsService,
    HouseArrestService,
    InstallationProxyService,
    NotificationProxyService,
    ScreenshotService,
    SpringBoardService,
    SyslogService,
)

__all__ = [
    "AfcError",
    "AfcFileInfo",
    "AfcService",
    "BackupError",
    "BackupFile",
    "Command",
    "Connection",
    "Device",
    "DeviceLockedError",
    "DeviceNotFoundError",
    "DiagnosticsService",
    "HouseArrestService",
    "InstallationProxyService",
    "LockdownClient",
    "Mobilebackup2Service",
    "NotPairedError",
    "NotificationProxyService",
    "PasswordRequiredError",
    "ScreenshotService",
    "SimpleIDeviceError",
    "usbmux",
    "SpringBoardService",
    "SyslogService",
    "device_list",
    "errors",
    "list_devices",
]
