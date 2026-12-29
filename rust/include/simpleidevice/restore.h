#ifndef SIMPLEIDEVICE_RESTORE_H
#define SIMPLEIDEVICE_RESTORE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

typedef struct sid_restore sid_restore_t;

SIMPLEIDEVICE_API sid_error_t sid_restore_new(sid_device_t *device, sid_restore_t **restore);
SIMPLEIDEVICE_API void sid_restore_free(sid_restore_t *restore);
SIMPLEIDEVICE_API sid_error_t sid_restore_query_type(sid_restore_t *restore, char **type, uint64_t *version);
SIMPLEIDEVICE_API sid_error_t sid_restore_query_value(sid_restore_t *restore, const char *key, plist_t *value);
SIMPLEIDEVICE_API sid_error_t sid_restore_send(sid_restore_t *restore, plist_t plist);
SIMPLEIDEVICE_API sid_error_t sid_restore_receive(sid_restore_t *restore, plist_t *plist);
SIMPLEIDEVICE_API sid_error_t sid_restore_start_restore(sid_restore_t *restore, plist_t options, uint64_t version);
SIMPLEIDEVICE_API sid_error_t sid_restore_reboot(sid_restore_t *restore);
SIMPLEIDEVICE_API sid_error_t sid_restore_goodbye(sid_restore_t *restore);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_RESTORE_H */
