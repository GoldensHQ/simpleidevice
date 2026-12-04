/*
 * notification_proxy.c
 * Device notifications (observe and post).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

struct sid_notification_proxy {
	idevice_t native;
	np_client_t client;
};

sid_error_t sid_notification_proxy_new(sid_device_t *device,
                                       sid_notification_proxy_t **proxy)
{
	lockdownd_service_descriptor_t service = NULL;
	np_client_t client = NULL;
	np_error_t error;
	sid_error_t result;
	sid_notification_proxy_t *handle;

	if (!proxy) {
		return sid_fail(SID_E_INVALID_ARG, "sid_notification_proxy_new: proxy is NULL");
	}
	*proxy = NULL;

	result = sid_device_take_service(device, "com.apple.mobile.notification_proxy", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = np_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != NP_E_SUCCESS) {
		return sid_fail(sid_map_np_error(error),
		                "could not open notification_proxy: %s (%d)",
		                sid_np_strerror(error), (int)error);
	}

	handle = (sid_notification_proxy_t *)calloc(1, sizeof(struct sid_notification_proxy));
	if (!handle) {
		np_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "notification_proxy handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*proxy = handle;
	return SID_E_SUCCESS;
}

void sid_notification_proxy_free(sid_notification_proxy_t *proxy)
{
	if (!proxy) {
		return;
	}
	if (proxy->client) {
		np_client_free(proxy->client);
	}
	free(proxy);
}

sid_error_t sid_notification_proxy_observe(sid_notification_proxy_t *proxy,
                                           const char *notification)
{
	np_error_t error;

	if (!proxy || !notification) {
		return sid_fail(SID_E_INVALID_ARG, "sid_notification_proxy_observe: invalid argument");
	}

	error = np_observe_notification(proxy->client, notification);
	if (error != NP_E_SUCCESS) {
		return sid_fail(sid_map_np_error(error),
		                "could not observe %s: %s (%d)",
		                notification, sid_np_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_notification_proxy_observe_many(sid_notification_proxy_t *proxy,
                                                 const char *const *notifications)
{
	np_error_t error;

	if (!proxy || !notifications) {
		return sid_fail(SID_E_INVALID_ARG, "sid_notification_proxy_observe_many: invalid argument");
	}

	error = np_observe_notifications(proxy->client, (const char **)notifications);
	if (error != NP_E_SUCCESS) {
		return sid_fail(sid_map_np_error(error),
		                "could not observe the notification list: %s (%d)",
		                sid_np_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_notification_proxy_set_callback(sid_notification_proxy_t *proxy,
                                                sid_notification_cb_t callback,
                                                void *user)
{
	np_error_t error;

	if (!proxy) {
		return sid_fail(SID_E_INVALID_ARG, "sid_notification_proxy_set_callback: proxy is NULL");
	}

	error = np_set_notify_callback(proxy->client, callback, user);
	if (error != NP_E_SUCCESS) {
		return sid_fail(sid_map_np_error(error),
		                "could not install the notification callback: %s (%d)",
		                sid_np_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_notification_proxy_post(sid_notification_proxy_t *proxy,
                                        const char *notification)
{
	np_error_t error;

	if (!proxy || !notification) {
		return sid_fail(SID_E_INVALID_ARG, "sid_notification_proxy_post: invalid argument");
	}

	error = np_post_notification(proxy->client, notification);
	if (error != NP_E_SUCCESS) {
		return sid_fail(sid_map_np_error(error),
		                "could not post %s: %s (%d)",
		                notification, sid_np_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}
