"""Classic and RemotePairing pairing files."""

from __future__ import annotations

import ctypes
import plistlib
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable, Optional

from . import errors
from ._api import (
    PAIRABLE_HOST_PIN_CB,
    PAIRABLE_HOST_READY_CB,
    PairableHostOptions,
    RP_PIN_REQUEST_CB,
    RpPeerDevice,
    c_handle,
    c_size,
    c_uint8,
    c_uint16,
    lib,
)

import sys

if sys.platform == "win32":
    _libc = ctypes.CDLL("msvcrt")
    if not hasattr(_libc, "strdup"):
        _libc.strdup = _libc._strdup
else:
    _libc = ctypes.CDLL(None)
_libc.strdup.argtypes = [ctypes.c_char_p]
_libc.strdup.restype = ctypes.c_void_p


def _decode(value: Optional[bytes]) -> Optional[str]:
    return value.decode("utf-8", "replace") if value is not None else None


def _take_bytes(pointer: Any, size: int) -> bytes:
    if pointer is None:
        return b""
    address = pointer.value if hasattr(pointer, "value") else int(pointer)
    if not address:
        return b""
    data = ctypes.string_at(address, size) if size else b""
    lib().sid_free(pointer)
    return data


def _take_peer(handle: Any) -> Optional["PeerDevice"]:
    if handle is None or (hasattr(handle, "value") and not handle.value):
        return None
    pointer = ctypes.cast(handle, ctypes.POINTER(RpPeerDevice))
    raw = pointer.contents
    peer = PeerDevice(
        name=_decode(raw.name),
        model=_decode(raw.model),
        udid=_decode(raw.udid),
        account_id=_decode(raw.account_id),
        alt_irk=bytes(raw.alt_irk),
    )
    lib().sid_rp_peer_device_free(handle)
    return peer


class PairRecord:
    """A classic lockdownd pair record (plist stored by usbmuxd/iTunes)."""

    def __init__(self, handle: c_handle):
        self._handle = handle

    @classmethod
    def from_bytes(cls, data: bytes) -> "PairRecord":
        raw = ctypes.create_string_buffer(bytes(data))
        handle = c_handle()
        errors.check(
            lib().sid_pair_record_from_bytes(raw, len(data), ctypes.byref(handle))
        )
        return cls(handle)

    @classmethod
    def read(cls, path: str) -> "PairRecord":
        handle = c_handle()
        errors.check(lib().sid_pair_record_read(path.encode("utf-8"), ctypes.byref(handle)))
        return cls(handle)

    @classmethod
    def load_host(cls, udid: str) -> Optional["PairRecord"]:
        """Loads the host's stored pair record for ``udid`` (first readable path)."""
        for path in host_pair_record_paths(udid):
            if not path.is_file():
                continue
            try:
                return cls.read(str(path))
            except Exception:
                continue
        return None

    @property
    def handle(self) -> c_handle:
        if not self._handle or not self._handle.value:
            raise errors.SimpleIDeviceError(errors.SID_E_INVALID_ARG, "PairRecord is closed")
        return self._handle

    def to_bytes(self) -> bytes:
        pointer = ctypes.c_void_p()
        size = c_size()
        errors.check(
            lib().sid_pair_record_to_bytes(
                self.handle, ctypes.byref(pointer), ctypes.byref(size)
            )
        )
        return _take_bytes(pointer, size.value)

    def write(self, path: str) -> None:
        errors.check(lib().sid_pair_record_write(self.handle, path.encode("utf-8")))

    def get_string(self, key: str) -> str:
        raw = ctypes.c_void_p()
        errors.check(
            lib().sid_pair_record_get_string(
                self.handle, key.encode("utf-8"), ctypes.byref(raw)
            )
        )
        try:
            return ctypes.string_at(raw.value).decode("utf-8", "replace") if raw.value else ""
        finally:
            if raw.value:
                lib().sid_free(raw)
            raw.value = None

    def to_dict(self) -> dict[str, Any]:
        """The pair record as a plain dictionary (empty when unreadable)."""
        try:
            data = plistlib.loads(self.to_bytes())
        except Exception:
            return {}
        return data if isinstance(data, dict) else {}

    def close(self) -> None:
        if self._handle and self._handle.value:
            lib().sid_pair_record_free(self._handle)
        self._handle = c_handle()

    def __enter__(self) -> "PairRecord":
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass


#: Host pair-record directories written by libimobiledevice / usbmuxd
#: (Windows uses ``%PROGRAMDATA%\Apple\Lockdown``).
_HOST_PAIR_RECORD_DIRS = (
    "/var/db/lockdown",   # macOS
    "/var/lib/lockdown",  # Linux
)


def host_pair_record_paths(udid: str) -> list[Path]:
    """Candidate on-disk locations of the host pair record for ``udid``."""
    import os

    paths: list[Path] = []
    if sys.platform == "win32":
        base = os.environ.get("PROGRAMDATA") or os.environ.get("ALLUSERSPROFILE")
        if base:
            paths.append(Path(base) / "Apple" / "Lockdown" / f"{udid}.plist")
    else:
        for base in _HOST_PAIR_RECORD_DIRS:
            paths.append(Path(base) / f"{udid}.plist")
    # pymobiledevice3's own cache folder (home directory).
    paths.append(Path.home() / f"{udid}.plist")
    return paths


def load_host_pair_record(udid: str) -> dict[str, Any]:
    """The host's stored pair record for ``udid`` as a dict ({} when none)."""
    record = PairRecord.load_host(udid)
    if record is None:
        return {}
    try:
        return record.to_dict()
    finally:
        try:
            record.close()
        except Exception:
            pass


class RemotePairingPairing:
    """A RemotePairing pairing file (Ed25519 key + host identifier)."""

    def __init__(self, handle: c_handle):
        self._handle = handle

    @classmethod
    def from_bytes(cls, data: bytes) -> "RemotePairingPairing":
        raw = ctypes.create_string_buffer(bytes(data))
        handle = c_handle()
        errors.check(
            lib().sid_rp_pairing_from_bytes(raw, len(data), ctypes.byref(handle))
        )
        return cls(handle)

    @classmethod
    def read(cls, path: str) -> "RemotePairingPairing":
        handle = c_handle()
        errors.check(
            lib().sid_rp_pairing_read(path.encode("utf-8"), ctypes.byref(handle))
        )
        return cls(handle)

    @classmethod
    def generate(cls, hostname: str = "simpleidevice") -> "RemotePairingPairing":
        handle = c_handle()
        errors.check(
            lib().sid_rp_pairing_generate(
                hostname.encode("utf-8"), ctypes.byref(handle)
            )
        )
        return cls(handle)

    @classmethod
    def _take(cls, handle: c_handle) -> "RemotePairingPairing":
        return cls(handle)

    @property
    def handle(self) -> c_handle:
        if not self._handle or not self._handle.value:
            raise errors.SimpleIDeviceError(
                errors.SID_E_INVALID_ARG, "RemotePairingPairing is closed"
            )
        return self._handle

    @property
    def identifier(self) -> str:
        raw = lib().sid_rp_pairing_identifier(self.handle)
        return raw.decode("utf-8", "replace") if raw else ""

    def to_bytes(self) -> bytes:
        pointer = ctypes.c_void_p()
        size = c_size()
        errors.check(
            lib().sid_rp_pairing_to_bytes(
                self.handle, ctypes.byref(pointer), ctypes.byref(size)
            )
        )
        return _take_bytes(pointer, size.value)

    def write(self, path: str) -> None:
        errors.check(lib().sid_rp_pairing_write(self.handle, path.encode("utf-8")))

    def set_alt_irk(self, alt_irk: bytes) -> None:
        data = bytes(alt_irk)
        if len(data) != 16:
            raise ValueError("alt_irk must be 16 bytes")
        buffer = (c_uint8 * 16).from_buffer_copy(data)
        errors.check(lib().sid_rp_pairing_set_alt_irk(self.handle, buffer, 16))

    def clear_alt_irk(self) -> None:
        errors.check(lib().sid_rp_pairing_clear_alt_irk(self.handle))

    def close(self) -> None:
        if self._handle and self._handle.value:
            lib().sid_rp_pairing_free(self._handle)
        self._handle = c_handle()

    def __enter__(self) -> "RemotePairingPairing":
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass


@dataclass(frozen=True)
class PeerDevice:
    name: Optional[str]
    model: Optional[str]
    udid: Optional[str]
    account_id: Optional[str]
    alt_irk: bytes


def pair_network(
    host: str,
    port: int,
    host_name: str,
    pairing: RemotePairingPairing,
    pin_provider: Optional[Callable[[], Optional[str]]] = None,
    timeout_ms: int = 10000,
) -> Optional[PeerDevice]:
    """Pairs with a device that listens for host-initiated RemotePairing."""
    callback: Any = None
    if pin_provider is not None:
        def _bridge(_user: Any) -> int:
            pin = pin_provider()
            if pin is None:
                return 0
            return _libc.strdup(str(pin).encode("utf-8"))

        callback = RP_PIN_REQUEST_CB(_bridge)
    peer = c_handle()
    try:
        errors.check(
            lib().sid_rp_pair_network(
                host.encode("utf-8"),
                port,
                host_name.encode("utf-8"),
                pairing.handle,
                callback,
                None,
                timeout_ms,
                ctypes.byref(peer),
            )
        )
    finally:
        del callback
    return _take_peer(peer)


def pair_lockdown(
    device: Any,
    host_name: str,
    pairing: RemotePairingPairing,
    timeout_ms: int = 30000,
) -> Optional[PeerDevice]:
    """Pairs with ``device`` over its lockdown RemotePairing channel.

    Promptless by construction: ``com.apple.dt.remotepairingdeviced.lockdown``
    only lends itself to an already-paired host, so pair-setup needs no
    on-device consent and no PIN callback. ``device`` is a
    :class:`simpleidevice.Device` (or a raw device handle). On success the
    pairing keys/altIRK in ``pairing`` are updated in place — persist it with
    ``pairing.write(...)``.
    """
    handle = getattr(device, "handle", device)
    peer = c_handle()
    errors.check(
        lib().sid_rp_pair_lockdown(
            handle,
            host_name.encode("utf-8"),
            pairing.handle,
            timeout_ms,
            ctypes.byref(peer),
        )
    )
    return _take_peer(peer)


def pairable_host_accept(
    name: str,
    model: str,
    port: int,
    pin_callback: Callable[[str], None],
    *,
    pairing_path: Optional[str] = None,
    host_alt_irk: Optional[bytes] = None,
    bind_address: Optional[str] = None,
    on_ready: Optional[Callable[[str, int, dict[str, str]], None]] = None,
) -> tuple[RemotePairingPairing, Optional[PeerDevice], bytes, int]:
    """Accepts one device-initiated pairing (iOS 27+ pairable host).

    ``pairing_path`` lets an existing pairing file be reused, and the updated
    file is written back there on success. ``host_alt_irk`` reuses the 16-byte
    host altIRK from a previous run. ``on_ready`` is called once the listener
    is bound, with the service identifier, port and full mDNS TXT records
    (including ``authTag``) to advertise over Bonjour.
    """

    def _bridge(pin: Optional[bytes], _user: Any) -> None:
        if pin is not None:
            pin_callback(pin.decode("utf-8", "replace"))

    callback = PAIRABLE_HOST_PIN_CB(_bridge)

    ready_callback = PAIRABLE_HOST_READY_CB()
    if on_ready is not None:
        def _ready_bridge(
            identifier: Optional[bytes],
            ready_port: int,
            keys: Any,
            values: Any,
            count: int,
            _user: Any,
        ) -> None:
            txt: dict[str, str] = {}
            if keys and values:
                for index in range(int(count)):
                    key = keys[index]
                    value = values[index]
                    if key is None or value is None:
                        continue
                    txt[key.decode("utf-8", "replace")] = value.decode(
                        "utf-8", "replace"
                    )
            on_ready(
                identifier.decode("utf-8", "replace") if identifier else "",
                int(ready_port),
                txt,
            )

        ready_callback = PAIRABLE_HOST_READY_CB(_ready_bridge)

    name_raw = name.encode("utf-8")
    model_raw = model.encode("utf-8")
    bind_raw = bind_address.encode("utf-8") if bind_address else None
    pairing_path_raw = pairing_path.encode("utf-8") if pairing_path else None

    alt_irk_buffer = None
    if host_alt_irk is not None:
        alt_irk_data = bytes(host_alt_irk)
        if len(alt_irk_data) != 16:
            raise ValueError("host_alt_irk must be 16 bytes")
        alt_irk_buffer = (c_uint8 * 16).from_buffer_copy(alt_irk_data)

    options = PairableHostOptions()
    options.name = name_raw
    options.model = model_raw
    options.bind_address = bind_raw
    options.port = port
    options.pairing_path = pairing_path_raw
    options.host_alt_irk = (
        ctypes.cast(alt_irk_buffer, ctypes.c_void_p)
        if alt_irk_buffer is not None else None
    )
    options.ready_callback = ready_callback
    options.pin_callback = callback
    options.user = None

    actual_port = c_uint16()
    host_alt_irk_out = (c_uint8 * 16)()
    peer = c_handle()
    pairing_handle = c_handle()
    try:
        errors.check(
            lib().sid_pairable_host_accept_with_options(
                ctypes.byref(options),
                ctypes.byref(actual_port),
                ctypes.cast(host_alt_irk_out, ctypes.c_void_p),
                ctypes.byref(peer),
                ctypes.byref(pairing_handle),
            )
        )
    finally:
        del callback, ready_callback, options
    pairing = RemotePairingPairing(pairing_handle)
    return (
        pairing,
        _take_peer(peer),
        bytes(host_alt_irk_out),
        int(actual_port.value),
    )


def auth_tag(alt_irk: bytes, service_identifier: str) -> bytes:
    """Computes the 6-byte mDNS authTag for an altIRK and service identifier."""
    data = bytes(alt_irk)
    if len(data) != 16:
        raise ValueError("alt_irk must be 16 bytes")
    irk = (c_uint8 * 16).from_buffer_copy(data)
    out = (c_uint8 * 6)()
    errors.check(
        lib().sid_rp_auth_tag(
            irk,
            service_identifier.encode("utf-8"),
            ctypes.cast(out, ctypes.c_void_p),
        )
    )
    return bytes(out)


__all__ = [
    "PairRecord",
    "PeerDevice",
    "RemotePairingPairing",
    "auth_tag",
    "host_pair_record_paths",
    "load_host_pair_record",
    "pair_network",
    "pair_lockdown",
    "pairable_host_accept",
]
