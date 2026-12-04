/**
 * @file simpleidevice/house_arrest.h
 * @brief App container access through house_arrest (VendContainer/VendDocuments).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_HOUSE_ARREST_H
#define SIMPLEIDEVICE_HOUSE_ARREST_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/afc.h>
#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/**
 * Vends the app's real container (what pymobiledevice3 calls
 * ``VendContainer``).
 *
 * The returned AFC handle is rooted at the container; free it with
 * sid_afc_free() as usual.  VendContainer is the reliable mode: some apps
 * serve a dead AFC root for VendDocuments even while Documents exists.
 */
SIMPLEIDEVICE_API sid_error_t sid_house_arrest_vend_container(sid_device_t *device,
                                                              const char *bundle_id,
                                                              sid_afc_t **afc);

/**
 * Vends the app's Documents directory (legacy ``VendDocuments``).
 *
 * Prefer sid_house_arrest_vend_container() unless the caller specifically
 * needs the Documents root.
 */
SIMPLEIDEVICE_API sid_error_t sid_house_arrest_vend_documents(sid_device_t *device,
                                                              const char *bundle_id,
                                                              sid_afc_t **afc);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_HOUSE_ARREST_H */
