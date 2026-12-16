/**
 * @file simpleidevice/heartbeat.h
 * @brief Heartbeat keep-alive service (com.apple.mobile.heartbeat).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_HEARTBEAT_H
#define SIMPLEIDEVICE_HEARTBEAT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open heartbeat connection. */
typedef struct sid_heartbeat sid_heartbeat_t;

/** Opens com.apple.mobile.heartbeat. */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_new(sid_device_t *device,
                                                sid_heartbeat_t **heartbeat);

/** Frees a heartbeat connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_heartbeat_free(sid_heartbeat_t *heartbeat);

/** Sends a raw plist to the heartbeat service. */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_send(sid_heartbeat_t *heartbeat,
                                                 plist_t plist);

/**
 * Receives a raw plist from the heartbeat service.
 *
 * @param timeout_ms wait timeout in milliseconds (0 = 1000)
 * @param plist      set to the received plist; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_receive(sid_heartbeat_t *heartbeat,
                                                    uint32_t timeout_ms,
                                                    plist_t *plist);

/**
 * Waits for a "Marco" message and reads its interval.
 *
 * @param timeout_ms wait timeout in milliseconds (0 = device default, 1000)
 * @param interval   set to the interval in seconds
 */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_get_marco(sid_heartbeat_t *heartbeat,
                                                      uint32_t timeout_ms,
                                                      uint64_t *interval);

/** Sends the "Polo" reply. */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_send_polo(sid_heartbeat_t *heartbeat);

/**
 * Performs one full Marco/Polo exchange.
 *
 * Equivalent to sid_heartbeat_get_marco() followed by
 * sid_heartbeat_send_polo().
 */
SIMPLEIDEVICE_API sid_error_t sid_heartbeat_perform(sid_heartbeat_t *heartbeat,
                                                    uint32_t timeout_ms,
                                                    uint64_t *interval);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_HEARTBEAT_H */
