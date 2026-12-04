"""Apple configuration-authority helpers (keybag creation).

The native ``sid_*`` library has no keybag writer, so this stays unsupported.
It is only reached by the skip-setup certificate path, which is already
disabled because the mobile-config service is unavailable.
"""

from __future__ import annotations


def create_keybag_file(path, organization_name: str = "") -> None:
    """Creates a (supervised) keybag at ``path``."""
    raise NotImplementedError(
        "simpleidevice: keybag creation is not implemented natively "
        "(the skip-setup certificate flow is unavailable)"
    )


__all__ = ["create_keybag_file"]
