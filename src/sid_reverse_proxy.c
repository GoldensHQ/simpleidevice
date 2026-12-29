#include "sid_internal.h"

#include <stdlib.h>

#include <libimobiledevice/reverse_proxy.h>

static reverse_proxy_client_t reverse_proxy_client = NULL;

sid_error_t sid_reverse_proxy_start(sid_device_t *device, int port)
{
	reverse_proxy_error_t error;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_reverse_proxy_start: device is NULL");
	}
	if (reverse_proxy_client) {
		return sid_fail(SID_E_ALREADY_EXISTS, "reverse proxy is already running");
	}

	if (port <= 0) {
		port = REVERSE_PROXY_DEFAULT_PORT;
	}

	error = reverse_proxy_client_create_with_port(sid_device_native(device), &reverse_proxy_client, (uint16_t)port);
	if (error != REVERSE_PROXY_E_SUCCESS) {
		reverse_proxy_client = NULL;
		return sid_fail(SID_E_UNKNOWN, "could not create reverse proxy: %d", (int)error);
	}

	error = reverse_proxy_client_start_proxy(reverse_proxy_client, 2);
	if (error != REVERSE_PROXY_E_SUCCESS) {
		reverse_proxy_client_free(reverse_proxy_client);
		reverse_proxy_client = NULL;
		return sid_fail(SID_E_UNKNOWN, "could not start reverse proxy: %d", (int)error);
	}

	return SID_E_SUCCESS;
}

sid_error_t sid_reverse_proxy_stop(void)
{
	if (!reverse_proxy_client) {
		return SID_E_SUCCESS;
	}
	reverse_proxy_client_free(reverse_proxy_client);
	reverse_proxy_client = NULL;
	return SID_E_SUCCESS;
}
