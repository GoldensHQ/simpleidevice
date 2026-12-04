/**
 * @file simpleidevice/screenshot.h
 * @brief Device screenshots.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_SCREENSHOT_H
#define SIMPLEIDEVICE_SCREENSHOT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open screenshotr connection. */
typedef struct sid_screenshot sid_screenshot_t;

/** Opens com.apple.mobile.screenshotr. */
SIMPLEIDEVICE_API sid_error_t sid_screenshot_new(sid_device_t *device,
                                                 sid_screenshot_t **screenshot);

/** Frees a screenshot connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_screenshot_free(sid_screenshot_t *screenshot);

/** Takes a screenshot; the PNG buffer is malloc'd (free with sid_free()). */
SIMPLEIDEVICE_API sid_error_t sid_screenshot_take(sid_screenshot_t *screenshot,
                                                  void **png,
                                                  uint64_t *size);

/** Takes a screenshot and writes it to a local file. */
SIMPLEIDEVICE_API sid_error_t sid_screenshot_save(sid_screenshot_t *screenshot,
                                                  const char *local_path);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_SCREENSHOT_H */
