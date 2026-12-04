"""Exception hierarchy for simpleidevice.

Named like the pymobiledevice3 exceptions they replace, so GoldenNugget's
error handling can switch the import without changing a single branch.
"""

from __future__ import annotations

from typing import Optional

from .errors import (
    AfcError,
    BackupError,
    BackupPasswordError,
    CancelledError,
    ConnectionError_,
    DeviceLockedError,
    DeviceNotFoundError,
    InvalidArgumentError,
    NotPairedError,
    OperationNotSupported,
    PasswordRequiredError,
    PairingRequiredError,
    PermissionDeniedError,
    SimpleIDeviceError,
    TimeoutError_,
)


class PyMobileDevice3Exception(SimpleIDeviceError):
    """Base class for every simpleidevice failure.

    Kept as an alias-shaped base so callers written against the
    pymobiledevice3 hierarchy keep working.
    """


class PasscodeRequiredError(PasswordRequiredError):
    """The device requires the passcode to be entered before the service starts.

    pymobiledevice3 exposes this as a distinct class while libimobiledevice
    reports the same ``PasswordProtected`` condition; callers check for both,
    so it deliberately subclasses :class:`PasswordRequiredError`.
    """


class AfcException(SimpleIDeviceError, OSError):
    """The device (or host) refused the AFC transfer: IO/lock/protocol error."""


class AfcFileNotFoundError(AfcException):
    """The AFC path did not exist on the device."""


class NotEnoughDiskSpaceError(PyMobileDevice3Exception, OSError):
    """The device (or host) refused the transfer: no room left."""


class BackupDiskSpaceError(PyMobileDevice3Exception):
    """GoldenNugget-side refusal surfaced from the free-space check."""


class BackupStorageError(PyMobileDevice3Exception):
    """The protective backup storage location is unusable."""


class PosterBoardBackupEncryptionError(PyMobileDevice3Exception):
    """PosterBoard backup encryption is not supported by the replacement."""


class CloudConfigurationAlreadyPresentError(PyMobileDevice3Exception):
    """An iCloud restore/configuration already exists on the device."""


class AppNotInstalledError(PyMobileDevice3Exception, LookupError):
    """The installation proxy reported that the app is not installed."""


class InvalidServiceError(PyMobileDevice3Exception):
    """The named device service is not available (yet)."""


class RemotePairingCompletedError(PyMobileDevice3Exception):
    """The host<->device pairing completed and the session can be exported."""


class ConnectionTerminatedError(PyMobileDevice3Exception, ConnectionError_):
    """The device connection dropped mid-operation."""


class ConnectionFailedError(PyMobileDevice3Exception, ConnectionError_):
    """The device connection failed to establish."""


class MuxException(PyMobileDevice3Exception):
    """usbmuxd reported a problem while talking to the device."""


class LockdownError(PyMobileDevice3Exception):
    """The lockdown session failed."""


class PairingError(PyMobileDevice3Exception):
    """Pair/validate/unpair failed."""


class FatalPairingError(PairingError):
    """Pairing could not be completed at all."""


class UserDeniedPairingError(PairingError):
    """The user denied the pairing prompt."""


class PairingDialogResponsePendingError(PairingError):
    """A pairing dialog is awaiting a user response."""


class MissingValueError(PyMobileDevice3Exception):
    """A required value was missing."""


class AccessDeniedError(PyMobileDevice3Exception):
    """Access denied by the device."""


class IncorrectModeError(PyMobileDevice3Exception):
    """The operation ran in a mode the device refuses (e.g. restore-only)."""


__all__ = [
    "AccessDeniedError",
    "AppNotInstalledError",
    "AfcError",
    "AfcException",
    "AfcFileNotFoundError",
    "BackupDiskSpaceError",
    "BackupError",
    "BackupPasswordError",
    "BackupStorageError",
    "CancelledError",
    "CloudConfigurationAlreadyPresentError",
    "ConnectionError_",
    "ConnectionFailedError",
    "ConnectionTerminatedError",
    "DeviceLockedError",
    "DeviceNotFoundError",
    "InvalidArgumentError",
    "InvalidServiceError",
    "LockdownError",
    "MissingValueError",
    "MuxException",
    "NotEnoughDiskSpaceError",
    "NotPairedError",
    "OperationNotSupported",
    "PasscodeRequiredError",
    "PasswordRequiredError",
    "PairingError",
    "PairingRequiredError",
    "PermissionDeniedError",
    "PosterBoardBackupEncryptionError",
    "PyMobileDevice3Exception",
    "SimpleIDeviceError",
    "TimeoutError_",
]
