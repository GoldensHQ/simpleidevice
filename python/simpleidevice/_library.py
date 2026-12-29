"""Loading ``simpleidevice`` and libplist.

The C API is exported from the same dylib/DLL as libimobiledevice, so a
consumer only needs one library on the search path.  Resolution order:

1. ``SIMPLEIDEVICE_LIBRARY`` - explicit path (used by the frozen app).
2. ``<package>/../lib`` - a vendored copy next to the Python package.
3. The dynamic loader's normal search (``ctypes.util.find_library``).

libplist is loaded for plist <-> Python conversion; it is a normal dependency
of libimobiledevice, so the same directory is checked first.
"""

from __future__ import annotations

import ctypes
import ctypes.util
import os
import sys
from pathlib import Path

LIBRARY_ENV = "SIMPLEIDEVICE_LIBRARY"
PLIST_ENV = "SIMPLEIDEVICE_PLIST_LIBRARY"
CA_BUNDLE_ENV = "SIMPLEIDEVICE_CA_BUNDLE"


def _configure_ca_bundle() -> None:
    """Point libcurl at the wheel's bundled CA roots when none is configured.

    System libcurl builds bake in build-machine paths (MSYS2's UCRT64 prefix,
    a manylinux container's /etc/pki, ...), so a wheel shipped on another
    machine cannot rely on them.  The package carries a Mozilla CA bundle at
    ``etc/ssl/certs/ca-bundle.crt``; libimobiledevice's HTTP client reads the
    path from this variable and passes it to CURLOPT_CAINFO.
    """
    if os.environ.get(CA_BUNDLE_ENV) or os.environ.get("CURL_CA_BUNDLE"):
        return
    here = Path(__file__).resolve().parent
    candidates = [
        here / "etc" / "ssl" / "certs" / "ca-bundle.crt",
        here.parent / "etc" / "ssl" / "certs" / "ca-bundle.crt",
    ]
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        root = Path(meipass)
        candidates += [
            root / "simpleidevice" / "etc" / "ssl" / "certs" / "ca-bundle.crt",
            root / "etc" / "ssl" / "certs" / "ca-bundle.crt",
        ]
    for candidate in candidates:
        if candidate.is_file():
            os.environ[CA_BUNDLE_ENV] = str(candidate)
            return


_configure_ca_bundle()


def _extension() -> str:
    if sys.platform == "win32":
        return ".dll"
    if sys.platform == "darwin":
        return ".dylib"
    return ".so"


def _platform_names(stem: str) -> list[str]:
    ext = _extension()
    if sys.platform == "win32":
        return [f"{stem}{ext}", f"lib{stem}{ext}"]
    if sys.platform == "darwin":
        return [f"lib{stem}{ext}", f"lib{stem}.1{ext}", f"lib{stem}.1.0{ext}"]
    return [f"lib{stem}{ext}", f"lib{stem}.so.1"]


def _search_dirs() -> list[Path]:
    here = Path(__file__).resolve().parent
    dirs = [here / "_lib", here.parent / "lib", here.parent.parent / "lib"]

    # Running straight out of a source checkout (the normal developer flow):
    # ``<repo>/python/simpleidevice`` -> ``<repo>/build/src/.libs``.  Building
    # in-tree must not require an install or an environment variable.
    repo = here.parent.parent
    dirs += [
        repo / "src" / ".libs",
        repo / "src",
        repo / "build" / "src" / ".libs",
        repo / "build" / "src",
        repo / "build" / "include",
    ]

    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        dirs.append(Path(meipass) / "idevice")
        dirs.append(Path(meipass))

    # Dependencies (libplist, libusbmuxd, ...) live where the package manager
    # put them.  These are only fallbacks: every candidate is symbol-probed,
    # so an unrelated stock libimobiledevice can never win over this build.
    if sys.platform == "darwin":
        dirs += [Path("/opt/local/lib"), Path("/opt/homebrew/lib"),
                 Path("/usr/local/lib")]
    elif sys.platform.startswith("linux"):
        dirs += [Path("/usr/lib/x86_64-linux-gnu"), Path("/usr/lib/aarch64-linux-gnu"),
                 Path("/usr/lib64"), Path("/usr/lib")]
    return [d for d in dirs if d.is_dir()]


def _candidates(stem: str, env_name: str) -> list[str]:
    explicit = os.environ.get(env_name)
    if explicit:
        return [explicit]
    found: list[str] = []
    for directory in _search_dirs():
        found.extend(str(directory / name) for name in _platform_names(stem))
    # Let the loader resolve a system installation as the last resort.
    discovered = ctypes.util.find_library(stem)
    if discovered:
        found.append(discovered)
    found.extend(_platform_names(stem))
    return found


def _load(stem: str, env_name: str, what: str, probe: str) -> ctypes.CDLL:
    """Loads the first candidate that actually carries the expected symbol.

    The search path can hold a stock libimobiledevice (Homebrew, MacPorts,
    distro packages) that has no ``sid_*`` API.  Accepting it would silently
    degrade to "attribute not found" deep inside a call, so every candidate is
    probed and a stock build is reported by name instead.
    """
    # On Windows, dependent DLLs (libplist, libusbmuxd, ...) must be
    # discoverable when a bundled copy is loaded from ``_lib``.
    if sys.platform == "win32":
        for directory in _search_dirs():
            try:
                os.add_dll_directory(str(directory))
            except (AttributeError, OSError):
                pass
    errors: list[str] = []
    for candidate in _candidates(stem, env_name):
        try:
            library = ctypes.CDLL(candidate)
        except OSError as exc:
            errors.append(f"{candidate}: {exc}")
            continue
        if not hasattr(library, probe):
            errors.append(
                f"{candidate}: loaded but has no {probe} "
                f"(not a simpleidevice build)")
            continue
        return library
    detail = "\n  ".join(errors) if errors else "no candidate paths"
    raise OSError(f"could not load {what};\n  {detail}")


_library: ctypes.CDLL | None = None
_plist: ctypes.CDLL | None = None


def library() -> ctypes.CDLL:
    """The simpleidevice ``sid_*`` library, loaded once."""
    global _library
    if _library is None:
        _library = _load("simpleidevice-1.0", LIBRARY_ENV, "simpleidevice",
                     "sid_version")
    return _library


def plist_library() -> ctypes.CDLL:
    """libplist, used for Python <-> plist conversion."""
    global _plist
    if _plist is None:
        _plist = _load("plist-2.0", PLIST_ENV, "libplist", "plist_to_bin")
    return _plist


def library_path() -> str:
    """Path of the loaded library (for diagnostics)."""
    return str(library()._name)
