"""Classic and RemotePairing pairing files."""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
from typing import Any, Callable, Optional

from . import errors
from ._api import (
    PAIRABLE_HOST_PIN_CB,
    RP_PIN_REQUEST_CB,
    RpPeerDevice,
    c_handle,
    c_size,
    c_uint8,
    c_uint16,
    lib,
)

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


def pairable_host_accept(
    name: str,
    model: str,
    port: int,
    pin_callback: Callable[[str], None],
) -> tuple[RemotePairingPairing, Optional[PeerDevice], bytes, int]:
    """Accepts one device-initiated pairing (iOS 27+ pairable host)."""

    def _bridge(pin: Optional[bytes], _user: Any) -> None:
        if pin is not None:
            pin_callback(pin.decode("utf-8", "replace"))

    callback = PAIRABLE_HOST_PIN_CB(_bridge)
    actual_port = c_uint16()
    host_alt_irk = (c_uint8 * 16)()
    peer = c_handle()
    pairing_handle = c_handle()
    try:
        errors.check(
            lib().sid_pairable_host_accept(
                name.encode("utf-8"),
                model.encode("utf-8"),
                port,
                callback,
                None,
                ctypes.byref(actual_port),
                ctypes.cast(host_alt_irk, ctypes.POINTER(c_uint8)),
                ctypes.byref(peer),
                ctypes.byref(pairing_handle),
            )
        )
    finally:
        del callback
    pairing = RemotePairingPairing(pairing_handle)
    return (
        pairing,
        _take_peer(peer),
        bytes(host_alt_irk),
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
    "pair_network",
    "pairable_host_accept",
]
