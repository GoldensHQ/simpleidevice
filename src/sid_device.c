/*
 * device.c
 * Device discovery, pairing and lockdown values.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "idevice.h"
#include "sid_internal.h"
#include "sid_rsd.h"
#include "sid_tunnel.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <stdio.h>

#include <stdlib.h>
#include <string.h>

#define SID_LABEL "simpleidevice"

static pthread_mutex_t sid_guard_registry = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sid_guard_drained = PTHREAD_COND_INITIALIZER;

void sid_guard_init(sid_guard_t *guard)
{
	pthread_mutexattr_t attributes;

	pthread_mutexattr_init(&attributes);
	pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&guard->mutex, &attributes);
	pthread_mutexattr_destroy(&attributes);
	guard->users = 1;
	guard->closing = 0;
}

int sid_guard_enter(sid_guard_t *guard)
{
	pthread_mutex_lock(&sid_guard_registry);
	if (guard->closing) {
		pthread_mutex_unlock(&sid_guard_registry);
		return 0;
	}
	guard->users++;
	pthread_mutex_unlock(&sid_guard_registry);

	pthread_mutex_lock(&guard->mutex);

	pthread_mutex_lock(&sid_guard_registry);
	if (guard->closing) {
		pthread_mutex_unlock(&sid_guard_registry);
		pthread_mutex_unlock(&guard->mutex);
		pthread_mutex_lock(&sid_guard_registry);
		if (--guard->users == 0 && guard->closing) {
			pthread_cond_broadcast(&sid_guard_drained);
		}
		pthread_mutex_unlock(&sid_guard_registry);
		return 0;
	}
	pthread_mutex_unlock(&sid_guard_registry);
	return 1;
}

void sid_guard_leave(sid_guard_t *guard)
{
	pthread_mutex_unlock(&guard->mutex);
	pthread_mutex_lock(&sid_guard_registry);
	if (--guard->users == 0 && guard->closing) {
		pthread_cond_broadcast(&sid_guard_drained);
	}
	pthread_mutex_unlock(&sid_guard_registry);
}

void sid_guard_close(sid_guard_t *guard)
{
	pthread_mutex_lock(&sid_guard_registry);
	guard->closing = 1;
	guard->users--;
	while (guard->users > 0) {
		pthread_cond_wait(&sid_guard_drained, &sid_guard_registry);
	}
	pthread_mutex_unlock(&sid_guard_registry);
}

void sid_guard_destroy(sid_guard_t *guard)
{
	pthread_mutex_destroy(&guard->mutex);
}

void sid_guard_scope_release(sid_guard_scope_t *scope)
{
	if (scope->active) {
		scope->active = 0;
		sid_guard_leave(scope->guard);
	}
}

struct sid_device_list {
	char **udids;
	sid_connection_t *connections;
	size_t count;
};

static sid_connection_t map_connection(enum idevice_connection_type type)
{
	return (type == CONNECTION_NETWORK) ? SID_CONNECTION_NETWORK : SID_CONNECTION_USB;
}

static int connection_options(sid_connection_t connection)
{
	switch (connection) {
	case SID_CONNECTION_USB:
		return IDEVICE_LOOKUP_USBMUX;
	case SID_CONNECTION_NETWORK:
		return IDEVICE_LOOKUP_NETWORK;
	case SID_CONNECTION_ANY:
	default:
		return IDEVICE_LOOKUP_USBMUX | IDEVICE_LOOKUP_NETWORK;
	}
}

sid_error_t sid_device_list_new(sid_device_list_t **list)
{
	idevice_info_t *native = NULL;
	int count = 0;
	int index;
	idevice_error_t error;
	sid_device_list_t *result;

	if (!list) {
		return sid_fail(SID_E_INVALID_ARG, "sid_device_list_new: list is NULL");
	}
	*list = NULL;

	error = idevice_get_device_list_extended(&native, &count);
	if (error != IDEVICE_E_SUCCESS) {
		return sid_fail(sid_map_idevice_error(error),
		                "device discovery failed: %s (%d)",
		                idevice_strerror(error), (int)error);
	}

	result = (sid_device_list_t *)calloc(1, sizeof(struct sid_device_list));
	if (!result) {
		idevice_device_list_extended_free(native);
		return sid_fail(SID_E_NO_MEMORY, "device list allocation failed");
	}

	if (count > 0) {
		result->udids = (char **)calloc((size_t)count, sizeof(char *));
		result->connections = (sid_connection_t *)calloc((size_t)count, sizeof(sid_connection_t));
		if (!result->udids || !result->connections) {
			free(result->udids);
			free(result->connections);
			free(result);
			idevice_device_list_extended_free(native);
			return sid_fail(SID_E_NO_MEMORY, "device list allocation failed");
		}
	}

	for (index = 0; index < count; index++) {
		idevice_info_t info = native[index];

		if (!info->udid) {
			continue;
		}
		result->udids[result->count] = strdup(info->udid);
		if (!result->udids[result->count]) {
			sid_device_list_free(result);
			idevice_device_list_extended_free(native);
			return sid_fail(SID_E_NO_MEMORY, "device list allocation failed");
		}
		result->connections[result->count] = map_connection(info->conn_type);
		result->count++;
	}

	idevice_device_list_extended_free(native);
	*list = result;
	return SID_E_SUCCESS;
}

void sid_device_list_free(sid_device_list_t *list)
{
	size_t index;

	if (!list) {
		return;
	}
	for (index = 0; index < list->count; index++) {
		free(list->udids[index]);
	}
	free(list->udids);
	free(list->connections);
	free(list);
}

size_t sid_device_list_count(const sid_device_list_t *list)
{
	return list ? list->count : 0;
}

sid_error_t sid_device_list_get(const sid_device_list_t *list,
                                size_t index,
                                const char **udid,
                                sid_connection_t *connection)
{
	if (!list) {
		return sid_fail(SID_E_INVALID_ARG, "sid_device_list_get: list is NULL");
	}
	if (index >= list->count) {
		return sid_fail(SID_E_NOT_FOUND, "device index %lu is out of range",
		                (unsigned long)index);
	}
	if (udid) {
		*udid = list->udids[index];
	}
	if (connection) {
		*connection = list->connections[index];
	}
	return SID_E_SUCCESS;
}

size_t sid_device_list_find(const sid_device_list_t *list, const char *udid)
{
	size_t index;

	if (!list || !udid) {
		return (size_t)-1;
	}
	for (index = 0; index < list->count; index++) {
		if (strcmp(list->udids[index], udid) == 0) {
			return index;
		}
	}
	return (size_t)-1;
}

sid_error_t sid_device_new(sid_device_t **device,
                           const char *udid,
                           sid_connection_t connection)
{
	sid_device_t *result;
	idevice_error_t error;
	char *native_udid = NULL;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_device_new: device is NULL");
	}
	*device = NULL;

	result = (sid_device_t *)calloc(1, sizeof(struct sid_device));
	if (!result) {
		return sid_fail(SID_E_NO_MEMORY, "device allocation failed");
	}

	error = idevice_new_with_options(&result->native, udid, connection_options(connection));
	if (error != IDEVICE_E_SUCCESS) {
		free(result);
		return sid_fail(sid_map_idevice_error(error),
		                "no device%s%s: %s (%d)",
		                udid ? " with udid " : "",
		                udid ? udid : "",
		                idevice_strerror(error), (int)error);
	}

	error = idevice_get_udid(result->native, &native_udid);
	if (error != IDEVICE_E_SUCCESS || !native_udid) {
		idevice_free(result->native);
		free(result);
		return sid_fail(sid_map_idevice_error(error), "could not read the device UDID");
	}
	result->udid = native_udid;
	result->connection = (connection == SID_CONNECTION_NETWORK) ? SID_CONNECTION_NETWORK
	                                                            : SID_CONNECTION_USB;
	sid_guard_init(&result->guard);

	*device = result;
	return SID_E_SUCCESS;
}

void sid_device_free(sid_device_t *device)
{
	if (!device) {
		return;
	}
	sid_guard_close(&device->guard);
	if (device->lockdown) {
		lockdownd_client_free(device->lockdown);
	}
	if (device->native) {
		idevice_free(device->native);
	}
	if (device->rsd) {
		sid_rsd_free((sid_rsd_t *)device->rsd);
	}
	free(device->udid);
	sid_guard_destroy(&device->guard);
	free(device);
}

sid_error_t sid_device_new_rsd(sid_tunnel_t *tunnel, sid_device_t **device)
{
	sid_device_t *result;
	sid_rsd_t *rsd = NULL;
	sid_error_t error;
	idevice_t native;
	const char *udid;
	const char *product_type;

	if (!tunnel || !device) {
		if (tunnel) {
			sid_tunnel_free(tunnel);
		}
		return sid_fail(SID_E_INVALID_ARG, "sid_device_new_rsd: invalid argument");
	}
	*device = NULL;
	error = sid_rsd_connect(tunnel, &rsd);
	if (error != SID_E_SUCCESS) {
		sid_tunnel_free(tunnel);
		return error;
	}
	udid = sid_rsd_udid(rsd);
	product_type = sid_rsd_product_type(rsd);
	result = (sid_device_t *)calloc(1, sizeof(struct sid_device));
	if (!result) {
		sid_rsd_free(rsd);
		return sid_fail(SID_E_NO_MEMORY, "device allocation failed");
	}
	native = (idevice_t)calloc(1, sizeof(struct idevice_private));
	if (!native) {
		sid_rsd_free(rsd);
		free(result);
		return sid_fail(SID_E_NO_MEMORY, "native device allocation failed");
	}
	result->udid = strdup(udid ? udid : "");
	native->udid = strdup(udid ? udid : "");
	if (!result->udid || !native->udid) {
		free(result->udid);
		free(native->udid);
		free(native);
		sid_rsd_free(rsd);
		free(result);
		return sid_fail(SID_E_NO_MEMORY, "device UDID allocation failed");
	}
	if (product_type && strstr(product_type, "iPhone")) {
		native->device_class = DEVICE_CLASS_IPHONE;
	} else if (product_type && strstr(product_type, "iPad")) {
		native->device_class = DEVICE_CLASS_IPAD;
	} else if (product_type && strstr(product_type, "iPod")) {
		native->device_class = DEVICE_CLASS_IPOD;
	} else if (product_type && strstr(product_type, "Watch")) {
		native->device_class = DEVICE_CLASS_WATCH;
	} else if (product_type && strstr(product_type, "AppleTV")) {
		native->device_class = DEVICE_CLASS_APPLETV;
	} else {
		native->device_class = DEVICE_CLASS_UNKNOWN;
	}
	native->conn_type = CONNECTION_USBMUXD;
	native->version = IDEVICE_DEVICE_VERSION(17, 0, 0);
	idevice_set_custom_transport(native, sid_rsd_custom_ops(), rsd);
	result->native = native;
	result->connection = SID_CONNECTION_NETWORK;
	result->rsd = rsd;
	sid_guard_init(&result->guard);
	*device = result;
	return SID_E_SUCCESS;
}

sid_error_t sid_device_new_tcp(const char *host,
                               uint16_t port,
                               const sid_pair_record_t *pair_record,
                               sid_device_t **device)
{
	sid_device_t *result;
	idevice_t native;
	struct addrinfo hints;
	struct addrinfo *results = NULL;
	struct sockaddr_storage storage;
	size_t addrlen;
	char port_text[16];
	plist_t record;

	if (!host || !device || port == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_device_new_tcp: invalid argument");
	}
	*device = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(port_text, sizeof(port_text), "%u", (unsigned)port);
	if (getaddrinfo(host, port_text, &hints, &results) != 0 || !results) {
		return sid_fail(SID_E_CONNECTION, "could not resolve %s", host);
	}
	memcpy(&storage, results->ai_addr, results->ai_addrlen);
	addrlen = results->ai_addrlen;
	freeaddrinfo(results);

	result = (sid_device_t *)calloc(1, sizeof(struct sid_device));
	native = (idevice_t)calloc(1, sizeof(struct idevice_private));
	if (!result || !native) {
		free(result);
		free(native);
		return sid_fail(SID_E_NO_MEMORY, "device allocation failed");
	}
	native->udid = strdup("");
	result->udid = strdup("");
	native->conn_data = malloc(addrlen);
	if (!native->udid || !result->udid || !native->conn_data) {
		free(native->udid);
		free(result->udid);
		free(native->conn_data);
		free(native);
		free(result);
		return sid_fail(SID_E_NO_MEMORY, "device allocation failed");
	}
	memcpy(native->conn_data, &storage, addrlen);
	native->conn_type = CONNECTION_NETWORK;
	native->version = 0;
	native->device_class = 0;
	if (pair_record) {
		record = sid_pair_record_plist(pair_record);
		if (record) {
			idevice_set_pair_record(native, record);
		}
	}
	result->native = native;
	result->connection = SID_CONNECTION_NETWORK;
	sid_guard_init(&result->guard);
	*device = result;
	return SID_E_SUCCESS;
}

const char *sid_device_udid(const sid_device_t *device)
{
	if (!device) {
		return NULL;
	}
	SID_GUARD_ACQUIRE(((sid_device_t *)device)->guard, NULL);
	return device->udid;
}

sid_connection_t sid_device_connection(const sid_device_t *device)
{
	if (!device) {
		return SID_CONNECTION_ANY;
	}
	SID_GUARD_ACQUIRE(((sid_device_t *)device)->guard, SID_CONNECTION_ANY);
	return device->connection;
}

idevice_t sid_device_native(sid_device_t *device)
{
	if (!device) {
		return NULL;
	}
	SID_GUARD_ACQUIRE(device->guard, NULL);
	return device->native;
}

sid_error_t sid_device_ensure_lockdown(sid_device_t *device)
{
	lockdownd_error_t error;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return SID_E_SUCCESS;
	}
	if (device->lockdown) {
		return SID_E_SUCCESS;
	}
	error = lockdownd_client_new_with_handshake(device->native, &device->lockdown, SID_LABEL);
	if (error != LOCKDOWN_E_SUCCESS) {
		device->lockdown = NULL;
		return sid_fail(sid_map_lockdown_error(error),
		                "could not open a lockdown session: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_ensure_lockdown_raw(sid_device_t *device)
{
	lockdownd_error_t error;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return SID_E_SUCCESS;
	}
	if (device->lockdown) {
		return SID_E_SUCCESS;
	}
	error = lockdownd_client_new(device->native, &device->lockdown, SID_LABEL);
	if (error != LOCKDOWN_E_SUCCESS) {
		device->lockdown = NULL;
		return sid_fail(sid_map_lockdown_error(error),
		                "could not open a lockdown connection: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

static const char *rsd_service_for_identifier(const char *identifier)
{
	static const struct {
		const char *classic;
		const char *rsd;
	} mapping[] = {
		{ AFC_SERVICE_NAME, "com.apple.afc.shim.remote" },
		{ "com.apple.mobile.installation_proxy", "com.apple.mobile.installation_proxy.shim.remote" },
		{ "com.apple.mobile.house_arrest", "com.apple.mobile.house_arrest.shim.remote" },
		{ "com.apple.mobile.diagnostics_relay", "com.apple.mobile.diagnostics_relay.shim.remote" },
		{ "com.apple.springboardservices", "com.apple.springboardservices.shim.remote" },
		{ "com.apple.mobile.screenshotr", "com.apple.mobile.screenshotr.shim.remote" },
		{ "com.apple.syslog_relay", "com.apple.syslog_relay.shim.remote" },
		{ "com.apple.mobile.notification_proxy", "com.apple.mobile.notification_proxy.shim.remote" },
		{ MISAGENT_SERVICE_NAME, "com.apple.misagent.shim.remote" },
		{ MOBILE_IMAGE_MOUNTER_SERVICE_NAME, "com.apple.mobile.mobile_image_mounter.shim.remote" },
		{ HEARTBEAT_SERVICE_NAME, "com.apple.mobile.heartbeat.shim.remote" },
		{ "com.apple.mobilebackup2", "com.apple.mobilebackup2.shim.remote" },
		{ "com.apple.mobile.lockdown", "com.apple.mobile.lockdown.remote.trusted" },
		{ NULL, NULL }
	};
	size_t i;
	for (i = 0; mapping[i].classic; i++) {
		if (strcmp(identifier, mapping[i].classic) == 0) {
			return mapping[i].rsd;
		}
	}
	return identifier;
}

sid_error_t sid_device_take_service(sid_device_t *device,
                                    const char *identifier,
                                    int escrow_bag,
                                    lockdownd_service_descriptor_t *service)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!service) {
		return sid_fail(SID_E_INVALID_ARG, "service output is NULL");
	}
	*service = NULL;
	if (!identifier) {
		return sid_fail(SID_E_INVALID_ARG, "service identifier is NULL");
	}
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));

	if (device->rsd) {
		const char *rsd_name = rsd_service_for_identifier(identifier);
		uint16_t port = 0;
		lockdownd_service_descriptor_t descriptor;
		(void)escrow_bag;
		if (sid_rsd_service_port((sid_rsd_t *)device->rsd, rsd_name, &port) != 0) {
			return sid_fail(SID_E_NOT_FOUND, "RSD service %s is not available", rsd_name);
		}
		descriptor = (lockdownd_service_descriptor_t)calloc(1, sizeof(struct lockdownd_service_descriptor));
		if (!descriptor) {
			return sid_fail(SID_E_NO_MEMORY, "service descriptor allocation failed");
		}
		descriptor->port = port;
		descriptor->ssl_enabled = 0;
		descriptor->identifier = strdup(rsd_name);
		if (!descriptor->identifier) {
			free(descriptor);
			return sid_fail(SID_E_NO_MEMORY, "service descriptor allocation failed");
		}
		*service = descriptor;
		return SID_E_SUCCESS;
	}

	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	if (escrow_bag) {
		error = lockdownd_start_service_with_escrow_bag(device->lockdown, identifier, service);
	} else {
		error = lockdownd_start_service(device->lockdown, identifier, service);
	}
	if (error != LOCKDOWN_E_SUCCESS || !*service) {
		*service = NULL;
		return sid_fail(sid_map_lockdown_error(error),
		                "could not start service %s: %s (%d)",
		                identifier, lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_get_value(sid_device_t *device,
                                 const char *domain,
                                 const char *key,
                                 plist_t *value)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!value) {
		return sid_fail(SID_E_INVALID_ARG, "value output is NULL");
	}
	*value = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return sid_rsd_lockdown_get_value((sid_rsd_t *)device->rsd, domain, key, value);
	}

	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = lockdownd_get_value(device->lockdown, domain, key, value);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not read %s%s%s: %s (%d)",
		                domain ? domain : "lockdown",
		                key ? " / " : "",
		                key ? key : "",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_set_value(sid_device_t *device,
                                 const char *domain,
                                 const char *key,
                                 plist_t value)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!value) {
		return sid_fail(SID_E_INVALID_ARG, "value is NULL");
	}
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return sid_rsd_lockdown_set_value((sid_rsd_t *)device->rsd, domain, key, value);
	}
	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_set_value(device->lockdown, domain, key, value);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not write %s%s%s: %s (%d)",
		                domain ? domain : "lockdown",
		                key ? " / " : "",
		                key ? key : "",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_remove_value(sid_device_t *device,
                                    const char *domain,
                                    const char *key)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return sid_rsd_lockdown_remove_value((sid_rsd_t *)device->rsd, domain, key);
	}
	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_remove_value(device->lockdown, domain, key);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not remove %s%s%s: %s (%d)",
		                domain ? domain : "lockdown",
		                key ? " / " : "",
		                key ? key : "",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_get_info(sid_device_t *device, plist_t *info)
{
	return sid_device_get_value(device, NULL, NULL, info);
}

sid_error_t sid_device_query_type(sid_device_t *device, char **type)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!type) {
		return sid_fail(SID_E_INVALID_ARG, "type output is NULL");
	}
	*type = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		*type = strdup("com.apple.mobile.lockdown");
		return *type ? SID_E_SUCCESS : sid_fail(SID_E_NO_MEMORY, "type allocation failed");
	}

	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_query_type(device->lockdown, type);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not query the device type: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_start_service(sid_device_t *device,
                                     const char *identifier,
                                     uint16_t *port,
                                     uint8_t *ssl_enabled)
{
	lockdownd_service_descriptor_t service = NULL;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	result = sid_device_take_service(device, identifier, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (port) {
		*port = service->port;
	}
	if (ssl_enabled) {
		*ssl_enabled = service->ssl_enabled;
	}
	lockdownd_service_descriptor_free(service);
	return SID_E_SUCCESS;
}

sid_error_t sid_device_start_service_with_escrow_bag(sid_device_t *device,
                                                     const char *identifier,
                                                     uint16_t *port,
                                                     uint8_t *ssl_enabled)
{
	lockdownd_service_descriptor_t service = NULL;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	result = sid_device_take_service(device, identifier, 1, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (port) {
		*port = service->port;
	}
	if (ssl_enabled) {
		*ssl_enabled = service->ssl_enabled;
	}
	lockdownd_service_descriptor_free(service);
	return SID_E_SUCCESS;
}

/* Drops a handshaked client so pair/unpair can start from a raw one. */
static void reset_lockdown(sid_device_t *device)
{
	if (device->lockdown) {
		lockdownd_client_free(device->lockdown);
		device->lockdown = NULL;
	}
}

sid_error_t sid_device_pair(sid_device_t *device)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return SID_E_SUCCESS;
	}
	reset_lockdown(device);
	result = sid_device_ensure_lockdown_raw(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_pair(device->lockdown, NULL);
	reset_lockdown(device);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "pairing failed: %s (%d) — unlock the device and accept the Trust prompt",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_validate_pair(sid_device_t *device)
{
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return SID_E_SUCCESS;
	}
	reset_lockdown(device);
	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return sid_fail(result, "pairing validation failed: %s",
		                sid_last_error() ? sid_last_error() : sid_strerror(result));
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_unpair(sid_device_t *device)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return sid_fail(SID_E_NOT_SUPPORTED, "unpair is not available over RSD");
	}
	reset_lockdown(device);
	result = sid_device_ensure_lockdown_raw(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_unpair(device->lockdown, NULL);
	reset_lockdown(device);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "unpair failed: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_is_paired(sid_device_t *device, int *paired)
{
	lockdownd_client_t probe = NULL;
	lockdownd_error_t error;

	if (!paired) {
		return sid_fail(SID_E_INVALID_ARG, "paired output is NULL");
	}
	*paired = 0;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		*paired = 1;
		return SID_E_SUCCESS;
	}

	error = lockdownd_client_new_with_handshake(device->native, &probe, SID_LABEL);
	if (probe) {
		lockdownd_client_free(probe);
	}
	if (error == LOCKDOWN_E_SUCCESS) {
		*paired = 1;
		return SID_E_SUCCESS;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_start_session(sid_device_t *device,
                                     const char *host_id,
                                     char **session_id,
                                     int *ssl_enabled)
{
	lockdownd_error_t error;
	sid_error_t result;

	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "device handle is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	if (device->rsd) {
		return sid_fail(SID_E_NOT_SUPPORTED, "lockdown sessions are not used over RSD");
	}
	result = sid_device_ensure_lockdown(device);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = lockdownd_start_session(device->lockdown, host_id, session_id, ssl_enabled);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not start a lockdown session: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_device_stop_session(sid_device_t *device, const char *session_id)
{
	lockdownd_error_t error;

	if (!device || !device->lockdown) {
		return sid_fail(SID_E_INVALID_ARG, "no lockdown session is open");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));
	error = lockdownd_stop_session(device->lockdown, session_id);
	if (error != LOCKDOWN_E_SUCCESS) {
		return sid_fail(sid_map_lockdown_error(error),
		                "could not stop the lockdown session: %s (%d)",
		                lockdownd_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}
