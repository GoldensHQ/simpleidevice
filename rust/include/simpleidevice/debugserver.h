/**
 * @file simpleidevice/debugserver.h
 * @brief Debug server and GDB remote commands (com.apple.debugserver).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_DEBUGSERVER_H
#define SIMPLEIDEVICE_DEBUGSERVER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open debugserver connection. */
typedef struct sid_debugserver sid_debugserver_t;

/**
 * Opens the debug server service.
 *
 * Tries com.apple.debugserver.DVTSecureSocketProxy first and falls back to
 * com.apple.debugserver.
 */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_new(sid_device_t *device,
                                                  sid_debugserver_t **debugserver);

/**
 * Opens a specific debug service.
 *
 * Use this for alternate service names such as
 * "com.apple.internal.dt.remote.debugproxy".
 */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_new_service(sid_device_t *device,
                                                          const char *service_name,
                                                          sid_debugserver_t **debugserver);

/** Frees a debugserver connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_debugserver_free(sid_debugserver_t *debugserver);

/**
 * Sends one debug server command and reads its reply.
 *
 * @param name     command text, for example "D" or "vAttach;1a2b"
 * @param argv     optional arguments (may be NULL when @p argc is 0)
 * @param argc     number of arguments
 * @param response optional reply string (malloc'd; free with sid_free())
 */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_send_command(sid_debugserver_t *debugserver,
                                                           const char *name,
                                                           const char *const *argv,
                                                           size_t argc,
                                                           char **response);

/**
 * Sets the argv used to launch a process ("A" command).
 *
 * @param argv     arguments; the first entry is the executable path
 * @param argc     number of arguments (must be greater than 0)
 * @param response optional reply string (malloc'd; free with sid_free())
 */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_set_argv(sid_debugserver_t *debugserver,
                                                       const char *const *argv,
                                                       size_t argc,
                                                       char **response);

/**
 * Sets one environment variable ("QEnvironmentHexEncoded:" command).
 *
 * @param env      "KEY=VALUE"
 * @param response optional reply string (malloc'd; free with sid_free())
 */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_set_environment(sid_debugserver_t *debugserver,
                                                              const char *env,
                                                              char **response);

/** Enables (1) or disables (0) packet acknowledgement mode. */
SIMPLEIDEVICE_API sid_error_t sid_debugserver_set_ack_mode(sid_debugserver_t *debugserver,
                                                           int enabled);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_DEBUGSERVER_H */
