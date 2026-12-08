"""Device model identifier -> user-facing name mapping.

Source: The Apple Wiki / community device identifier lists.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Iterable, Iterator, Optional


class IrecvDevice:
    """One device model entry: internal identifier + user-facing name."""

    def __init__(self, *args, **kwargs):
        # Accept both legacy (product_type, display_name) and new
        # (internal_name, user_facing_name) keyword/positional forms.
        internal = kwargs.pop("internal_name", None)
        user_facing = kwargs.pop("user_facing_name", None)
        if internal is None:
            internal = kwargs.pop("InternalName", None)
        if user_facing is None:
            user_facing = kwargs.pop("UserFacingName", None)
        product_type = kwargs.pop("product_type", None)
        display_name = kwargs.pop("display_name", None)
        name = kwargs.pop("name", None)
        model = kwargs.pop("model", None)
        identifier = kwargs.pop("identifier", None)
        # positional handling
        positional = list(args)
        if internal is None and product_type is None and identifier is None and positional:
            internal = positional.pop(0)
        if user_facing is None and display_name is None and name is None and model is None and positional:
            user_facing = positional.pop(0)
        if internal is None:
            internal = product_type or identifier or model
        if user_facing is None:
            user_facing = display_name or name
        self.product_type = internal
        self.display_name = user_facing
        # optional extra fields
        self.hardware_model = kwargs.pop("hardware_model", None)
        self.board_id = kwargs.pop("board_id", None)
        self.chip_id = kwargs.pop("chip_id", None)
        if kwargs:
            # ignore unknown extras
            pass

    @property
    def internal_name(self) -> Optional[str]:
        return self.product_type

    @property
    def user_facing_name(self) -> Optional[str]:
        return self.display_name

    # PascalCase aliases matching the requested column names.
    @property
    def InternalName(self) -> Optional[str]:
        return self.product_type

    @property
    def UserFacingName(self) -> Optional[str]:
        return self.display_name

    def __repr__(self) -> str:
        return f"IrecvDevice(product_type={self.product_type!r}, display_name={self.display_name!r})"

    def __eq__(self, other):
        if not isinstance(other, IrecvDevice):
            return NotImplemented
        return (self.product_type, self.display_name) == (other.product_type, other.display_name)

    def __hash__(self):
        return hash((self.product_type, self.display_name))


# Alias matching the requested column names.
DeviceModel = IrecvDevice


IRECV_DEVICES: list[IrecvDevice] = [
    IrecvDevice("i386", "iPhone Simulator"),
    IrecvDevice("x86_64", "iPhone Simulator"),
    IrecvDevice("arm64", "iPhone Simulator"),
    IrecvDevice("iPhone1,1", "iPhone"),
    IrecvDevice("iPhone1,2", "iPhone 3G"),
    IrecvDevice("iPhone2,1", "iPhone 3GS"),
    IrecvDevice("iPhone3,1", "iPhone 4"),
    IrecvDevice("iPhone3,2", "iPhone 4 GSM Rev A"),
    IrecvDevice("iPhone3,3", "iPhone 4 CDMA"),
    IrecvDevice("iPhone4,1", "iPhone 4S"),
    IrecvDevice("iPhone5,1", "iPhone 5 (GSM)"),
    IrecvDevice("iPhone5,2", "iPhone 5 (GSM+CDMA)"),
    IrecvDevice("iPhone5,3", "iPhone 5C (GSM)"),
    IrecvDevice("iPhone5,4", "iPhone 5C (Global)"),
    IrecvDevice("iPhone6,1", "iPhone 5S (GSM)"),
    IrecvDevice("iPhone6,2", "iPhone 5S (Global)"),
    IrecvDevice("iPhone7,1", "iPhone 6 Plus"),
    IrecvDevice("iPhone7,2", "iPhone 6"),
    IrecvDevice("iPhone8,1", "iPhone 6s"),
    IrecvDevice("iPhone8,2", "iPhone 6s Plus"),
    IrecvDevice("iPhone8,4", "iPhone SE (GSM)"),
    IrecvDevice("iPhone9,1", "iPhone 7"),
    IrecvDevice("iPhone9,2", "iPhone 7 Plus"),
    IrecvDevice("iPhone9,3", "iPhone 7"),
    IrecvDevice("iPhone9,4", "iPhone 7 Plus"),
    IrecvDevice("iPhone10,1", "iPhone 8"),
    IrecvDevice("iPhone10,2", "iPhone 8 Plus"),
    IrecvDevice("iPhone10,3", "iPhone X Global"),
    IrecvDevice("iPhone10,4", "iPhone 8"),
    IrecvDevice("iPhone10,5", "iPhone 8 Plus"),
    IrecvDevice("iPhone10,6", "iPhone X GSM"),
    IrecvDevice("iPhone11,2", "iPhone XS"),
    IrecvDevice("iPhone11,4", "iPhone XS Max"),
    IrecvDevice("iPhone11,6", "iPhone XS Max Global"),
    IrecvDevice("iPhone11,8", "iPhone XR"),
    IrecvDevice("iPhone12,1", "iPhone 11"),
    IrecvDevice("iPhone12,3", "iPhone 11 Pro"),
    IrecvDevice("iPhone12,5", "iPhone 11 Pro Max"),
    IrecvDevice("iPhone12,8", "iPhone SE 2nd Gen"),
    IrecvDevice("iPhone13,1", "iPhone 12 Mini"),
    IrecvDevice("iPhone13,2", "iPhone 12"),
    IrecvDevice("iPhone13,3", "iPhone 12 Pro"),
    IrecvDevice("iPhone13,4", "iPhone 12 Pro Max"),
    IrecvDevice("iPhone14,2", "iPhone 13 Pro"),
    IrecvDevice("iPhone14,3", "iPhone 13 Pro Max"),
    IrecvDevice("iPhone14,4", "iPhone 13 Mini"),
    IrecvDevice("iPhone14,5", "iPhone 13"),
    IrecvDevice("iPhone14,6", "iPhone SE 3rd Gen"),
    IrecvDevice("iPhone14,7", "iPhone 14"),
    IrecvDevice("iPhone14,8", "iPhone 14 Plus"),
    IrecvDevice("iPhone15,2", "iPhone 14 Pro"),
    IrecvDevice("iPhone15,3", "iPhone 14 Pro Max"),
    IrecvDevice("iPhone15,4", "iPhone 15"),
    IrecvDevice("iPhone15,5", "iPhone 15 Plus"),
    IrecvDevice("iPhone16,1", "iPhone 15 Pro"),
    IrecvDevice("iPhone16,2", "iPhone 15 Pro Max"),
    IrecvDevice("iPhone17,1", "iPhone 16 Pro"),
    IrecvDevice("iPhone17,2", "iPhone 16 Pro Max"),
    IrecvDevice("iPhone17,3", "iPhone 16"),
    IrecvDevice("iPhone17,4", "iPhone 16 Plus"),
    IrecvDevice("iPhone17,5", "iPhone 16e"),
    IrecvDevice("iPhone18,1", "iPhone 17 Pro"),
    IrecvDevice("iPhone18,2", "iPhone 17 Pro Max"),
    IrecvDevice("iPhone18,3", "iPhone 17"),
    IrecvDevice("iPhone18,4", "iPhone Air"),
    IrecvDevice("iPhone18,5", "iPhone 17e"),
    IrecvDevice("iPod1,1", "1st Gen iPod"),
    IrecvDevice("iPod2,1", "2nd Gen iPod"),
    IrecvDevice("iPod3,1", "3rd Gen iPod"),
    IrecvDevice("iPod4,1", "4th Gen iPod"),
    IrecvDevice("iPod5,1", "5th Gen iPod"),
    IrecvDevice("iPod7,1", "6th Gen iPod"),
    IrecvDevice("iPod9,1", "7th Gen iPod"),
    IrecvDevice("iPad1,1", "iPad"),
    IrecvDevice("iPad1,2", "iPad 3G"),
    IrecvDevice("iPad2,1", "2nd Gen iPad"),
    IrecvDevice("iPad2,2", "2nd Gen iPad GSM"),
    IrecvDevice("iPad2,3", "2nd Gen iPad CDMA"),
    IrecvDevice("iPad2,4", "2nd Gen iPad New Revision"),
    IrecvDevice("iPad3,1", "3rd Gen iPad"),
    IrecvDevice("iPad3,2", "3rd Gen iPad CDMA"),
    IrecvDevice("iPad3,3", "3rd Gen iPad GSM"),
    IrecvDevice("iPad2,5", "iPad mini"),
    IrecvDevice("iPad2,6", "iPad mini GSM+LTE"),
    IrecvDevice("iPad2,7", "iPad mini CDMA+LTE"),
    IrecvDevice("iPad3,4", "4th Gen iPad"),
    IrecvDevice("iPad3,5", "4th Gen iPad GSM+LTE"),
    IrecvDevice("iPad3,6", "4th Gen iPad CDMA+LTE"),
    IrecvDevice("iPad4,1", "iPad Air (WiFi)"),
    IrecvDevice("iPad4,2", "iPad Air (GSM+CDMA)"),
    IrecvDevice("iPad4,3", "1st Gen iPad Air (China)"),
    IrecvDevice("iPad4,4", "iPad mini Retina (WiFi)"),
    IrecvDevice("iPad4,5", "iPad mini Retina (GSM+CDMA)"),
    IrecvDevice("iPad4,6", "iPad mini Retina (China)"),
    IrecvDevice("iPad4,7", "iPad mini 3 (WiFi)"),
    IrecvDevice("iPad4,8", "iPad mini 3 (GSM+CDMA)"),
    IrecvDevice("iPad4,9", "iPad Mini 3 (China)"),
    IrecvDevice("iPad5,1", "iPad mini 4 (WiFi)"),
    IrecvDevice("iPad5,2", "iPad mini 4 (WiFi+Cellular)"),
    IrecvDevice("iPad5,3", "iPad Air 2 (WiFi)"),
    IrecvDevice("iPad5,4", "iPad Air 2 (Cellular)"),
    IrecvDevice("iPad6,3", "iPad Pro (9.7 inch, WiFi)"),
    IrecvDevice("iPad6,4", "iPad Pro (9.7 inch, WiFi+LTE)"),
    IrecvDevice("iPad6,7", "iPad Pro (12.9 inch, WiFi)"),
    IrecvDevice("iPad6,8", "iPad Pro (12.9 inch, WiFi+LTE)"),
    IrecvDevice("iPad6,11", "iPad (2017)"),
    IrecvDevice("iPad6,12", "iPad (2017)"),
    IrecvDevice("iPad7,1", "iPad Pro 2nd Gen (WiFi)"),
    IrecvDevice("iPad7,2", "iPad Pro 2nd Gen (WiFi+Cellular)"),
    IrecvDevice("iPad7,3", "iPad Pro 10.5-inch 2nd Gen (WiFi)"),
    IrecvDevice("iPad7,4", "iPad Pro 10.5-inch 2nd Gen (WiFi+Cellular)"),
    IrecvDevice("iPad7,5", "iPad 6th Gen (WiFi)"),
    IrecvDevice("iPad7,6", "iPad 6th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad7,11", "iPad 7th Gen 10.2-inch (WiFi)"),
    IrecvDevice("iPad7,12", "iPad 7th Gen 10.2-inch (WiFi+Cellular)"),
    IrecvDevice("iPad8,1", "iPad Pro 11 inch 3rd Gen (WiFi)"),
    IrecvDevice("iPad8,2", "iPad Pro 11 inch 3rd Gen (1TB, WiFi)"),
    IrecvDevice("iPad8,3", "iPad Pro 11 inch 3rd Gen (WiFi+Cellular)"),
    IrecvDevice("iPad8,4", "iPad Pro 11 inch 3rd Gen (1TB, WiFi+Cellular)"),
    IrecvDevice("iPad8,5", "iPad Pro 12.9 inch 3rd Gen (WiFi)"),
    IrecvDevice("iPad8,6", "iPad Pro 12.9 inch 3rd Gen (1TB, WiFi)"),
    IrecvDevice("iPad8,7", "iPad Pro 12.9 inch 3rd Gen (WiFi+Cellular)"),
    IrecvDevice("iPad8,8", "iPad Pro 12.9 inch 3rd Gen (1TB, WiFi+Cellular)"),
    IrecvDevice("iPad8,9", "iPad Pro 11 inch 4th Gen (WiFi)"),
    IrecvDevice("iPad8,10", "iPad Pro 11 inch 4th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad8,11", "iPad Pro 12.9 inch 4th Gen (WiFi)"),
    IrecvDevice("iPad8,12", "iPad Pro 12.9 inch 4th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad11,1", "iPad mini 5th Gen (WiFi)"),
    IrecvDevice("iPad11,2", "iPad mini 5th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad11,3", "iPad Air 3rd Gen (WiFi)"),
    IrecvDevice("iPad11,4", "iPad Air 3rd Gen (WiFi+Cellular)"),
    IrecvDevice("iPad11,6", "iPad 8th Gen (WiFi)"),
    IrecvDevice("iPad11,7", "iPad 8th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad12,1", "iPad 9th Gen (WiFi)"),
    IrecvDevice("iPad12,2", "iPad 9th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad14,1", "iPad mini 6th Gen (WiFi)"),
    IrecvDevice("iPad14,2", "iPad mini 6th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad13,1", "iPad Air 4th Gen (WiFi)"),
    IrecvDevice("iPad13,2", "iPad Air 4th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad13,4", "iPad Pro 11 inch 5th Gen"),
    IrecvDevice("iPad13,5", "iPad Pro 11 inch 5th Gen"),
    IrecvDevice("iPad13,6", "iPad Pro 11 inch 5th Gen"),
    IrecvDevice("iPad13,7", "iPad Pro 11 inch 5th Gen"),
    IrecvDevice("iPad13,8", "iPad Pro 12.9 inch 5th Gen"),
    IrecvDevice("iPad13,9", "iPad Pro 12.9 inch 5th Gen"),
    IrecvDevice("iPad13,10", "iPad Pro 12.9 inch 5th Gen"),
    IrecvDevice("iPad13,11", "iPad Pro 12.9 inch 5th Gen"),
    IrecvDevice("iPad13,16", "iPad Air 5th Gen (WiFi)"),
    IrecvDevice("iPad13,17", "iPad Air 5th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad13,18", "iPad 10th Gen (WiFi)"),
    IrecvDevice("iPad13,19", "iPad 10th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad14,3", "iPad Pro 11 inch 4th Gen (WiFi)"),
    IrecvDevice("iPad14,4", "iPad Pro 11 inch 4th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad14,5", "iPad Pro 12.9 inch 6th Gen (WiFi)"),
    IrecvDevice("iPad14,6", "iPad Pro 12.9 inch 6th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad14,8", "iPad Air 11 inch 6th Gen (WiFi)"),
    IrecvDevice("iPad14,9", "iPad Air 11 inch 6th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad14,10", "iPad Air 13 inch 6th Gen (WiFi)"),
    IrecvDevice("iPad14,11", "iPad Air 13 inch 6th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad15,3", "iPad Air 11-inch 7th Gen (WiFi)"),
    IrecvDevice("iPad15,4", "iPad Air 11-inch 7th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad15,5", "iPad Air 13-inch 7th Gen (WiFi)"),
    IrecvDevice("iPad15,6", "iPad Air 13-inch 7th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad15,7", "iPad 11th Gen (WiFi)"),
    IrecvDevice("iPad15,8", "iPad 11th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad16,1", "iPad mini 7th Gen (WiFi)"),
    IrecvDevice("iPad16,2", "iPad mini 7th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad16,3", "iPad Pro 11 inch 5th Gen (WiFi)"),
    IrecvDevice("iPad16,4", "iPad Pro 11 inch 5th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad16,5", "iPad Pro 12.9 inch 7th Gen (WiFi)"),
    IrecvDevice("iPad16,6", "iPad Pro 12.9 inch 7th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad16,8", "iPad Air 11-inch 8th Gen (WiFi)"),
    IrecvDevice("iPad16,9", "iPad Air 11-inch 8th Gen (WiFi+Cellular)"),
    IrecvDevice("iPad16,10", "iPad Air 13-inch 8th Gen (WiFi)"),
    IrecvDevice("iPad16,11", "iPad Air 13-inch 8th Gen (WiFi+Cellular)"),
    IrecvDevice("Watch1,1", "Apple Watch 38mm case"),
    IrecvDevice("Watch1,2", "Apple Watch 42mm case"),
    IrecvDevice("Watch2,6", "Apple Watch Series 1 38mm case"),
    IrecvDevice("Watch2,7", "Apple Watch Series 1 42mm case"),
    IrecvDevice("Watch2,3", "Apple Watch Series 2 38mm case"),
    IrecvDevice("Watch2,4", "Apple Watch Series 2 42mm case"),
    IrecvDevice("Watch3,1", "Apple Watch Series 3 38mm case (GPS+Cellular)"),
    IrecvDevice("Watch3,2", "Apple Watch Series 3 42mm case (GPS+Cellular)"),
    IrecvDevice("Watch3,3", "Apple Watch Series 3 38mm case (GPS)"),
    IrecvDevice("Watch3,4", "Apple Watch Series 3 42mm case (GPS)"),
    IrecvDevice("Watch4,1", "Apple Watch Series 4 40mm case (GPS)"),
    IrecvDevice("Watch4,2", "Apple Watch Series 4 44mm case (GPS)"),
    IrecvDevice("Watch4,3", "Apple Watch Series 4 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch4,4", "Apple Watch Series 4 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch5,1", "Apple Watch Series 5 40mm case (GPS)"),
    IrecvDevice("Watch5,2", "Apple Watch Series 5 44mm case (GPS)"),
    IrecvDevice("Watch5,3", "Apple Watch Series 5 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch5,4", "Apple Watch Series 5 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch5,9", "Apple Watch SE 40mm case (GPS)"),
    IrecvDevice("Watch5,10", "Apple Watch SE 44mm case (GPS)"),
    IrecvDevice("Watch5,11", "Apple Watch SE 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch5,12", "Apple Watch SE 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,1", "Apple Watch Series 6 40mm case (GPS)"),
    IrecvDevice("Watch6,2", "Apple Watch Series 6 44mm case (GPS)"),
    IrecvDevice("Watch6,3", "Apple Watch Series 6 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,4", "Apple Watch Series 6 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,6", "Apple Watch Series 7 41mm case (GPS)"),
    IrecvDevice("Watch6,7", "Apple Watch Series 7 45mm case (GPS)"),
    IrecvDevice("Watch6,8", "Apple Watch Series 7 41mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,9", "Apple Watch Series 7 45mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,10", "Apple Watch SE 40mm case (GPS)"),
    IrecvDevice("Watch6,11", "Apple Watch SE 44mm case (GPS)"),
    IrecvDevice("Watch6,12", "Apple Watch SE 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,13", "Apple Watch SE 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,14", "Apple Watch Series 8 41mm case (GPS)"),
    IrecvDevice("Watch6,15", "Apple Watch Series 8 45mm case (GPS)"),
    IrecvDevice("Watch6,16", "Apple Watch Series 8 41mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,17", "Apple Watch Series 8 45mm case (GPS+Cellular)"),
    IrecvDevice("Watch6,18", "Apple Watch Ultra"),
    IrecvDevice("Watch7,1", "Apple Watch Series 9 41mm case (GPS)"),
    IrecvDevice("Watch7,2", "Apple Watch Series 9 45mm case (GPS)"),
    IrecvDevice("Watch7,3", "Apple Watch Series 9 41mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,4", "Apple Watch Series 9 45mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,5", "Apple Watch Ultra 2"),
    IrecvDevice("Watch7,8", "Apple Watch Series 10 42mm case (GPS)"),
    IrecvDevice("Watch7,9", "Apple Watch Series 10 46mm case (GPS)"),
    IrecvDevice("Watch7,10", "Apple Watch Series 10 42mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,11", "Apple Watch Series 10 46mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,12", "Apple Watch Ultra 3 49mm case"),
    IrecvDevice("Watch7,13", "Apple Watch SE 3 40mm case"),
    IrecvDevice("Watch7,14", "Apple Watch SE 3 44mm case"),
    IrecvDevice("Watch7,15", "Apple Watch SE 3 40mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,16", "Apple Watch SE 3 44mm case (GPS+Cellular)"),
    IrecvDevice("Watch7,17", "Apple Watch Series 11 42mm case"),
    IrecvDevice("Watch7,18", "Apple Watch Series 11 46mm case"),
    IrecvDevice("Watch7,19", "Apple Watch Series 11 42mm case (GPS+Celllular)"),
    IrecvDevice("Watch7,20", "Apple Watch Series 11 46mm case (GPS+Celllular)"),
]


def get_device_by_model(model, devices=None):
    entries = list(IRECV_DEVICES if devices is None else devices)
    if not model:
        return None
    return next((item for item in entries if item.product_type == model or item.internal_name == model), None)


# Convenience mapping: InternalName -> UserFacingName
DEVICE_MODELS: dict[str, str] = {d.product_type: d.display_name for d in IRECV_DEVICES}
INTERNAL_TO_USER_FACING: dict[str, str] = DEVICE_MODELS
DEVICE_MODEL_NAMES: dict[str, str] = DEVICE_MODELS
MODELS: dict[str, str] = DEVICE_MODELS
INTERNAL_NAMES: list[str] = [d.product_type for d in IRECV_DEVICES]
USER_FACING_NAMES: list[str] = [d.display_name for d in IRECV_DEVICES]


def get_user_facing_name(internal_name, default=None):
    if default is None:
        default = internal_name
    return DEVICE_MODELS.get(internal_name, default)

def get_internal_name(user_facing_name, default=None):
    for k, v in DEVICE_MODELS.items():
        if v == user_facing_name:
            return k
    return default if default is not None else user_facing_name

def get_device_name(internal_name, default=None):
    return get_user_facing_name(internal_name, default)

def get_model_name(internal_name, default=None):
    return get_user_facing_name(internal_name, default)


__all__ = [
    "IRECV_DEVICES",
    "IrecvDevice",
    "DeviceModel",
    "get_device_by_model",
    "DEVICE_MODELS",
    "INTERNAL_TO_USER_FACING",
    "DEVICE_MODEL_NAMES",
    "MODELS",
    "INTERNAL_NAMES",
    "USER_FACING_NAMES",
    "get_user_facing_name",
    "get_internal_name",
    "get_device_name",
    "get_model_name",
    "DEVICE_NAMES",
    "DEVICE_NAME_BY_IDENTIFIER",
    "DEVICE_NAME_BY_MODEL",
    "IDENTIFIER_TO_NAME",
    "MODEL_TO_NAME",
    "NAME_BY_IDENTIFIER",
    "NAME_BY_MODEL",
    "DEVICE_MAPPING",
    "MODEL_MAPPING",
    "APPLE_DEVICE_MODELS",
    "DEVICE_LIST",
    "ALL_DEVICES",
    "DEVICE_MODEL_TABLE",
    "DEVICE_TABLE",
    "MODELS_TABLE",
    "TABLE",
]


# Additional aliases for compatibility with various naming conventions.
DEVICE_NAMES = DEVICE_MODELS
DEVICE_NAME_BY_IDENTIFIER = DEVICE_MODELS
DEVICE_NAME_BY_MODEL = DEVICE_MODELS
IDENTIFIER_TO_NAME = DEVICE_MODELS
MODEL_TO_NAME = DEVICE_MODELS
NAME_BY_IDENTIFIER = DEVICE_MODELS
NAME_BY_MODEL = DEVICE_MODELS
DEVICE_MAPPING = DEVICE_MODELS
MODEL_MAPPING = DEVICE_MODELS
APPLE_DEVICE_MODELS = DEVICE_MODELS
DEVICE_LIST = IRECV_DEVICES
ALL_DEVICES = IRECV_DEVICES

# Table form: list of records with the requested column names.
DEVICE_MODEL_TABLE = [{"InternalName": d.product_type, "UserFacingName": d.display_name} for d in IRECV_DEVICES]
DEVICE_TABLE = DEVICE_MODEL_TABLE
MODELS_TABLE = DEVICE_MODEL_TABLE
TABLE = DEVICE_MODEL_TABLE

# Additional table shapes for compatibility.
DEVICE_MODELS_TUPLES = [(d.product_type, d.display_name) for d in IRECV_DEVICES]
DEVICE_MODELS_PAIRS = DEVICE_MODELS_TUPLES
DEVICE_MODELS_ENTRIES = DEVICE_MODELS_TUPLES
