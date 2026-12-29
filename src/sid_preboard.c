#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/preboard.h>

struct sid_preboard {
	idevice_t native;
	preboard_client_t client;
};

sid_error_t sid_preboard_new(sid_device_t *device, sid_preboard_t **preboard)
{
	preboard_client_t client = NULL;
	preboard_error_t error;
	sid_preboard_t *handle;

	if (!preboard) {
		return sid_fail(SID_E_INVALID_ARG, "sid_preboard_new: preboard is NULL");
	}
	*preboard = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_preboard_new: device is NULL");
	}

	error = preboard_client_start_service(sid_device_native(device), &client, "simpleidevice");
	if (error != PREBOARD_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not open preboard: %d", (int)error);
	}

	handle = (sid_preboard_t *)calloc(1, sizeof(struct sid_preboard));
	if (!handle) {
		preboard_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "preboard handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*preboard = handle;
	return SID_E_SUCCESS;
}

void sid_preboard_free(sid_preboard_t *preboard)
{
	if (!preboard) {
		return;
	}
	if (preboard->client) {
		preboard_client_free(preboard->client);
	}
	free(preboard);
}

sid_error_t sid_preboard_create_stashbag(sid_preboard_t *preboard, plist_t manifest)
{
	preboard_error_t error;

	if (!preboard) {
		return sid_fail(SID_E_INVALID_ARG, "sid_preboard_create_stashbag: invalid argument");
	}
	error = preboard_create_stashbag(preboard->client, manifest, NULL, NULL);
	if (error != PREBOARD_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not create stashbag: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_preboard_commit_stashbag(sid_preboard_t *preboard, plist_t manifest)
{
	preboard_error_t error;

	if (!preboard) {
		return sid_fail(SID_E_INVALID_ARG, "sid_preboard_commit_stashbag: invalid argument");
	}
	error = preboard_commit_stashbag(preboard->client, manifest, NULL, NULL);
	if (error != PREBOARD_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not commit stashbag: %d", (int)error);
	}
	return SID_E_SUCCESS;
}
