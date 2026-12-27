/**
 * @file simpleidevice/pairing.h
 * @brief Classic and RemotePairing pairing files.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_PAIRING_H
#define SIMPLEIDEVICE_PAIRING_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>

/* Forward declaration (device.h cannot be included here: it pulls in
 * tunnel.h, which itself includes this header). */
typedef struct sid_device sid_device_t;

/** A classic lockdownd pair record (the plist stored by usbmuxd/iTunes). */
typedef struct sid_pair_record sid_pair_record_t;

/** A RemotePairing pairing file (Ed25519 key + host identifier). */
typedef struct sid_rp_pairing sid_rp_pairing_t;

/** Device identity returned by a RemotePairing pairing exchange. */
typedef struct sid_rp_peer_device {
	char *name;        /**< device name */
	char *model;       /**< device model, e.g. "iPhone14,4" */
	char *udid;        /**< remote pairing UDID */
	char *account_id;  /**< device account identifier */
	uint8_t alt_irk[16]; /**< 16-byte mDNS identity key */
} sid_rp_peer_device_t;

/** Parses a lockdownd pair record from plist bytes (XML or binary). */
SIMPLEIDEVICE_API sid_error_t sid_pair_record_from_bytes(const void *data,
                                                         size_t size,
                                                         sid_pair_record_t **record);

/** Reads a lockdownd pair record from a file. */
SIMPLEIDEVICE_API sid_error_t sid_pair_record_read(const char *path,
                                                   sid_pair_record_t **record);

/** Serialises a pair record to plist bytes (caller frees with sid_free()). */
SIMPLEIDEVICE_API sid_error_t sid_pair_record_to_bytes(const sid_pair_record_t *record,
                                                       void **data,
                                                       size_t *size);

/** Writes a pair record to a file. */
SIMPLEIDEVICE_API sid_error_t sid_pair_record_write(const sid_pair_record_t *record,
                                                    const char *path);

/** Frees a pair record. NULL is ignored. */
SIMPLEIDEVICE_API void sid_pair_record_free(sid_pair_record_t *record);

/** Reads a UDID or other string key from a pair record (caller frees). */
SIMPLEIDEVICE_API sid_error_t sid_pair_record_get_string(const sid_pair_record_t *record,
                                                         const char *key,
                                                         char **value);

/** Parses a RemotePairing pairing file from plist bytes. */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_from_bytes(const void *data,
                                                        size_t size,
                                                        sid_rp_pairing_t **pairing);

/** Reads a RemotePairing pairing file from disk. */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_read(const char *path,
                                                  sid_rp_pairing_t **pairing);

/**
 * Generates a new RemotePairing pairing file for a host name.
 *
 * The identifier is the UUIDv3 (DNS namespace) of @p hostname, matching the
 * Rust idevice and pymobiledevice3 generators.
 */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_generate(const char *hostname,
                                                      sid_rp_pairing_t **pairing);

/** Serialises a RemotePairing pairing file to XML plist bytes. */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_to_bytes(const sid_rp_pairing_t *pairing,
                                                      void **data,
                                                      size_t *size);

/** Writes a RemotePairing pairing file to disk. */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_write(const sid_rp_pairing_t *pairing,
                                                   const char *path);

/** Sets the 16-byte alt_irk returned by a wireless pairing exchange. */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_set_alt_irk(sid_rp_pairing_t *pairing,
                                                         const void *alt_irk,
                                                         size_t size);

/** Clears any stored alt_irk (for example before a fresh pairing exchange). */
SIMPLEIDEVICE_API sid_error_t sid_rp_pairing_clear_alt_irk(sid_rp_pairing_t *pairing);

/** Returns the pairing identifier (owned by the handle). */
SIMPLEIDEVICE_API const char *sid_rp_pairing_identifier(const sid_rp_pairing_t *pairing);

/** Frees a RemotePairing pairing file. NULL is ignored. */
SIMPLEIDEVICE_API void sid_rp_pairing_free(sid_rp_pairing_t *pairing);

/** Frees a peer device record. NULL is ignored. */
SIMPLEIDEVICE_API void sid_rp_peer_device_free(sid_rp_peer_device_t *peer);

/** Returns the pin the user must type, or NULL to cancel. Caller frees. */
typedef char *(*sid_rp_pin_request_cb_t)(void *user);

/**
 * Pairs with a device that listens for host-initiated RemotePairing.
 *
 * Performs pair-verify; when the device does not know @p pairing yet, runs the
 * SRP pair-setup (M1-M6), recreates the pairing keys, stores the device altIRK
 * in @p pairing and returns the device identity in @p peer (optional). The
 * caller should persist @p pairing with sid_rp_pairing_write().
 */
SIMPLEIDEVICE_API sid_error_t sid_rp_pair_network(const char *host,
                                                  uint16_t port,
                                                  const char *host_name,
                                                  sid_rp_pairing_t *pairing,
                                                  sid_rp_pin_request_cb_t pin_callback,
                                                  void *user,
                                                  int timeout_ms,
                                                  sid_rp_peer_device_t **peer);

/**
 * Pairs with a device over its lockdown RemotePairing control channel.
 *
 * Starts the `com.apple.dt.remotepairingdeviced.lockdown` lockdown service
 * on @p device and speaks the same RPPairing protocol as
 * sid_rp_pair_network() over that already-trusted connection: pair-verify,
 * and SRP pair-setup with the fixed iOS PIN ("000000") when the device does
 * not know @p pairing yet. Unlike network pairing this is promptless — no
 * on-device Trust dialog, no PIN to type and no Wi-Fi/Bonjour round-trip —
 * because lockdownd only lends the service to an already-paired host.
 *
 * On pair-setup the pairing keys are recreated and the device altIRK is
 * stored in @p pairing (persist it with sid_rp_pairing_write()). The device
 * identity is returned in @p peer (optional) on both the verify and the
 * setup path.
 */
SIMPLEIDEVICE_API sid_error_t sid_rp_pair_lockdown(sid_device_t *device,
                                                   const char *host_name,
                                                   sid_rp_pairing_t *pairing,
                                                   int timeout_ms,
                                                   sid_rp_peer_device_t **peer);

/** Called with the 6-digit code to show on the host screen. */
typedef void (*sid_pairable_host_pin_cb_t)(const char *pin, void *user);

/**
 * Called after the listener is bound and before waiting for a device.
 *
 * The TXT records are the exact `_remotepairing-pairable-host._tcp` key/value
 * pairs the device's RemotePairing daemon matches on (`name`, `identifier`,
 * `authTag`, `model`, `flags`, `ver`, `minVer`).  The caller publishes
 * @p service_identifier on @p port with these records; the pointers are only
 * valid for the duration of the callback.
 */
typedef void (*sid_pairable_host_ready_cb_t)(const char *service_identifier,
                                            uint16_t port,
                                            const char *const *txt_keys,
                                            const char *const *txt_values,
                                            size_t txt_count,
                                            void *user);

/**
 * Options for sid_pairable_host_accept_with_options().
 *
 * All string and byte pointers are owned by the caller and must stay valid for
 * the duration of the call.  NULL or zero fields select defaults.
 */
typedef struct sid_pairable_host_options {
	const char *name;             /**< host display name (required) */
	const char *model;            /**< host model identifier (default "Mac17,7") */
	const char *bind_address;     /**< IPv4 bind address (default "0.0.0.0") */
	uint16_t port;                /**< listen port, 0 selects a free port */
	const char *pairing_path;     /**< path the fresh pairing file is written to on success */
	const uint8_t *host_alt_irk;  /**< optional fixed 16-byte host altIRK, or NULL for a fresh one */
	sid_pairable_host_ready_cb_t ready_callback; /**< receives Bonjour details before accept */
	sid_pairable_host_pin_cb_t pin_callback;     /**< receives the 6-digit setup code */
	void *user;                   /**< passed to both callbacks */
} sid_pairable_host_options_t;

/**
 * Accepts one device-initiated pairing (iOS 27+ "pairable host") with options.
 *
 * Listens on the configured port, invokes @p ready_callback with the stable
 * service identifier, bound port and full mDNS TXT records, then blocks until a
 * device connects and completes pair-setup.  Every run generates a fresh host
 * identity (random identifier and key pair): a device that already paired with
 * an earlier run would otherwise answer with pair-verify, which a pairable host
 * cannot do.  Failed or stray connections do not stop the listener; it keeps
 * accepting until one pairing succeeds.  On success the new pairing file
 * (including the device altIRK) is written to @p pairing_path when set.
 */
SIMPLEIDEVICE_API sid_error_t sid_pairable_host_accept_with_options(
    const sid_pairable_host_options_t *options,
    uint16_t *actual_port,
    uint8_t *out_host_alt_irk,
    sid_rp_peer_device_t **out_peer,
    sid_rp_pairing_t **out_pairing);

/**
 * Accepts one device-initiated pairing (iOS 27+ "pairable host").
 *
 * Convenience wrapper around sid_pairable_host_accept_with_options() that
 * generates a fresh pairing file and host altIRK, and exposes no ready
 * callback. The caller advertises the `_remotepairing-pairable-host._tcp`
 * mDNS service and passes the port via @p actual_port (optional).
 *
 * @param out_host_alt_irk optional 16-byte buffer receiving the host altIRK
 * @param out_peer         optional device identity (free with sid_rp_peer_device_free)
 * @param out_pairing      receives the new pairing file on success
 */
SIMPLEIDEVICE_API sid_error_t sid_pairable_host_accept(const char *name,
                                                       const char *model,
                                                       uint16_t port,
                                                       sid_pairable_host_pin_cb_t pin_callback,
                                                       void *user,
                                                       uint16_t *actual_port,
                                                       uint8_t *out_host_alt_irk,
                                                       sid_rp_peer_device_t **out_peer,
                                                       sid_rp_pairing_t **out_pairing);

/**
 * Computes the 6-byte mDNS authTag for an altIRK and service identifier.
 *
 * Base64-encode the result for the `authTag` TXT record.
 */
SIMPLEIDEVICE_API sid_error_t sid_rp_auth_tag(const uint8_t alt_irk[16],
                                             const char *service_identifier,
                                             uint8_t out_tag[6]);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_PAIRING_H */
