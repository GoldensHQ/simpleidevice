/*
 * sid_heartbeat.c
 * Heartbeat keep-alive service (com.apple.mobile.heartbeat).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>
#include <string.h>

struct sid_heartbeat {
	idevice_t native;
	heartbeat_client_t client;
};

sid_error_t sid_heartbeat_new(sid_device_t *device, sid_heartbeat_t **heartbeat)
{
	lockdownd_service_descriptor_t service = NULL;
	heartbeat_client_t client = NULL;
	heartbeat_error_t error;
	sid_error_t result;
	sid_heartbeat_t *handle;

	if (!heartbeat) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_new: heartbeat is NULL");
	}
	*heartbeat = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_new: device is NULL");
	}

	result = sid_device_take_service(device, HEARTBEAT_SERVICE_NAME, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = heartbeat_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != HEARTBEAT_E_SUCCESS) {
		return sid_fail(sid_map_heartbeat_error(error),
		                "could not open heartbeat: %s (%d)",
		                sid_heartbeat_strerror(error), (int)error);
	}

	handle = (sid_heartbeat_t *)calloc(1, sizeof(struct sid_heartbeat));
	if (!handle) {
		heartbeat_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "heartbeat handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*heartbeat = handle;
	return SID_E_SUCCESS;
}

void sid_heartbeat_free(sid_heartbeat_t *heartbeat)
{
	if (!heartbeat) {
		return;
	}
	if (heartbeat->client) {
		heartbeat_client_free(heartbeat->client);
	}
	free(heartbeat);
}

sid_error_t sid_heartbeat_send(sid_heartbeat_t *heartbeat, plist_t plist)
{
	heartbeat_error_t error;

	if (!heartbeat || !plist) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_send: invalid argument");
	}

	error = heartbeat_send(heartbeat->client, plist);
	if (error != HEARTBEAT_E_SUCCESS) {
		return sid_fail(sid_map_heartbeat_error(error),
		                "could not send heartbeat plist: %s (%d)",
		                sid_heartbeat_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_heartbeat_receive(sid_heartbeat_t *heartbeat,
                                  uint32_t timeout_ms,
                                  plist_t *plist)
{
	heartbeat_error_t error;

	if (!heartbeat || !plist) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_receive: invalid argument");
	}
	*plist = NULL;

	if (timeout_ms == 0) {
		error = heartbeat_receive(heartbeat->client, plist);
	} else {
		error = heartbeat_receive_with_timeout(heartbeat->client, plist, timeout_ms);
	}
	if (error != HEARTBEAT_E_SUCCESS) {
		*plist = NULL;
		return sid_fail(sid_map_heartbeat_error(error),
		                "could not receive a heartbeat plist: %s (%d)",
		                sid_heartbeat_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_heartbeat_get_marco(sid_heartbeat_t *heartbeat,
                                    uint32_t timeout_ms,
                                    uint64_t *interval)
{
	plist_t plist = NULL;
	sid_error_t result;
	plist_t node;
	plist_t command;
	char *command_name = NULL;

	if (!heartbeat || !interval) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_get_marco: invalid argument");
	}

	result = sid_heartbeat_receive(heartbeat, timeout_ms, &plist);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (!plist || plist_get_node_type(plist) != PLIST_DICT) {
		plist_free(plist);
		return sid_fail(SID_E_PROTOCOL, "heartbeat reply is not a dictionary");
	}

	node = plist_dict_get_item(plist, "Interval");
	if (node && plist_get_node_type(node) == PLIST_UINT) {
		plist_get_uint_val(node, interval);
		plist_free(plist);
		return SID_E_SUCCESS;
	}

	command = plist_dict_get_item(plist, "Command");
	if (command && plist_get_node_type(command) == PLIST_STRING) {
		plist_get_string_val(command, &command_name);
		if (command_name && strcmp(command_name, "SleepyTime") == 0) {
			free(command_name);
			plist_free(plist);
			return sid_fail(SID_E_CONNECTION, "heartbeat: device is going to sleep");
		}
	}

	if (command_name) {
		sid_fail(SID_E_PROTOCOL, "unexpected heartbeat command: %s", command_name);
		free(command_name);
		plist_free(plist);
		return SID_E_PROTOCOL;
	}
	plist_free(plist);
	return sid_fail(SID_E_PROTOCOL, "heartbeat reply has no Interval");
}

sid_error_t sid_heartbeat_send_polo(sid_heartbeat_t *heartbeat)
{
	plist_t plist;
	sid_error_t result;

	if (!heartbeat) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_send_polo: heartbeat is NULL");
	}

	plist = plist_new_dict();
	if (!plist) {
		return sid_fail(SID_E_NO_MEMORY, "heartbeat plist allocation failed");
	}
	plist_dict_set_item(plist, "Command", plist_new_string("Polo"));
	result = sid_heartbeat_send(heartbeat, plist);
	plist_free(plist);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_heartbeat_perform(sid_heartbeat_t *heartbeat,
                                  uint32_t timeout_ms,
                                  uint64_t *interval)
{
	uint64_t value = 0;
	sid_error_t result;

	if (!heartbeat) {
		return sid_fail(SID_E_INVALID_ARG, "sid_heartbeat_perform: heartbeat is NULL");
	}

	result = sid_heartbeat_get_marco(heartbeat, timeout_ms, &value);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = sid_heartbeat_send_polo(heartbeat);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (interval) {
		*interval = value;
	}
	return SID_E_SUCCESS;
}
