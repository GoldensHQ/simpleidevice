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

struct sid_device {
	idevice_t native;
	lockdownd_client_t lockdown;
	char *udid;
	sid_connection_t connection;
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

/* Upstream only offers idevice/lockdown/afc strerror(), so the remaining
 * services describe their errors through the mapped simpleidevice text. */
const char *sid_instproxy_strerror(instproxy_error_t error);
const char *sid_house_arrest_strerror(house_arrest_error_t error);
const char *sid_diagnostics_relay_strerror(diagnostics_relay_error_t error);
const char *sid_sbservices_strerror(sbservices_error_t error);
const char *sid_screenshotr_strerror(screenshotr_error_t error);
const char *sid_syslog_relay_strerror(syslog_relay_error_t error);
const char *sid_np_strerror(np_error_t error);

/** Wraps an already created AFC client (used by house_arrest). */
sid_afc_t *sid_afc_wrap(idevice_t native, afc_client_t client, house_arrest_client_t ha);

/** Root AFC client behind a sid_afc handle. */
afc_client_t sid_afc_native(sid_afc_t *afc);

#endif /* SIMPLEIDEVICE_INTERNAL_H */
