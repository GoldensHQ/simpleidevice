/*
 * springboard.c
 * SpringBoard services: icon state, wallpapers, icons.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

struct sid_springboard {
	idevice_t native;
	sbservices_client_t client;
};

sid_error_t sid_springboard_new(sid_device_t *device, sid_springboard_t **springboard)
{
	lockdownd_service_descriptor_t service = NULL;
	sbservices_client_t client = NULL;
	sbservices_error_t error;
	sid_error_t result;
	sid_springboard_t *handle;

	if (!springboard) {
		return sid_fail(SID_E_INVALID_ARG, "sid_springboard_new: springboard is NULL");
	}
	*springboard = NULL;

	result = sid_device_take_service(device, "com.apple.springboardservices", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = sbservices_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != SBSERVICES_E_SUCCESS) {
		return sid_fail(sid_map_sbservices_error(error),
		                "could not open springboardservices: %s (%d)",
		                sid_sbservices_strerror(error), (int)error);
	}

	handle = (sid_springboard_t *)calloc(1, sizeof(struct sid_springboard));
	if (!handle) {
		sbservices_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "springboard handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*springboard = handle;
	return SID_E_SUCCESS;
}

void sid_springboard_free(sid_springboard_t *springboard)
{
	if (!springboard) {
		return;
	}
	if (springboard->client) {
		sbservices_client_free(springboard->client);
	}
	free(springboard);
}

sid_error_t sid_springboard_get_icon_state(sid_springboard_t *springboard,
                                           const char *format_version,
                                           plist_t *state)
{
	sbservices_error_t error;

	if (!springboard || !state) {
		return sid_fail(SID_E_INVALID_ARG, "sid_springboard_get_icon_state: invalid argument");
	}
	*state = NULL;

	error = sbservices_get_icon_state(springboard->client, state, format_version);
	if (error != SBSERVICES_E_SUCCESS) {
		*state = NULL;
		return sid_fail(sid_map_sbservices_error(error),
		                "could not read the icon state: %s (%d)",
		                sid_sbservices_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_springboard_set_icon_state(sid_springboard_t *springboard, plist_t state)
{
	sbservices_error_t error;

	if (!springboard || !state) {
		return sid_fail(SID_E_INVALID_ARG, "sid_springboard_set_icon_state: invalid argument");
	}

	error = sbservices_set_icon_state(springboard->client, state);
	if (error != SBSERVICES_E_SUCCESS) {
		return sid_fail(sid_map_sbservices_error(error),
		                "could not write the icon state: %s (%d)",
		                sid_sbservices_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_springboard_get_icon_png(sid_springboard_t *springboard,
                                         const char *bundle_id,
                                         void **png,
                                         uint64_t *size)
{
	sbservices_error_t error;
	char *data = NULL;
	uint64_t data_size = 0;

	if (!springboard || !bundle_id || !png) {
		return sid_fail(SID_E_INVALID_ARG, "sid_springboard_get_icon_png: invalid argument");
	}
	*png = NULL;
	if (size) {
		*size = 0;
	}

	error = sbservices_get_icon_pngdata(springboard->client, bundle_id, &data, &data_size);
	if (error != SBSERVICES_E_SUCCESS) {
		return sid_fail(sid_map_sbservices_error(error),
		                "could not read the icon of %s: %s (%d)",
		                bundle_id, sid_sbservices_strerror(error), (int)error);
	}
	*png = data;
	if (size) {
		*size = data_size;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_springboard_get_wallpaper_png(sid_springboard_t *springboard,
                                              void **png,
                                              uint64_t *size)
{
	sbservices_error_t error;
	char *data = NULL;
	uint64_t data_size = 0;

	if (!springboard || !png) {
		return sid_fail(SID_E_INVALID_ARG, "sid_springboard_get_wallpaper_png: invalid argument");
	}
	*png = NULL;
	if (size) {
		*size = 0;
	}

	error = sbservices_get_home_screen_wallpaper_pngdata(springboard->client, &data, &data_size);
	if (error != SBSERVICES_E_SUCCESS) {
		return sid_fail(sid_map_sbservices_error(error),
		                "could not read the wallpaper: %s (%d)",
		                sid_sbservices_strerror(error), (int)error);
	}
	*png = data;
	if (size) {
		*size = data_size;
	}
	return SID_E_SUCCESS;
}
