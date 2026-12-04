/*
 * screenshot.c
 * Device screenshots.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sid_screenshot {
	idevice_t native;
	screenshotr_client_t client;
};

sid_error_t sid_screenshot_new(sid_device_t *device, sid_screenshot_t **screenshot)
{
	lockdownd_service_descriptor_t service = NULL;
	screenshotr_client_t client = NULL;
	screenshotr_error_t error;
	sid_error_t result;
	sid_screenshot_t *handle;

	if (!screenshot) {
		return sid_fail(SID_E_INVALID_ARG, "sid_screenshot_new: screenshot is NULL");
	}
	*screenshot = NULL;

	result = sid_device_take_service(device, "com.apple.mobile.screenshotr", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = screenshotr_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != SCREENSHOTR_E_SUCCESS) {
		return sid_fail(sid_map_screenshotr_error(error),
		                "could not open screenshotr: %s (%d)",
		                sid_screenshotr_strerror(error), (int)error);
	}

	handle = (sid_screenshot_t *)calloc(1, sizeof(struct sid_screenshot));
	if (!handle) {
		screenshotr_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "screenshot handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*screenshot = handle;
	return SID_E_SUCCESS;
}

void sid_screenshot_free(sid_screenshot_t *screenshot)
{
	if (!screenshot) {
		return;
	}
	if (screenshot->client) {
		screenshotr_client_free(screenshot->client);
	}
	free(screenshot);
}

sid_error_t sid_screenshot_take(sid_screenshot_t *screenshot, void **png, uint64_t *size)
{
	screenshotr_error_t error;
	char *data = NULL;
	uint64_t data_size = 0;

	if (!screenshot || !png) {
		return sid_fail(SID_E_INVALID_ARG, "sid_screenshot_take: invalid argument");
	}
	*png = NULL;
	if (size) {
		*size = 0;
	}

	error = screenshotr_take_screenshot(screenshot->client, &data, &data_size);
	if (error != SCREENSHOTR_E_SUCCESS) {
		return sid_fail(sid_map_screenshotr_error(error),
		                "could not take a screenshot: %s (%d)",
		                sid_screenshotr_strerror(error), (int)error);
	}
	*png = data;
	if (size) {
		*size = data_size;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_screenshot_save(sid_screenshot_t *screenshot, const char *local_path)
{
	void *data = NULL;
	uint64_t size = 0;
	FILE *output;
	sid_error_t result;

	if (!local_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_screenshot_save: local_path is NULL");
	}

	result = sid_screenshot_take(screenshot, &data, &size);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	output = fopen(local_path, "wb");
	if (!output) {
		free(data);
		return sid_fail(SID_E_IO, "could not create %s: %s", local_path, strerror(errno));
	}
	if (size > 0 && fwrite(data, 1, (size_t)size, output) != (size_t)size) {
		fclose(output);
		free(data);
		return sid_fail(SID_E_IO, "could not write %s: %s", local_path, strerror(errno));
	}
	if (fclose(output) != 0) {
		free(data);
		return sid_fail(SID_E_IO, "could not finish %s: %s", local_path, strerror(errno));
	}
	free(data);
	return SID_E_SUCCESS;
}
