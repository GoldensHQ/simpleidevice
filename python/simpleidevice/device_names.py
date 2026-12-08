"""Device model identifier -> user-facing name mapping."""

from .irecv_devices import *
from . import irecv_devices as _m

for _k, _v in vars(_m).items():
    if not _k.startswith("__"):
        globals()[_k] = _v
