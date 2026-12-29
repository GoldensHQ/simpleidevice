#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/mobileactivation.h>

struct sid_mobileactivation {
	idevice_t native;
	mobileactivation_client_t client;
};

sid_error_t sid_mobileactivation_new(sid_device_t *device, sid_mobileactivation_t **activation)
{
	mobileactivation_client_t client = NULL;
	mobileactivation_error_t error;
	sid_mobileactivation_t *handle;

	if (!activation) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_new: activation is NULL");
	}
	*activation = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_new: device is NULL");
	}

	error = mobileactivation_client_start_service(sid_device_native(device), &client, "simpleidevice");
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not open mobileactivation: %d", (int)error);
	}

	handle = (sid_mobileactivation_t *)calloc(1, sizeof(struct sid_mobileactivation));
	if (!handle) {
		mobileactivation_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "mobileactivation handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*activation = handle;
	return SID_E_SUCCESS;
}

void sid_mobileactivation_free(sid_mobileactivation_t *activation)
{
	if (!activation) {
		return;
	}
	if (activation->client) {
		mobileactivation_client_free(activation->client);
	}
	free(activation);
}

sid_error_t sid_mobileactivation_get_activation_state(sid_mobileactivation_t *activation, plist_t *state)
{
	mobileactivation_error_t error;

	if (!activation || !state) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_get_activation_state: invalid argument");
	}
	*state = NULL;
	error = mobileactivation_get_activation_state(activation->client, state);
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not get activation state: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileactivation_create_activation_session_info(sid_mobileactivation_t *activation, plist_t *blob)
{
	mobileactivation_error_t error;

	if (!activation || !blob) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_create_activation_session_info: invalid argument");
	}
	*blob = NULL;
	error = mobileactivation_create_activation_session_info(activation->client, blob);
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not create activation session info: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileactivation_create_activation_info(sid_mobileactivation_t *activation, plist_t *info)
{
	mobileactivation_error_t error;

	if (!activation || !info) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_create_activation_info: invalid argument");
	}
	*info = NULL;
	error = mobileactivation_create_activation_info(activation->client, info);
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not create activation info: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileactivation_activate(sid_mobileactivation_t *activation, plist_t activation_record)
{
	mobileactivation_error_t error;

	if (!activation || !activation_record) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_activate: invalid argument");
	}
	error = mobileactivation_activate(activation->client, activation_record);
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not activate device: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileactivation_deactivate(sid_mobileactivation_t *activation)
{
	mobileactivation_error_t error;

	if (!activation) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileactivation_deactivate: invalid argument");
	}
	error = mobileactivation_deactivate(activation->client);
	if (error != MOBILEACTIVATION_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not deactivate device: %d", (int)error);
	}
	return SID_E_SUCCESS;
}
