"""pymobiledevice3-shaped async wrappers over the native sync services.

GoldenNugget awaits its service calls (``await ip.get_apps()``,
``await afc.fopen()`` ...), but the ``sid_*`` layer is blocking.  These
wrappers resolve a native :class:`~simpleidevice.device.Device` from a
pymobiledevice3-shaped client (which only carries a UDID), run each native call
in a worker thread, and expose the method names/types GoldenNugget uses.
"""

from __future__ import annotations

import asyncio
import os
import stat as _stat
import tempfile
from functools import partial
from typing import Any, Optional

from .. import errors
from ..device import Device
from ..exceptions import AfcFileNotFoundError


def _resolve_device(value: Any) -> Any:
    """Returns something with a native ``.handle``."""
    if value is None:
        raise errors.SimpleIDeviceError(
            errors.SID_E_INVALID_ARG, "a device or UDID-bearing client is required"
        )
    if isinstance(value, Device) or hasattr(value, "handle"):
        return value
    udid = getattr(value, "udid", None) or getattr(value, "serial", None)
    if not udid:
        raise errors.SimpleIDeviceError(
            errors.SID_E_INVALID_ARG,
            "cannot resolve a native handle from the supplied client",
        )
    return Device(serial=str(udid))


def _remote_path(path: Any) -> str:
    text = str(path)
    if text in ("", "."):
        return text
    return text if text.startswith("/") else "/" + text


def _stat_dict(info: Any) -> dict[str, Any]:
    fmt = 0
    try:
        fmt = _stat.S_IFMT(int(info.mode))
    except Exception:
        pass
    if fmt == _stat.S_IFLNK:
        kind = "S_IFLNK"
    elif bool(info.is_dir) or fmt == _stat.S_IFDIR:
        kind = "S_IFDIR"
    else:
        kind = "S_IFREG"
    return {
        "st_ifmt": kind,
        "st_size": int(info.size),
        "st_mtime": int(info.mtime),
        "st_mode": int(info.mode),
    }


class _AfcFile:
    """A streaming AFC handle backed by sid_afc_stream_*."""

    def __init__(self, service: "NativeAfcService", path: str, mode: str) -> None:
        self._service = service
        self.path = path
        self.mode = mode
        self._writable = any(flag in mode for flag in ("w", "a"))
        self._append = "a" in mode
        self._handle: Optional[int] = None
        self._temp_path: Optional[str] = None
        self._file: Optional[Any] = None

    async def open(self) -> None:
        afc = self._service._require()
        if self._append:
            holder = tempfile.NamedTemporaryFile(delete=False, prefix="sid-afc-")
            holder.close()
            self._temp_path = holder.name
            try:
                await asyncio.to_thread(afc.read_to_file, self.path, self._temp_path)
            except Exception:
                pass
            self._file = await asyncio.to_thread(open, self._temp_path, "ab")
            return
        mode_int = 4 if self._writable else 1
        self._handle = await asyncio.to_thread(afc.stream_open, self.path, mode_int)

    async def close(self) -> None:
        afc = self._service._require()
        if self._handle is not None:
            await asyncio.to_thread(afc.stream_close, self._handle)
            self._handle = None
        if self._file is not None:
            await asyncio.to_thread(self._file.close)
            self._file = None
        if self._writable and self._append and self._temp_path is not None:
            await asyncio.to_thread(afc.write_from_file, self.path, self._temp_path)
        self._discard()

    def _discard(self) -> None:
        path, self._temp_path = self._temp_path, None
        if path:
            try:
                os.unlink(path)
            except OSError:
                pass

class NativeAfcService:
    """Async AFC surface backed by the native ``sid_afc_*`` calls."""

    def __init__(self, client: Any = None, *args: Any, **kwargs: Any) -> None:
        client = client or kwargs.get("lockdown") or kwargs.get("device")
        self._device = _resolve_device(client)
        self._service_name = kwargs.get("service_name") or kwargs.get("service") or "com.apple.afc"
        self._afc: Any = None
        self.service_name = self._service_name

    async def _open(self) -> Any:
        from .afc import _NativeAfcService

        return await asyncio.to_thread(
            _NativeAfcService, self._device, service=self._service_name
        )

    async def __aenter__(self) -> "NativeAfcService":
        self._afc = await self._open()
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        await self.close()
        return False

    async def close(self) -> None:
        afc, self._afc = self._afc, None
        if afc is not None:
            await asyncio.to_thread(afc.close)

    def _require(self) -> Any:
        if self._afc is None:
            raise errors.AfcError(errors.SID_E_INVALID_ARG, "AFC connection is closed")
        return self._afc

    # -- directory / metadata ---------------------------------------------
    async def listdir(self, path: str = "/") -> list[str]:
        return await asyncio.to_thread(self._require().listdir, _remote_path(path) or "/")

    dirlist = listdir

    async def stat(self, path: str) -> dict[str, Any]:
        try:
            info = await asyncio.to_thread(self._require().stat, _remote_path(path))
        except errors.DeviceNotFoundError as error:
            # ``SID_E_NOT_FOUND`` means "no such path" for an AFC call; named
            # for the device that reads like a disconnected phone, so callers
            # that branch on not-found (mkdir dir-by-dir) never matched it.
            raise AfcFileNotFoundError(error.code, error.message) from error
        return _stat_dict(info)

    os_stat = stat

    async def exists(self, path: str) -> bool:
        try:
            return await asyncio.to_thread(self._require().exists, _remote_path(path))
        except Exception:
            return False

    async def isdir(self, path: str) -> bool:
        # Only a MISSING path answers False; a locked/unreachable device must
        # surface as an error instead of silently reading like "not a folder"
        # (that is how a plain missing /DCIM/100APPLE turned into the bogus
        # "exists but is not a directory" abort during the photo push).
        try:
            info = await asyncio.to_thread(self._require().stat, _remote_path(path))
        except (AfcFileNotFoundError, errors.DeviceNotFoundError):
            return False
        return bool(info.is_dir)

    async def mkdir(self, path: str) -> None:
        await asyncio.to_thread(self._require().mkdir, _remote_path(path))

    async def makedirs(self, path: str) -> None:
        await asyncio.to_thread(self._require().mkdir_p, _remote_path(path))

    async def rm(self, path: str) -> None:
        await asyncio.to_thread(self._require().remove_recursive, _remote_path(path))

    async def rm_single(self, path: str) -> None:
        await asyncio.to_thread(self._require().remove, _remote_path(path))

    async def rename(self, source: str, destination: str) -> None:
        await asyncio.to_thread(
            self._require().rename, _remote_path(source), _remote_path(destination)
        )

    # -- files ------------------------------------------------------------
    async def get_file_contents(self, path: str) -> bytes:
        return await asyncio.to_thread(self._require().read_file, _remote_path(path))

    async def set_file_contents(self, path: str, data: bytes) -> None:
        await asyncio.to_thread(self._require().write_file, _remote_path(path), data)

    async def read_to_file(self, remote_path: str, local_path: str) -> None:
        """Download one file straight to ``local_path`` through the native AFC."""
        await asyncio.to_thread(
            self._require().read_to_file, _remote_path(remote_path), os.fspath(local_path)
        )

    async def write_from_file(self, remote_path: str, local_path: str) -> None:
        """Upload one local file straight from ``local_path`` through the native AFC."""
        await asyncio.to_thread(
            self._require().write_from_file, _remote_path(remote_path), os.fspath(local_path)
        )

    async def push(self, local: str, remote: str, progress=None) -> None:
        await asyncio.to_thread(
            self._require().push, os.fspath(local), _remote_path(remote), progress
        )

    async def pull(self, remote: str, local: str, progress=None) -> None:
        await asyncio.to_thread(
            self._require().pull, _remote_path(remote), os.fspath(local), progress
        )

    async def get_device_info(self) -> dict[str, Any]:
        try:
            info = await asyncio.to_thread(
                self._device.get_value, "com.apple.disk_usage"
            )
        except Exception:
            return {}
        if not isinstance(info, dict):
            return {}
        def _first(*keys: str):
            for key in keys:
                value = info.get(key)
                if isinstance(value, (int, float)):
                    return int(value)
            return None

        return {
            "FSTotalBytes": _first("TotalDiskCapacity", "TotalDataCapacity"),
            "FSFreeBytes": _first(
                "TotalDataAvailable", "AmountDataAvailable", "TotalAvailableCapacity"
            ),
        }

    # -- file handles (temp-file backed) ----------------------------------
    async def fopen(self, path: str, mode: str = "r") -> _AfcFile:
        handle = _AfcFile(self, _remote_path(path), mode)
        await handle.open()
        return handle

    async def fread(self, handle: _AfcFile, size: int) -> bytes:
        if handle._handle is not None:
            return await asyncio.to_thread(self._require().stream_read, handle._handle, size)
        if handle._file is None:
            return b""
        return await asyncio.to_thread(handle._file.read, size)

    async def fwrite(self, handle: _AfcFile, data: bytes) -> None:
        if handle._handle is not None:
            await asyncio.to_thread(self._require().stream_write, handle._handle, data)
            return
        if handle._file is None:
            raise errors.AfcError(errors.SID_E_INVALID_ARG, "file handle is not open")
        await asyncio.to_thread(handle._file.write, data)

    async def fclose(self, handle: _AfcFile) -> None:
        await handle.close()


class NativeInstallationProxyService:
    """Async installation-proxy surface backed by ``sid_instproxy_*``."""

    def __init__(self, client: Any = None, *args: Any, **kwargs: Any) -> None:
        client = client or kwargs.get("lockdown") or kwargs.get("device")
        self._device = _resolve_device(client)
        self._service: Any = None

    async def __aenter__(self) -> "NativeInstallationProxyService":
        from .impl import InstallationProxyService as _Native

        self._service = await asyncio.to_thread(_Native, self._device)
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        await self.close()
        return False

    async def close(self) -> None:
        service, self._service = self._service, None
        if service is not None:
            await asyncio.to_thread(service.close)

    def _require(self) -> Any:
        if self._service is None:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, "installation proxy is not connected"
            )
        return self._service

    async def get_apps(
        self, application_type: str = "Any", calculate_sizes: bool = False, **_: Any
    ) -> dict[str, dict[str, Any]]:
        apps = await asyncio.to_thread(self._require().list_apps)
        result: dict[str, dict[str, Any]] = {}
        for app in apps:
            bundle_id = app.get("CFBundleIdentifier")
            if not bundle_id:
                continue
            if application_type and application_type != "Any":
                if app.get("ApplicationType") not in (application_type, None):
                    continue
            result[bundle_id] = app
        return result

    browse = get_apps

    async def lookup(self, bundle_ids: list[str]) -> list[dict[str, Any]]:
        return await asyncio.to_thread(self._require().lookup, list(bundle_ids))

    async def install_from_local(
        self, path: str, handler: Any = None, **_: Any
    ) -> None:
        await asyncio.to_thread(
            self._require().install_package, os.fspath(path), None
        )
        if handler is not None:
            try:
                handler(100.0)
            except Exception:
                pass

    install_package = install_from_local

    async def upgrade(self, path: str, **_: Any) -> None:
        await asyncio.to_thread(
            self._require().upgrade_package, os.fspath(path), None
        )

    async def uninstall(self, bundle_id: str, **_: Any) -> None:
        await asyncio.to_thread(self._require().uninstall, bundle_id, None)

    async def check_capabilities_match(self, capabilities: list[str]) -> Any:
        return await asyncio.to_thread(self._require().check_capabilities, list(capabilities))


class NativeDiagnosticsService:
    """Async diagnostics surface backed by ``sid_diagnostics_*``."""

    def __init__(self, client: Any = None, *args: Any, **kwargs: Any) -> None:
        client = client or kwargs.get("lockdown") or kwargs.get("device")
        self._device = _resolve_device(client)
        self._service: Any = None

    async def __aenter__(self) -> "NativeDiagnosticsService":
        from .impl import DiagnosticsService as _Native

        self._service = await asyncio.to_thread(_Native, self._device)
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        await self.close()
        return False

    async def close(self) -> None:
        service, self._service = self._service, None
        if service is not None:
            await asyncio.to_thread(service.close)

    def _require(self) -> Any:
        if self._service is None:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, "diagnostics is not connected"
            )
        return self._service

    async def get_battery(self) -> Any:
        return await asyncio.to_thread(self._require().battery)

    async def ioregistry(self, entry: str, plane: Optional[str] = None) -> Any:
        return await asyncio.to_thread(
            self._require().ioregistry_entry, entry, plane
        )

    ioregistry_entry = ioregistry

    async def mobilegestalt(self, keys: list[str]) -> Any:
        return await asyncio.to_thread(self._require().mobilegestalt, list(keys))

    async def request(self, name: str) -> Any:
        return await asyncio.to_thread(self._require().request, name)

    action = request

    async def info(self) -> Any:
        return await self.request("All")

    async def restart(self, userspace: bool = False) -> None:
        await asyncio.to_thread(partial(self._require().restart, userspace=userspace))

    async def shutdown(self) -> None:
        await asyncio.to_thread(self._require().shutdown)

    async def sleep(self) -> None:
        await asyncio.to_thread(self._require().sleep)

    async def goodbye(self) -> None:
        await asyncio.to_thread(self._require().goodbye)


class NativeSpringBoardServicesService:
    """Async springboard surface backed by ``sid_springboard_*``."""

    def __init__(self, client: Any = None, *args: Any, **kwargs: Any) -> None:
        client = client or kwargs.get("lockdown") or kwargs.get("device")
        self._device = _resolve_device(client)
        self._service: Any = None

    async def __aenter__(self) -> "NativeSpringBoardServicesService":
        from .impl import SpringBoardService as _Native

        self._service = await asyncio.to_thread(_Native, self._device)
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        await self.close()
        return False

    async def close(self) -> None:
        service, self._service = self._service, None
        if service is not None:
            await asyncio.to_thread(service.close)

    def _require(self) -> Any:
        if self._service is None:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, "springboard services is not connected"
            )
        return self._service

    async def get_icon_pngdata(self, bundle_id: str) -> bytes:
        return await asyncio.to_thread(self._require().get_icon_png, bundle_id)

    async def get_icon_state(self, format_version: Optional[str] = None) -> Any:
        return await asyncio.to_thread(
            self._require().get_icon_state, format_version
        )

    async def set_icon_state(self, state: Any) -> None:
        await asyncio.to_thread(self._require().set_icon_state, state)

    async def get_wallpaper_pngdata(self) -> bytes:
        return await asyncio.to_thread(self._require().get_wallpaper_png)

    async def get_interface_orientation(self) -> Any:
        return None

    async def get_homescreen_icon_metrics(self) -> Any:
        return None

    async def get_wallpaper_info(self) -> Any:
        return {}


class NativeHouseArrestService(NativeAfcService):
    """Async house-arrest surface: ``send_command`` then AFC calls."""

    def __init__(self, client: Any = None, *args: Any, **kwargs: Any) -> None:
        client = client or kwargs.get("lockdown") or kwargs.get("device")
        self._device = _resolve_device(client)
        self._documents_only = bool(kwargs.get("documents_only", False))
        self._afc: Any = None
        self.service_name = "com.apple.mobile.house_arrest"

    async def _open(self) -> Any:  # only via send_command
        raise errors.SimpleIDeviceError(
            errors.SID_E_INVALID_ARG,
            "HouseArrest needs send_command(bundle_id, command) first",
        )

    async def send_command(
        self, bundle_id: str, command: str = "VendContainer"
    ) -> None:
        from .impl import HouseArrestService as _Native

        documents = command.strip().lower() == "venddocuments" or self._documents_only
        self._afc = await asyncio.to_thread(
            _Native, self._device, bundle_id, documents=documents
        )

    async def vend_container(self, bundle_id: str) -> None:
        """Vend the app's whole container (root holds ``Documents/``)."""
        await self.send_command(bundle_id, "VendContainer")

    async def vend_documents(self, bundle_id: str) -> None:
        """Vend only the app's Documents folder."""
        await self.send_command(bundle_id, "VendDocuments")


__all__ = [
    "NativeAfcService",
    "NativeDiagnosticsService",
    "NativeHouseArrestService",
    "NativeInstallationProxyService",
    "NativeSpringBoardServicesService",
]
