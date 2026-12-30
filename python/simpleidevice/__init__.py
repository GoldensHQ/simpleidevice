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

__version__ = "1.5.1"

import importlib

# Submodules that may be imported lazily.  Keeping these out of the module's
# top level avoids re-entering the package (and the "partially initialized
# module" circular import) when a single submodule such as ``_library`` is
# imported in isolation, e.g. by the engine load check in the build scripts.
_LAZY_SUBMODULES = (
    "errors",
    "exceptions",
    "device",
    "device_errors",
    "usbmux",
    "afc",
    "apple_id",
    "backup2",
    "keyring",
    "services",
    "lockdown",
    "ca",
    "irecv_devices",
    "device_names",
    "apple_device_models",
    "device_name",
    "models_list",
    "model_names",
    "device_table",
    "developer",
    "device_models",
    "device_model",
    "models",
    "devices",
    "apple_devices",
    "service_connection",
    "remote",
    "pairing",
    "tunnel",
    "_api",
    "_library",
    "_plist",
)


def __getattr__(name: str):
    if name in _LAZY_SUBMODULES:
        module = importlib.import_module(f".{name}", __name__)
        globals()[name] = module
        return module
    # Fall back to attributes exported by the lazily loaded submodules.
    for modname in ("device", "device_errors", "errors", "exceptions", "afc", "apple_id", "backup2", "developer",
                    "services", "usbmux", "lockdown", "ca", "irecv_devices",
                    "device_models", "device_model", "models", "devices",
                    "apple_devices", "service_connection", "pairing", "tunnel"):
        try:
            module = importlib.import_module(f".{modname}", __name__)
        except (ImportError, ModuleNotFoundError):
            continue
        if hasattr(module, name):
            value = getattr(module, name)
            globals()[name] = value
            return value
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")


def __dir__():
    return sorted(set(globals()) | set(_LAZY_SUBMODULES) | set(__all__))


__all__ = [
    "AfcError",
    "AfcFileInfo",
    "AfcService",
    "BackupError",
    "BackupFile",
    "Command",
    "Connection",
    "DebugserverService",
    "Device",
    "DeviceLockedError",
    "DeviceNotFoundError",
    "DiagnosticsService",
    "HeartbeatService",
    "HouseArrestService",
    "InstallationProxyService",
    "LockdownClient",
    "MisagentService",
    "MobileImageMounterService",
    "Mobilebackup2Service",
    "MounterService",
    "PairRecord",
    "PeerDevice",
    "RemotePairingPairing",
    "Tunnel",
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