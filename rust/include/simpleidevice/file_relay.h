#ifndef SIMPLEIDEVICE_FILE_RELAY_H
#define SIMPLEIDEVICE_FILE_RELAY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

typedef struct sid_file_relay sid_file_relay_t;

SIMPLEIDEVICE_API sid_error_t sid_file_relay_new(sid_device_t *device, sid_file_relay_t **relay);
SIMPLEIDEVICE_API void sid_file_relay_free(sid_file_relay_t *relay);
SIMPLEIDEVICE_API sid_error_t sid_file_relay_request_sources(sid_file_relay_t *relay, const char **sources, void **connection, unsigned int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_FILE_RELAY_H */
