/**
 * @file simpleidevice/syslog.h
 * @brief Live device syslog capture.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_SYSLOG_H
#define SIMPLEIDEVICE_SYSLOG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open syslog_relay connection. */
typedef struct sid_syslog sid_syslog_t;

/**
 * Receives one syslog chunk.
 *
 * @param data NUL-terminated text (not necessarily one line)
 */
typedef void (*sid_syslog_cb_t)(const char *data, void *user);

/** Opens com.apple.syslog_relay. */
SIMPLEIDEVICE_API sid_error_t sid_syslog_new(sid_device_t *device, sid_syslog_t **syslog);

/** Stops capture (if running) and frees the connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_syslog_free(sid_syslog_t *syslog);

/**
 * Starts capturing the syslog into @p callback.
 *
 * Capture runs on an internal thread, exactly like libimobiledevice's
 * syslog_relay_start_capture(); sid_syslog_stop() must be called before
 * sid_syslog_free() when a capture was started.
 */
SIMPLEIDEVICE_API sid_error_t sid_syslog_start(sid_syslog_t *syslog,
                                               sid_syslog_cb_t callback,
                                               void *user);

/** Stops a running capture. Safe to call when none is running. */
SIMPLEIDEVICE_API sid_error_t sid_syslog_stop(sid_syslog_t *syslog);

/**
 * Receives raw bytes with a timeout (no internal thread).
 *
 * Useful for embedders that own their event loop.
 */
SIMPLEIDEVICE_API sid_error_t sid_syslog_receive(sid_syslog_t *syslog,
                                                 char *buffer,
                                                 uint32_t size,
                                                 uint32_t *received,
                                                 unsigned int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_SYSLOG_H */
