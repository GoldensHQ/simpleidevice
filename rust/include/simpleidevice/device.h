/**
 * @file simpleidevice/device.h
 * @brief Device discovery, pairing and lockdown values.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_DEVICE_H
#define SIMPLEIDEVICE_DEVICE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/tunnel.h>

/** A snapshot of the devices currently known to usbmuxd. */
typedef struct sid_device_list sid_device_list_t;

/** A connected device with a lazily opened lockdownd session. */
typedef struct sid_device sid_device_t;

/**
 * Takes a snapshot of the connected devices (USB and network).
 *
 * The list owns its strings; it stays valid until sid_device_list_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_device_list_new(sid_device_list_t **list);

/** Frees a device list. NULL is ignored. */
SIMPLEIDEVICE_API void sid_device_list_free(sid_device_list_t *list);

/** Number of devices in the snapshot. */
SIMPLEIDEVICE_API size_t sid_device_list_count(const sid_device_list_t *list);

/**
 * Reads one entry of the snapshot.
 *
 * @param udid       set to a list-owned UDID (valid until the list is freed)
 * @param connection set to how the device is reachable (may be NULL)
 */
SIMPLEIDEVICE_API sid_error_t sid_device_list_get(const sid_device_list_t *list,
                                                  size_t index,
                                                  const char **udid,
                                                  sid_connection_t *connection);

/** Index of @p udid in the snapshot, or (size_t)-1 when it is absent. */
SIMPLEIDEVICE_API size_t sid_device_list_find(const sid_device_list_t *list,
                                              const char *udid);

/**
 * Opens a device.
 *
 * @param udid       device UDID, or NULL for the first device found
 * @param connection preferred transport; SID_CONNECTION_ANY tries USB first
 *
 * The lockdownd session is opened on first use, so discovery-only callers pay
 * nothing.  This does not pair the device.
 */
SIMPLEIDEVICE_API sid_error_t sid_device_new(sid_device_t **device,
                                             const char *udid,
                                             sid_connection_t connection);

/**
 * Opens a device through a RemotePairing tunnel (iOS 17+).
 *
 * Performs the RemoteXPC/RSD handshake over @p tunnel. The tunnel is consumed
 * whether this call succeeds or fails.
 */
SIMPLEIDEVICE_API sid_error_t sid_device_new_rsd(sid_tunnel_t *tunnel,
                                                 sid_device_t **device);

/**
 * Opens a network device using the classic lockdownd protocol over TCP.
 *
 * @param host       device IP or host name
 * @param port       lockdownd port (usually 62078)
 * @param pair_record classic lockdownd pair record used for the TLS handshake
 */
SIMPLEIDEVICE_API sid_error_t sid_device_new_tcp(const char *host,
                                                 uint16_t port,
                                                 const sid_pair_record_t *pair_record,
                                                 sid_device_t **device);

/** Frees a device. NULL is ignored. */
SIMPLEIDEVICE_API void sid_device_free(sid_device_t *device);

/** UDID of the device (owned by the handle). */
SIMPLEIDEVICE_API const char *sid_device_udid(const sid_device_t *device);

/** Transport the handle is using. */
SIMPLEIDEVICE_API sid_connection_t sid_device_connection(const sid_device_t *device);

/**
 * Reads a lockdown value.
 *
 * @param domain lockdown domain, or NULL for the global domain
 * @param key    key name, or NULL to read the whole domain
 * @param value  set to a new plist node; free with plist_free()
 *
 * This is the direct equivalent of pymobiledevice3's
 * ``LockdownClient.get_value(domain, key)``.
 */
SIMPLEIDEVICE_API sid_error_t sid_device_get_value(sid_device_t *device,
                                                   const char *domain,
                                                   const char *key,
                                                   plist_t *value);

/** Writes a lockdown value (plist node is copied by the callee). */
SIMPLEIDEVICE_API sid_error_t sid_device_set_value(sid_device_t *device,
                                                   const char *domain,
                                                   const char *key,
                                                   plist_t value);

/** Removes a lockdown value. */
SIMPLEIDEVICE_API sid_error_t sid_device_remove_value(sid_device_t *device,
                                                      const char *domain,
                                                      const char *key);

/**
 * Reads the full device information dictionary.
 *
 * Equivalent to sid_device_get_value(device, NULL, NULL, &info).
 */
SIMPLEIDEVICE_API sid_error_t sid_device_get_info(sid_device_t *device, plist_t *info);

/** Reads the lockdownd "Type" (e.g. "iPhone"). Caller frees with sid_free(). */
SIMPLEIDEVICE_API sid_error_t sid_device_query_type(sid_device_t *device, char **type);

/**
 * Starts a lockdown service and returns its port.
 *
 * Most callers should use the typed service APIs (sid_afc_new(),
 * sid_instproxy_new(), ...) instead.  This is the escape hatch for services
 * that have no wrapper yet.
 */
SIMPLEIDEVICE_API sid_error_t sid_device_start_service(sid_device_t *device,
                                                       const char *identifier,
                                                       uint16_t *port,
                                                       uint8_t *ssl_enabled);

/** Starts a lockdown service that needs the escrow bag (mobilebackup2). */
SIMPLEIDEVICE_API sid_error_t sid_device_start_service_with_escrow_bag(sid_device_t *device,
                                                                       const char *identifier,
                                                                       uint16_t *port,
                                                                       uint8_t *ssl_enabled);

/** Sends the pairing request; the device shows its Trust dialog. */
SIMPLEIDEVICE_API sid_error_t sid_device_pair(sid_device_t *device);

/** Re-validates an existing pairing. */
SIMPLEIDEVICE_API sid_error_t sid_device_validate_pair(sid_device_t *device);

/** Removes this host's pairing record from the device. */
SIMPLEIDEVICE_API sid_error_t sid_device_unpair(sid_device_t *device);

/** Sets @p paired to 1 when this host is trusted by the device. */
SIMPLEIDEVICE_API sid_error_t sid_device_is_paired(sid_device_t *device, int *paired);

/** Starts a lockdown session (needed by some services). */
SIMPLEIDEVICE_API sid_error_t sid_device_start_session(sid_device_t *device,
                                                       const char *host_id,
                                                       char **session_id,
                                                       int *ssl_enabled);

/** Stops a lockdown session started with sid_device_start_session(). */
SIMPLEIDEVICE_API sid_error_t sid_device_stop_session(sid_device_t *device,
                                                      const char *session_id);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_DEVICE_H */
