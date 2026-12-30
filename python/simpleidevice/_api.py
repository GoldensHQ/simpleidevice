"""ctypes prototypes for the ``sid_*`` C API.

Kept in one place so argument handling can never drift between service
classes.  All pointers are opaque handles (``c_void_p``); plist nodes too.
"""

from __future__ import annotations

import ctypes

from ._library import library, plist_library

# --- primitive C types -----------------------------------------------------
c_int = ctypes.c_int
c_error = ctypes.c_int
c_connection = ctypes.c_int
c_handle = ctypes.c_void_p
c_plist = ctypes.c_void_p
c_size = ctypes.c_size_t


class AnisetteServer(ctypes.Structure):
    """Mirror of ``sid_anisette_server_t``."""

    _fields_ = [
        ("name", ctypes.c_char_p),
        ("address", ctypes.c_char_p),
        ("kind", ctypes.c_int),
    ]


class TwoFactorRequest(ctypes.Structure):
    """Mirror of ``sid_two_factor_request_t``."""

    _fields_ = [
        ("kind", ctypes.c_int),
        ("details", c_plist),
    ]


#: (request, answer, answer_len, user) -> sid_error_t
TWO_FACTOR_CB = ctypes.CFUNCTYPE(
    c_error, ctypes.POINTER(TwoFactorRequest), ctypes.c_char_p, c_size,
    ctypes.c_void_p,
)
c_uint8 = ctypes.c_uint8
c_uint16 = ctypes.c_uint16
c_uint32 = ctypes.c_uint32
c_uint64 = ctypes.c_uint64

#: (level, message, user) -> None
LOG_CB = ctypes.CFUNCTYPE(None, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p)
#: (done, total, user) -> None
PROGRESS_CB = ctypes.CFUNCTYPE(None, ctypes.c_uint64, ctypes.c_uint64, ctypes.c_void_p)
#: (text, user) -> None
TEXT_CB = ctypes.CFUNCTYPE(None, ctypes.c_char_p, ctypes.c_void_p)
#: (notification, user) -> None
NOTIFICATION_CB = ctypes.CFUNCTYPE(None, ctypes.c_char_p, ctypes.c_void_p)
#: (file_name, device_name, user) -> int (non-zero keeps the payload)
BACKUP_FILTER_CB = ctypes.CFUNCTYPE(
    ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p
)

#: (event, detail, user) -> None
BACKUP2_EVENT_CB = ctypes.CFUNCTYPE(
    None, ctypes.c_int, ctypes.c_char_p, ctypes.c_void_p
)


class RpPeerDevice(ctypes.Structure):
    """Mirror of ``sid_rp_peer_device_t`` from pairing.h."""

    _fields_ = [
        ("name", ctypes.c_char_p),
        ("model", ctypes.c_char_p),
        ("udid", ctypes.c_char_p),
        ("account_id", ctypes.c_char_p),
        ("alt_irk", c_uint8 * 16),
    ]


#: () -> char * (malloc'd, or NULL to cancel); caller passes a user pointer
RP_PIN_REQUEST_CB = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)
#: (pin, user) -> None
PAIRABLE_HOST_PIN_CB = ctypes.CFUNCTYPE(None, ctypes.c_char_p, ctypes.c_void_p)
#: (service_identifier, port, txt_keys, txt_values, txt_count, user) -> None
PAIRABLE_HOST_READY_CB = ctypes.CFUNCTYPE(
    None,
    ctypes.c_char_p,
    c_uint16,
    ctypes.POINTER(ctypes.c_char_p),
    ctypes.POINTER(ctypes.c_char_p),
    c_size,
    ctypes.c_void_p,
)


class PairableHostOptions(ctypes.Structure):
    """Mirror of ``sid_pairable_host_options_t`` from pairing.h."""

    _fields_ = [
        ("name", ctypes.c_char_p),
        ("model", ctypes.c_char_p),
        ("bind_address", ctypes.c_char_p),
        ("port", c_uint16),
        ("pairing_path", ctypes.c_char_p),
        ("host_alt_irk", ctypes.c_void_p),
        ("ready_callback", PAIRABLE_HOST_READY_CB),
        ("pin_callback", PAIRABLE_HOST_PIN_CB),
        ("user", ctypes.c_void_p),
    ]


class AfcFileInfo(ctypes.Structure):
    _fields_ = [
        ("is_dir", ctypes.c_int),
        ("size", ctypes.c_uint64),
        ("mtime", ctypes.c_uint64),
        ("mode", ctypes.c_uint32),
    ]


class Backup2Options(ctypes.Structure):
    """Mirror of ``sid_backup2_options_t`` from backup2.h."""

    _fields_ = [
        ("command", ctypes.c_int),
        ("udid", ctypes.c_char_p),
        ("source_udid", ctypes.c_char_p),
        ("backup_directory", ctypes.c_char_p),
        ("password", ctypes.c_char_p),
        ("new_password", ctypes.c_char_p),
        ("connection", c_connection),
        ("device", c_handle),
        ("force_full", ctypes.c_int),
        ("restore_system_files", ctypes.c_int),
        ("no_reboot", ctypes.c_int),
        ("copy_backup", ctypes.c_int),
        ("restore_settings", ctypes.c_int),
        ("remove_items", ctypes.c_int),
        ("skip_apps", ctypes.c_int),
        ("verbose", ctypes.c_int),
        ("factory_info", c_plist),
        ("filter", BACKUP_FILTER_CB),
        ("filter_user", ctypes.c_void_p),
        ("progress", PROGRESS_CB),
        ("log", LOG_CB),
        ("user", ctypes.c_void_p),
        ("cancel", ctypes.POINTER(ctypes.c_int)),
        ("event", BACKUP2_EVENT_CB),
    ]


_bindings_ready = False


def bind() -> None:
    """Installs signatures once; every accessor below is then plain ctypes."""
    global _bindings_ready
    if _bindings_ready:
        return

    lib = library()
    pl = plist_library()

    # --- common -----------------------------------------------------------
    lib.sid_version.restype = ctypes.c_char_p
    lib.sid_version.argtypes = []
    lib.sid_strerror.restype = ctypes.c_char_p
    lib.sid_strerror.argtypes = [c_error]
    lib.sid_last_error.restype = ctypes.c_char_p
    lib.sid_last_error.argtypes = []
    lib.sid_clear_error.restype = None
    lib.sid_clear_error.argtypes = []
    lib.sid_free.restype = None
    lib.sid_free.argtypes = [ctypes.c_void_p]
    lib.sid_free_string_list.restype = None
    lib.sid_free_string_list.argtypes = [ctypes.POINTER(ctypes.c_char_p)]

    # --- configuration authority -----------------------------------------
    lib.sid_ca_create_keybag_file.restype = c_error
    lib.sid_ca_create_keybag_file.argtypes = [
        ctypes.c_char_p, ctypes.c_char_p,
        ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_size),
    ]

    # --- device -----------------------------------------------------------
    lib.sid_device_list_new.restype = c_error
    lib.sid_device_list_new.argtypes = [ctypes.POINTER(c_handle)]
    lib.sid_device_list_free.restype = None
    lib.sid_device_list_free.argtypes = [c_handle]
    lib.sid_device_list_count.restype = c_size
    lib.sid_device_list_count.argtypes = [c_handle]
    lib.sid_device_list_get.restype = c_error
    lib.sid_device_list_get.argtypes = [
        c_handle, c_size, ctypes.POINTER(ctypes.c_char_p),
        ctypes.POINTER(c_connection),
    ]
    lib.sid_device_list_find.restype = c_size
    lib.sid_device_list_find.argtypes = [c_handle, ctypes.c_char_p]

    lib.sid_device_new.restype = c_error
    lib.sid_device_new.argtypes = [
        ctypes.POINTER(c_handle), ctypes.c_char_p, c_connection,
    ]
    lib.sid_device_new_rsd.restype = c_error
    lib.sid_device_new_rsd.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_device_new_tcp.restype = c_error
    lib.sid_device_new_tcp.argtypes = [
        ctypes.c_char_p, c_uint16, c_handle, ctypes.POINTER(c_handle),
    ]
    lib.sid_device_free.restype = None
    lib.sid_device_free.argtypes = [c_handle]
    lib.sid_device_udid.restype = ctypes.c_char_p
    lib.sid_device_udid.argtypes = [c_handle]
    lib.sid_device_connection.restype = c_connection
    lib.sid_device_connection.argtypes = [c_handle]
    lib.sid_device_get_value.restype = c_error
    lib.sid_device_get_value.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_device_set_value.restype = c_error
    lib.sid_device_set_value.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, c_plist,
    ]
    lib.sid_device_remove_value.restype = c_error
    lib.sid_device_remove_value.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p,
    ]
    lib.sid_device_get_info.restype = c_error
    lib.sid_device_get_info.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_device_query_type.restype = c_error
    lib.sid_device_query_type.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_device_start_service.restype = c_error
    lib.sid_device_start_service.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_uint16),
        ctypes.POINTER(c_uint8),
    ]
    lib.sid_device_start_service_with_escrow_bag.restype = c_error
    lib.sid_device_start_service_with_escrow_bag.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_uint16),
        ctypes.POINTER(c_uint8),
    ]
    lib.sid_device_pair.restype = c_error
    lib.sid_device_pair.argtypes = [c_handle]
    lib.sid_device_validate_pair.restype = c_error
    lib.sid_device_validate_pair.argtypes = [c_handle]
    lib.sid_device_unpair.restype = c_error
    lib.sid_device_unpair.argtypes = [c_handle]
    lib.sid_device_is_paired.restype = c_error
    lib.sid_device_is_paired.argtypes = [c_handle, ctypes.POINTER(ctypes.c_int)]
    lib.sid_device_start_session.restype = c_error
    lib.sid_device_start_session.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p),
        ctypes.POINTER(ctypes.c_int),
    ]
    lib.sid_device_stop_session.restype = c_error
    lib.sid_device_stop_session.argtypes = [c_handle, ctypes.c_char_p]

    # --- AFC --------------------------------------------------------------
    lib.sid_afc_new.restype = c_error
    lib.sid_afc_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_afc_free.restype = None
    lib.sid_afc_free.argtypes = [c_handle]
    lib.sid_afc_listdir.restype = c_error
    lib.sid_afc_listdir.argtypes = [
        c_handle, ctypes.c_char_p,
        ctypes.POINTER(ctypes.POINTER(ctypes.c_char_p)),
    ]
    lib.sid_afc_read_file.restype = c_error
    lib.sid_afc_read_file.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(c_uint64),
    ]
    lib.sid_afc_write_file.restype = c_error
    lib.sid_afc_write_file.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_void_p, c_uint64,
    ]
    lib.sid_afc_read_to_file.restype = c_error
    lib.sid_afc_read_to_file.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p,
    ]
    lib.sid_afc_write_from_file.restype = c_error
    lib.sid_afc_write_from_file.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p,
    ]
    lib.sid_afc_stream_open.restype = c_error
    lib.sid_afc_stream_open.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_int, ctypes.POINTER(c_uint64),
    ]
    lib.sid_afc_stream_read.restype = c_error
    lib.sid_afc_stream_read.argtypes = [
        c_handle, c_uint64, ctypes.c_void_p, c_uint32,
        ctypes.POINTER(c_uint32),
    ]
    lib.sid_afc_stream_write.restype = c_error
    lib.sid_afc_stream_write.argtypes = [
        c_handle, c_uint64, ctypes.c_void_p, c_uint32,
        ctypes.POINTER(c_uint32),
    ]
    lib.sid_afc_stream_close.restype = c_error
    lib.sid_afc_stream_close.argtypes = [c_handle, c_uint64]
    lib.sid_afc_remove.restype = c_error
    lib.sid_afc_remove.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_afc_remove_recursive.restype = c_error
    lib.sid_afc_remove_recursive.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_afc_mkdir.restype = c_error
    lib.sid_afc_mkdir.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_afc_mkdir_p.restype = c_error
    lib.sid_afc_mkdir_p.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_afc_rename.restype = c_error
    lib.sid_afc_rename.argtypes = [c_handle, ctypes.c_char_p, ctypes.c_char_p]
    lib.sid_afc_stat.restype = c_error
    lib.sid_afc_stat.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(AfcFileInfo),
    ]
    lib.sid_afc_exists.restype = c_error
    lib.sid_afc_exists.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_int),
    ]
    lib.sid_afc_get_size.restype = c_error
    lib.sid_afc_get_size.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_uint64),
    ]
    lib.sid_afc_push.restype = c_error
    lib.sid_afc_push.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, PROGRESS_CB,
        ctypes.c_void_p,
    ]
    lib.sid_afc_pull.restype = c_error
    lib.sid_afc_pull.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, PROGRESS_CB,
        ctypes.c_void_p,
    ]

    # --- installation_proxy ----------------------------------------------
    lib.sid_instproxy_new.restype = c_error
    lib.sid_instproxy_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_instproxy_free.restype = None
    lib.sid_instproxy_free.argtypes = [c_handle]
    lib.sid_instproxy_list_apps.restype = c_error
    lib.sid_instproxy_list_apps.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_instproxy_lookup.restype = c_error
    lib.sid_instproxy_lookup.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(c_plist),
    ]
    lib.sid_instproxy_install.restype = c_error
    lib.sid_instproxy_install.argtypes = [
        c_handle, ctypes.c_char_p, LOG_CB, ctypes.c_void_p,
    ]
    lib.sid_instproxy_upgrade.restype = c_error
    lib.sid_instproxy_upgrade.argtypes = [
        c_handle, ctypes.c_char_p, LOG_CB, ctypes.c_void_p,
    ]
    lib.sid_instproxy_install_package.restype = c_error
    lib.sid_instproxy_install_package.argtypes = [
        c_handle, ctypes.c_char_p, LOG_CB, ctypes.c_void_p,
    ]
    lib.sid_instproxy_upgrade_package.restype = c_error
    lib.sid_instproxy_upgrade_package.argtypes = [
        c_handle, ctypes.c_char_p, LOG_CB, ctypes.c_void_p,
    ]
    lib.sid_instproxy_uninstall.restype = c_error
    lib.sid_instproxy_uninstall.argtypes = [
        c_handle, ctypes.c_char_p, LOG_CB, ctypes.c_void_p,
    ]
    lib.sid_instproxy_get_path.restype = c_error
    lib.sid_instproxy_get_path.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_instproxy_check_capabilities.restype = c_error
    lib.sid_instproxy_check_capabilities.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(c_plist),
    ]

    # --- house_arrest -----------------------------------------------------
    lib.sid_house_arrest_vend_container.restype = c_error
    lib.sid_house_arrest_vend_container.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_handle),
    ]
    lib.sid_house_arrest_vend_documents.restype = c_error
    lib.sid_house_arrest_vend_documents.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_handle),
    ]

    # --- diagnostics ------------------------------------------------------
    lib.sid_diagnostics_new.restype = c_error
    lib.sid_diagnostics_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_diagnostics_free.restype = None
    lib.sid_diagnostics_free.argtypes = [c_handle]
    lib.sid_diagnostics_request.restype = c_error
    lib.sid_diagnostics_request.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_diagnostics_battery.restype = c_error
    lib.sid_diagnostics_battery.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_diagnostics_mobilegestalt.restype = c_error
    lib.sid_diagnostics_mobilegestalt.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(c_plist),
    ]
    lib.sid_diagnostics_ioregistry_entry.restype = c_error
    lib.sid_diagnostics_ioregistry_entry.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_diagnostics_ioregistry_plane.restype = c_error
    lib.sid_diagnostics_ioregistry_plane.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_diagnostics_restart.restype = c_error
    lib.sid_diagnostics_restart.argtypes = [c_handle, ctypes.c_int]
    lib.sid_diagnostics_shutdown.restype = c_error
    lib.sid_diagnostics_shutdown.argtypes = [c_handle]
    lib.sid_diagnostics_sleep.restype = c_error
    lib.sid_diagnostics_sleep.argtypes = [c_handle]
    lib.sid_diagnostics_goodbye.restype = c_error
    lib.sid_diagnostics_goodbye.argtypes = [c_handle]

    # --- springboard ------------------------------------------------------
    lib.sid_springboard_new.restype = c_error
    lib.sid_springboard_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_springboard_free.restype = None
    lib.sid_springboard_free.argtypes = [c_handle]
    lib.sid_springboard_get_icon_state.restype = c_error
    lib.sid_springboard_get_icon_state.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_springboard_set_icon_state.restype = c_error
    lib.sid_springboard_set_icon_state.argtypes = [c_handle, c_plist]
    lib.sid_springboard_get_icon_png.restype = c_error
    lib.sid_springboard_get_icon_png.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(c_uint64),
    ]
    lib.sid_springboard_get_wallpaper_png.restype = c_error
    lib.sid_springboard_get_wallpaper_png.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_uint64),
    ]

    # --- screenshot -------------------------------------------------------
    lib.sid_screenshot_new.restype = c_error
    lib.sid_screenshot_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_screenshot_free.restype = None
    lib.sid_screenshot_free.argtypes = [c_handle]
    lib.sid_screenshot_take.restype = c_error
    lib.sid_screenshot_take.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_uint64),
    ]
    lib.sid_screenshot_save.restype = c_error
    lib.sid_screenshot_save.argtypes = [c_handle, ctypes.c_char_p]

    # --- syslog -----------------------------------------------------------
    lib.sid_syslog_new.restype = c_error
    lib.sid_syslog_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_syslog_free.restype = None
    lib.sid_syslog_free.argtypes = [c_handle]
    lib.sid_syslog_start.restype = c_error
    lib.sid_syslog_start.argtypes = [c_handle, TEXT_CB, ctypes.c_void_p]
    lib.sid_syslog_stop.restype = c_error
    lib.sid_syslog_stop.argtypes = [c_handle]
    lib.sid_syslog_receive.restype = c_error
    lib.sid_syslog_receive.argtypes = [
        c_handle, ctypes.c_char_p, c_uint32, ctypes.POINTER(c_uint32),
        ctypes.c_uint,
    ]

    # --- notification_proxy ----------------------------------------------
    lib.sid_notification_proxy_new.restype = c_error
    lib.sid_notification_proxy_new.argtypes = [
        c_handle, ctypes.POINTER(c_handle),
    ]
    lib.sid_notification_proxy_free.restype = None
    lib.sid_notification_proxy_free.argtypes = [c_handle]
    lib.sid_notification_proxy_observe.restype = c_error
    lib.sid_notification_proxy_observe.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_notification_proxy_observe_many.restype = c_error
    lib.sid_notification_proxy_observe_many.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_notification_proxy_set_callback.restype = c_error
    lib.sid_notification_proxy_set_callback.argtypes = [
        c_handle, NOTIFICATION_CB, ctypes.c_void_p,
    ]
    lib.sid_notification_proxy_post.restype = c_error
    lib.sid_notification_proxy_post.argtypes = [c_handle, ctypes.c_char_p]

    # --- mobileconfig -----------------------------------------------------
    lib.sid_mobileconfig_new.restype = c_error
    lib.sid_mobileconfig_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_mobileconfig_free.restype = None
    lib.sid_mobileconfig_free.argtypes = [c_handle]
    lib.sid_mobileconfig_request.restype = c_error
    lib.sid_mobileconfig_request.argtypes = [
        c_handle, c_plist, ctypes.POINTER(c_plist),
    ]
    lib.sid_mobileconfig_get_cloud_configuration.restype = c_error
    lib.sid_mobileconfig_get_cloud_configuration.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_mobileconfig_set_cloud_configuration.restype = c_error
    lib.sid_mobileconfig_set_cloud_configuration.argtypes = [c_handle, c_plist]

    # --- backup2 ----------------------------------------------------------
    lib.sid_backup2_run.restype = c_error
    lib.sid_backup2_run.argtypes = [ctypes.POINTER(Backup2Options)]
    lib.sid_backup2_read_info.restype = c_error
    lib.sid_backup2_read_info.argtypes = [
        ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_backup2_read_manifest.restype = c_error
    lib.sid_backup2_read_manifest.argtypes = [
        ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]

    # --- keyring (optional system backend) --------------------------------
    # These symbols are present in every build that compiles sid_keyring.cpp,
    # but an older/cached engine may lack them. Binding them conditionally keeps
    # ``lib()`` (and therefore the whole module) usable in that case; the
    # keyring helpers degrade to "not available" instead of crashing at import.
    if hasattr(lib, "sid_keyring_available"):
        lib.sid_keyring_available.restype = ctypes.c_int
        lib.sid_keyring_available.argtypes = []
        lib.sid_keyring_backend.restype = ctypes.c_char_p
        lib.sid_keyring_backend.argtypes = []
        lib.sid_keyring_set.restype = c_error
        lib.sid_keyring_set.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p]
        lib.sid_keyring_get.restype = c_error
        lib.sid_keyring_get.argtypes = [
            ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_handle),
        ]
        lib.sid_keyring_delete.restype = c_error
        lib.sid_keyring_delete.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        lib.sid_keyring_free_string.restype = None
        lib.sid_keyring_free_string.argtypes = [c_handle]

    # --- apple id / anisette ---------------------------------------------
    lib.sid_anisette_fetch_servers.restype = c_error
    lib.sid_anisette_fetch_servers.argtypes = [
        ctypes.POINTER(ctypes.POINTER(AnisetteServer)), ctypes.POINTER(c_size),
    ]
    lib.sid_anisette_servers_free.restype = None
    lib.sid_anisette_servers_free.argtypes = [ctypes.POINTER(AnisetteServer), c_size]

    lib.sid_anisette_new.restype = c_error
    lib.sid_anisette_new.argtypes = [ctypes.POINTER(c_handle)]
    lib.sid_anisette_free.restype = None
    lib.sid_anisette_free.argtypes = [c_handle]
    lib.sid_anisette_set_urls.restype = c_error
    lib.sid_anisette_set_urls.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), c_size,
    ]
    lib.sid_anisette_load_servers.restype = c_error
    lib.sid_anisette_load_servers.argtypes = [c_handle]
    lib.sid_anisette_set_state_path.restype = c_error
    lib.sid_anisette_set_state_path.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_anisette_get_client_info.restype = c_error
    lib.sid_anisette_get_client_info.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_anisette_get_headers.restype = c_error
    lib.sid_anisette_get_headers.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_anisette_get_cpd.restype = c_error
    lib.sid_anisette_get_cpd.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_anisette_resync.restype = c_error
    lib.sid_anisette_resync.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_anisette_free_string.restype = None
    lib.sid_anisette_free_string.argtypes = [ctypes.c_char_p]

    lib.sid_apple_id_new.restype = c_error
    lib.sid_apple_id_new.argtypes = [
        ctypes.POINTER(c_handle), ctypes.c_char_p, c_handle, TWO_FACTOR_CB,
        ctypes.c_void_p,
    ]
    lib.sid_apple_id_free.restype = None
    lib.sid_apple_id_free.argtypes = [c_handle]
    lib.sid_apple_id_login.restype = c_error
    lib.sid_apple_id_login.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_apple_id_get_app_token.restype = c_error
    lib.sid_apple_id_get_app_token.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_apple_id_get_spd.restype = c_error
    lib.sid_apple_id_get_spd.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_apple_id_free_string.restype = None
    lib.sid_apple_id_free_string.argtypes = [ctypes.c_char_p]

    # --- developer portal --------------------------------------------------
    lib.sid_developer_new.restype = c_error
    lib.sid_developer_new.argtypes = [
        ctypes.POINTER(c_handle), ctypes.c_char_p, ctypes.c_char_p, c_handle,
    ]
    lib.sid_developer_free.restype = None
    lib.sid_developer_free.argtypes = [c_handle]
    lib.sid_developer_new_from_apple_id.restype = c_error
    lib.sid_developer_new_from_apple_id.argtypes = [
        ctypes.POINTER(c_handle), c_handle,
    ]
    lib.sid_developer_list_teams.restype = c_error
    lib.sid_developer_list_teams.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_developer_register_device.restype = c_error
    lib.sid_developer_register_device.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,
        ctypes.c_char_p,
    ]
    lib.sid_developer_create_certificate.restype = c_error
    lib.sid_developer_create_certificate.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p,
        ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_developer_ensure_app_id.restype = c_error
    lib.sid_developer_ensure_app_id.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,
        ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_developer_download_profile.restype = c_error
    lib.sid_developer_download_profile.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p,
        ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_size),
    ]
    lib.sid_developer_free_string.restype = None
    lib.sid_developer_free_string.argtypes = [ctypes.c_char_p]

    # --- misagent ---------------------------------------------------------
    lib.sid_misagent_new.restype = c_error
    lib.sid_misagent_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_misagent_free.restype = None
    lib.sid_misagent_free.argtypes = [c_handle]
    lib.sid_misagent_install.restype = c_error
    lib.sid_misagent_install.argtypes = [c_handle, ctypes.c_void_p, c_size]
    lib.sid_misagent_remove.restype = c_error
    lib.sid_misagent_remove.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_misagent_copy_all.restype = c_error
    lib.sid_misagent_copy_all.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_misagent_copy.restype = c_error
    lib.sid_misagent_copy.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_misagent_status.restype = c_int
    lib.sid_misagent_status.argtypes = [c_handle]

    # --- restore ----------------------------------------------------------
    lib.sid_restore_new.restype = c_error
    lib.sid_restore_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_restore_free.restype = None
    lib.sid_restore_free.argtypes = [c_handle]
    lib.sid_restore_query_type.restype = c_error
    lib.sid_restore_query_type.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(c_uint64),
    ]
    lib.sid_restore_query_value.restype = c_error
    lib.sid_restore_query_value.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_restore_send.restype = c_error
    lib.sid_restore_send.argtypes = [c_handle, c_plist]
    lib.sid_restore_receive.restype = c_error
    lib.sid_restore_receive.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_restore_start_restore.restype = c_error
    lib.sid_restore_start_restore.argtypes = [c_handle, c_plist, c_uint64]
    lib.sid_restore_reboot.restype = c_error
    lib.sid_restore_reboot.argtypes = [c_handle]
    lib.sid_restore_goodbye.restype = c_error
    lib.sid_restore_goodbye.argtypes = [c_handle]

    # --- file_relay -------------------------------------------------------
    lib.sid_file_relay_new.restype = c_error
    lib.sid_file_relay_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_file_relay_free.restype = None
    lib.sid_file_relay_free.argtypes = [c_handle]
    lib.sid_file_relay_request_sources.restype = c_error
    lib.sid_file_relay_request_sources.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p),
        ctypes.POINTER(ctypes.c_void_p), ctypes.c_uint,
    ]

    # --- mobileactivation -------------------------------------------------
    lib.sid_mobileactivation_new.restype = c_error
    lib.sid_mobileactivation_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_mobileactivation_free.restype = None
    lib.sid_mobileactivation_free.argtypes = [c_handle]
    lib.sid_mobileactivation_get_activation_state.restype = c_error
    lib.sid_mobileactivation_get_activation_state.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_mobileactivation_create_activation_session_info.restype = c_error
    lib.sid_mobileactivation_create_activation_session_info.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_mobileactivation_create_activation_info.restype = c_error
    lib.sid_mobileactivation_create_activation_info.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_mobileactivation_activate.restype = c_error
    lib.sid_mobileactivation_activate.argtypes = [c_handle, c_plist]
    lib.sid_mobileactivation_deactivate.restype = c_error
    lib.sid_mobileactivation_deactivate.argtypes = [c_handle]

    # --- companion_proxy --------------------------------------------------
    lib.sid_companion_proxy_new.restype = c_error
    lib.sid_companion_proxy_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_companion_proxy_free.restype = None
    lib.sid_companion_proxy_free.argtypes = [c_handle]
    lib.sid_companion_proxy_get_device_registry.restype = c_error
    lib.sid_companion_proxy_get_device_registry.argtypes = [
        c_handle, ctypes.POINTER(c_plist),
    ]
    lib.sid_companion_proxy_get_value_from_registry.restype = c_error
    lib.sid_companion_proxy_get_value_from_registry.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]

    # --- preboard ---------------------------------------------------------
    lib.sid_preboard_new.restype = c_error
    lib.sid_preboard_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_preboard_free.restype = None
    lib.sid_preboard_free.argtypes = [c_handle]
    lib.sid_preboard_create_stashbag.restype = c_error
    lib.sid_preboard_create_stashbag.argtypes = [c_handle, c_plist]
    lib.sid_preboard_commit_stashbag.restype = c_error
    lib.sid_preboard_commit_stashbag.argtypes = [c_handle, c_plist]

    # --- reverse_proxy ----------------------------------------------------
    lib.sid_reverse_proxy_start.restype = c_error
    lib.sid_reverse_proxy_start.argtypes = [c_handle, ctypes.c_int]
    lib.sid_reverse_proxy_stop.restype = c_error
    lib.sid_reverse_proxy_stop.argtypes = []

    # --- mobile image mounter ---------------------------------------------
    lib.sid_mounter_new.restype = c_error
    lib.sid_mounter_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_mounter_free.restype = None
    lib.sid_mounter_free.argtypes = [c_handle]
    lib.sid_mounter_copy_devices.restype = c_error
    lib.sid_mounter_copy_devices.argtypes = [c_handle, ctypes.POINTER(c_plist)]
    lib.sid_mounter_lookup_image.restype = c_error
    lib.sid_mounter_lookup_image.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_mounter_is_image_mounted.restype = c_error
    lib.sid_mounter_is_image_mounted.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_int),
    ]
    lib.sid_mounter_upload_image.restype = c_error
    lib.sid_mounter_upload_image.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_void_p, c_size,
        ctypes.c_void_p, c_size, PROGRESS_CB, ctypes.c_void_p,
    ]
    lib.sid_mounter_mount_image.restype = c_error
    lib.sid_mounter_mount_image.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_void_p, c_size,
        ctypes.c_void_p, c_size, c_plist, c_plist, ctypes.POINTER(c_plist),
    ]
    lib.sid_mounter_mount_path.restype = c_error
    lib.sid_mounter_mount_path.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, c_size,
        c_plist, ctypes.POINTER(c_plist),
    ]
    lib.sid_mounter_unmount_image.restype = c_error
    lib.sid_mounter_unmount_image.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_mounter_hangup.restype = c_error
    lib.sid_mounter_hangup.argtypes = [c_handle]
    lib.sid_mounter_query_developer_mode.restype = c_error
    lib.sid_mounter_query_developer_mode.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_int),
    ]
    lib.sid_mounter_query_nonce.restype = c_error
    lib.sid_mounter_query_nonce.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(c_size),
    ]
    lib.sid_mounter_query_personalization_identifiers.restype = c_error
    lib.sid_mounter_query_personalization_identifiers.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_plist),
    ]
    lib.sid_mounter_query_personalization_manifest.restype = c_error
    lib.sid_mounter_query_personalization_manifest.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.c_void_p, c_size,
        ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_size),
    ]
    lib.sid_mounter_roll_personalization_nonce.restype = c_error
    lib.sid_mounter_roll_personalization_nonce.argtypes = [c_handle]
    lib.sid_mounter_roll_cryptex_nonce.restype = c_error
    lib.sid_mounter_roll_cryptex_nonce.argtypes = [c_handle]
    lib.sid_mounter_mount_personalized.restype = c_error
    lib.sid_mounter_mount_personalized.argtypes = [
        c_handle, ctypes.c_void_p, c_size, ctypes.c_void_p, c_size,
        ctypes.c_void_p, c_size, c_plist, c_uint64, PROGRESS_CB,
        ctypes.c_void_p,
    ]

    # --- pairing (classic + RemotePairing) --------------------------------
    lib.sid_pair_record_from_bytes.restype = c_error
    lib.sid_pair_record_from_bytes.argtypes = [
        ctypes.c_void_p, c_size, ctypes.POINTER(c_handle),
    ]
    lib.sid_pair_record_read.restype = c_error
    lib.sid_pair_record_read.argtypes = [ctypes.c_char_p, ctypes.POINTER(c_handle)]
    lib.sid_pair_record_to_bytes.restype = c_error
    lib.sid_pair_record_to_bytes.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_size),
    ]
    lib.sid_pair_record_write.restype = c_error
    lib.sid_pair_record_write.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_pair_record_free.restype = None
    lib.sid_pair_record_free.argtypes = [c_handle]
    lib.sid_pair_record_get_string.restype = c_error
    lib.sid_pair_record_get_string.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p),
    ]
    lib.sid_rp_pairing_from_bytes.restype = c_error
    lib.sid_rp_pairing_from_bytes.argtypes = [
        ctypes.c_void_p, c_size, ctypes.POINTER(c_handle),
    ]
    lib.sid_rp_pairing_read.restype = c_error
    lib.sid_rp_pairing_read.argtypes = [ctypes.c_char_p, ctypes.POINTER(c_handle)]
    lib.sid_rp_pairing_generate.restype = c_error
    lib.sid_rp_pairing_generate.argtypes = [
        ctypes.c_char_p, ctypes.POINTER(c_handle),
    ]
    lib.sid_rp_pairing_to_bytes.restype = c_error
    lib.sid_rp_pairing_to_bytes.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(c_size),
    ]
    lib.sid_rp_pairing_write.restype = c_error
    lib.sid_rp_pairing_write.argtypes = [c_handle, ctypes.c_char_p]
    lib.sid_rp_pairing_set_alt_irk.restype = c_error
    lib.sid_rp_pairing_set_alt_irk.argtypes = [
        c_handle, ctypes.c_void_p, c_size,
    ]
    lib.sid_rp_pairing_clear_alt_irk.restype = c_error
    lib.sid_rp_pairing_clear_alt_irk.argtypes = [c_handle]
    lib.sid_rp_pairing_identifier.restype = ctypes.c_char_p
    lib.sid_rp_pairing_identifier.argtypes = [c_handle]
    lib.sid_rp_pairing_free.restype = None
    lib.sid_rp_pairing_free.argtypes = [c_handle]
    lib.sid_rp_peer_device_free.restype = None
    lib.sid_rp_peer_device_free.argtypes = [c_handle]
    lib.sid_rp_pair_network.restype = c_error
    lib.sid_rp_pair_network.argtypes = [
        ctypes.c_char_p, c_uint16, ctypes.c_char_p, c_handle,
        RP_PIN_REQUEST_CB, ctypes.c_void_p, c_int, ctypes.POINTER(c_handle),
    ]
    # Conditional like sid_keyring_*: an older wheel without the lockdown
    # RemotePairing entry point must not break every other binding.
    if hasattr(lib, "sid_rp_pair_lockdown"):
        lib.sid_rp_pair_lockdown.restype = c_error
        lib.sid_rp_pair_lockdown.argtypes = [
            c_handle, ctypes.c_char_p, c_handle, c_int, ctypes.POINTER(c_handle),
        ]
    lib.sid_pairable_host_accept.restype = c_error
    lib.sid_pairable_host_accept.argtypes = [
        ctypes.c_char_p, ctypes.c_char_p, c_uint16, PAIRABLE_HOST_PIN_CB,
        ctypes.c_void_p, ctypes.POINTER(c_uint16), ctypes.c_void_p,
        ctypes.POINTER(c_handle), ctypes.POINTER(c_handle),
    ]
    lib.sid_pairable_host_accept_with_options.restype = c_error
    lib.sid_pairable_host_accept_with_options.argtypes = [
        ctypes.POINTER(PairableHostOptions), ctypes.POINTER(c_uint16),
        ctypes.c_void_p, ctypes.POINTER(c_handle), ctypes.POINTER(c_handle),
    ]
    lib.sid_rp_auth_tag.restype = c_error
    lib.sid_rp_auth_tag.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p,
    ]

    # --- tunnel ------------------------------------------------------------
    lib.sid_tunnel_create_rppairing.restype = c_error
    lib.sid_tunnel_create_rppairing.argtypes = [
        ctypes.c_char_p, c_uint16, c_handle, c_int, ctypes.POINTER(c_handle),
    ]
    lib.sid_tunnel_rsd_port.restype = c_uint16
    lib.sid_tunnel_rsd_port.argtypes = [c_handle]
    lib.sid_tunnel_free.restype = None
    lib.sid_tunnel_free.argtypes = [c_handle]

    # --- heartbeat --------------------------------------------------------
    lib.sid_heartbeat_new.restype = c_error
    lib.sid_heartbeat_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_heartbeat_free.restype = None
    lib.sid_heartbeat_free.argtypes = [c_handle]
    lib.sid_heartbeat_send.restype = c_error
    lib.sid_heartbeat_send.argtypes = [c_handle, c_plist]
    lib.sid_heartbeat_receive.restype = c_error
    lib.sid_heartbeat_receive.argtypes = [
        c_handle, c_uint32, ctypes.POINTER(c_plist),
    ]
    lib.sid_heartbeat_get_marco.restype = c_error
    lib.sid_heartbeat_get_marco.argtypes = [
        c_handle, c_uint32, ctypes.POINTER(c_uint64),
    ]
    lib.sid_heartbeat_send_polo.restype = c_error
    lib.sid_heartbeat_send_polo.argtypes = [c_handle]
    lib.sid_heartbeat_perform.restype = c_error
    lib.sid_heartbeat_perform.argtypes = [
        c_handle, c_uint32, ctypes.POINTER(c_uint64),
    ]

    # --- debugserver ------------------------------------------------------
    lib.sid_debugserver_new.restype = c_error
    lib.sid_debugserver_new.argtypes = [c_handle, ctypes.POINTER(c_handle)]
    lib.sid_debugserver_new_service.restype = c_error
    lib.sid_debugserver_new_service.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(c_handle),
    ]
    lib.sid_debugserver_free.restype = None
    lib.sid_debugserver_free.argtypes = [c_handle]
    lib.sid_debugserver_send_command.restype = c_error
    lib.sid_debugserver_send_command.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p), c_size,
        ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_debugserver_set_argv.restype = c_error
    lib.sid_debugserver_set_argv.argtypes = [
        c_handle, ctypes.POINTER(ctypes.c_char_p), c_size,
        ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_debugserver_set_environment.restype = c_error
    lib.sid_debugserver_set_environment.argtypes = [
        c_handle, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p),
    ]
    lib.sid_debugserver_set_ack_mode.restype = c_error
    lib.sid_debugserver_set_ack_mode.argtypes = [c_handle, c_int]

    # --- plist ------------------------------------------------------------
    pl.plist_free.restype = None
    pl.plist_free.argtypes = [c_plist]
    pl.plist_to_bin.restype = ctypes.c_int
    pl.plist_to_bin.argtypes = [
        c_plist, ctypes.POINTER(ctypes.c_void_p),
        ctypes.POINTER(c_uint32),
    ]
    pl.plist_from_bin.restype = ctypes.c_int
    pl.plist_from_bin.argtypes = [
        ctypes.c_char_p, c_uint32, ctypes.POINTER(c_plist),
    ]
    pl.plist_mem_free.restype = None
    pl.plist_mem_free.argtypes = [ctypes.c_void_p]

    _bindings_ready = True


def lib():
    bind()
    return library()
