/*
 * sid_mobileconfig.c
 * com.apple.mobile.MCInstall: cloud (supervision) configuration.
 *
 * MCInstall is a plain plist request/response service: a request dictionary
 * carries a "RequestType" (and its arguments) and the reply carries a "Status"
 * of "Acknowledged" plus the answer.  This wraps that protocol so GoldenNugget
 * can drive the setup-assistant cloud configuration without a second
 * transport implementation.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <libimobiledevice/property_list_service.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define SID_MOBILECONFIG_SERVICE "com.apple.mobile.MCInstall"

/* ErrorChain code meaning "the device already has a cloud configuration". */
#define SID_MC_ERROR_CLOUD_CONFIGURATION_ALREADY_PRESENT 14002

struct sid_mobileconfig {
	idevice_t native;
	property_list_service_client_t client;
};

/** Copies a string value out of a dictionary, or returns NULL. */
static char *dict_string(plist_t dict, const char *key)
{
	plist_t node;
	char *value = NULL;

	if (!dict || plist_get_node_type(dict) != PLIST_DICT) {
		return NULL;
	}
	node = plist_dict_get_item(dict, key);
	if (!node || plist_get_node_type(node) != PLIST_STRING) {
		return NULL;
	}
	plist_get_string_val(node, &value);
	return value;
}

/**
 * Renders the device's ErrorChain into a readable one-line message.
 *
 * @returns the first error code found, or 0 when the reply carries none.
 */
static int describe_error_chain(plist_t response, char *buffer, size_t size)
{
	plist_t chain = plist_dict_get_item(response, "ErrorChain");
	uint32_t count;
	size_t used = 0;
	uint32_t index;
	int first_code = 0;

	buffer[0] = '\0';
	if (!chain || plist_get_node_type(chain) != PLIST_ARRAY) {
		return 0;
	}
	count = plist_array_get_size(chain);
	for (index = 0; index < count && used + 1 < size; index++) {
		plist_t entry = plist_array_get_item(chain, index);
		char *domain = dict_string(entry, "ErrorDomain");
		char *description = dict_string(entry, "LocalizedDescription");
		plist_t code_node = plist_dict_get_item(entry, "ErrorCode");
		uint64_t code = 0;

		if (code_node && plist_get_node_type(code_node) == PLIST_UINT) {
			plist_get_uint_val(code_node, &code);
		}
		if (index == 0) {
			first_code = (int)code;
		}
		if (used + 1 >= size) {
			break;
		}
		used += (size_t)snprintf(buffer + used, size - used,
		                         "%s%s(%llu)%s%s",
		                         index ? "; " : "",
		                         domain ? domain : "ErrorDomain",
		                         (unsigned long long)code,
		                         description ? ": " : "",
		                         description ? description : "");
		free(domain);
		free(description);
	}
	buffer[size - 1] = '\0';
	return first_code;
}

static sid_error_t mobileconfig_transport_error(property_list_service_error_t error,
                                                const char *what)
{
	sid_error_t code = error == PROPERTY_LIST_SERVICE_E_MUX_ERROR
	                   || error == PROPERTY_LIST_SERVICE_E_SSL_ERROR
	                   ? SID_E_CONNECTION
	                   : SID_E_IO;

	return sid_fail(code, "%s: %d", what, (int)error);
}

sid_error_t sid_mobileconfig_new(sid_device_t *device, sid_mobileconfig_t **mobileconfig)
{
	lockdownd_service_descriptor_t service = NULL;
	property_list_service_client_t client = NULL;
	property_list_service_error_t error;
	sid_error_t result;
	sid_mobileconfig_t *handle;

	if (!mobileconfig) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileconfig_new: mobileconfig is NULL");
	}
	*mobileconfig = NULL;

	result = sid_device_take_service(device, SID_MOBILECONFIG_SERVICE, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = property_list_service_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		return sid_fail(error == PROPERTY_LIST_SERVICE_E_MUX_ERROR ? SID_E_CONNECTION : SID_E_IO,
		                "could not open %s: %d", SID_MOBILECONFIG_SERVICE, (int)error);
	}

	handle = (sid_mobileconfig_t *)calloc(1, sizeof(struct sid_mobileconfig));
	if (!handle) {
		property_list_service_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "mobile-config handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->client = client;
	*mobileconfig = handle;
	return SID_E_SUCCESS;
}

void sid_mobileconfig_free(sid_mobileconfig_t *mobileconfig)
{
	if (!mobileconfig) {
		return;
	}
	if (mobileconfig->client) {
		property_list_service_client_free(mobileconfig->client);
	}
	free(mobileconfig);
}

sid_error_t sid_mobileconfig_request(sid_mobileconfig_t *mobileconfig,
                                     plist_t request,
                                     plist_t *response)
{
	property_list_service_error_t error;
	plist_t reply = NULL;
	char *status;
	char chain[512];
	int error_code;
	sid_error_t result;

	if (!mobileconfig || !request || !response) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileconfig_request: invalid argument");
	}
	if (plist_get_node_type(request) != PLIST_DICT) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mobileconfig_request: request is not a dictionary");
	}
	*response = NULL;

	error = property_list_service_send_xml_plist(mobileconfig->client, request);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		return mobileconfig_transport_error(error, "could not send the mobile-config request");
	}

	error = property_list_service_receive_plist(mobileconfig->client, &reply);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		if (reply) {
			plist_free(reply);
		}
		return mobileconfig_transport_error(error, "could not read the mobile-config response");
	}
	if (!reply || plist_get_node_type(reply) != PLIST_DICT) {
		if (reply) {
			plist_free(reply);
		}
		return sid_fail(SID_E_PROTOCOL,
		                "the device answered with something that is not a mobile-config dictionary");
	}

	status = dict_string(reply, "Status");
	if (!status || strcmp(status, "Acknowledged") != 0) {
		char *request_type = dict_string(request, "RequestType");

		error_code = describe_error_chain(reply, chain, sizeof(chain));
		result = sid_fail(error_code == SID_MC_ERROR_CLOUD_CONFIGURATION_ALREADY_PRESENT
		                  ? SID_E_ALREADY_EXISTS : SID_E_PROTOCOL,
		                  "the device rejected the %s request: Status=%s%s%s",
		                  request_type ? request_type : "mobile-config",
		                  status ? status : "(missing)",
		                  chain[0] ? "; " : "", chain);
		free(request_type);
		free(status);
		plist_free(reply);
		return result;
	}
	free(status);

	*response = reply;
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileconfig_get_cloud_configuration(sid_mobileconfig_t *mobileconfig,
                                                     plist_t *configuration)
{
	plist_t request;
	plist_t response = NULL;
	plist_t item;
	sid_error_t result;

	if (!mobileconfig || !configuration) {
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_mobileconfig_get_cloud_configuration: invalid argument");
	}
	*configuration = NULL;

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "mobile-config request allocation failed");
	}
	plist_dict_set_item(request, "RequestType", plist_new_string("GetCloudConfiguration"));
	result = sid_mobileconfig_request(mobileconfig, request, &response);
	plist_free(request);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	item = plist_dict_get_item(response, "CloudConfiguration");
	if (item && plist_get_node_type(item) == PLIST_DICT) {
		*configuration = plist_copy(item);
		plist_free(response);
		if (!*configuration) {
			return sid_fail(SID_E_NO_MEMORY, "cloud configuration copy failed");
		}
		return SID_E_SUCCESS;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

sid_error_t sid_mobileconfig_set_cloud_configuration(sid_mobileconfig_t *mobileconfig,
                                                     plist_t configuration)
{
	plist_t request;
	plist_t response = NULL;
	plist_t copy;
	sid_error_t result;

	if (!mobileconfig || !configuration) {
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_mobileconfig_set_cloud_configuration: invalid argument");
	}
	if (plist_get_node_type(configuration) != PLIST_DICT) {
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_mobileconfig_set_cloud_configuration: configuration is not a dictionary");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "mobile-config request allocation failed");
	}
	copy = plist_copy(configuration);
	if (!copy) {
		plist_free(request);
		return sid_fail(SID_E_NO_MEMORY, "cloud configuration copy failed");
	}
	plist_dict_set_item(request, "RequestType", plist_new_string("SetCloudConfiguration"));
	plist_dict_set_item(request, "CloudConfiguration", copy);

	result = sid_mobileconfig_request(mobileconfig, request, &response);
	plist_free(request);
	if (response) {
		plist_free(response);
	}
	return result;
}
