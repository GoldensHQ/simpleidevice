#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/restore.h>

struct sid_restore {
	idevice_t native;
	restored_client_t client;
};

sid_error_t sid_restore_new(sid_device_t *device, sid_restore_t **restore)
{
	restored_client_t client = NULL;
	restored_error_t error;
	sid_restore_t *handle;

	if (!restore) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_new: restore is NULL");
	}
	*restore = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_new: device is NULL");
	}

	error = restored_client_new(sid_device_native(device), &client, "simpleidevice");
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not open restore service: %d", (int)error);
	}

	handle = (sid_restore_t *)calloc(1, sizeof(struct sid_restore));
	if (!handle) {
		restored_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "restore handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*restore = handle;
	return SID_E_SUCCESS;
}

void sid_restore_free(sid_restore_t *restore)
{
	if (!restore) {
		return;
	}
	if (restore->client) {
		restored_client_free(restore->client);
	}
	free(restore);
}

sid_error_t sid_restore_query_type(sid_restore_t *restore, char **type, uint64_t *version)
{
	restored_error_t error;

	if (!restore || !type) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_query_type: invalid argument");
	}
	*type = NULL;
	if (version) {
		*version = 0;
	}
	error = restored_query_type(restore->client, type, version);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not query restore type: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_query_value(sid_restore_t *restore, const char *key, plist_t *value)
{
	restored_error_t error;

	if (!restore || !value) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_query_value: invalid argument");
	}
	*value = NULL;
	error = restored_get_value(restore->client, key, value);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not query restore value: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_send(sid_restore_t *restore, plist_t plist)
{
	restored_error_t error;

	if (!restore || !plist) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_send: invalid argument");
	}
	error = restored_send(restore->client, plist);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not send restore plist: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_receive(sid_restore_t *restore, plist_t *plist)
{
	restored_error_t error;

	if (!restore || !plist) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_receive: invalid argument");
	}
	*plist = NULL;
	error = restored_receive(restore->client, plist);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not receive restore plist: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_start_restore(sid_restore_t *restore, plist_t options, uint64_t version)
{
	restored_error_t error;

	if (!restore) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_start_restore: invalid argument");
	}
	error = restored_start_restore(restore->client, options, version);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not start restore: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_reboot(sid_restore_t *restore)
{
	restored_error_t error;

	if (!restore) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_reboot: invalid argument");
	}
	error = restored_reboot(restore->client);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not reboot device: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_restore_goodbye(sid_restore_t *restore)
{
	restored_error_t error;

	if (!restore) {
		return sid_fail(SID_E_INVALID_ARG, "sid_restore_goodbye: invalid argument");
	}
	error = restored_goodbye(restore->client);
	if (error != RESTORE_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not send goodbye: %d", (int)error);
	}
	return SID_E_SUCCESS;
}
