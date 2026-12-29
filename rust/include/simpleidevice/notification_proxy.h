/**
 * @file simpleidevice/notification_proxy.h
 * @brief Device notifications (observe and post).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_NOTIFICATION_PROXY_H
#define SIMPLEIDEVICE_NOTIFICATION_PROXY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open notification_proxy connection. */
typedef struct sid_notification_proxy sid_notification_proxy_t;

/** Receives observed notification names. */
typedef void (*sid_notification_cb_t)(const char *notification, void *user);

/** Opens com.apple.mobile.notification_proxy. */
SIMPLEIDEVICE_API sid_error_t sid_notification_proxy_new(sid_device_t *device,
                                                         sid_notification_proxy_t **proxy);

/** Frees a notification_proxy connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_notification_proxy_free(sid_notification_proxy_t *proxy);

/** Subscribes to one notification. */
SIMPLEIDEVICE_API sid_error_t sid_notification_proxy_observe(sid_notification_proxy_t *proxy,
                                                             const char *notification);

/** Subscribes to a NULL-terminated list of notifications. */
SIMPLEIDEVICE_API sid_error_t sid_notification_proxy_observe_many(sid_notification_proxy_t *proxy,
                                                                  const char *const *notifications);

/**
 * Installs the receive callback and starts the internal receiver thread.
 *
 * Call this before observing notifications, or the device's messages will sit
 * unread in the socket.
 */
SIMPLEIDEVICE_API sid_error_t sid_notification_proxy_set_callback(sid_notification_proxy_t *proxy,
                                                                  sid_notification_cb_t callback,
                                                                  void *user);

/** Posts a notification to the device. */
SIMPLEIDEVICE_API sid_error_t sid_notification_proxy_post(sid_notification_proxy_t *proxy,
                                                          const char *notification);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_NOTIFICATION_PROXY_H */
