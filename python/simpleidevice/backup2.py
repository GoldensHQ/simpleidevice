"""mobilebackup2 backup/restore, in-process.

This wraps ``sid_backup2_run()``: the same engine the ``idevicebackup2`` tool
drives, without spawning a process.  The callbacks are ordinary Python
callables, so an application can show the transfer in its own UI and cancel
it between protocol steps.

Encrypted backups are out of scope for the replacement (they are deprecated);
the engine still accepts a password but this layer no longer offers one.
"""

from __future__ import annotations

import asyncio
import ctypes
import plistlib
import threading
from dataclasses import dataclass
from enum import IntEnum
from pathlib import Path
from typing import Any, Callable, Optional

from . import errors
from ._api import (
    BACKUP2_EVENT_CB,
    BACKUP_FILTER_CB,
    LOG_CB,
    PROGRESS_CB,
    Backup2Options,
    c_handle,
    c_int,
    lib,
)
from ._plist import c_plist, to_python


@dataclass(frozen=True)
class BackupFile:
    """One payload offered by the device, in ``filter_callback`` terms.

    Mirrors pymobiledevice3's ``BackupFile`` so an existing filter predicate
    (``backup_file.device_name``) works unchanged.
    """

    file_name: str
    device_name: Optional[str] = None

    @property
    def domain(self) -> Optional[str]:
        if self.device_name is None:
            return None
        return self.device_name.split("-", 1)[0]

    @property
    def relative_path(self) -> Optional[str]:
        if self.device_name is None or "-" not in self.device_name:
            return None
        return self.device_name.split("-", 1)[1]


class BackupEvent(IntEnum):
    """Structured events emitted by ``sid_backup2_run()``."""

    AUTH_PRESENTED = 1
    AUTH_DISMISSED = 2
    ACTIVITY = 3
    WAITING = 4


class Command(IntEnum):
    """Mirror of ``sid_backup2_command_t``."""

    BACKUP = 0
    RESTORE = 1
    INFO = 2
    LIST = 3
    UNBACK = 4
    ENCRYPTION_ENABLE = 5
    ENCRYPTION_DISABLE = 6
    CHANGE_PASSWORD = 7
    CLOUD_ENABLE = 8
    CLOUD_DISABLE = 9


def _c_text(value: Any) -> str:
    """Coerces a ctypes ``c_char_p`` argument to a python ``str``."""
    if value is None:
        return ""
    if isinstance(value, bytes):
        return value.decode("utf-8", "replace")
    return str(value)


def _bytes(value: Optional[str]) -> Optional[bytes]:
    return None if value is None else str(value).encode("utf-8")


class Mobilebackup2Service:
    """Backup and restore through the library's mobilebackup2 engine.

    ``device`` may be an open :class:`~simpleidevice.device.Device` (reused
    session) or ``None``, in which case the engine opens its own connection
    for ``udid`` (or the first device).
    """

    def __init__(
        self,
        device: Any = None,
        *,
        udid: Optional[str] = None,
        connection: int = 0,
    ):
        self._device = self._coerce(device)
        # A pymobiledevice3-shaped lockdown client carries the UDID but not a
        # native handle; keep the UDID so the engine can open its own session.
        self.udid = udid or getattr(device, "udid", None)
        self.connection = connection
        self._cancel_flag = c_int(0)
        self._running = False
        self._owned_device: Any = None

    @staticmethod
    def coerce_device(device: Any) -> Any:
        """Accepts a native :class:`~simpleidevice.device.Device` or an async
        lockdown adapter/client and resolves it to the native device handle."""
        if device is None:
            return None
        inner = getattr(device, "_device", None)
        if inner is None:
            inner = getattr(device, "device", None)
        if inner is not None and hasattr(inner, "handle"):
            return inner
        if hasattr(device, "handle"):
            return device
        # pymobiledevice3-shaped client: no native handle, but it carries the
        # UDID.  Keep it so callers such as ``ProtectiveBackupService`` can see
        # a usable service; the engine opens its own session from the UDID.
        if getattr(device, "udid", None):
            return device
        return None

    _coerce = coerce_device

    # -- lifecycle ---------------------------------------------------------
    async def connect(self) -> None:
        """No-op: the native engine opens its connection when an operation runs.

        Kept because callers written against pymobiledevice3 await it before
        reading the backup encryption state.
        """
        return None

    async def close(self) -> None:
        self._release_owned_device()

    def _release_owned_device(self) -> None:
        device, self._owned_device = self._owned_device, None
        if device is not None:
            try:
                device.close()
            except Exception:
                pass

    def _device_handle(self) -> Any:
        """Returns a native handle, opening one from the UDID if necessary."""
        device = self._device
        if device is not None and hasattr(device, "handle"):
            return device.handle
        if self.udid:
            if self._owned_device is None:
                from .device import Device

                self._owned_device = Device(serial=self.udid)
            return self._owned_device.handle
        raise errors.SimpleIDeviceError(
            errors.SID_E_INVALID_ARG, "mobilebackup2 needs a device handle"
        )

    # -- cancellation ------------------------------------------------------
    def cancel(self) -> None:
        """Requests cancellation of the running operation."""
        self._cancel_flag.value = 1

    @property
    def cancelled(self) -> bool:
        return bool(self._cancel_flag.value)

    # -- async surface (GoldenNugget drives everything from the event loop) -
    async def __aenter__(self) -> "Mobilebackup2Service":
        return self

    async def __aexit__(self, *exc: Any) -> bool:
        self._release_owned_device()
        return False

    async def backup(
        self,
        full: bool = True,
        backup_directory: str = ".",
        progress_callback: Optional[Callable[[float], None]] = None,
        filter_callback: Optional[Callable[["BackupFile"], bool]] = None,
        password: str = "",
        unback: bool = False,
        patch_manifest: bool = False,
    ) -> None:
        """Back up the device into ``backup_directory/<udid>`` (async).

        ``progress_callback`` receives the completion percentage (0..100). The
        engine calls it from the worker thread, so it is marshalled back onto
        the event loop to keep GUI thread affinity.
        """
        loop = asyncio.get_running_loop()
        if progress_callback is not None:
            def _progress(done: float) -> None:
                loop.call_soon_threadsafe(progress_callback, done)
        else:
            _progress = None

        await asyncio.to_thread(
            self.backup_sync,
            full=full,
            backup_directory=backup_directory,
            progress_callback=_progress,
            filter_callback=filter_callback,
            password=password,
            unback=unback,
            patch_manifest=patch_manifest,
        )

    async def get_will_encrypt(self) -> bool:
        """Reports whether the device is configured to encrypt its backups."""
        node = c_plist()
        errors.check(
            lib().sid_device_get_value(
                self._device_handle(),
                b"com.apple.mobile.backup",
                b"WillEncrypt",
                ctypes.byref(node),
            )
        )
        value = to_python(node)
        return bool(value.get("WillEncrypt")) if isinstance(value, dict) else False

    async def restore(
        self,
        backup_directory: str,
        *,
        system: bool = True,
        reboot: bool = False,
        no_reboot: Optional[bool] = None,
        copy: bool = False,
        copy_backup: Optional[bool] = None,
        settings: bool = False,
        remove: bool = False,
        skip_apps: bool = False,
        source: Optional[str] = None,
        password: Optional[str] = None,
        progress_callback: Optional[Callable[[float], None]] = None,
        progress: Optional[Callable[[float], None]] = None,
        log: Optional[Callable[[str], None]] = None,
    ) -> None:
        """Restore ``backup_directory`` onto the device (async).

        Accepts both the GoldenNugget call shape (``reboot``, ``source``,
        ``progress_callback``, ``copy_backup``) and the pymobiledevice3 one
        (``no_reboot``, ``progress``), so existing call sites keep working.
        """
        loop = asyncio.get_running_loop()
        callback = progress_callback or progress
        if callback is not None:
            def _progress(value: float) -> None:
                loop.call_soon_threadsafe(callback, value)
        else:
            _progress = None
        if log is not None:
            def _log(message: str) -> None:
                loop.call_soon_threadsafe(log, message)
        else:
            _log = None
        if copy_backup is not None:
            copy = copy_backup
        if no_reboot is None:
            no_reboot = not reboot

        await asyncio.to_thread(
            self.restore_sync,
            backup_directory,
            system=system,
            no_reboot=no_reboot,
            copy=copy,
            settings=settings,
            remove=remove,
            skip_apps=skip_apps,
            source=source,
            password=password,
            progress=_progress,
            log=_log,
        )

    # -- main entry point --------------------------------------------------
    def run(
        self,
        command: Command,
        backup_directory: Optional[str] = None,
        *,
        source_udid: Optional[str] = None,
        force_full: bool = False,
        system: bool = False,
        no_reboot: bool = False,
        copy: bool = False,
        settings: bool = False,
        remove: bool = False,
        skip_apps: bool = False,
        verbose: bool = False,
        progress: Optional[Callable[[float], None]] = None,
        log: Optional[Callable[[str], None]] = None,
        info: Optional[Callable[[str], None]] = None,
        event: Optional[Callable[[int, str], None]] = None,
        cancel_event: Optional[threading.Event] = None,
        filter_callback: Optional[Callable[["BackupFile"], bool]] = None,
        password: Optional[str] = None,
        new_password: Optional[str] = None,
    ) -> None:
        """Runs one operation.

        ``progress`` receives the completion percentage (0..100).  ``log``
        receives status and error lines (the device's own messages included);
        ``info`` receives the per-file chatter that is only useful when
        debugging and is therefore not delivered unless it is installed.

        ``filter_callback`` selects the payloads a BACKUP keeps; rejected
        payloads are drained (not stored) exactly like the DeviceLink protocol
        expects.
        """
        if self._running:
            raise errors.BackupError(
                errors.SID_E_ALREADY_EXISTS,
                "another backup2 operation is already running",
            )

        callbacks: list[Any] = []
        progress_cb = PROGRESS_CB()
        log_cb = LOG_CB()
        if progress is not None:

            def progress_bridge(done: int, total: int, _user: Any) -> None:
                if total:
                    progress(done / 100.0)

            progress_cb = PROGRESS_CB(progress_bridge)
            callbacks.append(progress_cb)
        if log is not None or info is not None:

            def log_bridge(level: int, message: Optional[bytes], _user: Any) -> None:
                text = _c_text(message) if message else ""
                if not text:
                    return
                if level <= 1:
                    if log is not None:
                        log(text)
                elif info is not None:
                    info(text)

            log_cb = LOG_CB(log_bridge)
            callbacks.append(log_cb)
        event_cb = BACKUP2_EVENT_CB()
        if event is not None:

            def event_bridge(event_code: int, detail: Optional[bytes], _user: Any) -> None:
                event(int(event_code), _c_text(detail) if detail else "")

            event_cb = BACKUP2_EVENT_CB(event_bridge)
            callbacks.append(event_cb)

        options = Backup2Options()
        options.command = int(command)
        options.udid = _bytes(self.udid)
        options.source_udid = _bytes(source_udid)
        options.backup_directory = _bytes(backup_directory)
        options.connection = self.connection
        # ``Device.handle`` is already a ``c_handle`` (c_void_p). Wrapping it
        # in ``c_handle()`` a second time raises ``TypeError: cannot be
        # converted to pointer`` on CPython 3.15 (and only worked by accident
        # on older versions). c_void_p struct fields accept a c_void_p
        # instance, a plain int, or None directly.
        options.device = (
            self._device.handle
            if self._device is not None and hasattr(self._device, "handle")
            else None
        )
        options.force_full = int(force_full)
        options.restore_system_files = int(system)
        options.no_reboot = int(no_reboot)
        options.copy_backup = int(copy)
        options.restore_settings = int(settings)
        options.remove_items = int(remove)
        options.skip_apps = int(skip_apps)
        if filter_callback is None:

            def _keep_all(file_name: Any, device_name: Any, user: Any) -> int:
                return 1

            keep_callback: Any = BACKUP_FILTER_CB(_keep_all)
        else:

            def _keep_file(file_name: Any, device_name: Any, user: Any) -> int:
                keep = bool(
                    filter_callback(
                        BackupFile(file_name=_c_text(file_name), device_name=_c_text(device_name))
                    )
                )
                return 1 if keep else 0

            keep_callback = BACKUP_FILTER_CB(_keep_file)

        options.verbose = int(verbose)
        options.factory_info = None
        options.filter = keep_callback
        options.filter_user = None
        options.progress = progress_cb
        options.log = log_cb
        options.user = None
        options.cancel = ctypes.pointer(self._cancel_flag)
        options.event = event_cb
        options.password = _bytes(password)
        options.new_password = _bytes(new_password)

        poller: Optional[threading.Thread] = None
        if cancel_event is not None:
            def poll() -> None:
                while self._running and not cancel_event.is_set():
                    cancel_event.wait(0.1)
                if cancel_event.is_set():
                    self._cancel_flag.value = 1

            poller = threading.Thread(target=poll, name="simpleidevice-cancel", daemon=True)

        self._cancel_flag.value = 0
        self._running = True
        if poller is not None:
            poller.start()
        try:
            try:
                errors.check(lib().sid_backup2_run(ctypes.byref(options)))
            except errors.AfcError as error:
                # SID_E_IO is shared with AFC; raised from the backup engine it
                # is a backup/restore failure, not a file operation, and must
                # not look like a connection problem to a caller's classifier.
                raise errors.BackupError(error.code, error.message) from error
        finally:
            self._running = False
            if poller is not None:
                poller.join(timeout=1.0)
            del callbacks

    # -- shortcuts ---------------------------------------------------------
    def backup_sync(
        self,
        full: bool = True,
        backup_directory: str = ".",
        progress_callback: Optional[Callable[[float], None]] = None,
        filter_callback: Optional[Callable[["BackupFile"], bool]] = None,
        password: str = "",
        unback: bool = False,
        patch_manifest: bool = False,
    ) -> None:
        """Blocking form of :meth:`backup` (the native engine owns the thread).

        Encryption is deprecated and no longer managed here; ``password`` is
        accepted for call-shape compatibility and ignored by the native engine
        (which is unencrypted-only for now).
        """
        self.run(
            Command.BACKUP,
            backup_directory,
            force_full=full,
            progress=progress_callback,
            filter_callback=filter_callback,
            password=password or None,
        )

    def restore_sync(
        self,
        backup_directory: str,
        *,
        system: bool = True,
        no_reboot: bool = True,
        copy: bool = False,
        settings: bool = False,
        remove: bool = False,
        skip_apps: bool = False,
        source: Optional[str] = None,
        password: Optional[str] = None,
        progress: Optional[Callable[[float], None]] = None,
        log: Optional[Callable[[str], None]] = None,
        **kwargs: Any,
    ) -> None:
        """Blocking form of :meth:`restore` (the native engine owns the thread)."""
        self.run(
            Command.RESTORE,
            backup_directory,
            source_udid=source,
            system=system,
            no_reboot=no_reboot,
            copy=copy,
            settings=settings,
            remove=remove,
            skip_apps=skip_apps,
            password=password,
            progress=progress,
            log=log,
        )

    def info(self, backup_directory: str, **kwargs: Any) -> None:
        self.run(Command.INFO, backup_directory, **kwargs)

    def list(self, backup_directory: str, **kwargs: Any) -> None:
        self.run(Command.LIST, backup_directory, **kwargs)

    def unback(self, backup_directory: str, **kwargs: Any) -> None:
        self.run(Command.UNBACK, backup_directory, **kwargs)

    def encryption(self, enable: bool, password: str, **kwargs: Any) -> None:
        """Deprecated/ignored: the app no longer manages backup encryption."""
        if enable:
            self.run(Command.ENCRYPTION_ENABLE, new_password=password, **kwargs)
        else:
            self.run(Command.ENCRYPTION_DISABLE, password=password, **kwargs)

    def changepw(self, password: str, new_password: str, **kwargs: Any) -> None:
        self.run(
            Command.CHANGE_PASSWORD,
            password=password,
            new_password=new_password,
            **kwargs,
        )

    def cloud(self, enable: bool, **kwargs: Any) -> None:
        self.run(Command.CLOUD_ENABLE if enable else Command.CLOUD_DISABLE, **kwargs)

    # -- local backup inspection ------------------------------------------
    @staticmethod
    def read_info(backup_directory: str, udid: Optional[str] = None) -> dict[str, Any]:
        node = c_plist()
        errors.check(
            lib().sid_backup2_read_info(
                _bytes(backup_directory), _bytes(udid), ctypes.byref(node)
            )
        )
        value = to_python(node)
        return value if isinstance(value, dict) else {}

    @staticmethod
    def read_manifest(backup_directory: str, udid: Optional[str] = None) -> dict[str, Any]:
        node = c_plist()
        errors.check(
            lib().sid_backup2_read_manifest(
                _bytes(backup_directory), _bytes(udid), ctypes.byref(node)
            )
        )
        value = to_python(node)
        return value if isinstance(value, dict) else {}

    # -- Manifest inspection / encryption ----------------------------------
    #
    # The native library has no keybag helpers yet, so the encrypted-manifest
    # path reuses the pymobiledevice3 crypto primitives.  ``_is_encrypted_backup``
    # is pure plist inspection and needs no dependency; it sits on the default
    # restore path, so it must never depend on an optional package.
    @staticmethod
    def _backup_manifest_plist_path(device_directory: Path) -> Optional[Path]:
        directory = Path(device_directory)
        for candidate in (
            directory / "Manifest.plist",
            directory / "Snapshot" / "Manifest.plist",
        ):
            if candidate.exists() and candidate.stat().st_size > 0:
                return candidate
        return None

    @staticmethod
    def _is_encrypted_backup(device_directory: Path) -> bool:
        manifest_plist = Mobilebackup2Service._backup_manifest_plist_path(
            Path(device_directory)
        )
        if manifest_plist is None:
            return False
        return bool(
            plistlib.loads(manifest_plist.read_bytes()).get("IsEncrypted", False)
        )

    @staticmethod
    def _decrypt_backup_manifest_db(
        device_directory: Path, password: str, decrypted_manifest_path: Path
    ) -> bytes:
        raise errors.OperationNotSupported(
            errors.SID_E_NOT_SUPPORTED,
            "simpleidevice: encrypted backup Manifest.db decryption is not "
            "implemented natively yet (backup encryption is deprecated)",
        )

    @staticmethod
    def _encrypt_backup_manifest_db(
        decrypted_manifest_path: Path, manifest_db_path: Path, manifest_key: bytes
    ) -> None:
        raise errors.OperationNotSupported(
            errors.SID_E_NOT_SUPPORTED,
            "simpleidevice: encrypted backup Manifest.db encryption is not "
            "implemented natively yet (backup encryption is deprecated)",
        )


__all__ = ["BackupFile", "Command", "Mobilebackup2Service"]
