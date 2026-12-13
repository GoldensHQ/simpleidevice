"""Apple ID sign-in and remote Anisette (sideloading) bindings.

Wraps ``sid_anisette_*`` and ``sid_apple_id_*`` from the simpleidevice C API.
"""

from __future__ import annotations

import ctypes
import inspect
import plistlib
from typing import Any, Callable, Optional

from ._library import plist_library

from . import errors
from ._api import (
    TWO_FACTOR_CB,
    AnisetteServer as _AnisetteServerStruct,
    TwoFactorRequest as _TwoFactorRequestStruct,
    c_handle,
    c_plist,
    c_size,
    lib,
)
from ._plist import to_python
from ._api import c_uint32


def _plist_to_python(node: Any) -> Any:
    """Converts a plist node to Python WITHOUT freeing it."""
    if not node:
        return None
    pl = plist_library()
    buffer = ctypes.c_void_p()
    length = c_uint32()
    result = pl.plist_to_bin(node, ctypes.byref(buffer), ctypes.byref(length))
    if result != 0 or not buffer.value:
        return None
    try:
        raw = ctypes.string_at(buffer, length.value)
        return plistlib.loads(raw)
    finally:
        if buffer.value:
            pl.plist_mem_free(buffer)


class AnisetteServer:
    """One entry of the SideStore anisette server list."""

    def __init__(self, name: str, address: str, kind: int) -> None:
        self.name = name
        self.address = address
        self.kind = kind

    def __repr__(self) -> str:
        return f"AnisetteServer(name={self.name!r}, address={self.address!r}, kind={self.kind})"


def fetch_servers() -> list[AnisetteServer]:
    """Fetches the SideStore anisette server list."""
    ptr = ctypes.POINTER(_AnisetteServerStruct)()
    count = c_size()
    errors.check(
        lib().sid_anisette_fetch_servers(ctypes.byref(ptr), ctypes.byref(count))
    )
    try:
        result: list[AnisetteServer] = []
        for i in range(count.value):
            entry = ptr[i]
            name = entry.name.decode("utf-8", "replace") if entry.name else ""
            address = entry.address.decode("utf-8", "replace") if entry.address else ""
            result.append(AnisetteServer(name, address, int(entry.kind)))
        return result
    finally:
        if ptr:
            lib().sid_anisette_servers_free(ptr, count.value)


def fetch_anisette_servers() -> list[AnisetteServer]:
    return fetch_servers()


class Anisette:
    """Remote Anisette V3 provider."""

    def __init__(self, urls: Optional[list[str]] = None, state_path: Optional[str] = None) -> None:
        self._handle = c_handle()
        errors.check(lib().sid_anisette_new(ctypes.byref(self._handle)))
        self._callback_keepalive: Any = None
        if urls is not None:
            self.set_urls(urls)
        if state_path is not None:
            self.set_state_path(state_path)

    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.SimpleIDeviceError(errors.SID_E_INVALID_ARG, "Anisette is closed")
        return self._handle

    def close(self) -> None:
        if self._handle:
            lib().sid_anisette_free(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "Anisette":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    def set_urls(self, urls: list[str]) -> None:
        array = (ctypes.c_char_p * len(urls))()
        for i, url in enumerate(urls):
            array[i] = url.encode("utf-8")
        errors.check(lib().sid_anisette_set_urls(self.handle, array, len(urls)))

    def load_servers(self) -> None:
        errors.check(lib().sid_anisette_load_servers(self.handle))

    def set_state_path(self, path: str) -> None:
        errors.check(lib().sid_anisette_set_state_path(self.handle, path.encode("utf-8")))

    def get_client_info(self) -> tuple[Optional[str], Optional[str]]:
        info = ctypes.c_char_p()
        agent = ctypes.c_char_p()
        errors.check(
            lib().sid_anisette_get_client_info(
                self.handle, ctypes.byref(info), ctypes.byref(agent)
            )
        )
        try:
            info_text = info.value.decode("utf-8", "replace") if info.value else None
            agent_text = agent.value.decode("utf-8", "replace") if agent.value else None
            return info_text, agent_text
        finally:
            if info.value:
                lib().sid_anisette_free_string(info)
            if agent.value:
                lib().sid_anisette_free_string(agent)

    def get_headers(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_anisette_get_headers(self.handle, ctypes.byref(node)))
        return to_python(node)

    def get_cpd(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_anisette_get_cpd(self.handle, ctypes.byref(node)))
        return to_python(node)

    def resync(self, sim: str) -> Any:
        node = c_plist()
        errors.check(
            lib().sid_anisette_resync(self.handle, sim.encode("utf-8"), ctypes.byref(node))
        )
        return to_python(node)


class TwoFactorRequest(dict):
    """Wrapper around the C two-factor request.

    Behaves like a dict (``request["details"]``) and an object
    (``request.details``) at the same time.
    """

    def __init__(self, kind: int, details: Any) -> None:
        super().__init__(kind=kind, details=details)
        self.kind = kind
        self.kind_name = "device" if kind == 0 else "sms"
        self.details = details

    @property
    def is_device(self) -> bool:
        return self.kind == 0

    @property
    def is_sms(self) -> bool:
        return self.kind == 1


class AppleID:
    """A signed-in Apple ID, usable to request developer app tokens."""

    def __init__(
        self,
        apple_id: str,
        anisette: Anisette,
        two_factor: Optional[Callable[[TwoFactorRequest], Optional[str]]] = None,
        user_data: Any = None,
    ) -> None:
        self._anisette = anisette
        self._callback_keepalive: Any = None
        self._user_data = user_data

        if two_factor is None:
            c_callback = None
        else:
            def bridge(request_ptr, answer_buf, answer_len, user) -> int:
                try:
                    req_struct = ctypes.cast(
                        request_ptr, ctypes.POINTER(_TwoFactorRequestStruct)
                    ).contents
                    details = _plist_to_python(req_struct.details) if req_struct.details else {}
                    request = TwoFactorRequest(int(req_struct.kind), details)
                    answer = two_factor(request)
                except Exception:
                    return errors.SID_E_CANCELLED
                if answer is None:
                    return errors.SID_E_CANCELLED
                text = answer if isinstance(answer, str) else bytes(answer).decode(
                    "utf-8", "replace"
                )
                encoded = text.encode("utf-8")
                if answer_len and len(encoded) >= answer_len:
                    encoded = encoded[: answer_len - 1]
                ctypes.memmove(answer_buf, encoded + b"\x00", len(encoded) + 1)
                return errors.SID_E_SUCCESS

            c_callback = TWO_FACTOR_CB(bridge)
            self._callback_keepalive = c_callback

        self._handle = c_handle()
        errors.check(
            lib().sid_apple_id_new(
                ctypes.byref(self._handle),
                apple_id.encode("utf-8"),
                anisette.handle if isinstance(anisette, Anisette) else anisette,
                c_callback,
                user_data,
            )
        )

    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.SimpleIDeviceError(errors.SID_E_INVALID_ARG, "AppleID is closed")
        return self._handle

    def close(self) -> None:
        if self._handle:
            lib().sid_apple_id_free(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "AppleID":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    def login(self, password: str) -> None:
        errors.check(lib().sid_apple_id_login(self.handle, password.encode("utf-8")))

    def get_app_token(self, app: str) -> str:
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_apple_id_get_app_token(
                self.handle, app.encode("utf-8"), ctypes.byref(raw)
            )
        )
        try:
            return raw.value.decode("utf-8", "replace") if raw.value else ""
        finally:
            if raw.value:
                lib().sid_apple_id_free_string(raw)

    def get_spd(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_apple_id_get_spd(self.handle, ctypes.byref(node)))
        return to_python(node)

    @property
    def anisette(self) -> Anisette:
        return self._anisette


# Backwards/alternative names
AnisetteProvider = Anisette
AnisetteV3 = Anisette
AppleId = AppleID
AppleAccount = AppleID
AppleIDAccount = AppleID


__all__ = [
    "Anisette",
    "AnisetteProvider",
    "AnisetteV3",
    "AnisetteServer",
    "AppleID",
    "AppleId",
    "AppleAccount",
    "AppleIDAccount",
    "TwoFactorRequest",
    "fetch_anisette_servers",
    "fetch_servers",
]