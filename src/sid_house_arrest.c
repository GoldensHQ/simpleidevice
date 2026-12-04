/*
 * house_arrest.c
 * App container access through house_arrest (VendContainer/VendDocuments).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdlib.h>

static sid_error_t house_arrest_vend(sid_device_t *device,
                                     const char *bundle_id,
                                     const char *command,
                                     sid_afc_t **afc)
{
	lockdownd_service_descriptor_t service = NULL;
	house_arrest_client_t client = NULL;
	afc_client_t afc_client = NULL;
	plist_t result = NULL;
	house_arrest_error_t error;
	afc_error_t afc_error;
	sid_error_t status;
	sid_afc_t *handle;

	if (!bundle_id || !afc) {
		return sid_fail(SID_E_INVALID_ARG, "house arrest: invalid argument");
	}
	*afc = NULL;

	status = sid_device_take_service(device, "com.apple.mobile.house_arrest", 0, &service);
	if (status != SID_E_SUCCESS) {
		return status;
	}

	error = house_arrest_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != HOUSE_ARREST_E_SUCCESS) {
		return sid_fail(sid_map_house_arrest_error(error),
		                "could not open house_arrest: %s (%d)",
		                sid_house_arrest_strerror(error), (int)error);
	}

	error = house_arrest_send_command(client, command, bundle_id);
	if (error != HOUSE_ARREST_E_SUCCESS) {
		house_arrest_client_free(client);
		return sid_fail(sid_map_house_arrest_error(error),
		                "house_arrest %s failed for %s: %s (%d)",
		                command, bundle_id, sid_house_arrest_strerror(error), (int)error);
	}

	error = house_arrest_get_result(client, &result);
	if (error != HOUSE_ARREST_E_SUCCESS) {
		plist_free(result);
		house_arrest_client_free(client);
		return sid_fail(sid_map_house_arrest_error(error),
		                "house_arrest %s returned no result for %s: %s (%d)",
		                command, bundle_id, sid_house_arrest_strerror(error), (int)error);
	}

	{
		plist_t error_node = result ? plist_dict_get_item(result, "Error") : NULL;
		if (error_node) {
			char *message = NULL;
			plist_get_string_val(error_node, &message);
			sid_set_error("house_arrest %s failed for %s: %s",
			              command, bundle_id, message ? message : "unknown app error");
			free(message);
			plist_free(result);
			house_arrest_client_free(client);
			return SID_E_NOT_FOUND;
		}
	}
	plist_free(result);

	afc_error = afc_client_new_from_house_arrest_client(client, &afc_client);
	if (afc_error != AFC_E_SUCCESS) {
		house_arrest_client_free(client);
		return sid_fail(sid_map_afc_error(afc_error),
		                "could not open the AFC channel of %s: %s (%d)",
		                bundle_id, afc_strerror(afc_error), (int)afc_error);
	}

	handle = sid_afc_wrap(sid_device_native(device), afc_client, client);
	if (!handle) {
		return sid_fail(SID_E_NO_MEMORY, "AFC handle allocation failed");
	}
	*afc = handle;
	return SID_E_SUCCESS;
}

sid_error_t sid_house_arrest_vend_container(sid_device_t *device,
                                            const char *bundle_id,
                                            sid_afc_t **afc)
{
	return house_arrest_vend(device, bundle_id, "VendContainer", afc);
}

sid_error_t sid_house_arrest_vend_documents(sid_device_t *device,
                                            const char *bundle_id,
                                            sid_afc_t **afc)
{
	return house_arrest_vend(device, bundle_id, "VendDocuments", afc);
}
