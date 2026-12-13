"""Apple Developer Portal (free-account sideloading) bindings."""

from __future__ import annotations

import ctypes
from typing import Any, Optional

from . import errors
from ._api import c_handle, c_plist, c_size, lib
from ._plist import to_python
from .apple_id import Anisette, AppleID


class Developer:
    """Developer Portal session."""

    def __init__(
        self,
        adsid: Optional[str] = None,
        xcode_token: Optional[str] = None,
        anisette: Any = None,
        apple_id: Optional[AppleID] = None,
    ) -> None:
        self._handle = c_handle()
        self._owned_anisette = False
        if apple_id is not None:
            errors.check(
                lib().sid_developer_new_from_apple_id(
                    ctypes.byref(self._handle), apple_id.handle
                )
            )
            self._anisette = getattr(apple_id, "anisette", None)
            return
        if adsid is None or xcode_token is None or anisette is None:
            raise errors.InvalidArgumentError(
                errors.SID_E_INVALID_ARG,
                "Developer requires adsid, xcode_token and anisette (or apple_id)",
            )
        ani_handle = anisette.handle if isinstance(anisette, Anisette) else anisette
        errors.check(
            lib().sid_developer_new(
                ctypes.byref(self._handle),
                adsid.encode("utf-8"),
                xcode_token.encode("utf-8"),
                ani_handle,
            )
        )
        self._anisette = anisette

    @property
    def handle(self) -> c_handle:
        if not self._handle:
            raise errors.SimpleIDeviceError(errors.SID_E_INVALID_ARG, "Developer is closed")
        return self._handle

    def close(self) -> None:
        if self._handle:
            lib().sid_developer_free(self._handle)
            self._handle = c_handle()

    def __enter__(self) -> "Developer":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    def list_teams(self) -> Any:
        node = c_plist()
        errors.check(lib().sid_developer_list_teams(self.handle, ctypes.byref(node)))
        return to_python(node)

    def register_device(
        self,
        team_id: str,
        udid: str,
        name: Optional[str] = None,
        platform: Optional[str] = None,
    ) -> None:
        errors.check(
            lib().sid_developer_register_device(
                self.handle,
                team_id.encode("utf-8"),
                udid.encode("utf-8"),
                (name or "").encode("utf-8") if name is not None else None,
                (platform or "").encode("utf-8") if platform is not None else None,
            )
        )

    def create_certificate(
        self, team_id: str, machine_name: Optional[str] = None
    ) -> tuple[str, str]:
        cert = ctypes.c_char_p()
        key = ctypes.c_char_p()
        errors.check(
            lib().sid_developer_create_certificate(
                self.handle,
                team_id.encode("utf-8"),
                machine_name.encode("utf-8") if machine_name else None,
                ctypes.byref(cert),
                ctypes.byref(key),
            )
        )
        try:
            cert_text = cert.value.decode("utf-8", "replace") if cert.value else ""
            key_text = key.value.decode("utf-8", "replace") if key.value else ""
            return cert_text, key_text
        finally:
            if cert.value:
                lib().sid_developer_free_string(cert)
            if key.value:
                lib().sid_developer_free_string(key)

    def ensure_app_id(
        self, team_id: str, identifier: str, name: Optional[str] = None
    ) -> str:
        raw = ctypes.c_char_p()
        errors.check(
            lib().sid_developer_ensure_app_id(
                self.handle,
                team_id.encode("utf-8"),
                identifier.encode("utf-8"),
                name.encode("utf-8") if name else None,
                ctypes.byref(raw),
            )
        )
        try:
            return raw.value.decode("utf-8", "replace") if raw.value else ""
        finally:
            if raw.value:
                lib().sid_developer_free_string(raw)

    def download_profile(self, team_id: str, app_id_id: str) -> bytes:
        raw = ctypes.c_char_p()
        size = c_size()
        errors.check(
            lib().sid_developer_download_profile(
                self.handle,
                team_id.encode("utf-8"),
                app_id_id.encode("utf-8"),
                ctypes.byref(raw),
                ctypes.byref(size),
            )
        )
        try:
            if not raw.value:
                return b""
            return ctypes.string_at(raw.value, size.value)
        finally:
            if raw.value:
                lib().sid_developer_free_string(raw)


# Aliases
DeveloperPortal = Developer
DeveloperAccount = Developer
DeveloperSession = Developer


__all__ = ["Developer", "DeveloperPortal", "DeveloperAccount", "DeveloperSession"]