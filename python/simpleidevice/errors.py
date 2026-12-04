"""Error hierarchy for simpleidevice.

Every failure raises a subclass of :class:`SimpleIDeviceError` carrying the
numeric ``sid_error_t`` code and the library's thread-local message (the
upstream error text, which is what a bug report needs).
"""

from __future__ import annotations

from ._api import lib

SID_E_SUCCESS = 0
SID_E_INVALID_ARG = 1
SID_E_NO_MEMORY = 2
SID_E_NOT_FOUND = 3
SID_E_INVALID_CONF = 4
SID_E_PAIRING_REQUIRED = 5
SID_E_PASSWORD_REQUIRED = 6
SID_E_DEVICE_LOCKED = 7
SID_E_PERMISSION_DENIED = 8
SID_E_NOT_SUPPORTED = 9
SID_E_TIMEOUT = 10
SID_E_CONNECTION = 11
SID_E_IO = 12
SID_E_NO_SPACE = 13
SID_E_ALREADY_EXISTS = 14
SID_E_DIR_NOT_EMPTY = 15
SID_E_BACKUP_PASSWORD = 16
SID_E_CRYPTO = 17
SID_E_CANCELLED = 18
SID_E_PROTOCOL = 19
SID_E_UNKNOWN = 20


class SimpleIDeviceError(Exception):
    """Base class; carries the C error code and the library message.

    ``check()`` always passes ``(code, message)``, but the constructor also
    accepts the pymobiledevice3 shape (a message, or nothing at all): a str
    first argument is the message and the class's ``default_code`` supplies
    the code. Callers written against pymobiledevice3 raise these exception
    types directly (e.g. a bare ``NotPairedError()`` in the reconnect loop),
    and a TypeError from the constructor must never replace the real error.
    """

    default_code = SID_E_UNKNOWN

    def __init__(self, code: int | str | None = None,
                 message: str | None = None):
        if message is None and (code is None or isinstance(code, str)):
            message = "" if code is None else code
            code = self.default_code
        elif code is None:
            code = self.default_code
        self.code = int(code)
        self.message = message or ""
        super().__init__(self.message)


class InvalidArgumentError(SimpleIDeviceError, ValueError):
    default_code = SID_E_INVALID_ARG


class DeviceNotFoundError(SimpleIDeviceError, LookupError):
    default_code = SID_E_NOT_FOUND


class PairingRequiredError(SimpleIDeviceError):
    default_code = SID_E_PAIRING_REQUIRED


class PasswordRequiredError(SimpleIDeviceError):
    default_code = SID_E_PASSWORD_REQUIRED


class DeviceLockedError(PasswordRequiredError):
    """lockdownd refused a service until the device is unlocked.

    Derived from :class:`PasswordRequiredError` on purpose: pymobiledevice3
    reports the same ``PasswordProtected`` condition as ``PasswordRequiredError``,
    and callers written against that hierarchy branch on one type to mean "the
    user has to enter the passcode, so keep waiting".
    """

    default_code = SID_E_DEVICE_LOCKED


class PermissionDeniedError(SimpleIDeviceError):
    default_code = SID_E_PERMISSION_DENIED


class OperationNotSupported(SimpleIDeviceError):
    default_code = SID_E_NOT_SUPPORTED


class TimeoutError_(SimpleIDeviceError, TimeoutError):
    default_code = SID_E_TIMEOUT


class ConnectionError_(SimpleIDeviceError, ConnectionError):
    default_code = SID_E_CONNECTION


class AfcError(SimpleIDeviceError, OSError):
    default_code = SID_E_IO


class BackupError(SimpleIDeviceError):
    default_code = SID_E_INVALID_CONF


class BackupPasswordError(BackupError):
    default_code = SID_E_BACKUP_PASSWORD


class CancelledError(SimpleIDeviceError):
    default_code = SID_E_CANCELLED


class NotPairedError(PairingRequiredError):
    pass


_BY_CODE = {
    SID_E_INVALID_ARG: InvalidArgumentError,
    SID_E_NOT_FOUND: DeviceNotFoundError,
    SID_E_INVALID_CONF: BackupError,
    SID_E_PAIRING_REQUIRED: PairingRequiredError,
    SID_E_PASSWORD_REQUIRED: PasswordRequiredError,
    SID_E_DEVICE_LOCKED: DeviceLockedError,
    SID_E_PERMISSION_DENIED: PermissionDeniedError,
    SID_E_NOT_SUPPORTED: OperationNotSupported,
    SID_E_TIMEOUT: TimeoutError_,
    SID_E_CONNECTION: ConnectionError_,
    SID_E_IO: AfcError,
    SID_E_NO_SPACE: AfcError,
    SID_E_ALREADY_EXISTS: AfcError,
    SID_E_DIR_NOT_EMPTY: AfcError,
    SID_E_BACKUP_PASSWORD: BackupPasswordError,
    SID_E_CRYPTO: BackupError,
    SID_E_CANCELLED: CancelledError,
    SID_E_PROTOCOL: SimpleIDeviceError,
    SID_E_UNKNOWN: SimpleIDeviceError,
}


def last_error() -> str:
    raw = lib().sid_last_error()
    return raw.decode("utf-8", "replace") if raw else ""


def check(code: int) -> int:
    """Raises the mapped exception unless ``code`` is success."""
    if code == SID_E_SUCCESS:
        return code
    cls = _BY_CODE.get(code, SimpleIDeviceError)
    detail = last_error()
    if not detail:
        raw = lib().sid_strerror(code)
        detail = raw.decode("utf-8", "replace") if raw else f"error {code}"
    raise cls(code, detail)
