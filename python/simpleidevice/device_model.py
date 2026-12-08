"""Device model identifier -> user-facing name mapping."""

from .irecv_devices import *
from . import irecv_devices as _m

DEVICE_MODELS = _m.DEVICE_MODELS
MODELS = _m.MODELS
INTERNAL_TO_USER_FACING = _m.INTERNAL_TO_USER_FACING
