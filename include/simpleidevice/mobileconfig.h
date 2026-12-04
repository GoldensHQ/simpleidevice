/**
 * @file simpleidevice/mobileconfig.h
 * @brief Cloud (supervision) configuration and profiles via MCInstall.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_MOBILECONFIG_H
#define SIMPLEIDEVICE_MOBILECONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open com.apple.mobile.MCInstall connection. */
typedef struct sid_mobileconfig sid_mobileconfig_t;

/** Opens com.apple.mobile.MCInstall. */
SIMPLEIDEVICE_API sid_error_t sid_mobileconfig_new(sid_device_t *device,
                                                   sid_mobileconfig_t **mobileconfig);

/** Frees a mobile-config connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_mobileconfig_free(sid_mobileconfig_t *mobileconfig);

/**
 * Sends one request plist (``RequestType`` and its arguments) and returns the
 * device's reply, which the caller frees with plist_free().
 *
 * A reply whose ``Status`` is anything but ``Acknowledged`` is a failure: the
 * call reports the device's ``ErrorChain`` text and returns SID_E_PROTOCOL
 * (SID_E_ALREADY_EXISTS for "cloud configuration already present").
 */
SIMPLEIDEVICE_API sid_error_t sid_mobileconfig_request(sid_mobileconfig_t *mobileconfig,
                                                       plist_t request,
                                                       plist_t *response);

/**
 * Reads the cloud (supervision) configuration.
 *
 * @param configuration Receives a copy of the ``CloudConfiguration``
 *        dictionary, or NULL when the device has none set.
 */
SIMPLEIDEVICE_API sid_error_t sid_mobileconfig_get_cloud_configuration(sid_mobileconfig_t *mobileconfig,
                                                                       plist_t *configuration);

/** Writes the cloud (supervision) configuration dictionary. */
SIMPLEIDEVICE_API sid_error_t sid_mobileconfig_set_cloud_configuration(sid_mobileconfig_t *mobileconfig,
                                                                       plist_t configuration);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_MOBILECONFIG_H */
