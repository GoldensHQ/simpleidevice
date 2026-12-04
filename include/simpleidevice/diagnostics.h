/**
 * @file simpleidevice/diagnostics.h
 * @brief Battery, IORegistry and power actions.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_DIAGNOSTICS_H
#define SIMPLEIDEVICE_DIAGNOSTICS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open diagnostics_relay connection. */
typedef struct sid_diagnostics sid_diagnostics_t;

/** Opens com.apple.mobile.diagnostics_relay. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_new(sid_device_t *device,
                                                  sid_diagnostics_t **diagnostics);

/** Frees a diagnostics connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_diagnostics_free(sid_diagnostics_t *diagnostics);

/**
 * Requests a diagnostics blob.
 *
 * @param type e.g. "All", "Battery", "GasGauge", "NAND", "WiFi"
 */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_request(sid_diagnostics_t *diagnostics,
                                                      const char *type,
                                                      plist_t *result);

/** Reads the battery information dictionary. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_battery(sid_diagnostics_t *diagnostics,
                                                      plist_t *result);

/** Reads a MobileGestalt dictionary for the given keys (NULL = all). */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_mobilegestalt(sid_diagnostics_t *diagnostics,
                                                            plist_t keys,
                                                            plist_t *result);

/** Reads one IORegistry entry, optionally filtered by class. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_ioregistry_entry(sid_diagnostics_t *diagnostics,
                                                               const char *entry,
                                                               const char *entry_class,
                                                               plist_t *result);

/** Reads a whole IORegistry plane (e.g. "IOService"). */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_ioregistry_plane(sid_diagnostics_t *diagnostics,
                                                               const char *plane,
                                                               plist_t *result);

/** Reboots the device. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_restart(sid_diagnostics_t *diagnostics,
                                                      int display_message);

/** Shuts the device down. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_shutdown(sid_diagnostics_t *diagnostics,
                                                       int display_message);

/** Puts the device to sleep. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_sleep(sid_diagnostics_t *diagnostics);

/** Closes the diagnostics session cleanly. */
SIMPLEIDEVICE_API sid_error_t sid_diagnostics_goodbye(sid_diagnostics_t *diagnostics);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_DIAGNOSTICS_H */
