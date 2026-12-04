"""Python object <-> ``plist_t`` conversion through libplist.

The C API hands out plist nodes for dictionaries (device info, app lists).
Converting through the binary plist format keeps the wrapper independent of
libplist's per-type getters and supports every node kind, including UID and
date values that plain dict walking would lose.
"""

from __future__ import annotations

import ctypes
import plistlib
from typing import Any

from ._api import c_plist, c_uint32, lib
from ._library import plist_library


class PlistOwner:
    """Keeps a ``plist_t`` alive for the duration of a C call."""

    def __init__(self, node: c_plist | None = None):
        if node is None:
            self._node = c_plist()
            self._owned = False
        else:
            # ``from_python`` already holds a c_void_p instance; wrapping it
            # again (``c_void_p(c_void_p(...))``) is a TypeError on modern
            # Python. Accept both a raw address and an existing pointer.
            self._node = node if isinstance(node, ctypes.c_void_p) else c_plist(node)
            self._owned = True

    @property
    def node(self) -> c_plist:
        return self._node

    def detach(self) -> c_plist:
        """Returns the node without freeing it on close."""
        self._owned = False
        return self._node

    def close(self) -> None:
        if self._node and self._owned:
            plist_library().plist_free(self._node)
        self._node = c_plist()
        self._owned = False

    def __enter__(self) -> "PlistOwner":
        return self

    def __exit__(self, *exc: Any) -> None:
        self.close()


def to_python(node: c_plist) -> Any:
    """Converts and frees a library-owned plist node."""
    if not node:
        raise ValueError("plist node is NULL")

    pl = plist_library()
    buffer = ctypes.c_void_p()
    length = c_uint32()
    result = pl.plist_to_bin(node, ctypes.byref(buffer), ctypes.byref(length))
    try:
        if result != 0 or not buffer.value:
            raise ValueError(f"plist serialisation failed ({result})")
        raw = ctypes.string_at(buffer, length.value)
    finally:
        pl.plist_free(node)
        if buffer.value:
            pl.plist_mem_free(buffer)

    return plistlib.loads(raw)


def from_python(value: Any) -> PlistOwner:
    """Builds a plist node from a Python object (kept alive by the owner)."""
    raw = plistlib.dumps(value, fmt=plistlib.FMT_BINARY)
    pl = plist_library()
    node = c_plist()
    result = pl.plist_from_bin(raw, len(raw), ctypes.byref(node))
    if result != 0 or not node.value:
        raise ValueError(f"could not build a plist from {type(value).__name__}")
    return PlistOwner(node)


def free(node: c_plist) -> None:
    if node:
        plist_library().plist_free(node)


def string_array(values: list[str]) -> Any:
    """Builds a NULL-terminated ``const char *[]`` for C calls."""
    array = (ctypes.c_char_p * (len(values) + 1))()
    for index, value in enumerate(values):
        array[index] = value.encode("utf-8")
    array[len(values)] = None
    return array


def free_string_list(entries: Any) -> None:
    if entries:
        lib().sid_free_string_list(entries)


__all__ = [
    "PlistOwner",
    "c_plist",
    "free",
    "free_string_list",
    "from_python",
    "string_array",
    "to_python",
]
