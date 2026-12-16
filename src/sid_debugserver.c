/*
 * sid_debugserver.c
 * Debug server and GDB remote commands (com.apple.debugserver).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

struct sid_debugserver {
	idevice_t native;
	debugserver_client_t client;
};

static sid_error_t debugserver_open(sid_device_t *device,
                                    const char *service_name,
                                    sid_debugserver_t **out)
{
	lockdownd_service_descriptor_t service = NULL;
	debugserver_client_t client = NULL;
	debugserver_error_t error;
	sid_error_t result;
	sid_debugserver_t *handle;

	result = sid_device_take_service(device, service_name, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = debugserver_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != DEBUGSERVER_E_SUCCESS) {
		return sid_fail(sid_map_debugserver_error(error),
		                "could not open %s: %s (%d)",
		                service_name, sid_debugserver_strerror(error), (int)error);
	}

	handle = (sid_debugserver_t *)calloc(1, sizeof(struct sid_debugserver));
	if (!handle) {
		debugserver_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "debugserver handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*out = handle;
	return SID_E_SUCCESS;
}

sid_error_t sid_debugserver_new_service(sid_device_t *device,
                                        const char *service_name,
                                        sid_debugserver_t **debugserver)
{
	if (!debugserver) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_new_service: debugserver is NULL");
	}
	*debugserver = NULL;
	if (!device || !service_name) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_new_service: invalid argument");
	}
	return debugserver_open(device, service_name, debugserver);
}

sid_error_t sid_debugserver_new(sid_device_t *device,
                                sid_debugserver_t **debugserver)
{
	sid_error_t result;

	if (!debugserver) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_new: debugserver is NULL");
	}
	*debugserver = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_new: device is NULL");
	}

	result = debugserver_open(device, DEBUGSERVER_SECURE_SERVICE_NAME, debugserver);
	if (result == SID_E_SUCCESS) {
		sid_clear_error();
		return SID_E_SUCCESS;
	}
	result = debugserver_open(device, DEBUGSERVER_SERVICE_NAME, debugserver);
	if (result == SID_E_SUCCESS) {
		sid_clear_error();
	}
	return result;
}

void sid_debugserver_free(sid_debugserver_t *debugserver)
{
	if (!debugserver) {
		return;
	}
	if (debugserver->client) {
		debugserver_client_free(debugserver->client);
	}
	free(debugserver);
}

static sid_error_t debugserver_error(sid_debugserver_t *debugserver,
                                     debugserver_error_t error,
                                     const char *what)
{
	if (error == DEBUGSERVER_E_SUCCESS) {
		return SID_E_SUCCESS;
	}
	return sid_fail(sid_map_debugserver_error(error),
	                "%s: %s (%d)", what,
	                sid_debugserver_strerror(error), (int)error);
}

sid_error_t sid_debugserver_send_command(sid_debugserver_t *debugserver,
                                         const char *name,
                                         const char *const *argv,
                                         size_t argc,
                                         char **response)
{
	debugserver_command_t command = NULL;
	debugserver_error_t error;
	char *reply = NULL;

	if (!debugserver || !name) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_send_command: invalid argument");
	}
	if (argc > 0 && !argv) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_send_command: argv is NULL");
	}
	if (response) {
		*response = NULL;
	}

	error = debugserver_command_new(name, (int)argc, (char **)argv, &command);
	if (error != DEBUGSERVER_E_SUCCESS) {
		return debugserver_error(debugserver, error, "could not build debugserver command");
	}

	error = debugserver_client_send_command(debugserver->client, command,
	                                        response ? &reply : NULL, NULL);
	debugserver_command_free(command);
	if (error != DEBUGSERVER_E_SUCCESS) {
		free(reply);
		return debugserver_error(debugserver, error, "debugserver command failed");
	}
	if (response) {
		*response = reply;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_debugserver_set_argv(sid_debugserver_t *debugserver,
                                     const char *const *argv,
                                     size_t argc,
                                     char **response)
{
	debugserver_error_t error;
	char *reply = NULL;

	if (!debugserver || !argv || argc == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_set_argv: invalid argument");
	}
	if (response) {
		*response = NULL;
	}

	error = debugserver_client_set_argv(debugserver->client, (int)argc,
	                                    (char **)argv, response ? &reply : NULL);
	if (error != DEBUGSERVER_E_SUCCESS) {
		free(reply);
		return debugserver_error(debugserver, error, "could not set process argv");
	}
	if (response) {
		*response = reply;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_debugserver_set_environment(sid_debugserver_t *debugserver,
                                            const char *env,
                                            char **response)
{
	debugserver_error_t error;
	char *reply = NULL;

	if (!debugserver || !env) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_set_environment: invalid argument");
	}
	if (response) {
		*response = NULL;
	}

	error = debugserver_client_set_environment_hex_encoded(debugserver->client, env,
	                                                       response ? &reply : NULL);
	if (error != DEBUGSERVER_E_SUCCESS) {
		free(reply);
		return debugserver_error(debugserver, error, "could not set environment variable");
	}
	if (response) {
		*response = reply;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_debugserver_set_ack_mode(sid_debugserver_t *debugserver,
                                         int enabled)
{
	debugserver_error_t error;

	if (!debugserver) {
		return sid_fail(SID_E_INVALID_ARG, "sid_debugserver_set_ack_mode: debugserver is NULL");
	}

	error = debugserver_client_set_ack_mode(debugserver->client, enabled ? 1 : 0);
	if (error != DEBUGSERVER_E_SUCCESS) {
		return debugserver_error(debugserver, error, "could not set ACK mode");
	}
	return SID_E_SUCCESS;
}
