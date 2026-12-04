/*
 * installation_proxy.c
 * App listing, installation and removal.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sid_instproxy {
	idevice_t native;
	instproxy_client_t client;
};

/* Adapts an installation_proxy status message to a sid_log_cb_t. */
struct instproxy_log_bridge {
	sid_log_cb_t log;
	void *user;
};

static void instproxy_status_bridge(plist_t command, plist_t status, void *user_data)
{
	struct instproxy_log_bridge *bridge = (struct instproxy_log_bridge *)user_data;
	char *name = NULL;
	char *description = NULL;
	char *command_name = NULL;
	uint64_t code = 0;
	int percent = -1;

	(void)command;
	if (!status || !bridge || !bridge->log) {
		return;
	}

	instproxy_status_get_name(status, &name);
	instproxy_status_get_percent_complete(status, &percent);
	instproxy_command_get_name(command, &command_name);

	if (instproxy_status_get_error(status, &name, &description, &code) == INSTPROXY_E_SUCCESS && description) {
		bridge->log(0, description, bridge->user);
	} else {
		char line[512];
		if (percent >= 0) {
			snprintf(line, sizeof(line), "%s: %s %d%%",
			         command_name ? command_name : "status",
			         name ? name : "working", percent);
		} else {
			snprintf(line, sizeof(line), "%s: %s",
			         command_name ? command_name : "status",
			         name ? name : "working");
		}
		bridge->log(2, line, bridge->user);
	}

	free(name);
	free(description);
	free(command_name);
}

sid_error_t sid_instproxy_new(sid_device_t *device, sid_instproxy_t **proxy)
{
	lockdownd_service_descriptor_t service = NULL;
	instproxy_client_t client = NULL;
	instproxy_error_t error;
	sid_error_t result;
	sid_instproxy_t *handle;

	if (!proxy) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_new: proxy is NULL");
	}
	*proxy = NULL;

	result = sid_device_take_service(device, "com.apple.mobile.installation_proxy", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = instproxy_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not open installation_proxy: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}

	handle = (sid_instproxy_t *)calloc(1, sizeof(struct sid_instproxy));
	if (!handle) {
		instproxy_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "installation_proxy handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*proxy = handle;
	return SID_E_SUCCESS;
}

void sid_instproxy_free(sid_instproxy_t *proxy)
{
	if (!proxy) {
		return;
	}
	if (proxy->client) {
		instproxy_client_free(proxy->client);
	}
	free(proxy);
}

sid_error_t sid_instproxy_list_apps(sid_instproxy_t *proxy, plist_t *apps)
{
	instproxy_error_t error;

	if (!proxy || !apps) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_list_apps: invalid argument");
	}
	*apps = NULL;

	error = instproxy_browse(proxy->client, NULL, apps);
	if (error != INSTPROXY_E_SUCCESS) {
		*apps = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "could not list applications: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_lookup(sid_instproxy_t *proxy,
                                 const char *const *bundle_ids,
                                 plist_t *result)
{
	instproxy_error_t error;

	if (!proxy || !bundle_ids || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_lookup: invalid argument");
	}
	*result = NULL;

	error = instproxy_lookup(proxy->client, (const char **)bundle_ids, NULL, result);
	if (error != INSTPROXY_E_SUCCESS) {
		*result = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "application lookup failed: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

static sid_error_t instproxy_package(instproxy_client_t client,
                                     const char *package_path,
                                     sid_log_cb_t log,
                                     void *user,
                                     int upgrade)
{
	struct instproxy_log_bridge bridge;
	instproxy_error_t error;

	bridge.log = log;
	bridge.user = user;

	if (upgrade) {
		error = instproxy_upgrade(client, package_path, NULL, instproxy_status_bridge, &bridge);
	} else {
		error = instproxy_install(client, package_path, NULL, instproxy_status_bridge, &bridge);
	}
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not %s %s: %s (%d)",
		                upgrade ? "upgrade" : "install", package_path,
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_install(sid_instproxy_t *proxy,
                                  const char *package_path,
                                  sid_log_cb_t log,
                                  void *user)
{
	if (!proxy || !package_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_install: invalid argument");
	}
	return instproxy_package(proxy->client, package_path, log, user, 0);
}

sid_error_t sid_instproxy_upgrade(sid_instproxy_t *proxy,
                                  const char *package_path,
                                  sid_log_cb_t log,
                                  void *user)
{
	if (!proxy || !package_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_upgrade: invalid argument");
	}
	return instproxy_package(proxy->client, package_path, log, user, 1);
}

sid_error_t sid_instproxy_uninstall(sid_instproxy_t *proxy,
                                    const char *bundle_id,
                                    sid_log_cb_t log,
                                    void *user)
{
	struct instproxy_log_bridge bridge;
	instproxy_error_t error;

	if (!proxy || !bundle_id) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_uninstall: invalid argument");
	}

	bridge.log = log;
	bridge.user = user;
	error = instproxy_uninstall(proxy->client, bundle_id, NULL, instproxy_status_bridge, &bridge);
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not uninstall %s: %s (%d)",
		                bundle_id, sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_get_path(sid_instproxy_t *proxy,
                                   const char *bundle_id,
                                   char **path)
{
	instproxy_error_t error;

	if (!proxy || !bundle_id || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_get_path: invalid argument");
	}
	*path = NULL;

	error = instproxy_client_get_path_for_bundle_identifier(proxy->client, bundle_id, path);
	if (error != INSTPROXY_E_SUCCESS) {
		*path = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "could not resolve the container of %s: %s (%d)",
		                bundle_id, sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_check_capabilities(sid_instproxy_t *proxy,
                                             const char *const *capabilities,
                                             plist_t *result)
{
	instproxy_error_t error;

	if (!proxy || !capabilities || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_check_capabilities: invalid argument");
	}
	*result = NULL;

	error = instproxy_check_capabilities_match(proxy->client, (const char **)capabilities, NULL, result);
	if (error != INSTPROXY_E_SUCCESS) {
		*result = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "capability check failed: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}
