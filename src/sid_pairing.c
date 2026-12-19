/*
 * sid_pairing.c
 * Classic lockdownd pair records and RemotePairing pairing files.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"
#include "sid_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct sid_pair_record {
	plist_t plist;
};

struct sid_rp_pairing {
	uint8_t private_key[32];
	uint8_t public_key[32];
	char *identifier;
	uint8_t alt_irk[16];
	int has_alt_irk;
};

static sid_error_t read_whole_file(const char *path, uint8_t **data, size_t *size)
{
	FILE *file;
	long length;
	uint8_t *buffer;

	if (!path || !data || !size) {
		return sid_fail(SID_E_INVALID_ARG, "invalid file argument");
	}
	*data = NULL;
	*size = 0;
	file = fopen(path, "rb");
	if (!file) {
		return sid_fail(SID_E_IO, "could not open %s", path);
	}
	if (fseek(file, 0, SEEK_END) != 0) {
		fclose(file);
		return sid_fail(SID_E_IO, "could not seek %s", path);
	}
	length = ftell(file);
	if (length < 0) {
		fclose(file);
		return sid_fail(SID_E_IO, "could not size %s", path);
	}
	if (fseek(file, 0, SEEK_SET) != 0) {
		fclose(file);
		return sid_fail(SID_E_IO, "could not rewind %s", path);
	}
	buffer = (uint8_t *)malloc((size_t)length + 1);
	if (!buffer) {
		fclose(file);
		return sid_fail(SID_E_NO_MEMORY, "file buffer allocation failed");
	}
	if (length > 0 && fread(buffer, 1, (size_t)length, file) != (size_t)length) {
		free(buffer);
		fclose(file);
		return sid_fail(SID_E_IO, "could not read %s", path);
	}
	fclose(file);
	buffer[length] = 0;
	*data = buffer;
	*size = (size_t)length;
	return SID_E_SUCCESS;
}

static sid_error_t write_whole_file(const char *path, const void *data, size_t size)
{
	FILE *file;

	if (!path || (!data && size)) {
		return sid_fail(SID_E_INVALID_ARG, "invalid file argument");
	}
	file = fopen(path, "wb");
	if (!file) {
		return sid_fail(SID_E_IO, "could not create %s", path);
	}
	if (size > 0 && fwrite(data, 1, size, file) != size) {
		fclose(file);
		return sid_fail(SID_E_IO, "could not write %s", path);
	}
	if (fclose(file) != 0) {
		return sid_fail(SID_E_IO, "could not close %s", path);
	}
	return SID_E_SUCCESS;
}

/* ---- classic pair record ------------------------------------------------ */

sid_error_t sid_pair_record_from_bytes(const void *data,
                                       size_t size,
                                       sid_pair_record_t **record)
{
	plist_t plist = NULL;
	sid_pair_record_t *result;

	if (!record) {
		return sid_fail(SID_E_INVALID_ARG, "sid_pair_record_from_bytes: record is NULL");
	}
	*record = NULL;
	if (!data || size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "pair record data is empty");
	}
	plist_from_memory((const char *)data, (uint32_t)size, &plist, NULL);
	if (!plist || plist_get_node_type(plist) != PLIST_DICT) {
		plist_free(plist);
		return sid_fail(SID_E_INVALID_CONF, "pair record is not a plist dictionary");
	}
	result = (sid_pair_record_t *)calloc(1, sizeof(struct sid_pair_record));
	if (!result) {
		plist_free(plist);
		return sid_fail(SID_E_NO_MEMORY, "pair record allocation failed");
	}
	result->plist = plist;
	*record = result;
	return SID_E_SUCCESS;
}

sid_error_t sid_pair_record_read(const char *path, sid_pair_record_t **record)
{
	uint8_t *data = NULL;
	size_t size = 0;
	sid_error_t result;

	result = read_whole_file(path, &data, &size);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = sid_pair_record_from_bytes(data, size, record);
	free(data);
	return result;
}

sid_error_t sid_pair_record_to_bytes(const sid_pair_record_t *record,
                                     void **data,
                                     size_t *size)
{
	char *xml = NULL;
	uint32_t length = 0;

	if (!record || !data || !size) {
		return sid_fail(SID_E_INVALID_ARG, "sid_pair_record_to_bytes: invalid argument");
	}
	*data = NULL;
	*size = 0;
	plist_to_xml(record->plist, &xml, &length);
	if (!xml || length == 0) {
		free(xml);
		return sid_fail(SID_E_PROTOCOL, "could not serialise pair record");
	}
	*data = xml;
	*size = length;
	return SID_E_SUCCESS;
}

sid_error_t sid_pair_record_write(const sid_pair_record_t *record, const char *path)
{
	void *data = NULL;
	size_t size = 0;
	sid_error_t result;

	result = sid_pair_record_to_bytes(record, &data, &size);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = write_whole_file(path, data, size);
	free(data);
	return result;
}

void sid_pair_record_free(sid_pair_record_t *record)
{
	if (!record) {
		return;
	}
	plist_free(record->plist);
	free(record);
}

sid_error_t sid_pair_record_get_string(const sid_pair_record_t *record,
                                       const char *key,
                                       char **value)
{
	plist_t node;

	if (!record || !key || !value) {
		return sid_fail(SID_E_INVALID_ARG, "sid_pair_record_get_string: invalid argument");
	}
	*value = NULL;
	node = plist_dict_get_item(record->plist, key);
	if (!node || plist_get_node_type(node) != PLIST_STRING) {
		return sid_fail(SID_E_NOT_FOUND, "pair record has no string key %s", key);
	}
	plist_get_string_val(node, value);
	return *value ? SID_E_SUCCESS : sid_fail(SID_E_NO_MEMORY, "string allocation failed");
}

/* ---- RemotePairing pairing file ---------------------------------------- */

static void uuid_v3_dns(const char *name, char out[37])
{
	static const uint8_t namespace_dns[16] = {
		0x6b, 0xa7, 0xb8, 0x10, 0x9d, 0xad, 0x11, 0xd1,
		0x80, 0xb4, 0x00, 0xc0, 0x4f, 0xd4, 0x30, 0xc8
	};
	uint8_t *buffer;
	size_t name_len = strlen(name);
	uint8_t digest[16];

	buffer = (uint8_t *)malloc(16 + name_len);
	if (!buffer) {
		out[0] = '\0';
		return;
	}
	memcpy(buffer, namespace_dns, 16);
	memcpy(buffer + 16, name, name_len);
	if (sid_crypto_md5(buffer, 16 + name_len, digest) != 0) {
		free(buffer);
		out[0] = '\0';
		return;
	}
	free(buffer);
	digest[6] = (uint8_t)((digest[6] & 0x0f) | 0x30);
	digest[8] = (uint8_t)((digest[8] & 0x3f) | 0x80);
	snprintf(out, 37,
	         "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
	         digest[0], digest[1], digest[2], digest[3],
	         digest[4], digest[5], digest[6], digest[7],
	         digest[8], digest[9], digest[10], digest[11],
	         digest[12], digest[13], digest[14], digest[15]);
}

sid_error_t sid_rp_pairing_from_bytes(const void *data,
                                      size_t size,
                                      sid_rp_pairing_t **pairing)
{
	plist_t plist = NULL;
	plist_t private_node;
	plist_t public_node;
	plist_t identifier_node;
	plist_t alt_node;
	char *private_data = NULL;
	char *public_data = NULL;
	uint64_t private_len = 0;
	uint64_t public_len = 0;
	char *identifier = NULL;
	sid_rp_pairing_t *result;

	if (!pairing) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_pairing_from_bytes: pairing is NULL");
	}
	*pairing = NULL;
	if (!data || size == 0) {
		return sid_fail(SID_E_INVALID_ARG, "RemotePairing file data is empty");
	}
	plist_from_memory((const char *)data, (uint32_t)size, &plist, NULL);
	if (!plist || plist_get_node_type(plist) != PLIST_DICT) {
		plist_free(plist);
		return sid_fail(SID_E_INVALID_CONF, "RemotePairing file is not a plist dictionary");
	}

	private_node = plist_dict_get_item(plist, "private_key");
	public_node = plist_dict_get_item(plist, "public_key");
	identifier_node = plist_dict_get_item(plist, "identifier");
	if (!private_node || plist_get_node_type(private_node) != PLIST_DATA
	    || !public_node || plist_get_node_type(public_node) != PLIST_DATA
	    || !identifier_node || plist_get_node_type(identifier_node) != PLIST_STRING) {
		plist_free(plist);
		return sid_fail(SID_E_INVALID_CONF, "RemotePairing file lacks key or identifier fields");
	}
	plist_get_data_val(private_node, &private_data, &private_len);
	plist_get_data_val(public_node, &public_data, &public_len);
	plist_get_string_val(identifier_node, &identifier);
	if (!private_data || !public_data || private_len != 32 || public_len != 32 || !identifier) {
		free(private_data);
		free(public_data);
		free(identifier);
		plist_free(plist);
		return sid_fail(SID_E_INVALID_CONF, "RemotePairing key is not 32 bytes");
	}

	result = (sid_rp_pairing_t *)calloc(1, sizeof(struct sid_rp_pairing));
	if (!result) {
		free(private_data);
		free(public_data);
		free(identifier);
		plist_free(plist);
		return sid_fail(SID_E_NO_MEMORY, "pairing allocation failed");
	}
	memcpy(result->private_key, private_data, 32);
	memcpy(result->public_key, public_data, 32);
	result->identifier = identifier;
	alt_node = plist_dict_get_item(plist, "alt_irk");
	if (alt_node && plist_get_node_type(alt_node) == PLIST_DATA) {
		char *alt = NULL;
		uint64_t alt_len = 0;
		plist_get_data_val(alt_node, &alt, &alt_len);
		if (alt && alt_len == 16) {
			memcpy(result->alt_irk, alt, 16);
			result->has_alt_irk = 1;
		}
		free(alt);
	}
	free(private_data);
	free(public_data);
	plist_free(plist);
	*pairing = result;
	return SID_E_SUCCESS;
}

sid_error_t sid_rp_pairing_read(const char *path, sid_rp_pairing_t **pairing)
{
	uint8_t *data = NULL;
	size_t size = 0;
	sid_error_t result;

	result = read_whole_file(path, &data, &size);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = sid_rp_pairing_from_bytes(data, size, pairing);
	free(data);
	return result;
}

sid_error_t sid_rp_pairing_generate(const char *hostname, sid_rp_pairing_t **pairing)
{
	sid_rp_pairing_t *result;
	char uuid[37];

	if (!pairing) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_pairing_generate: pairing is NULL");
	}
	*pairing = NULL;
	if (!hostname || !*hostname) {
		return sid_fail(SID_E_INVALID_ARG, "hostname is empty");
	}
	result = (sid_rp_pairing_t *)calloc(1, sizeof(struct sid_rp_pairing));
	if (!result) {
		return sid_fail(SID_E_NO_MEMORY, "pairing allocation failed");
	}
	if (sid_crypto_ed25519_generate(result->private_key, result->public_key) != 0) {
		free(result);
		return sid_fail(SID_E_CRYPTO, "could not generate Ed25519 key");
	}
	uuid_v3_dns(hostname, uuid);
	if (!uuid[0]) {
		free(result);
		return sid_fail(SID_E_CRYPTO, "could not generate pairing identifier");
	}
	result->identifier = strdup(uuid);
	if (!result->identifier) {
		free(result);
		return sid_fail(SID_E_NO_MEMORY, "identifier allocation failed");
	}
	*pairing = result;
	return SID_E_SUCCESS;
}

sid_error_t sid_rp_pairing_randomize_identifier(sid_rp_pairing_t *pairing)
{
	uint8_t bytes[16];
	char uuid[37];
	char *copy;

	if (!pairing) {
		return sid_fail(SID_E_INVALID_ARG, "pairing is NULL");
	}
	if (sid_crypto_random(bytes, sizeof(bytes)) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not generate pairing identifier");
	}
	bytes[6] = (uint8_t)((bytes[6] & 0x0f) | 0x40);
	bytes[8] = (uint8_t)((bytes[8] & 0x3f) | 0x80);
	snprintf(uuid, sizeof(uuid),
	         "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
	         bytes[0], bytes[1], bytes[2], bytes[3],
	         bytes[4], bytes[5], bytes[6], bytes[7],
	         bytes[8], bytes[9], bytes[10], bytes[11],
	         bytes[12], bytes[13], bytes[14], bytes[15]);
	copy = strdup(uuid);
	if (!copy) {
		return sid_fail(SID_E_NO_MEMORY, "identifier allocation failed");
	}
	free(pairing->identifier);
	pairing->identifier = copy;
	return SID_E_SUCCESS;
}

sid_error_t sid_rp_pairing_to_bytes(const sid_rp_pairing_t *pairing,
                                    void **data,
                                    size_t *size)
{
	plist_t plist;
	char *xml = NULL;
	uint32_t length = 0;

	if (!pairing || !data || !size) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_pairing_to_bytes: invalid argument");
	}
	*data = NULL;
	*size = 0;
	plist = plist_new_dict();
	if (!plist) {
		return sid_fail(SID_E_NO_MEMORY, "plist allocation failed");
	}
	plist_dict_set_item(plist, "public_key",
	                    plist_new_data((const char *)pairing->public_key, 32));
	plist_dict_set_item(plist, "private_key",
	                    plist_new_data((const char *)pairing->private_key, 32));
	plist_dict_set_item(plist, "identifier", plist_new_string(pairing->identifier));
	if (pairing->has_alt_irk) {
		plist_dict_set_item(plist, "alt_irk",
		                    plist_new_data((const char *)pairing->alt_irk, 16));
	}
	plist_to_xml(plist, &xml, &length);
	plist_free(plist);
	if (!xml || length == 0) {
		free(xml);
		return sid_fail(SID_E_PROTOCOL, "could not serialise RemotePairing file");
	}
	*data = xml;
	*size = length;
	return SID_E_SUCCESS;
}

sid_error_t sid_rp_pairing_write(const sid_rp_pairing_t *pairing, const char *path)
{
	void *data = NULL;
	size_t size = 0;
	sid_error_t result;

	result = sid_rp_pairing_to_bytes(pairing, &data, &size);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = write_whole_file(path, data, size);
	free(data);
	return result;
}

sid_error_t sid_rp_pairing_set_alt_irk(sid_rp_pairing_t *pairing,
                                       const void *alt_irk,
                                       size_t size)
{
	if (!pairing || !alt_irk || size != 16) {
		return sid_fail(SID_E_INVALID_ARG, "alt_irk must be 16 bytes");
	}
	memcpy(pairing->alt_irk, alt_irk, 16);
	pairing->has_alt_irk = 1;
	return SID_E_SUCCESS;
}

sid_error_t sid_rp_pairing_clear_alt_irk(sid_rp_pairing_t *pairing)
{
	if (!pairing) {
		return sid_fail(SID_E_INVALID_ARG, "pairing is NULL");
	}
	pairing->has_alt_irk = 0;
	memset(pairing->alt_irk, 0, sizeof(pairing->alt_irk));
	return SID_E_SUCCESS;
}

const char *sid_rp_pairing_identifier(const sid_rp_pairing_t *pairing)
{
	return pairing ? pairing->identifier : NULL;
}

void sid_rp_pairing_free(sid_rp_pairing_t *pairing)
{
	if (!pairing) {
		return;
	}
	free(pairing->identifier);
	free(pairing);
}

/* Internal accessors. */
sid_error_t sid_rp_pairing_recreate_keys(sid_rp_pairing_t *pairing)
{
	if (!pairing) {
		return sid_fail(SID_E_INVALID_ARG, "pairing is NULL");
	}
	if (sid_crypto_ed25519_generate(pairing->private_key, pairing->public_key) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not generate Ed25519 key");
	}
	pairing->has_alt_irk = 0;
	memset(pairing->alt_irk, 0, sizeof(pairing->alt_irk));
	return SID_E_SUCCESS;
}

void sid_rp_pairing_set_keys(sid_rp_pairing_t *pairing,
                             const uint8_t private_key[32],
                             const uint8_t public_key[32])
{
	if (!pairing || !private_key || !public_key) {
		return;
	}
	memcpy(pairing->private_key, private_key, 32);
	memcpy(pairing->public_key, public_key, 32);
}

const uint8_t *sid_rp_pairing_private_key(const sid_rp_pairing_t *pairing)
{
	return pairing ? pairing->private_key : NULL;
}

const uint8_t *sid_rp_pairing_public_key(const sid_rp_pairing_t *pairing)
{
	return pairing ? pairing->public_key : NULL;
}

size_t sid_rp_pairing_alt_irk(const sid_rp_pairing_t *pairing, uint8_t out[16])
{
	if (!pairing || !pairing->has_alt_irk || !out) {
		return 0;
	}
	memcpy(out, pairing->alt_irk, 16);
	return 16;
}

plist_t sid_pair_record_plist(const sid_pair_record_t *record)
{
	return record ? record->plist : NULL;
}
