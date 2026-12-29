#ifndef SIMPLEIDEVICE_COMPANION_PROXY_H
#define SIMPLEIDEVICE_COMPANION_PROXY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

typedef struct sid_companion_proxy sid_companion_proxy_t;

SIMPLEIDEVICE_API sid_error_t sid_companion_proxy_new(sid_device_t *device, sid_companion_proxy_t **proxy);
SIMPLEIDEVICE_API void sid_companion_proxy_free(sid_companion_proxy_t *proxy);
SIMPLEIDEVICE_API sid_error_t sid_companion_proxy_get_device_registry(sid_companion_proxy_t *proxy, plist_t *paired_devices);
SIMPLEIDEVICE_API sid_error_t sid_companion_proxy_get_value_from_registry(sid_companion_proxy_t *proxy, const char *companion_udid, const char *key, plist_t *value);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_COMPANION_PROXY_H */
