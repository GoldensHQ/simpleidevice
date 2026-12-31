/**
 * @file sid_internal.h
 * @brief Private helpers shared by the simpleidevice implementation.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_INTERNAL_H
#define SIMPLEIDEVICE_INTERNAL_H

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <simpleidevice/simpleidevice.h>
#include <simpleidevice/pairing.h>

#include <pthread.h>

#include <libimobiledevice/libimobiledevice.h>
#include <libimobiledevice/lockdown.h>
#include <libimobiledevice/afc.h>
#include <libimobiledevice/installation_proxy.h>
#include <libimobiledevice/house_arrest.h>
#include <libimobiledevice/diagnostics_relay.h>
#include <libimobiledevice/sbservices.h>
#include <libimobiledevice/screenshotr.h>
#include <libimobiledevice/syslog_relay.h>
#include <libimobiledevice/notification_proxy.h>
#include <libimobiledevice/misagent.h>
#include <libimobiledevice/mobile_image_mounter.h>
#include <libimobiledevice/heartbeat.h>
#include <libimobiledevice/debugserver.h>

/* Serializes native calls on one handle and keeps the handle alive until they
 * finish. A call takes a reference and the recursive op mutex; close marks the
 * handle closing, drops the owner's reference and waits for every active call
 * to leave before the caller frees the native resources. This keeps a worker
 * thread from using a handle that another thread closed. */
typedef struct sid_guard {
	pthread_mutex_t mutex;
	int users;
	int closing;
} sid_guard_t;

typedef struct sid_guard_scope {
	sid_guard_t *guard;
	int active;
} sid_guard_scope_t;

void sid_guard_init(sid_guard_t *guard);
int sid_guard_enter(sid_guard_t *guard);
void sid_guard_leave(sid_guard_t *guard);
void sid_guard_close(sid_guard_t *guard);
void sid_guard_destroy(sid_guard_t *guard);
void sid_guard_scope_release(sid_guard_scope_t *scope);

#define SID_GUARD_ACQUIRE(guard, failed) \
	if (!sid_guard_enter(&(guard))) { \
		return (failed); \
	} \
	sid_guard_scope_t _sid_guard_scope __attribute__((cleanup(sid_guard_scope_release))) = { &(guard), 1 }

struct sid_device {
	idevice_t native;
	lockdownd_client_t lockdown;
	char *udid;
	sid_connection_t connection;
	void *rsd;
	sid_guard_t guard;
};

/** Records a formatted message as this thread's last error. */
void sid_set_error(const char *format, ...);

/** Records an upstream error text plus context, then returns @p code. */
sid_error_t sid_fail(sid_error_t code, const char *format, ...);

/** Opens lockdownd (handshake included) on first use. */
sid_error_t sid_device_ensure_lockdown(sid_device_t *device);

/** Opens lockdownd without a handshake (pair/unpair need this). */
sid_error_t sid_device_ensure_lockdown_raw(sid_device_t *device);

/** Upstream device handle; NULL when the device is not open. */
idevice_t sid_device_native(sid_device_t *device);

/** Starts a lockdown service and hands back the descriptor. */
sid_error_t sid_device_take_service(sid_device_t *device,
                                    const char *identifier,
                                    int escrow_bag,
                                    lockdownd_service_descriptor_t *service);

sid_error_t sid_map_idevice_error(idevice_error_t error);
sid_error_t sid_map_lockdown_error(lockdownd_error_t error);
sid_error_t sid_map_afc_error(afc_error_t error);
sid_error_t sid_map_instproxy_error(instproxy_error_t error);
sid_error_t sid_map_house_arrest_error(house_arrest_error_t error);
sid_error_t sid_map_diagnostics_error(diagnostics_relay_error_t error);
sid_error_t sid_map_sbservices_error(sbservices_error_t error);
sid_error_t sid_map_screenshotr_error(screenshotr_error_t error);
sid_error_t sid_map_syslog_error(syslog_relay_error_t error);
sid_error_t sid_map_np_error(np_error_t error);
sid_error_t sid_map_misagent_error(misagent_error_t error);
sid_error_t sid_map_mounter_error(mobile_image_mounter_error_t error);
sid_error_t sid_map_heartbeat_error(heartbeat_error_t error);
sid_error_t sid_map_debugserver_error(debugserver_error_t error);

/* Upstream only offers idevice/lockdown/afc strerror(), so the remaining
 * services describe their errors through the mapped simpleidevice text. */
const char *sid_instproxy_strerror(instproxy_error_t error);
const char *sid_house_arrest_strerror(house_arrest_error_t error);
const char *sid_diagnostics_relay_strerror(diagnostics_relay_error_t error);
const char *sid_sbservices_strerror(sbservices_error_t error);
const char *sid_screenshotr_strerror(screenshotr_error_t error);
const char *sid_syslog_relay_strerror(syslog_relay_error_t error);
const char *sid_np_strerror(np_error_t error);
const char *sid_misagent_strerror(misagent_error_t error);
const char *sid_mounter_strerror(mobile_image_mounter_error_t error);
const char *sid_heartbeat_strerror(heartbeat_error_t error);
const char *sid_debugserver_strerror(debugserver_error_t error);

/** Wraps an already created AFC client (used by house_arrest). */
sid_afc_t *sid_afc_wrap(idevice_t native, afc_client_t client, house_arrest_client_t ha);

/** Root AFC client behind a sid_afc handle. */
afc_client_t sid_afc_native(sid_afc_t *afc);

/* Pairing-file internals used by the RPPairing transport. */
sid_error_t sid_rp_pairing_recreate_keys(sid_rp_pairing_t *pairing);
/* Replaces the identifier with a fresh random UUID so a new pairing run
 * cannot collide with an identity the device already paired with. */
sid_error_t sid_rp_pairing_randomize_identifier(sid_rp_pairing_t *pairing);
void sid_rp_pairing_set_keys(sid_rp_pairing_t *pairing,
                             const uint8_t private_key[32],
                             const uint8_t public_key[32]);
const uint8_t *sid_rp_pairing_private_key(const sid_rp_pairing_t *pairing);
const uint8_t *sid_rp_pairing_public_key(const sid_rp_pairing_t *pairing);
size_t sid_rp_pairing_alt_irk(const sid_rp_pairing_t *pairing, uint8_t out[16]);
plist_t sid_pair_record_plist(const sid_pair_record_t *record);

/** Writes a diagnostic line to the configured sinks. */
void sid_log_write(int level, const char *format, ...);

/* Identity for the Xcode app-token request and the developer services that
 * use the token.  Apple refuses the token (-80046) when the request claims a
 * non-Mac client, even if the sign-in itself used another platform. */
#define SID_XCODE_TOKEN_CLIENT_INFO \
	"<MacBookPro17,1> <Mac OS X;26.2.2;25C56> <com.apple.AuthKit/1 (com.apple.akd/1.0)>"
#define SID_XCODE_TOKEN_USER_AGENT \
	"akd/1.0 CFNetwork/3896.200.61 Darwin/27.2.0"

#endif /* SIMPLEIDEVICE_INTERNAL_H */
