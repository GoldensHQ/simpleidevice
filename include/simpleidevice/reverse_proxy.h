#ifndef SIMPLEIDEVICE_REVERSE_PROXY_H
#define SIMPLEIDEVICE_REVERSE_PROXY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>

SIMPLEIDEVICE_API sid_error_t sid_reverse_proxy_start(sid_device_t *device, int port);
SIMPLEIDEVICE_API sid_error_t sid_reverse_proxy_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_REVERSE_PROXY_H */
