/**
 * @file simpleidevice/misagent.h
 * @brief Provisioning profile management (com.apple.misagent).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_MISAGENT_H
#define SIMPLEIDEVICE_MISAGENT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open misagent connection. */
typedef struct sid_misagent sid_misagent_t;

/** Opens com.apple.misagent. */
SIMPLEIDEVICE_API sid_error_t sid_misagent_new(sid_device_t *device,
                                               sid_misagent_t **misagent);

/** Frees a misagent connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_misagent_free(sid_misagent_t *misagent);

/**
 * Installs a provisioning profile.
 *
 * @param profile raw .mobileprovision bytes
 * @param size    length of @p profile
 */
SIMPLEIDEVICE_API sid_error_t sid_misagent_install(sid_misagent_t *misagent,
                                                   const void *profile,
                                                   size_t size);

/** Removes the provisioning profile with the given UUID. */
SIMPLEIDEVICE_API sid_error_t sid_misagent_remove(sid_misagent_t *misagent,
                                                  const char *profile_id);

/**
 * Retrieves all installed provisioning profiles (iOS 9.3 or higher).
 *
 * @param profiles set to a plist array of profile data; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_misagent_copy_all(sid_misagent_t *misagent,
                                                    plist_t *profiles);

/**
 * Retrieves the installed provisioning profile (iOS 9.2.1 or below).
 *
 * @param profiles set to a plist array of profile data; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_misagent_copy(sid_misagent_t *misagent,
                                                plist_t *profiles);

/** Status code from the last request, or -1 when @p misagent is NULL. */
SIMPLEIDEVICE_API int sid_misagent_status(const sid_misagent_t *misagent);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_MISAGENT_H */
