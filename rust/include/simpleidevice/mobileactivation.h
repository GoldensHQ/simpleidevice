#ifndef SIMPLEIDEVICE_MOBILEACTIVATION_H
#define SIMPLEIDEVICE_MOBILEACTIVATION_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

typedef struct sid_mobileactivation sid_mobileactivation_t;

SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_new(sid_device_t *device, sid_mobileactivation_t **activation);
SIMPLEIDEVICE_API void sid_mobileactivation_free(sid_mobileactivation_t *activation);
SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_get_activation_state(sid_mobileactivation_t *activation, plist_t *state);
SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_create_activation_session_info(sid_mobileactivation_t *activation, plist_t *blob);
SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_create_activation_info(sid_mobileactivation_t *activation, plist_t *info);
SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_activate(sid_mobileactivation_t *activation, plist_t activation_record);
SIMPLEIDEVICE_API sid_error_t sid_mobileactivation_deactivate(sid_mobileactivation_t *activation);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_MOBILEACTIVATION_H */
