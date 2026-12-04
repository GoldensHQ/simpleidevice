"""pymobiledevice3-shaped mobile-config (MCInstall) service.

Drives ``com.apple.mobile.MCInstall`` — the service Apple Configurator and
MDM use — for the cloud (supervision) configuration that lets the setup
assistant skip panes.  The wire protocol is plain plist request/response and
lives in ``sid_mobileconfig_*``; because that block is synchronous, every
call hops to a worker thread.

A pymobiledevice3-shaped lockdown client (GoldenNugget's
``LockdownAdapter``) only carries the UDID, so the service opens its own
native device for it and closes it again on exit; a native
:class:`simpleidevice.device.Device` is used as-is and left open.
"""

from __future__ import annotations

import asyncio
import ctypes
from typing import Any

from .. import errors
from .._api import c_handle, c_plist, lib
from .._library import plist_library
from .._plist import from_python, to_python
from ..device import Device
from ..exceptions import CloudConfigurationAlreadyPresentError


class MobileConfigService:
    """``com.apple.mobile.MCInstall`` (cloud configuration, profiles)."""

    SERVICE_NAME = "com.apple.mobile.MCInstall"

    def __init__(self, lockdown: Any = None, device: Any = None,
                 *args: Any, **kwargs: Any) -> None:
        target = device if device is not None else lockdown
        if target is None and args:
            target = args[0]
        if target is None:
            for key in ("lockdown_client", "client"):
                if kwargs.get(key) is not None:
                    target = kwargs[key]
                    break
        self._target = target
        self._handle: c_handle | None = None
        self._device: Device | None = None
        self._owned_device = False
        self._connect_lock = asyncio.Lock()

    # -- lifecycle ---------------------------------------------------------
    @property
    def service_name(self) -> str:
        return self.SERVICE_NAME

    def _resolve_device(self) -> tuple[Device, bool]:
        """Native device to run on, plus whether this service owns it."""
        target = self._target
        if isinstance(target, Device):
            return target, False
        if isinstance(target, (ctypes.c_void_p, int)) and not isinstance(target, bool):
            raise errors.InvalidArgumentError(
                errors.SID_E_INVALID_ARG,
                "pass a simpleidevice Device or a client with a udid, not a raw handle",
            )
        if target is None:
            return Device(), True
        udid = getattr(target, "udid", None) or getattr(target, "serial", None)
        if not udid:
            raise errors.InvalidArgumentError(
                errors.SID_E_INVALID_ARG,
                "MobileConfigService needs a Device or a lockdown client with a udid",
            )
        return Device(udid), True

    def _open_blocking(self) -> tuple[Device, bool, c_handle]:
        device, owned = self._resolve_device()
        handle = c_handle()
        try:
            errors.check(lib().sid_mobileconfig_new(device.handle,
                                                    ctypes.byref(handle)))
        except BaseException:
            if owned:
                device.close()
            raise
        return device, owned, handle

    async def connect(self) -> "MobileConfigService":
        """Opens the MCInstall connection (idempotent)."""
        async with self._connect_lock:
            if self._handle is None:
                device, owned, handle = await asyncio.to_thread(self._open_blocking)
                self._device, self._owned_device, self._handle = device, owned, handle
        return self

    async def close(self) -> None:
        async with self._connect_lock:
            handle, self._handle = self._handle, None
            device, owned = self._device, self._owned_device
            self._device, self._owned_device = None, False
        if handle:
            await asyncio.to_thread(lib().sid_mobileconfig_free, handle)
        if owned and device is not None:
            await asyncio.to_thread(device.close)

    async def __aenter__(self) -> "MobileConfigService":
        return await self.connect()

    async def __aexit__(self, *exc: Any) -> bool:
        await self.close()
        return False

    def _require(self) -> c_handle:
        if self._handle is None:
            raise errors.InvalidArgumentError(
                errors.SID_E_INVALID_ARG,
                "the mobile-config connection is not open; use it as an async context manager",
            )
        return self._handle

    # -- requests ----------------------------------------------------------
    def _request_blocking(self, request: dict) -> dict:
        handle = self._require()
        response = c_plist()
        with from_python(request) as node:
            code = lib().sid_mobileconfig_request(handle, node.node,
                                                  ctypes.byref(response))
            if code == errors.SID_E_ALREADY_EXISTS:
                if response.value:
                    plist_library().plist_free(response)
                raise CloudConfigurationAlreadyPresentError(errors.last_error())
            if code != errors.SID_E_SUCCESS:
                if response.value:
                    plist_library().plist_free(response)
                errors.check(code)
        if not response.value:
            raise errors.SimpleIDeviceError(
                errors.SID_E_PROTOCOL,
                "the device answered without a mobile-config reply",
            )
        return to_python(response)

    async def request(self, request: dict) -> dict:
        """Sends an arbitrary MCInstall request dictionary."""
        await self.connect()
        return await asyncio.to_thread(self._request_blocking, dict(request))

    # -- cloud configuration ----------------------------------------------
    def _get_cloud_configuration_blocking(self) -> dict | None:
        handle = self._require()
        configuration = c_plist()
        code = lib().sid_mobileconfig_get_cloud_configuration(
            handle, ctypes.byref(configuration))
        if code == errors.SID_E_SUCCESS and not configuration.value:
            return None
        errors.check(code)
        return to_python(configuration)

    def _set_cloud_configuration_blocking(self, configuration: dict) -> None:
        handle = self._require()
        with from_python(dict(configuration)) as node:
            code = lib().sid_mobileconfig_set_cloud_configuration(
                handle, node.node)
        if code == errors.SID_E_ALREADY_EXISTS:
            raise CloudConfigurationAlreadyPresentError(errors.last_error())
        errors.check(code)

    async def get_cloud_configuration(self) -> dict | None:
        """The device's ``CloudConfiguration``, or None when it has none."""
        await self.connect()
        return await asyncio.to_thread(self._get_cloud_configuration_blocking)

    async def set_cloud_configuration(self, cloud_configuration: dict) -> None:
        """Writes the device's ``CloudConfiguration`` dictionary."""
        await self.connect()
        await asyncio.to_thread(self._set_cloud_configuration_blocking,
                                cloud_configuration)


__all__ = ["MobileConfigService"]
