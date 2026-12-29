#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/companion_proxy.h>

struct sid_companion_proxy {
	idevice_t native;
	companion_proxy_client_t client;
};

sid_error_t sid_companion_proxy_new(sid_device_t *device, sid_companion_proxy_t **proxy)
{
	companion_proxy_client_t client = NULL;
	companion_proxy_error_t error;
	sid_companion_proxy_t *handle;

	if (!proxy) {
		return sid_fail(SID_E_INVALID_ARG, "sid_companion_proxy_new: proxy is NULL");
	}
	*proxy = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_companion_proxy_new: device is NULL");
	}

	error = companion_proxy_client_start_service(sid_device_native(device), &client, "simpleidevice");
	if (error != COMPANION_PROXY_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not open companion_proxy: %d", (int)error);
	}

	handle = (sid_companion_proxy_t *)calloc(1, sizeof(struct sid_companion_proxy));
	if (!handle) {
		companion_proxy_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "companion_proxy handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*proxy = handle;
	return SID_E_SUCCESS;
}

void sid_companion_proxy_free(sid_companion_proxy_t *proxy)
{
	if (!proxy) {
		return;
	}
	if (proxy->client) {
		companion_proxy_client_free(proxy->client);
	}
	free(proxy);
}

sid_error_t sid_companion_proxy_get_device_registry(sid_companion_proxy_t *proxy, plist_t *paired_devices)
{
	companion_proxy_error_t error;

	if (!proxy || !paired_devices) {
		return sid_fail(SID_E_INVALID_ARG, "sid_companion_proxy_get_device_registry: invalid argument");
	}
	*paired_devices = NULL;
	error = companion_proxy_get_device_registry(proxy->client, paired_devices);
	if (error != COMPANION_PROXY_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not get device registry: %d", (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_companion_proxy_get_value_from_registry(sid_companion_proxy_t *proxy, const char *companion_udid, const char *key, plist_t *value)
{
	companion_proxy_error_t error;

	if (!proxy || !companion_udid || !key || !value) {
		return sid_fail(SID_E_INVALID_ARG, "sid_companion_proxy_get_value_from_registry: invalid argument");
	}
	*value = NULL;
	error = companion_proxy_get_value_from_registry(proxy->client, companion_udid, key, value);
	if (error != COMPANION_PROXY_E_SUCCESS) {
		return sid_fail(SID_E_UNKNOWN, "could not get value from registry: %d", (int)error);
	}
	return SID_E_SUCCESS;
}
