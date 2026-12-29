"""Bundle the built simpleidevice C library into the Python package.

Run after building (and installing) libimobiledevice with a prefix, e.g.:

    SIMPLEIDEVICE_PREFIX=/usr/local python bundle_lib.py

The script copies libimobiledevice (and libplist) shared libraries into
``simpleidevice/_lib`` so that the resulting wheel is self-contained.  On
Windows the DLLs import the MSYS2/UCRT64 runtime and third-party libraries
(OpenSSL, curl, libusbmuxd, ...) by name, so the full transitive dependency
closure is copied next to them as well; those DLLs are not part of Windows
itself and cannot be resolved from a clean user machine.
"""
from __future__ import annotations

import os
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
PKG = ROOT / "simpleidevice"
DEST = PKG / "_lib"

prefix = Path(os.environ.get("SIMPLEIDEVICE_PREFIX", "/usr/local"))
if sys.platform == "win32":
    libdir = prefix / "bin"
    exts = (".dll",)
elif sys.platform == "darwin":
    libdir = prefix / "lib"
    exts = (".dylib",)
else:
    libdir = prefix / "lib"
    exts = (".so", ".so.1", ".so.1.0")

names = ("simpleidevice", "plist")
DEST.mkdir(parents=True, exist_ok=True)
copied = 0
for libname in names:
    for candidate in libdir.iterdir():
        if not candidate.is_file():
            continue
        if libname not in candidate.name:
            continue
        if not candidate.name.endswith(exts):
            continue
        # also match versioned names like libimobiledevice-1.0.so.0
        shutil.copy2(candidate, DEST / candidate.name)
        copied += 1


def _pe_imports(path: Path) -> list[str]:
    """Return the DLL names imported by a PE32/PE32+ image."""
    data = path.read_bytes()
    if data[:2] != b"MZ":
        raise ValueError(f"{path}: not a PE image")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        raise ValueError(f"{path}: missing PE signature")
    coff = pe_offset + 4
    machine, section_count = struct.unpack_from("<HH", data, coff)
    if machine not in (0x8664, 0x14C):
        raise ValueError(f"{path}: unsupported PE machine {machine:#x}")
    optional_size = struct.unpack_from("<H", data, coff + 16)[0]
    optional = coff + 20
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic == 0x20B:  # PE32+
        data_dir = optional + 112
    elif magic == 0x10B:  # PE32
        data_dir = optional + 96
    else:
        raise ValueError(f"{path}: unsupported optional header {magic:#x}")
    import_rva, import_size = struct.unpack_from("<II", data, data_dir + 8)
    if not import_rva or not import_size:
        return []

    sections = []
    section_table = optional + optional_size
    for index in range(section_count):
        offset = section_table + index * 40
        virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from(
            "<IIII", data, offset + 8)
        sections.append((virtual_address, max(virtual_size, raw_size), raw_offset))

    def rva_to_offset(rva: int) -> int:
        for virtual_address, span, raw_offset in sections:
            if virtual_address <= rva < virtual_address + span:
                return raw_offset + (rva - virtual_address)
        raise ValueError(f"{path}: RVA {rva:#x} is not mapped by a section")

    imports: list[str] = []
    descriptor = rva_to_offset(import_rva)
    while True:
        original_first_thunk, timestamp, forwarder, name_rva, first_thunk = \
            struct.unpack_from("<IIIII", data, descriptor)
        if not (original_first_thunk or timestamp or forwarder or name_rva or first_thunk):
            break
        name_offset = rva_to_offset(name_rva)
        end = data.index(b"\0", name_offset)
        imports.append(data[name_offset:end].decode("ascii", errors="replace"))
        descriptor += 20
    return imports


_SYSTEM_DLL_PREFIXES = (
    "api-ms-win-",
    "ext-ms-win-",
)
_SYSTEM_DLLS = {
    "advapi32.dll", "bcrypt.dll", "cabinet.dll", "cfgmgr32.dll", "comctl32.dll",
    "comdlg32.dll", "crypt32.dll", "dnsapi.dll", "gdi32.dll", "iphlpapi.dll",
    "kernel32.dll", "kernelbase.dll", "mswsock.dll", "ncrypt.dll", "netapi32.dll",
    "normaliz.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll", "powrprof.dll",
    "propsys.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll", "setupapi.dll",
    "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll", "userenv.dll",
    "uuid.dll", "version.dll", "winhttp.dll", "winmm.dll", "wldap32.dll",
    "ws2_32.dll",
}


def _is_system_dll(name: str) -> bool:
    lowered = name.casefold()
    return lowered in _SYSTEM_DLLS or lowered.startswith(_SYSTEM_DLL_PREFIXES)


def _bundle_windows_dependencies(initial: list[str]) -> int:
    """Copy every non-system DLL transitively imported by ``initial``."""
    available = {entry.name.casefold(): entry for entry in libdir.iterdir()
                 if entry.is_file() and entry.suffix.casefold() == ".dll"}
    pending = list(initial)
    seen = {Path(name).name.casefold() for name in initial}
    added = 0
    missing: list[tuple[str, str]] = []
    while pending:
        current = pending.pop()
        if not current.exists():
            candidate = available.get(current.name.casefold())
            if candidate is not None:
                shutil.copy2(candidate, DEST / candidate.name)
                current = DEST / candidate.name
                added += 1
            else:
                continue
        for imported in _pe_imports(current):
            key = imported.casefold()
            if key in seen:
                continue
            seen.add(key)
            candidate = available.get(key)
            if candidate is None:
                if not _is_system_dll(imported):
                    missing.append((current.name, imported))
                continue
            target = DEST / candidate.name
            if target.exists():
                pending.append(target)
                continue
            shutil.copy2(candidate, target)
            added += 1
            pending.append(target)
    if missing:
        details = ", ".join(f"{dll} (from {owner})" for owner, dll in missing)
        raise SystemExit(f"missing Windows DLL dependencies in {libdir}: {details}")
    return added


if sys.platform == "win32":
    roots = [DEST / entry.name for entry in libdir.iterdir()
             if entry.is_file() and entry.name.endswith(exts)
             and any(name in entry.name for name in names)]
    copied += _bundle_windows_dependencies(roots)
print(f"bundled {copied} libraries into {DEST}")
