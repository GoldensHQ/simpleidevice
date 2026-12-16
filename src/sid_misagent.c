/*
 * sid_misagent.c
 * Provisioning profile management (com.apple.misagent).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

struct sid_misagent {
	idevice_t native;
	misagent_client_t client;
};

sid_error_t sid_misagent_new(sid_device_t *device, sid_misagent_t **misagent)
{
	lockdownd_service_descriptor_t service = NULL;
	misagent_client_t client = NULL;
	misagent_error_t error;
	sid_error_t result;
	sid_misagent_t *handle;

	if (!misagent) {
		return sid_fail(SID_E_INVALID_ARG, "sid_misagent_new: misagent is NULL");
	}
	*misagent = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_misagent_new: device is NULL");
	}

	result = sid_device_take_service(device, MISAGENT_SERVICE_NAME, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = misagent_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != MISAGENT_E_SUCCESS) {
		return sid_fail(sid_map_misagent_error(error),
		                "could not open misagent: %s (%d)",
		                sid_misagent_strerror(error), (int)error);
	}

	handle = (sid_misagent_t *)calloc(1, sizeof(struct sid_misagent));
	if (!handle) {
		misagent_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "misagent handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*misagent = handle;
	return SID_E_SUCCESS;
}

void sid_misagent_free(sid_misagent_t *misagent)
{
	if (!misagent) {
		return;
	}
	if (misagent->client) {
		misagent_client_free(misagent->client);
	}
	free(misagent);
}

static sid_error_t misagent_failure(misagent_client_t client,
                                    misagent_error_t error,
                                    const char *what)
{
	int status = client ? misagent_get_status_code(client) : -1;

	return sid_fail(sid_map_misagent_error(error),
	                "%s failed: %s (%d, status %d)",
	                what, sid_misagent_strerror(error), (int)error, status);
}

sid_error_t sid_misagent_install(sid_misagent_t *misagent,
                                 const void *profile,
                                 size_t size)
{
	plist_t data;
	misagent_error_t error;

	if (!misagent || !profile || size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_misagent_install: invalid argument");
	}

	data = plist_new_data((const char *)profile, size);
	if (!data) {
		return sid_fail(SID_E_NO_MEMORY, "profile plist allocation failed");
	}
	error = misagent_install(misagent->client, data);
	plist_free(data);
	if (error != MISAGENT_E_SUCCESS) {
		return misagent_failure(misagent->client, error, "could not install the provisioning profile");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_misagent_remove(sid_misagent_t *misagent,
                                const char *profile_id)
{
	misagent_error_t error;

	if (!misagent || !profile_id) {
		return sid_fail(SID_E_INVALID_ARG, "sid_misagent_remove: invalid argument");
	}

	error = misagent_remove(misagent->client, profile_id);
	if (error != MISAGENT_E_SUCCESS) {
		return misagent_failure(misagent->client, error, "could not remove the provisioning profile");
	}
	return SID_E_SUCCESS;
}

static sid_error_t misagent_copy_profiles(sid_misagent_t *misagent,
                                          int all,
                                          plist_t *profiles)
{
	misagent_error_t error;

	if (!misagent || !profiles) {
		return sid_fail(SID_E_INVALID_ARG, "sid_misagent_copy: invalid argument");
	}
	*profiles = NULL;

	if (all) {
		error = misagent_copy_all(misagent->client, profiles);
	} else {
		error = misagent_copy(misagent->client, profiles);
	}
	if (error != MISAGENT_E_SUCCESS) {
		*profiles = NULL;
		return misagent_failure(misagent->client, error, "could not read the provisioning profiles");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_misagent_copy_all(sid_misagent_t *misagent,
                                  plist_t *profiles)
{
	return misagent_copy_profiles(misagent, 1, profiles);
}

sid_error_t sid_misagent_copy(sid_misagent_t *misagent,
                              plist_t *profiles)
{
	return misagent_copy_profiles(misagent, 0, profiles);
}

int sid_misagent_status(const sid_misagent_t *misagent)
{
	if (!misagent || !misagent->client) {
		return -1;
	}
	return misagent_get_status_code(misagent->client);
}
