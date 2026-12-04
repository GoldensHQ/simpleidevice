/*
 * syslog.c
 * Live device syslog capture.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sid_syslog {
	idevice_t native;
	syslog_relay_client_t client;
	sid_syslog_cb_t callback;
	void *user;
	char *line;
	size_t length;
	size_t capacity;
	int capturing;
};

/* Flushes the accumulated bytes to the caller as one chunk. */
static void syslog_flush(struct sid_syslog *syslog)
{
	if (syslog->length == 0) {
		return;
	}
	syslog->line[syslog->length] = '\0';
	if (syslog->callback) {
		syslog->callback(syslog->line, syslog->user);
	}
	syslog->length = 0;
}

/* Adapts libimobiledevice's per-character callback to whole-line chunks. */
static void syslog_character(char c, void *user_data)
{
	struct sid_syslog *syslog = (struct sid_syslog *)user_data;

	if (syslog->length + 2 > syslog->capacity) {
		size_t next = syslog->capacity ? syslog->capacity * 2 : 512;
		char *grown = (char *)realloc(syslog->line, next);

		if (!grown) {
			return;
		}
		syslog->line = grown;
		syslog->capacity = next;
	}
	syslog->line[syslog->length++] = c;
	syslog->line[syslog->length] = '\0';

	if (c == '\n') {
		syslog_flush(syslog);
	}
}

sid_error_t sid_syslog_new(sid_device_t *device, sid_syslog_t **syslog)
{
	lockdownd_service_descriptor_t service = NULL;
	syslog_relay_client_t client = NULL;
	syslog_relay_error_t error;
	sid_error_t result;
	sid_syslog_t *handle;

	if (!syslog) {
		return sid_fail(SID_E_INVALID_ARG, "sid_syslog_new: syslog is NULL");
	}
	*syslog = NULL;

	result = sid_device_take_service(device, "com.apple.syslog_relay", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = syslog_relay_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != SYSLOG_RELAY_E_SUCCESS) {
		return sid_fail(sid_map_syslog_error(error),
		                "could not open syslog_relay: %s (%d)",
		                sid_syslog_relay_strerror(error), (int)error);
	}

	handle = (sid_syslog_t *)calloc(1, sizeof(struct sid_syslog));
	if (!handle) {
		syslog_relay_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "syslog handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*syslog = handle;
	return SID_E_SUCCESS;
}

void sid_syslog_free(sid_syslog_t *syslog)
{
	if (!syslog) {
		return;
	}
	if (syslog->capturing) {
		syslog_relay_stop_capture(syslog->client);
	}
	if (syslog->client) {
		syslog_relay_client_free(syslog->client);
	}
	free(syslog->line);
	free(syslog);
}

sid_error_t sid_syslog_start(sid_syslog_t *syslog, sid_syslog_cb_t callback, void *user)
{
	syslog_relay_error_t error;

	if (!syslog || !callback) {
		return sid_fail(SID_E_INVALID_ARG, "sid_syslog_start: invalid argument");
	}
	if (syslog->capturing) {
		return sid_fail(SID_E_ALREADY_EXISTS, "syslog capture is already running");
	}

	syslog->callback = callback;
	syslog->user = user;
	syslog->length = 0;

	error = syslog_relay_start_capture(syslog->client, syslog_character, syslog);
	if (error != SYSLOG_RELAY_E_SUCCESS) {
		syslog->callback = NULL;
		syslog->user = NULL;
		return sid_fail(sid_map_syslog_error(error),
		                "could not start the syslog capture: %s (%d)",
		                sid_syslog_relay_strerror(error), (int)error);
	}
	syslog->capturing = 1;
	return SID_E_SUCCESS;
}

sid_error_t sid_syslog_stop(sid_syslog_t *syslog)
{
	syslog_relay_error_t error;

	if (!syslog) {
		return sid_fail(SID_E_INVALID_ARG, "sid_syslog_stop: syslog is NULL");
	}
	if (!syslog->capturing) {
		return SID_E_SUCCESS;
	}

	error = syslog_relay_stop_capture(syslog->client);
	syslog->capturing = 0;
	/* The capture thread is joined by stop_capture, so this is safe. */
	syslog_flush(syslog);
	syslog->callback = NULL;
	syslog->user = NULL;

	if (error != SYSLOG_RELAY_E_SUCCESS) {
		return sid_fail(sid_map_syslog_error(error),
		                "could not stop the syslog capture: %s (%d)",
		                sid_syslog_relay_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_syslog_receive(sid_syslog_t *syslog,
                               char *buffer,
                               uint32_t size,
                               uint32_t *received,
                               unsigned int timeout_ms)
{
	syslog_relay_error_t error;

	if (!syslog || !buffer || !received || size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_syslog_receive: invalid argument");
	}
	if (syslog->capturing) {
		return sid_fail(SID_E_ALREADY_EXISTS,
		                "syslog_receive cannot be used while a capture is running");
	}
	*received = 0;

	if (timeout_ms > 0) {
		error = syslog_relay_receive_with_timeout(syslog->client, buffer, size, received, timeout_ms);
	} else {
		error = syslog_relay_receive(syslog->client, buffer, size, received);
	}
	if (error != SYSLOG_RELAY_E_SUCCESS) {
		return sid_fail(sid_map_syslog_error(error),
		                "could not receive syslog data: %s (%d)",
		                sid_syslog_relay_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}
