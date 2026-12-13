"""System keyring access (optional native feature).

The native library uses libsecret on Linux/BSD, the Keychain on macOS and the
Credential Manager on Windows.  When the build has no backend, ``available()``
is False and every operation raises :class:`OperationNotSupported`.

Secrets are addressed by ``(service, account)``.  The default service for this
library is ``simpleidevice.appleid``; pass the Apple ID as the account::

    from simpleidevice import keyring

    if keyring.available():
        keyring.set_secret("me@icloud.com", "app-password")
        password = keyring.get_secret("me@icloud.com")
"""

from __future__ import annotations

import ctypes

from . import errors
from ._api import lib

#: Conventional service name used by the CLI and the sideloading helpers.
DEFAULT_SERVICE = "simpleidevice.appleid"


def _has_symbols() -> bool:
    handle = lib()
    return hasattr(handle, "sid_keyring_available")


def available() -> bool:
    """True when this build has a usable system keyring backend."""
    if not _has_symbols():
        return False
    try:
        return bool(lib().sid_keyring_available())
    except Exception:
        return False


def backend() -> str | None:
    """Native backend name (``libsecret``/``keychain``/``wincred``).

    Returns None when keyring support was not built in.
    """
    if not _has_symbols():
        return None
    value = lib().sid_keyring_backend()
    return value.decode("utf-8", "replace") if value else None


def set_secret(account: str, secret: str, service: str = DEFAULT_SERVICE) -> None:
    """Stores (or replaces) a secret.  Raises on backend failure."""
    if not _has_symbols():
        raise errors.OperationNotSupported(
            "system keyring support was not built into this engine"
        )
    errors.check(lib().sid_keyring_set(
        service.encode("utf-8"), account.encode("utf-8"), secret.encode("utf-8")
    ))


def get_secret(account: str, service: str = DEFAULT_SERVICE, default=None):
    """Returns a stored secret as text.

    ``default`` is returned instead of raising when the item does not exist.
    """
    if not _has_symbols():
        raise errors.OperationNotSupported(
            "system keyring support was not built into this engine"
        )
    out = ctypes.c_void_p()
    code = lib().sid_keyring_get(
        service.encode("utf-8"), account.encode("utf-8"), ctypes.byref(out)
    )
    if code == errors.SID_E_NOT_FOUND and default is not None:
        return default
    errors.check(code)
    try:
        if not out.value:
            return ""
        return ctypes.string_at(out.value).decode("utf-8", "replace")
    finally:
        lib().sid_keyring_free_string(out)


def delete_secret(account: str, service: str = DEFAULT_SERVICE) -> None:
    """Deletes a secret.  Raises when the item does not exist."""
    if not _has_symbols():
        raise errors.OperationNotSupported(
            "system keyring support was not built into this engine"
        )
    errors.check(lib().sid_keyring_delete(
        service.encode("utf-8"), account.encode("utf-8")
    ))


__all__ = [
    "DEFAULT_SERVICE", "available", "backend",
    "set_secret", "get_secret", "delete_secret",
]
