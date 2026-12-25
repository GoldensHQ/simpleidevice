"""Bundle the built simpleidevice C library into the Python package.

Run after building (and installing) libimobiledevice with a prefix, e.g.:

    SIMPLEIDEVICE_PREFIX=/usr/local python bundle_lib.py

The script copies libimobiledevice (and libplist) shared libraries into
``simpleidevice/_lib`` so that the resulting wheel is self-contained.
"""
import os
import shutil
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

names = ("imobiledevice", "plist")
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
print(f"bundled {copied} libraries into {DEST}")
