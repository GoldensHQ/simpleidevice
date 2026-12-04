/*
 * diagnostics.c
 * Battery, IORegistry and power actions.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

struct sid_diagnostics {
	idevice_t native;
	diagnostics_relay_client_t client;
};

sid_error_t sid_diagnostics_new(sid_device_t *device, sid_diagnostics_t **diagnostics)
{
	lockdownd_service_descriptor_t service = NULL;
	diagnostics_relay_client_t client = NULL;
	diagnostics_relay_error_t error;
	sid_error_t result;
	sid_diagnostics_t *handle;

	if (!diagnostics) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_new: diagnostics is NULL");
	}
	*diagnostics = NULL;

	result = sid_device_take_service(device, "com.apple.mobile.diagnostics_relay", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = diagnostics_relay_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != DIAGNOSTICS_RELAY_E_SUCCESS) {
		return sid_fail(sid_map_diagnostics_error(error),
		                "could not open diagnostics_relay: %s (%d)",
		                sid_diagnostics_relay_strerror(error), (int)error);
	}

	handle = (sid_diagnostics_t *)calloc(1, sizeof(struct sid_diagnostics));
	if (!handle) {
		diagnostics_relay_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "diagnostics handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*diagnostics = handle;
	return SID_E_SUCCESS;
}

void sid_diagnostics_free(sid_diagnostics_t *diagnostics)
{
	if (!diagnostics) {
		return;
	}
	if (diagnostics->client) {
		diagnostics_relay_client_free(diagnostics->client);
	}
	free(diagnostics);
}

static sid_error_t diagnostics_query(diagnostics_relay_error_t error,
                                     const char *what,
                                     plist_t *result)
{
	if (error != DIAGNOSTICS_RELAY_E_SUCCESS) {
		if (result) {
			*result = NULL;
		}
		return sid_fail(sid_map_diagnostics_error(error),
		                "%s failed: %s (%d)", what,
		                sid_diagnostics_relay_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_diagnostics_request(sid_diagnostics_t *diagnostics,
                                    const char *type,
                                    plist_t *result)
{
	if (!diagnostics || !type || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_request: invalid argument");
	}
	*result = NULL;
	return diagnostics_query(
	    diagnostics_relay_request_diagnostics(diagnostics->client, type, result),
	    "diagnostics request", result);
}

sid_error_t sid_diagnostics_battery(sid_diagnostics_t *diagnostics, plist_t *result)
{
	return sid_diagnostics_request(diagnostics, DIAGNOSTICS_RELAY_REQUEST_TYPE_GAS_GAUGE, result);
}

sid_error_t sid_diagnostics_mobilegestalt(sid_diagnostics_t *diagnostics,
                                          plist_t keys,
                                          plist_t *result)
{
	if (!diagnostics || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_mobilegestalt: invalid argument");
	}
	*result = NULL;
	return diagnostics_query(
	    diagnostics_relay_query_mobilegestalt(diagnostics->client, keys, result),
	    "MobileGestalt query", result);
}

sid_error_t sid_diagnostics_ioregistry_entry(sid_diagnostics_t *diagnostics,
                                             const char *entry,
                                             const char *entry_class,
                                             plist_t *result)
{
	if (!diagnostics || !entry || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_ioregistry_entry: invalid argument");
	}
	*result = NULL;
	return diagnostics_query(
	    diagnostics_relay_query_ioregistry_entry(diagnostics->client, entry, entry_class, result),
	    "IORegistry entry query", result);
}

sid_error_t sid_diagnostics_ioregistry_plane(sid_diagnostics_t *diagnostics,
                                             const char *plane,
                                             plist_t *result)
{
	if (!diagnostics || !plane || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_ioregistry_plane: invalid argument");
	}
	*result = NULL;
	return diagnostics_query(
	    diagnostics_relay_query_ioregistry_plane(diagnostics->client, plane, result),
	    "IORegistry plane query", result);
}

sid_error_t sid_diagnostics_restart(sid_diagnostics_t *diagnostics, int display_message)
{
	diagnostics_relay_action_t flags = DIAGNOSTICS_RELAY_ACTION_FLAG_WAIT_FOR_DISCONNECT;

	if (!diagnostics) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_restart: diagnostics is NULL");
	}
	if (display_message) {
		flags |= DIAGNOSTICS_RELAY_ACTION_FLAG_DISPLAY_PASS;
	}
	return diagnostics_query(diagnostics_relay_restart(diagnostics->client, flags),
	                         "device restart", NULL);
}

sid_error_t sid_diagnostics_shutdown(sid_diagnostics_t *diagnostics, int display_message)
{
	diagnostics_relay_action_t flags = DIAGNOSTICS_RELAY_ACTION_FLAG_WAIT_FOR_DISCONNECT;

	if (!diagnostics) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_shutdown: diagnostics is NULL");
	}
	if (display_message) {
		flags |= DIAGNOSTICS_RELAY_ACTION_FLAG_DISPLAY_PASS;
	}
	return diagnostics_query(diagnostics_relay_shutdown(diagnostics->client, flags),
	                         "device shutdown", NULL);
}

sid_error_t sid_diagnostics_sleep(sid_diagnostics_t *diagnostics)
{
	if (!diagnostics) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_sleep: diagnostics is NULL");
	}
	return diagnostics_query(diagnostics_relay_sleep(diagnostics->client), "device sleep", NULL);
}

sid_error_t sid_diagnostics_goodbye(sid_diagnostics_t *diagnostics)
{
	if (!diagnostics) {
		return sid_fail(SID_E_INVALID_ARG, "sid_diagnostics_goodbye: diagnostics is NULL");
	}
	return diagnostics_query(diagnostics_relay_goodbye(diagnostics->client), "diagnostics goodbye", NULL);
}
