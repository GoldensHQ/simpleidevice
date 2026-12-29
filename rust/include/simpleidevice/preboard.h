#ifndef SIMPLEIDEVICE_PREBOARD_H
#define SIMPLEIDEVICE_PREBOARD_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

typedef struct sid_preboard sid_preboard_t;

SIMPLEIDEVICE_API sid_error_t sid_preboard_new(sid_device_t *device, sid_preboard_t **preboard);
SIMPLEIDEVICE_API void sid_preboard_free(sid_preboard_t *preboard);
SIMPLEIDEVICE_API sid_error_t sid_preboard_create_stashbag(sid_preboard_t *preboard, plist_t manifest);
SIMPLEIDEVICE_API sid_error_t sid_preboard_commit_stashbag(sid_preboard_t *preboard, plist_t manifest);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_PREBOARD_H */
