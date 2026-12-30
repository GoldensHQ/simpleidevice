"""AFC file access, shaped like pymobiledevice3's ``AfcService``."""

from __future__ import annotations

import ctypes
import os
from dataclasses import dataclass
from typing import Any, Callable, Optional

from .. import errors
from .._api import AfcFileInfo as _CAfcFileInfo
from .._api import PROGRESS_CB, c_handle, c_int, c_uint64, lib
from .._plist import free_string_list
from ..errors import AfcError  # noqa: F401  (re-exported pymobiledevice3-style)

#: Maximum bytes fetched per single AFC read (4 MiB, like pymobiledevice3).
MAXIMUM_READ_SIZE = 4 * 1024**2


@dataclass(frozen=True)
class AfcFileInfo:
    """Metadata for one device file (``is_dir``, ``size``, ``mtime``)."""

    is_dir: bool
    size: int
    mtime: int
    mode: int

    @property
    def st_size(self) -> int:
        return self.size

    @property
    def st_mtime(self) -> int:
        return self.mtime


class _NativeAfcService:
    """An open AFC connection (``com.apple.afc``)."""

    def __init__(self, device: Any, *, service: str = "com.apple.afc"):
        self._handle = c_handle()
        if isinstance(device, c_handle) or isinstance(device, int):
            # c_handle(x) rejects an existing c_void_p on CPython 3.15; keep
            # an already-native handle as-is instead of wrapping it twice.
            self._handle = device if isinstance(device, c_handle) else c_handle(device)
        else:
            errors.check(lib().sid_afc_new(device.handle, ctypes.byref(self._handle)))
        self.service_name = service

    # -- lifecycle ---------------------------------------------------------
    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.AfcError(errors.SID_E_INVALID_ARG, "AFC connection is closed")
        return self._handle

    def close(self) -> None:
        if self._handle:
            lib().sid_afc_free(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "AfcService":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    # -- directory ---------------------------------------------------------
    def listdir(self, path: str) -> list[str]:
        entries = ctypes.POINTER(ctypes.c_char_p)()
        errors.check(
            lib().sid_afc_listdir(
                self.handle, path.encode("utf-8"), ctypes.byref(entries)
            )
        )
        names: list[str] = []
        try:
            index = 0
            while entries and entries[index]:
                names.append(entries[index].decode("utf-8", "replace"))
                index += 1
        finally:
            free_string_list(entries)
        return names

    def mkdir(self, path: str) -> None:
        errors.check(lib().sid_afc_mkdir(self.handle, path.encode("utf-8")))

    def mkdir_p(self, path: str) -> None:
        errors.check(lib().sid_afc_mkdir_p(self.handle, path.encode("utf-8")))

    def rename(self, source: str, destination: str) -> None:
        errors.check(
            lib().sid_afc_rename(
                self.handle,
                source.encode("utf-8"),
                destination.encode("utf-8"),
            )
        )

    def remove(self, path: str) -> None:
        errors.check(lib().sid_afc_remove(self.handle, path.encode("utf-8")))

    def remove_recursive(self, path: str) -> None:
        errors.check(
            lib().sid_afc_remove_recursive(self.handle, path.encode("utf-8"))
        )

    rm = remove_recursive

    # -- files -------------------------------------------------------------
    def read_file(self, path: str) -> bytes:
        data = ctypes.c_void_p()
        size = c_uint64()
        errors.check(
            lib().sid_afc_read_file(
                self.handle, path.encode("utf-8"), ctypes.byref(data), ctypes.byref(size)
            )
        )
        if not data.value:
            return b""
        try:
            return ctypes.string_at(data, size.value)
        finally:
            lib().sid_free(data)

    get_file_contents = read_file

    def write_file(self, path: str, data: bytes) -> None:
        buffer = ctypes.create_string_buffer(data, len(data))
        errors.check(
            lib().sid_afc_write_file(
                self.handle, path.encode("utf-8"), buffer, len(data)
            )
        )

    set_file_contents = write_file

    def read_to_file(self, remote_path: str, local_path: str) -> None:
        errors.check(
            lib().sid_afc_read_to_file(
                self.handle,
                remote_path.encode("utf-8"),
                os.fspath(local_path).encode("utf-8"),
            )
        )

    def write_from_file(self, remote_path: str, local_path: str) -> None:
        errors.check(
            lib().sid_afc_write_from_file(
                self.handle,
                remote_path.encode("utf-8"),
                os.fspath(local_path).encode("utf-8"),
            )
        )

    def stream_open(self, path: str, mode: int = 1) -> int:
        handle = c_uint64()
        errors.check(
            lib().sid_afc_stream_open(
                self.handle, path.encode("utf-8"), int(mode), ctypes.byref(handle)
            )
        )
        return int(handle.value)

    def stream_read(self, handle: int, size: int) -> bytes:
        if size <= 0:
            return b""
        buffer = ctypes.create_string_buffer(size)
        read_bytes = ctypes.c_uint32()
        errors.check(
            lib().sid_afc_stream_read(
                self.handle,
                int(handle),
                buffer,
                int(size),
                ctypes.byref(read_bytes),
            )
        )
        return buffer.raw[: int(read_bytes.value)]

    def stream_write(self, handle: int, data: bytes) -> int:
        if not data:
            return 0
        buffer = ctypes.create_string_buffer(data, len(data))
        written = ctypes.c_uint32()
        errors.check(
            lib().sid_afc_stream_write(
                self.handle,
                int(handle),
                buffer,
                len(data),
                ctypes.byref(written),
            )
        )
        return int(written.value)

    def stream_close(self, handle: int) -> None:
        errors.check(lib().sid_afc_stream_close(self.handle, int(handle)))

    def get_size(self, path: str) -> int:
        size = c_uint64()
        errors.check(
            lib().sid_afc_get_size(
                self.handle, path.encode("utf-8"), ctypes.byref(size)
            )
        )
        return int(size.value)

    def stat(self, path: str) -> AfcFileInfo:
        info = _CAfcFileInfo()
        errors.check(
            lib().sid_afc_stat(
                self.handle, path.encode("utf-8"), ctypes.byref(info)
            )
        )
        return AfcFileInfo(
            is_dir=bool(info.is_dir),
            size=int(info.size),
            mtime=int(info.mtime),
            mode=int(info.mode),
        )

    def exists(self, path: str) -> bool:
        exists = c_int()
        errors.check(
            lib().sid_afc_exists(
                self.handle, path.encode("utf-8"), ctypes.byref(exists)
            )
        )
        return bool(exists.value)

    # -- recursive transfers ----------------------------------------------
    def push(
        self,
        local_path: str,
        remote_path: str,
        progress: Optional[Callable[[int, int], None]] = None,
    ) -> None:
        callback, user, keep = _progress_bridge(progress)
        errors.check(
            lib().sid_afc_push(
                self.handle,
                os.fspath(local_path).encode("utf-8"),
                remote_path.encode("utf-8"),
                callback,
                user,
            )
        )
        del keep

    def pull(
        self,
        remote_path: str,
        local_path: str,
        progress: Optional[Callable[[int, int], None]] = None,
    ) -> None:
        callback, user, keep = _progress_bridge(progress)
        errors.check(
            lib().sid_afc_pull(
                self.handle,
                remote_path.encode("utf-8"),
                os.fspath(local_path).encode("utf-8"),
                callback,
                user,
            )
        )
        del keep


def _progress_bridge(callback: Optional[Callable[[int, int], None]]):
    """Returns (C callback, user pointer, keep-alive) for a Python callable."""
    if callback is None:
        return PROGRESS_CB(), None, None

    def bridge(done: int, total: int, _user: Any) -> None:
        callback(int(done), int(total))

    c_callback = PROGRESS_CB(bridge)
    return c_callback, None, c_callback


from ._dispatch import dispatcher as _dispatcher
from ._native_async import NativeAfcService as _AsyncAfcService

#: Native device -> the synchronous ``sid_*`` implementation; a
#: pymobiledevice3-shaped client -> the async native wrapper
#: (fopen/fread/fwrite/... over temp-file buffering).
AfcService = _dispatcher(_NativeAfcService, _AsyncAfcService)


def async_afc_service(client: Any = None) -> "_AsyncAfcService":
    """The AWAITABLE AFC service, whatever kind of client is supplied.

    ``AfcService`` hands a native :class:`~simpleidevice.device.Device` the
    synchronous class (``with AfcService(device)``), so purely async callers
    — every ``await afc.listdir(...)`` in GoldenNugget — died with
    ``'_NativeAfcService' object has no attribute '__aenter__'`` when a phase
    happened to hold a native device instead of a lockdown client. This always
    returns the async native wrapper; it resolves the device from a native
    device or from a client's UDID.
    """
    return _AsyncAfcService(client)


__all__ = [
    "AfcFileInfo",
    "AfcService",
    "AfcError",
    "MAXIMUM_READ_SIZE",
    "async_afc_service",
]
