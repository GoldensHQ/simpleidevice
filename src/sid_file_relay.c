#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/file_relay.h>

struct sid_file_relay {
	idevice_t native;
	file_relay_client_t client;
};

sid_error_t sid_file_relay_new(sid_device_t *device, sid_file_relay_t **relay)
{
	file_relay_client_t client = NULL;
	file_relay_error_t error;
	sid_file_relay_t *handle;

	if (!relay) {
		return sid_fail(SID_E_INVALID_ARG, "sid_file_relay_new: relay is NULL");
	}
	*relay = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_file_relay_new: device is NULL");
	}

	error = file_relay_client_start_service(sid_device_native(device), &client, "simpleidevice");
	if (error != FILE_RELAY_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not open file_relay: %d", (int)error);
	}

	handle = (sid_file_relay_t *)calloc(1, sizeof(struct sid_file_relay));
	if (!handle) {
		file_relay_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "file_relay handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*relay = handle;
	return SID_E_SUCCESS;
}

void sid_file_relay_free(sid_file_relay_t *relay)
{
	if (!relay) {
		return;
	}
	if (relay->client) {
		file_relay_client_free(relay->client);
	}
	free(relay);
}

sid_error_t sid_file_relay_request_sources(sid_file_relay_t *relay, const char **sources, void **connection, unsigned int timeout_ms)
{
	file_relay_error_t error;
	idevice_connection_t conn = NULL;

	if (!relay || !sources || !connection) {
		return sid_fail(SID_E_INVALID_ARG, "sid_file_relay_request_sources: invalid argument");
	}
	*connection = NULL;
	if (timeout_ms > 0) {
		error = file_relay_request_sources_timeout(relay->client, sources, &conn, timeout_ms);
	} else {
		error = file_relay_request_sources(relay->client, sources, &conn);
	}
	*connection = (void *)conn;
	if (error != FILE_RELAY_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not request file_relay sources: %d", (int)error);
	}
	return SID_E_SUCCESS;
}
