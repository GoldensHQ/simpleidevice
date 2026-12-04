"""AFC file access, shaped like pymobiledevice3's ``AfcService``.

Re-exported from :mod:`simpleidevice.services.afc` so both import paths used
by pymobiledevice3-shaped callers resolve to one implementation.
"""

from .services.afc import AfcFileInfo, AfcService

__all__ = ["AfcFileInfo", "AfcService"]
