/*
 * sid_mounter.c
 * Disk image mounting (com.apple.mobile.mobile_image_mounter).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "property_list_service.h"
#include "sid_internal.h"
#include "sid_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>

#define SID_MOUNTER_CHUNK (64u * 1024u)

struct sid_mounter {
	idevice_t native;
	sid_device_t *device;
	property_list_service_client_t client;
};

static sid_error_t mounter_transport_error(property_list_service_error_t error,
                                           const char *what)
{
	sid_error_t code;

	switch (error) {
	case PROPERTY_LIST_SERVICE_E_INVALID_ARG:
		code = SID_E_INVALID_ARG;
		break;
	case PROPERTY_LIST_SERVICE_E_PLIST_ERROR:
		code = SID_E_PROTOCOL;
		break;
	case PROPERTY_LIST_SERVICE_E_MUX_ERROR:
		code = SID_E_CONNECTION;
		break;
	case PROPERTY_LIST_SERVICE_E_SSL_ERROR:
		code = SID_E_CRYPTO;
		break;
	case PROPERTY_LIST_SERVICE_E_RECEIVE_TIMEOUT:
		code = SID_E_TIMEOUT;
		break;
	case PROPERTY_LIST_SERVICE_E_NOT_ENOUGH_DATA:
		code = SID_E_CONNECTION;
		break;
	default:
		code = SID_E_UNKNOWN;
		break;
	}
	return sid_fail(code, "%s: %d", what, (int)error);
}

sid_error_t sid_mounter_new(sid_device_t *device, sid_mounter_t **mounter)
{
	lockdownd_service_descriptor_t service = NULL;
	property_list_service_client_t client = NULL;
	property_list_service_error_t error;
	sid_error_t result;
	sid_mounter_t *handle;

	if (!mounter) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_new: mounter is NULL");
	}
	*mounter = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_new: device is NULL");
	}

	result = sid_device_take_service(device, MOBILE_IMAGE_MOUNTER_SERVICE_NAME, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = property_list_service_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		return mounter_transport_error(error, "could not open the image mounter service");
	}

	handle = (sid_mounter_t *)calloc(1, sizeof(struct sid_mounter));
	if (!handle) {
		property_list_service_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "mounter handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->device = device;
	handle->client = client;
	*mounter = handle;
	return SID_E_SUCCESS;
}

void sid_mounter_free(sid_mounter_t *mounter)
{
	if (!mounter) {
		return;
	}
	if (mounter->client) {
		property_list_service_client_free(mounter->client);
	}
	free(mounter);
}

static sid_error_t mounter_exchange(sid_mounter_t *mounter,
                                    plist_t request,
                                    plist_t *response)
{
	property_list_service_error_t error;

	error = property_list_service_send_xml_plist(mounter->client, request);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		return mounter_transport_error(error, "could not send the image mounter request");
	}

	*response = NULL;
	error = property_list_service_receive_plist(mounter->client, response);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		if (*response) {
			plist_free(*response);
			*response = NULL;
		}
		return mounter_transport_error(error, "could not read the image mounter reply");
	}
	return SID_E_SUCCESS;
}

static sid_error_t mounter_response_error(plist_t response, const char *what)
{
	plist_t node = plist_dict_get_item(response, "Error");
	plist_t detailed = plist_dict_get_item(response, "DetailedError");
	char *error_text = NULL;
	char *detail_text = NULL;
	sid_error_t code = SID_E_UNKNOWN;

	if (!node) {
		return SID_E_SUCCESS;
	}
	if (plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &error_text);
	}
	if (detailed && plist_get_node_type(detailed) == PLIST_STRING) {
		plist_get_string_val(detailed, &detail_text);
	}

	if (error_text && strcmp(error_text, "DeviceLocked") == 0) {
		code = SID_E_DEVICE_LOCKED;
	} else if (error_text && (strcmp(error_text, "UnknownCommand") == 0
	                          || strcmp(error_text, "InvalidCommand") == 0)) {
		code = SID_E_NOT_SUPPORTED;
	} else if (error_text && (strcmp(error_text, "MissingValue") == 0
	                          || strcmp(error_text, "InvalidArgument") == 0)) {
		code = SID_E_INVALID_ARG;
	}

	if (detail_text) {
		code = sid_fail(code, "%s failed: %s (%s)", what,
		                error_text ? error_text : "device error", detail_text);
	} else {
		code = sid_fail(code, "%s failed: %s", what,
		                error_text ? error_text : "device error");
	}
	free(error_text);
	free(detail_text);
	return code;
}

static sid_error_t mounter_check_status(plist_t response,
                                        const char *expected,
                                        const char *what)
{
	plist_t node = plist_dict_get_item(response, "Status");
	char *status = NULL;

	if (node && plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &status);
	}
	if (!status || strcmp(status, expected) != 0) {
		sid_error_t code = sid_fail(SID_E_PROTOCOL, "%s: expected status %s, got %s",
		                            what, expected, status ? status : "none");
		free(status);
		return code;
	}
	free(status);
	return SID_E_SUCCESS;
}

static sid_error_t mounter_command(sid_mounter_t *mounter,
                                   plist_t request,
                                   const char *what,
                                   plist_t *response)
{
	sid_error_t result;

	*response = NULL;
	result = mounter_exchange(mounter, request, response);
	plist_free(request);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (!*response || plist_get_node_type(*response) != PLIST_DICT) {
		plist_free(*response);
		*response = NULL;
		return sid_fail(SID_E_PROTOCOL, "%s: reply is not a dictionary", what);
	}
	result = mounter_response_error(*response, what);
	if (result != SID_E_SUCCESS) {
		plist_free(*response);
		*response = NULL;
		return result;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_copy_devices(sid_mounter_t *mounter, plist_t *devices)
{
	plist_t request;
	plist_t response = NULL;
	plist_t list;
	sid_error_t result;

	if (!mounter || !devices) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_copy_devices: invalid argument");
	}
	*devices = NULL;

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("CopyDevices"));

	result = mounter_command(mounter, request, "CopyDevices", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	list = plist_dict_get_item(response, "EntryList");
	if (list && plist_get_node_type(list) == PLIST_ARRAY) {
		*devices = plist_copy(list);
	} else {
		*devices = plist_new_array();
	}
	plist_free(response);
	if (!*devices) {
		return sid_fail(SID_E_NO_MEMORY, "device list allocation failed");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_lookup_image(sid_mounter_t *mounter,
                                     const char *image_type,
                                     plist_t *result)
{
	plist_t request;

	if (!mounter || !image_type || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_lookup_image: invalid argument");
	}
	*result = NULL;

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("LookupImage"));
	plist_dict_set_item(request, "ImageType", plist_new_string(image_type));

	return mounter_command(mounter, request, "LookupImage", result);
}

sid_error_t sid_mounter_is_image_mounted(sid_mounter_t *mounter,
                                         const char *image_type,
                                         int *mounted)
{
	plist_t response = NULL;
	plist_t signatures;
	sid_error_t result;

	if (!mounter || !image_type || !mounted) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_is_image_mounted: invalid argument");
	}
	*mounted = 0;

	result = sid_mounter_lookup_image(mounter, image_type, &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	signatures = plist_dict_get_item(response, "ImageSignature");
	if (signatures && plist_get_node_type(signatures) == PLIST_ARRAY
	    && plist_array_get_size(signatures) > 0) {
		*mounted = 1;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_upload_image(sid_mounter_t *mounter,
                                     const char *image_type,
                                     const void *image,
                                     size_t image_size,
                                     const void *signature,
                                     size_t signature_size,
                                     sid_progress_cb_t progress,
                                     void *user)
{
	plist_t request;
	plist_t response = NULL;
	property_list_service_error_t error;
	sid_error_t result;
	const unsigned char *bytes = (const unsigned char *)image;
	size_t sent = 0;

	if (!mounter || !image_type || !image || image_size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_upload_image: invalid argument");
	}
	if (signature_size > 0 && !signature) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_upload_image: signature is NULL");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("ReceiveBytes"));
	plist_dict_set_item(request, "ImageType", plist_new_string(image_type));
	plist_dict_set_item(request, "ImageSize", plist_new_uint((uint64_t)image_size));
	if (signature && signature_size > 0) {
		plist_dict_set_item(request, "ImageSignature",
		                    plist_new_data((const char *)signature, (uint64_t)signature_size));
	}

	result = mounter_command(mounter, request, "ReceiveBytes", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = mounter_check_status(response, "ReceiveBytesAck", "ReceiveBytes");
	plist_free(response);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	while (sent < image_size) {
		uint32_t chunk = (uint32_t)((image_size - sent) < SID_MOUNTER_CHUNK
		                            ? (image_size - sent) : SID_MOUNTER_CHUNK);
		uint32_t written = 0;
		service_error_t send_error;

		send_error = service_send(mounter->client->parent,
		                          (const char *)(bytes + sent), chunk, &written);
		if (send_error != SERVICE_E_SUCCESS || written == 0) {
			return sid_fail(send_error == SERVICE_E_TIMEOUT ? SID_E_TIMEOUT : SID_E_CONNECTION,
			                "could not upload the image data: %d", (int)send_error);
		}
		sent += written;
		if (progress) {
			progress((uint64_t)sent, (uint64_t)image_size, user);
		}
	}

	response = NULL;
	error = property_list_service_receive_plist(mounter->client, &response);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		if (response) {
			plist_free(response);
		}
		return mounter_transport_error(error, "could not read the image upload reply");
	}
	if (!response || plist_get_node_type(response) != PLIST_DICT) {
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "image upload reply is not a dictionary");
	}
	result = mounter_response_error(response, "ReceiveBytes");
	if (result == SID_E_SUCCESS) {
		result = mounter_check_status(response, "Complete", "ReceiveBytes");
	}
	plist_free(response);
	return result;
}

static sid_error_t mounter_mount(sid_mounter_t *mounter,
                                 plist_t request,
                                 const char *what,
                                 plist_t *result)
{
	plist_t response = NULL;
	sid_error_t status;

	status = mounter_command(mounter, request, what, &response);
	if (status != SID_E_SUCCESS) {
		return status;
	}
	status = mounter_check_status(response, "Complete", what);
	if (status != SID_E_SUCCESS) {
		plist_free(response);
		return status;
	}
	if (result) {
		*result = response;
	} else {
		plist_free(response);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_mount_image(sid_mounter_t *mounter,
                                    const char *image_type,
                                    const void *signature,
                                    size_t signature_size,
                                    const void *trust_cache,
                                    size_t trust_cache_size,
                                    plist_t info_plist,
                                    plist_t options,
                                    plist_t *result)
{
	plist_t request;

	if (!mounter || !image_type) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_image: invalid argument");
	}
	if (signature_size > 0 && !signature) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_image: signature is NULL");
	}
	if (trust_cache_size > 0 && !trust_cache) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_image: trust cache is NULL");
	}
	if (result) {
		*result = NULL;
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("MountImage"));
	plist_dict_set_item(request, "ImageType", plist_new_string(image_type));
	if (signature && signature_size > 0) {
		plist_dict_set_item(request, "ImageSignature",
		                    plist_new_data((const char *)signature, (uint64_t)signature_size));
	}
	if (trust_cache && trust_cache_size > 0) {
		plist_dict_set_item(request, "ImageTrustCache",
		                    plist_new_data((const char *)trust_cache, (uint64_t)trust_cache_size));
	}
	if (info_plist) {
		plist_dict_set_item(request, "ImageInfoPlist", plist_copy(info_plist));
	}
	if (options && plist_get_node_type(options) == PLIST_DICT) {
		plist_dict_merge(&request, options);
	}

	return mounter_mount(mounter, request, "MountImage", result);
}

sid_error_t sid_mounter_mount_path(sid_mounter_t *mounter,
                                   const char *image_path,
                                   const char *image_type,
                                   const void *signature,
                                   size_t signature_size,
                                   plist_t options,
                                   plist_t *result)
{
	plist_t request;

	if (!mounter || !image_path || !image_type) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_path: invalid argument");
	}
	if (signature_size > 0 && !signature) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_path: signature is NULL");
	}
	if (result) {
		*result = NULL;
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("MountImage"));
	plist_dict_set_item(request, "ImagePath", plist_new_string(image_path));
	plist_dict_set_item(request, "ImageType", plist_new_string(image_type));
	if (signature && signature_size > 0) {
		plist_dict_set_item(request, "ImageSignature",
		                    plist_new_data((const char *)signature, (uint64_t)signature_size));
	}
	if (options && plist_get_node_type(options) == PLIST_DICT) {
		plist_dict_merge(&request, options);
	}

	return mounter_mount(mounter, request, "MountImage", result);
}

sid_error_t sid_mounter_unmount_image(sid_mounter_t *mounter,
                                      const char *mount_path)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	if (!mounter || !mount_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_unmount_image: invalid argument");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("UnmountImage"));
	plist_dict_set_item(request, "MountPath", plist_new_string(mount_path));

	result = mounter_command(mounter, request, "UnmountImage", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_hangup(sid_mounter_t *mounter)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	if (!mounter) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_hangup: mounter is NULL");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("Hangup"));

	result = mounter_command(mounter, request, "Hangup", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_query_developer_mode(sid_mounter_t *mounter,
                                             int *enabled)
{
	plist_t request;
	plist_t response = NULL;
	plist_t node;
	uint8_t value = 0;
	sid_error_t result;

	if (!mounter || !enabled) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_query_developer_mode: invalid argument");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("QueryDeveloperModeStatus"));

	result = mounter_command(mounter, request, "QueryDeveloperModeStatus", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	node = plist_dict_get_item(response, "DeveloperModeStatus");
	if (!node || plist_get_node_type(node) != PLIST_BOOLEAN) {
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "image mounter reply has no DeveloperModeStatus");
	}
	plist_get_bool_val(node, &value);
	*enabled = value != 0;
	plist_free(response);
	return SID_E_SUCCESS;
}

static sid_error_t mounter_query_data(sid_mounter_t *mounter,
                                      plist_t request,
                                      const char *key,
                                      const char *what,
                                      void **data,
                                      size_t *size)
{
	plist_t response = NULL;
	plist_t node;
	char *buffer = NULL;
	uint64_t length = 0;
	sid_error_t result;

	*data = NULL;
	if (size) {
		*size = 0;
	}

	result = mounter_command(mounter, request, what, &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	node = plist_dict_get_item(response, key);
	if (!node || plist_get_node_type(node) != PLIST_DATA) {
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "%s: reply has no %s data", what, key);
	}
	plist_get_data_val(node, &buffer, &length);
	plist_free(response);
	if (!buffer) {
		return sid_fail(SID_E_PROTOCOL, "%s: reply has no %s data", what, key);
	}
	*data = buffer;
	if (size) {
		*size = (size_t)length;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_query_nonce(sid_mounter_t *mounter,
                                    const char *image_type,
                                    void **nonce,
                                    size_t *nonce_size)
{
	plist_t request;

	if (!mounter || !nonce) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_query_nonce: invalid argument");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("QueryNonce"));
	if (image_type) {
		plist_dict_set_item(request, "PersonalizedImageType", plist_new_string(image_type));
	}

	return mounter_query_data(mounter, request, "PersonalizationNonce",
	                          "QueryNonce", nonce, nonce_size);
}

sid_error_t sid_mounter_query_personalization_identifiers(sid_mounter_t *mounter,
                                                          const char *image_type,
                                                          plist_t *result)
{
	plist_t request;
	plist_t response = NULL;
	plist_t identifiers;
	sid_error_t status;

	if (!mounter || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_query_personalization_identifiers: invalid argument");
	}
	*result = NULL;

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("QueryPersonalizationIdentifiers"));
	if (image_type) {
		plist_dict_set_item(request, "PersonalizedImageType", plist_new_string(image_type));
	}

	status = mounter_command(mounter, request, "QueryPersonalizationIdentifiers", &response);
	if (status != SID_E_SUCCESS) {
		return status;
	}
	identifiers = plist_dict_get_item(response, "PersonalizationIdentifiers");
	if (!identifiers) {
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "image mounter reply has no PersonalizationIdentifiers");
	}
	*result = plist_copy(identifiers);
	plist_free(response);
	if (!*result) {
		return sid_fail(SID_E_NO_MEMORY, "identifier dictionary allocation failed");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_mounter_query_personalization_manifest(sid_mounter_t *mounter,
                                                       const char *image_type,
                                                       const void *signature,
                                                       size_t signature_size,
                                                       void **manifest,
                                                       size_t *manifest_size)
{
	plist_t request;

	if (!mounter || !image_type || !signature || signature_size == 0 || !manifest) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_query_personalization_manifest: invalid argument");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("QueryPersonalizationManifest"));
	plist_dict_set_item(request, "PersonalizedImageType", plist_new_string(image_type));
	plist_dict_set_item(request, "ImageType", plist_new_string(image_type));
	plist_dict_set_item(request, "ImageSignature",
	                    plist_new_data((const char *)signature, (uint64_t)signature_size));

	return mounter_query_data(mounter, request, "ImageSignature",
	                          "QueryPersonalizationManifest", manifest, manifest_size);
}

sid_error_t sid_mounter_roll_personalization_nonce(sid_mounter_t *mounter)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	if (!mounter) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_roll_personalization_nonce: mounter is NULL");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("RollPersonalizationNonce"));

	result = mounter_command(mounter, request, "RollPersonalizationNonce", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

/* ---- personalized DDI mounting (TSS) ----------------------------------- */

static sid_error_t mounter_reconnect(sid_mounter_t *mounter)
{
	lockdownd_service_descriptor_t service = NULL;
	property_list_service_client_t client = NULL;
	property_list_service_error_t error;
	sid_error_t result;

	if (!mounter || !mounter->device) {
		return sid_fail(SID_E_INVALID_ARG, "mounter has no device to reconnect with");
	}
	if (mounter->client) {
		property_list_service_client_free(mounter->client);
		mounter->client = NULL;
	}
	result = sid_device_take_service(mounter->device, MOBILE_IMAGE_MOUNTER_SERVICE_NAME,
	                                  0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	error = property_list_service_client_new(sid_device_native(mounter->device),
	                                         service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != PROPERTY_LIST_SERVICE_E_SUCCESS) {
		return mounter_transport_error(error, "could not reopen the image mounter service");
	}
	mounter->native = sid_device_native(mounter->device);
	mounter->client = client;
	return SID_E_SUCCESS;
}

static int plist_rule_equal(plist_t a, plist_t b)
{
	if (!a || !b) {
		return 0;
	}
	if (a == b) {
		return 1;
	}
	if (plist_get_node_type(a) != plist_get_node_type(b)) {
		return 0;
	}
	if (plist_get_node_type(a) == PLIST_BOOLEAN) {
		uint8_t va = 0, vb = 0;
		plist_get_bool_val(a, &va);
		plist_get_bool_val(b, &vb);
		return va == vb;
	}
	if (plist_get_node_type(a) == PLIST_UINT) {
		uint64_t va = 0, vb = 0;
		plist_get_uint_val(a, &va);
		plist_get_uint_val(b, &vb);
		return va == vb;
	}
	if (plist_get_node_type(a) == PLIST_STRING) {
		char *sa = NULL, *sb = NULL;
		int equal;
		plist_get_string_val(a, &sa);
		plist_get_string_val(b, &sb);
		equal = sa && sb && strcmp(sa, sb) == 0;
		free(sa);
		free(sb);
		return equal;
	}
	if (plist_get_node_type(a) == PLIST_DATA) {
		char *da = NULL, *db = NULL;
		uint64_t la = 0, lb = 0;
		int equal;
		plist_get_data_val(a, &da, &la);
		plist_get_data_val(b, &db, &lb);
		equal = la == lb && (la == 0 || (da && db && memcmp(da, db, (size_t)la) == 0));
		free(da);
		free(db);
		return equal;
	}
	return 0;
}

static void mounter_apply_restore_rules(plist_t entry, plist_t rules)
{
	uint32_t rule_count;
	uint32_t i;

	if (!entry || !rules || plist_get_node_type(rules) != PLIST_ARRAY) {
		return;
	}
	rule_count = plist_array_get_size(rules);
	for (i = 0; i < rule_count; i++) {
		plist_t rule = plist_array_get_item(rules, i);
		plist_t conditions;
		plist_t actions;
		plist_dict_iter iter = NULL;
		char *key = NULL;
		plist_t value = NULL;
		int fulfilled = 1;

		if (!rule || plist_get_node_type(rule) != PLIST_DICT) {
			continue;
		}
		conditions = plist_dict_get_item(rule, "Conditions");
		if (!conditions || plist_get_node_type(conditions) != PLIST_DICT) {
			continue;
		}
		plist_dict_new_iter(conditions, &iter);
		while (iter) {
			plist_dict_next_item(conditions, iter, &key, &value);
			if (!key) {
				break;
			}
			{
				plist_t expected = NULL;
				int known = 1;
				if (strcmp(key, "ApRawProductionMode") == 0
				    || strcmp(key, "ApCurrentProductionMode") == 0
				    || strcmp(key, "ApRawSecurityMode") == 0
				    || strcmp(key, "ApRequiresImage4") == 0) {
					expected = plist_new_bool(1);
				} else {
					known = 0;
				}
				if (!known || !expected || !plist_rule_equal(value, expected)) {
					fulfilled = 0;
				}
				plist_free(expected);
			}
			free(key);
			key = NULL;
			if (!fulfilled) {
				break;
			}
		}
		free(iter);
		free(key);
		if (!fulfilled) {
			continue;
		}
		actions = plist_dict_get_item(rule, "Actions");
		if (!actions || plist_get_node_type(actions) != PLIST_DICT) {
			continue;
		}
		iter = NULL;
		plist_dict_new_iter(actions, &iter);
		while (iter) {
			char *akey = NULL;
			plist_t avalue = NULL;
			plist_dict_next_item(actions, iter, &akey, &avalue);
			if (!akey) {
				break;
			}
			{
				int skip = 0;
				if (avalue && plist_get_node_type(avalue) == PLIST_UINT) {
					uint64_t number = 0;
					plist_get_uint_val(avalue, &number);
					skip = (number == 255);
				}
				if (!skip && avalue) {
					plist_dict_remove_item(entry, akey);
					plist_dict_set_item(entry, akey, plist_copy(avalue));
				}
			}
			free(akey);
		}
		free(iter);
	}
}

static void mounter_uuid_upper(char out[37])
{
	uint8_t b[16];
	if (sid_crypto_random(b, sizeof(b)) != 0) {
		memset(b, 0, sizeof(b));
	}
	b[6] = (uint8_t)((b[6] & 0x0f) | 0x40);
	b[8] = (uint8_t)((b[8] & 0x3f) | 0x80);
	snprintf(out, 37,
	         "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
	         b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
	         b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static int mounter_parse_hex(const char *text, uint64_t *out)
{
	char *end = NULL;
	unsigned long long value;

	if (!text || !out) {
		return -1;
	}
	if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
		text += 2;
	}
	if (!*text) {
		return -1;
	}
	value = strtoull(text, &end, 16);
	if (!end || *end != '\0') {
		return -1;
	}
	*out = (uint64_t)value;
	return 0;
}

static plist_t mounter_find_build_identity(plist_t build_manifest,
                                           uint64_t board_id,
                                           uint64_t chip_id)
{
	plist_t identities;
	uint32_t count;
	uint32_t i;

	if (!build_manifest || plist_get_node_type(build_manifest) != PLIST_DICT) {
		return NULL;
	}
	identities = plist_dict_get_item(build_manifest, "BuildIdentities");
	if (!identities || plist_get_node_type(identities) != PLIST_ARRAY) {
		return NULL;
	}
	count = plist_array_get_size(identities);
	for (i = 0; i < count; i++) {
		plist_t identity = plist_array_get_item(identities, i);
		plist_t board_node;
		plist_t chip_node;
		char *board_text = NULL;
		char *chip_text = NULL;
		uint64_t identity_board = 0;
		uint64_t identity_chip = 0;
		int match = 0;

		if (!identity || plist_get_node_type(identity) != PLIST_DICT) {
			continue;
		}
		board_node = plist_dict_get_item(identity, "ApBoardID");
		chip_node = plist_dict_get_item(identity, "ApChipID");
		if (board_node && plist_get_node_type(board_node) == PLIST_STRING
		    && chip_node && plist_get_node_type(chip_node) == PLIST_STRING) {
			plist_get_string_val(board_node, &board_text);
			plist_get_string_val(chip_node, &chip_text);
			match = mounter_parse_hex(board_text, &identity_board) == 0
			        && mounter_parse_hex(chip_text, &identity_chip) == 0
			        && identity_board == board_id && identity_chip == chip_id;
		}
		free(board_text);
		free(chip_text);
		if (match) {
			return identity;
		}
	}
	return NULL;
}

struct mounter_curl_response {
	char *data;
	size_t length;
};

static size_t mounter_curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	struct mounter_curl_response *response = (struct mounter_curl_response *)userdata;
	size_t total = size * nmemb;
	char *grown;

	if (!response || total == 0) {
		return 0;
	}
	grown = (char *)realloc(response->data, response->length + total);
	if (!grown) {
		return 0;
	}
	response->data = grown;
	memcpy(response->data + response->length, ptr, total);
	response->length += total;
	return total;
}

static sid_error_t mounter_tss_request(plist_t request,
                                       void **manifest,
                                       size_t *manifest_size)
{
	char *xml = NULL;
	uint32_t xml_length = 0;
	CURL *curl = NULL;
	struct mounter_curl_response response;
	struct curl_slist *headers = NULL;
	char *ticket_data = NULL;
	uint64_t ticket_len = 0;
	CURLcode curl_result;
	long http_code = 0;
	sid_error_t status = SID_E_UNKNOWN;
	char *body = NULL;
	char *cursor;
	plist_t tss_response = NULL;
	plist_t ticket;

	memset(&response, 0, sizeof(response));
	*manifest = NULL;
	*manifest_size = 0;
	plist_to_xml(request, &xml, &xml_length);
	if (!xml || xml_length == 0) {
		free(xml);
		return sid_fail(SID_E_PROTOCOL, "could not serialize the TSS request");
	}
	curl = curl_easy_init();
	if (!curl) {
		free(xml);
		return sid_fail(SID_E_IO, "could not initialize HTTP for TSS");
	}
	headers = curl_slist_append(headers, "Cache-Control: no-cache");
	headers = curl_slist_append(headers, "Content-type: text/xml; charset=\"utf-8\"");
	headers = curl_slist_append(headers, "User-Agent: InetURL/1.0");
	curl_easy_setopt(curl, CURLOPT_URL, "http://gs.apple.com/TSS/controller?action=2");
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, xml);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)xml_length);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mounter_curl_write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
	curl_result = curl_easy_perform(curl);
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	free(xml);
	if (curl_result != CURLE_OK) {
		free(response.data);
		return sid_fail(SID_E_IO, "TSS request failed: %s", curl_easy_strerror(curl_result));
	}
	if (http_code != 200) {
		free(response.data);
		return sid_fail(SID_E_IO, "TSS server returned HTTP %ld", http_code);
	}
	if (!response.data) {
		return sid_fail(SID_E_PROTOCOL, "TSS server returned an empty response");
	}
	body = (char *)malloc(response.length + 1);
	if (!body) {
		free(response.data);
		return sid_fail(SID_E_NO_MEMORY, "TSS response allocation failed");
	}
	memcpy(body, response.data, response.length);
	body[response.length] = '\0';
	free(response.data);

	cursor = body;
	if (strncmp(cursor, "STATUS=0&", 9) == 0) {
		cursor += 9;
	}
	if (strncmp(cursor, "MESSAGE=", 8) == 0) {
		cursor += 8;
	}
	if (strncmp(cursor, "SUCCESS", 7) != 0) {
		status = sid_fail(SID_E_PROTOCOL, "TSS server rejected the request: %.120s", cursor);
		free(body);
		return status;
	}
	cursor = strstr(cursor, "REQUEST_STRING=");
	if (!cursor) {
		free(body);
		return sid_fail(SID_E_PROTOCOL, "TSS response has no REQUEST_STRING");
	}
	cursor += strlen("REQUEST_STRING=");
	plist_from_memory(cursor, (uint32_t)strlen(cursor), &tss_response, NULL);
	free(body);
	if (!tss_response || plist_get_node_type(tss_response) != PLIST_DICT) {
		plist_free(tss_response);
		return sid_fail(SID_E_PROTOCOL, "TSS response is not a plist dictionary");
	}
	ticket = plist_dict_get_item(tss_response, "ApImg4Ticket");
	if (!ticket || plist_get_node_type(ticket) != PLIST_DATA) {
		plist_free(tss_response);
		return sid_fail(SID_E_PROTOCOL, "TSS response lacks ApImg4Ticket");
	}
	plist_get_data_val(ticket, &ticket_data, &ticket_len);
	if (!ticket_data || ticket_len == 0) {
		free(ticket_data);
		plist_free(tss_response);
		return sid_fail(SID_E_PROTOCOL, "TSS returned an empty ApImg4Ticket");
	}
	*manifest = ticket_data;
	*manifest_size = (size_t)ticket_len;
	plist_free(tss_response);
	return SID_E_SUCCESS;
}

static sid_error_t mounter_get_manifest_from_tss(sid_mounter_t *mounter,
                                                 const void *build_manifest_data,
                                                 size_t build_manifest_size,
                                                 uint64_t unique_chip_id,
                                                 void **manifest,
                                                 size_t *manifest_size)
{
	plist_t build_manifest = NULL;
	plist_t identifiers = NULL;
	plist_t request = NULL;
	plist_t board_node;
	plist_t chip_node;
	plist_t identity;
	plist_t manifest_dict;
	plist_t rules = NULL;
	uint64_t board_id = 0;
	uint64_t chip_id = 0;
	void *nonce = NULL;
	size_t nonce_len = 0;
	char uuid[37];
	plist_dict_iter iter = NULL;
	char *key = NULL;
	plist_t value = NULL;
	sid_error_t status;

	*manifest = NULL;
	*manifest_size = 0;
	if (!build_manifest_data || build_manifest_size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "build manifest is empty");
	}
	plist_from_memory((const char *)build_manifest_data, (uint32_t)build_manifest_size,
	                  &build_manifest, NULL);
	if (!build_manifest || plist_get_node_type(build_manifest) != PLIST_DICT) {
		plist_free(build_manifest);
		return sid_fail(SID_E_INVALID_CONF, "build manifest is not a plist dictionary");
	}
	status = sid_mounter_query_personalization_identifiers(mounter, NULL, &identifiers);
	if (status != SID_E_SUCCESS) {
		plist_free(build_manifest);
		return status;
	}
	board_node = plist_dict_get_item(identifiers, "BoardId");
	chip_node = plist_dict_get_item(identifiers, "ChipID");
	if (!board_node || !chip_node || plist_get_node_type(board_node) != PLIST_UINT
	    || plist_get_node_type(chip_node) != PLIST_UINT) {
		plist_free(identifiers);
		plist_free(build_manifest);
		return sid_fail(SID_E_PROTOCOL, "personalization identifiers lack BoardId or ChipID");
	}
	plist_get_uint_val(board_node, &board_id);
	plist_get_uint_val(chip_node, &chip_id);
	identity = mounter_find_build_identity(build_manifest, board_id, chip_id);
	if (!identity) {
		plist_free(identifiers);
		plist_free(build_manifest);
		return sid_fail(SID_E_INVALID_CONF, "build manifest has no identity for this device");
	}
	manifest_dict = plist_dict_get_item(identity, "Manifest");
	if (!manifest_dict || plist_get_node_type(manifest_dict) != PLIST_DICT) {
		plist_free(identifiers);
		plist_free(build_manifest);
		return sid_fail(SID_E_INVALID_CONF, "build identity lacks a Manifest dictionary");
	}
	{
		plist_t ltc = plist_dict_get_item(manifest_dict, "LoadableTrustCache");
		plist_t ltc_info = ltc ? plist_dict_get_item(ltc, "Info") : NULL;
		if (ltc_info && plist_get_node_type(ltc_info) == PLIST_DICT) {
			rules = plist_dict_get_item(ltc_info, "RestoreRequestRules");
		}
	}
	status = sid_mounter_query_nonce(mounter, "DeveloperDiskImage", &nonce, &nonce_len);
	if (status != SID_E_SUCCESS) {
		plist_free(identifiers);
		plist_free(build_manifest);
		return status;
	}
	request = plist_new_dict();
	if (!request) {
		free(nonce);
		plist_free(identifiers);
		plist_free(build_manifest);
		return sid_fail(SID_E_NO_MEMORY, "TSS request allocation failed");
	}
	mounter_uuid_upper(uuid);
	plist_dict_set_item(request, "@HostPlatformInfo", plist_new_string("mac"));
	plist_dict_set_item(request, "@VersionInfo", plist_new_string("libauthinstall-1033.0.2"));
	plist_dict_set_item(request, "@UUID", plist_new_string(uuid));
	plist_dict_new_iter(identifiers, &iter);
	while (iter) {
		plist_dict_next_item(identifiers, iter, &key, &value);
		if (!key) {
			break;
		}
		if (strncmp(key, "Ap,", 3) == 0 && value) {
			plist_dict_set_item(request, key, plist_copy(value));
		}
		free(key);
		key = NULL;
	}
	free(iter);
	free(key);
	plist_dict_set_item(request, "@ApImg4Ticket", plist_new_bool(1));
	plist_dict_set_item(request, "@BBTicket", plist_new_bool(1));
	plist_dict_set_item(request, "ApBoardID", plist_new_uint(board_id));
	plist_dict_set_item(request, "ApChipID", plist_new_uint(chip_id));
	plist_dict_set_item(request, "ApECID", plist_new_uint(unique_chip_id));
	plist_dict_set_item(request, "ApNonce", plist_new_data((const char *)nonce, (uint64_t)nonce_len));
	free(nonce);
	plist_dict_set_item(request, "ApProductionMode", plist_new_bool(1));
	plist_dict_set_item(request, "ApSecurityDomain", plist_new_uint(1));
	plist_dict_set_item(request, "ApSecurityMode", plist_new_bool(1));
	{
		uint8_t sep_nonce[20] = {0};
		plist_dict_set_item(request, "SepNonce", plist_new_data((const char *)sep_nonce, 20));
	}
	plist_dict_set_item(request, "UID_MODE", plist_new_bool(0));

	iter = NULL;
	plist_dict_new_iter(manifest_dict, &iter);
	while (iter) {
		plist_t item;
		plist_t trusted;
		plist_t entry;
		plist_dict_next_item(manifest_dict, iter, &key, &item);
		if (!key) {
			break;
		}
		if (!item || plist_get_node_type(item) != PLIST_DICT) {
			free(key);
			key = NULL;
			continue;
		}
		if (!plist_dict_get_item(item, "Info")) {
			free(key);
			key = NULL;
			continue;
		}
		trusted = plist_dict_get_item(item, "Trusted");
		if (!trusted || plist_get_node_type(trusted) != PLIST_BOOLEAN) {
			free(key);
			key = NULL;
			continue;
		}
		{
			uint8_t is_trusted = 0;
			plist_get_bool_val(trusted, &is_trusted);
			if (!is_trusted) {
				free(key);
				key = NULL;
				continue;
			}
		}
		entry = plist_copy(item);
		if (!entry) {
			free(key);
			key = NULL;
			continue;
		}
		plist_dict_remove_item(entry, "Info");
		mounter_apply_restore_rules(entry, rules);
		if (!plist_dict_get_item(item, "Digest")
		    && !plist_dict_get_item(entry, "Digest")) {
			plist_dict_set_item(entry, "Digest", plist_new_data("", 0));
		}
		plist_dict_set_item(request, key, entry);
		free(key);
		key = NULL;
	}
	free(iter);
	free(key);
	plist_free(identifiers);
	plist_free(build_manifest);

	status = mounter_tss_request(request, manifest, manifest_size);
	plist_free(request);
	return status;
}

sid_error_t sid_mounter_mount_personalized(sid_mounter_t *mounter,
                                           const void *image,
                                           size_t image_size,
                                           const void *trust_cache,
                                           size_t trust_cache_size,
                                           const void *build_manifest,
                                           size_t build_manifest_size,
                                           plist_t info_plist,
                                           uint64_t unique_chip_id,
                                           sid_progress_cb_t progress,
                                           void *user)
{
	uint8_t image_hash[48];
	void *manifest = NULL;
	size_t manifest_size = 0;
	sid_error_t status;

	if (!mounter || !image || image_size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_mount_personalized: invalid argument");
	}
	if (trust_cache_size > 0 && !trust_cache) {
		return sid_fail(SID_E_INVALID_ARG, "trust cache is NULL");
	}
	if (sid_crypto_sha384(image, image_size, image_hash) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not hash the image");
	}
	status = sid_mounter_query_personalization_manifest(mounter, "DeveloperDiskImage",
	                                                    image_hash, sizeof(image_hash),
	                                                    &manifest, &manifest_size);
	if (status != SID_E_SUCCESS) {
		/* A failed manifest query usually closes the service connection. */
		status = mounter_reconnect(mounter);
		if (status != SID_E_SUCCESS) {
			return status;
		}
		status = mounter_get_manifest_from_tss(mounter, build_manifest,
		                                      build_manifest_size, unique_chip_id,
		                                      &manifest, &manifest_size);
		if (status != SID_E_SUCCESS) {
			return status;
		}
	}
	status = sid_mounter_upload_image(mounter, "Personalized", image, image_size,
	                                  manifest, manifest_size, progress, user);
	if (status == SID_E_SUCCESS) {
		status = sid_mounter_mount_image(mounter, "Personalized",
		                                 manifest, manifest_size,
		                                 trust_cache, trust_cache_size,
		                                 info_plist, NULL, NULL);
	}
	free(manifest);
	return status;
}

sid_error_t sid_mounter_roll_cryptex_nonce(sid_mounter_t *mounter)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	if (!mounter) {
		return sid_fail(SID_E_INVALID_ARG, "sid_mounter_roll_cryptex_nonce: mounter is NULL");
	}

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "image mounter request allocation failed");
	}
	plist_dict_set_item(request, "Command", plist_new_string("RollCryptexNonce"));

	result = mounter_command(mounter, request, "RollCryptexNonce", &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}
