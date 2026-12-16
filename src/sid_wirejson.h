/*
 * sid_wirejson.h
 * Small JSON parser/builder used by the RemotePairing and CDTunnel protocols.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_WIREJSON_H
#define SIMPLEIDEVICE_WIREJSON_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
	SID_JSON_NULL,
	SID_JSON_BOOL,
	SID_JSON_INT,
	SID_JSON_UINT,
	SID_JSON_DOUBLE,
	SID_JSON_STRING,
	SID_JSON_ARRAY,
	SID_JSON_OBJECT
} sid_json_type_t;

typedef struct sid_json sid_json_t;

struct sid_json {
	sid_json_type_t type;
	union {
		int boolean;
		int64_t integer;
		uint64_t uinteger;
		double number;
		char *string;
		struct {
			sid_json_t **items;
			size_t count;
		} array;
		struct {
			char **keys;
			sid_json_t **values;
			size_t count;
		} object;
	} value;
};

sid_json_t *sid_json_parse(const char *text, size_t length);
void sid_json_free(sid_json_t *json);
void sid_json_free_string(char *string);
void sid_json_free_bytes(uint8_t *bytes);

sid_json_t *sid_json_object_get(const sid_json_t *json, const char *key);
sid_json_t *sid_json_array_get(const sid_json_t *json, size_t index);
const char *sid_json_get_string(const sid_json_t *json);
int sid_json_get_u64(const sid_json_t *json, uint64_t *out);
char *sid_json_dup_string(const sid_json_t *json);

sid_json_t *sid_json_new_null(void);
sid_json_t *sid_json_new_bool(int value);
sid_json_t *sid_json_new_int(int64_t value);
sid_json_t *sid_json_new_uint(uint64_t value);
sid_json_t *sid_json_new_string(const char *value);
sid_json_t *sid_json_new_string_n(const char *value, size_t length);
sid_json_t *sid_json_new_base64(const void *data, size_t length);
sid_json_t *sid_json_new_array(void);
sid_json_t *sid_json_new_object(void);
void sid_json_object_set(sid_json_t *object, const char *key, sid_json_t *value);
void sid_json_array_append(sid_json_t *array, sid_json_t *value);
char *sid_json_dump(const sid_json_t *json, size_t *length);

/* Decodes a JSON string as base64; returns NULL on failure. */
uint8_t *sid_json_string_base64(const sid_json_t *json, size_t *out_len);

#endif /* SIMPLEIDEVICE_WIREJSON_H */
