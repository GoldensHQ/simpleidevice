/**
 * @file simpleidevice/springboard.h
 * @brief SpringBoard services: icon state, wallpapers, icons.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_SPRINGBOARD_H
#define SIMPLEIDEVICE_SPRINGBOARD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open springboardservices connection. */
typedef struct sid_springboard sid_springboard_t;

/** Opens com.apple.springboardservices. */
SIMPLEIDEVICE_API sid_error_t sid_springboard_new(sid_device_t *device,
                                                  sid_springboard_t **springboard);

/** Frees a SpringBoard connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_springboard_free(sid_springboard_t *springboard);

/**
 * Reads the home-screen icon state.
 *
 * @param format_version e.g. "2", or NULL for the device default
 */
SIMPLEIDEVICE_API sid_error_t sid_springboard_get_icon_state(sid_springboard_t *springboard,
                                                             const char *format_version,
                                                             plist_t *state);

/** Applies a home-screen icon state previously read with get_icon_state(). */
SIMPLEIDEVICE_API sid_error_t sid_springboard_set_icon_state(sid_springboard_t *springboard,
                                                             plist_t state);

/** Reads a bundle's icon as PNG data (caller frees with sid_free()). */
SIMPLEIDEVICE_API sid_error_t sid_springboard_get_icon_png(sid_springboard_t *springboard,
                                                           const char *bundle_id,
                                                           void **png,
                                                           uint64_t *size);

/** Reads the current home-screen wallpaper as PNG data. */
SIMPLEIDEVICE_API sid_error_t sid_springboard_get_wallpaper_png(sid_springboard_t *springboard,
                                                                void **png,
                                                                uint64_t *size);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_SPRINGBOARD_H */
