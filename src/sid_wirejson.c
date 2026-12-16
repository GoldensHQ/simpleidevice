/*
 * sid_json.c
 * Small JSON parser/builder used by the RemotePairing and CDTunnel protocols.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_wirejson.h"
#include "sid_crypto.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sid_json_free_string(char *string)
{
	free(string);
}

void sid_json_free_bytes(uint8_t *bytes)
{
	free(bytes);
}

static sid_json_t *json_alloc(sid_json_type_t type)
{
	sid_json_t *json = (sid_json_t *)calloc(1, sizeof(sid_json_t));
	if (json) {
		json->type = type;
	}
	return json;
}

void sid_json_free(sid_json_t *json)
{
	size_t i;

	if (!json) {
		return;
	}
	switch (json->type) {
	case SID_JSON_STRING:
		free(json->value.string);
		break;
	case SID_JSON_ARRAY:
		for (i = 0; i < json->value.array.count; i++) {
			sid_json_free(json->value.array.items[i]);
		}
		free(json->value.array.items);
		break;
	case SID_JSON_OBJECT:
		for (i = 0; i < json->value.object.count; i++) {
			free(json->value.object.keys[i]);
			sid_json_free(json->value.object.values[i]);
		}
		free(json->value.object.keys);
		free(json->value.object.values);
		break;
	default:
		break;
	}
	free(json);
}

sid_json_t *sid_json_new_null(void)
{
	return json_alloc(SID_JSON_NULL);
}

sid_json_t *sid_json_new_bool(int value)
{
	sid_json_t *json = json_alloc(SID_JSON_BOOL);
	if (json) {
		json->value.boolean = value ? 1 : 0;
	}
	return json;
}

sid_json_t *sid_json_new_int(int64_t value)
{
	sid_json_t *json = json_alloc(SID_JSON_INT);
	if (json) {
		json->value.integer = value;
	}
	return json;
}

sid_json_t *sid_json_new_uint(uint64_t value)
{
	sid_json_t *json = json_alloc(SID_JSON_UINT);
	if (json) {
		json->value.uinteger = value;
	}
	return json;
}

sid_json_t *sid_json_new_string_n(const char *value, size_t length)
{
	sid_json_t *json = json_alloc(SID_JSON_STRING);
	char *copy;
	if (!json) {
		return NULL;
	}
	copy = (char *)malloc(length + 1);
	if (!copy) {
		free(json);
		return NULL;
	}
	if (length) {
		memcpy(copy, value, length);
	}
	copy[length] = '\0';
	json->value.string = copy;
	return json;
}

sid_json_t *sid_json_new_string(const char *value)
{
	return sid_json_new_string_n(value ? value : "", value ? strlen(value) : 0);
}

sid_json_t *sid_json_new_base64(const void *data, size_t length)
{
	char *encoded = sid_base64_encode(data, length);
	sid_json_t *json;
	if (!encoded) {
		return NULL;
	}
	json = sid_json_new_string(encoded);
	free(encoded);
	return json;
}

sid_json_t *sid_json_new_array(void)
{
	return json_alloc(SID_JSON_ARRAY);
}

sid_json_t *sid_json_new_object(void)
{
	return json_alloc(SID_JSON_OBJECT);
}

void sid_json_object_set(sid_json_t *object, const char *key, sid_json_t *value)
{
	size_t i;
	char *key_copy;
	sid_json_t **new_values;
	char **new_keys;

	if (!object || object->type != SID_JSON_OBJECT || !key || !value) {
		sid_json_free(value);
		return;
	}
	for (i = 0; i < object->value.object.count; i++) {
		if (strcmp(object->value.object.keys[i], key) == 0) {
			sid_json_free(object->value.object.values[i]);
			object->value.object.values[i] = value;
			return;
		}
	}
	key_copy = strdup(key);
	if (!key_copy) {
		sid_json_free(value);
		return;
	}
	new_keys = (char **)realloc(object->value.object.keys,
	                            (object->value.object.count + 1) * sizeof(char *));
	if (!new_keys) {
		free(key_copy);
		sid_json_free(value);
		return;
	}
	object->value.object.keys = new_keys;
	new_values = (sid_json_t **)realloc(object->value.object.values,
	                                    (object->value.object.count + 1) * sizeof(sid_json_t *));
	if (!new_values) {
		free(key_copy);
		sid_json_free(value);
		return;
	}
	object->value.object.values = new_values;
	object->value.object.keys[object->value.object.count] = key_copy;
	object->value.object.values[object->value.object.count] = value;
	object->value.object.count++;
}

void sid_json_array_append(sid_json_t *array, sid_json_t *value)
{
	sid_json_t **items;

	if (!array || array->type != SID_JSON_ARRAY || !value) {
		sid_json_free(value);
		return;
	}
	items = (sid_json_t **)realloc(array->value.array.items,
	                               (array->value.array.count + 1) * sizeof(sid_json_t *));
	if (!items) {
		sid_json_free(value);
		return;
	}
	array->value.array.items = items;
	array->value.array.items[array->value.array.count++] = value;
}

sid_json_t *sid_json_object_get(const sid_json_t *json, const char *key)
{
	size_t i;

	if (!json || json->type != SID_JSON_OBJECT || !key) {
		return NULL;
	}
	for (i = 0; i < json->value.object.count; i++) {
		if (strcmp(json->value.object.keys[i], key) == 0) {
			return json->value.object.values[i];
		}
	}
	return NULL;
}

sid_json_t *sid_json_array_get(const sid_json_t *json, size_t index)
{
	if (!json || json->type != SID_JSON_ARRAY || index >= json->value.array.count) {
		return NULL;
	}
	return json->value.array.items[index];
}

const char *sid_json_get_string(const sid_json_t *json)
{
	if (!json || json->type != SID_JSON_STRING) {
		return NULL;
	}
	return json->value.string;
}

char *sid_json_dup_string(const sid_json_t *json)
{
	const char *text = sid_json_get_string(json);
	return text ? strdup(text) : NULL;
}

int sid_json_get_u64(const sid_json_t *json, uint64_t *out)
{
	if (!json || !out) {
		return -1;
	}
	if (json->type == SID_JSON_UINT) {
		*out = json->value.uinteger;
		return 0;
	}
	if (json->type == SID_JSON_INT && json->value.integer >= 0) {
		*out = (uint64_t)json->value.integer;
		return 0;
	}
	if (json->type == SID_JSON_STRING) {
		char *end = NULL;
		unsigned long long value = strtoull(json->value.string, &end, 10);
		if (end && *end == '\0' && end != json->value.string) {
			*out = (uint64_t)value;
			return 0;
		}
	}
	return -1;
}

uint8_t *sid_json_string_base64(const sid_json_t *json, size_t *out_len)
{
	const char *text = sid_json_get_string(json);
	if (!text) {
		return NULL;
	}
	return sid_base64_decode(text, strlen(text), out_len);
}

/* ---- parser ------------------------------------------------------------ */

struct parser {
	const char *text;
	size_t length;
	size_t position;
};

static void skip_ws(struct parser *p)
{
	while (p->position < p->length) {
		char c = p->text[p->position];
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
			p->position++;
		} else {
			break;
		}
	}
}

static int append_utf8(char **buffer, size_t *length, size_t *capacity, unsigned int codepoint)
{
	unsigned char bytes[4];
	size_t count;
	size_t i;

	if (codepoint <= 0x7f) {
		bytes[0] = (unsigned char)codepoint;
		count = 1;
	} else if (codepoint <= 0x7ff) {
		bytes[0] = (unsigned char)(0xc0 | (codepoint >> 6));
		bytes[1] = (unsigned char)(0x80 | (codepoint & 0x3f));
		count = 2;
	} else if (codepoint <= 0xffff) {
		bytes[0] = (unsigned char)(0xe0 | (codepoint >> 12));
		bytes[1] = (unsigned char)(0x80 | ((codepoint >> 6) & 0x3f));
		bytes[2] = (unsigned char)(0x80 | (codepoint & 0x3f));
		count = 3;
	} else {
		bytes[0] = (unsigned char)(0xf0 | (codepoint >> 18));
		bytes[1] = (unsigned char)(0x80 | ((codepoint >> 12) & 0x3f));
		bytes[2] = (unsigned char)(0x80 | ((codepoint >> 6) & 0x3f));
		bytes[3] = (unsigned char)(0x80 | (codepoint & 0x3f));
		count = 4;
	}
	if (*length + count + 1 > *capacity) {
		size_t new_cap = (*capacity ? *capacity * 2 : 64) + count;
		char *grown = (char *)realloc(*buffer, new_cap);
		if (!grown) {
			return -1;
		}
		*buffer = grown;
		*capacity = new_cap;
	}
	for (i = 0; i < count; i++) {
		(*buffer)[(*length)++] = (char)bytes[i];
	}
	return 0;
}

static int parse_hex4(struct parser *p, unsigned int *out)
{
	unsigned int value = 0;
	int i;

	if (p->position + 4 > p->length) {
		return -1;
	}
	for (i = 0; i < 4; i++) {
		char c = p->text[p->position++];
		value <<= 4;
		if (c >= '0' && c <= '9') {
			value |= (unsigned int)(c - '0');
		} else if (c >= 'a' && c <= 'f') {
			value |= (unsigned int)(c - 'a' + 10);
		} else if (c >= 'A' && c <= 'F') {
			value |= (unsigned int)(c - 'A' + 10);
		} else {
			return -1;
		}
	}
	*out = value;
	return 0;
}

static char *parse_string_raw(struct parser *p)
{
	char *buffer = NULL;
	size_t length = 0;
	size_t capacity = 0;

	if (p->position >= p->length || p->text[p->position] != '"') {
		return NULL;
	}
	p->position++;
	while (p->position < p->length) {
		char c = p->text[p->position++];
		if (c == '"') {
			if (!buffer) {
				buffer = strdup("");
			} else {
				buffer[length] = '\0';
			}
			return buffer;
		}
		if (c == '\\') {
			unsigned int codepoint;
			if (p->position >= p->length) {
				break;
			}
			c = p->text[p->position++];
			switch (c) {
			case '"': case '\\': case '/': codepoint = (unsigned char)c; break;
			case 'b': codepoint = '\b'; break;
			case 'f': codepoint = '\f'; break;
			case 'n': codepoint = '\n'; break;
			case 'r': codepoint = '\r'; break;
			case 't': codepoint = '\t'; break;
			case 'u':
				if (parse_hex4(p, &codepoint) != 0) {
					free(buffer);
					return NULL;
				}
				if (codepoint >= 0xd800 && codepoint <= 0xdbff
				    && p->position + 6 <= p->length
				    && p->text[p->position] == '\\' && p->text[p->position + 1] == 'u') {
					unsigned int low;
					p->position += 2;
					if (parse_hex4(p, &low) != 0 || low < 0xdc00 || low > 0xdfff) {
						free(buffer);
						return NULL;
					}
					codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
				}
				break;
			default:
				free(buffer);
				return NULL;
			}
			if (append_utf8(&buffer, &length, &capacity, codepoint) != 0) {
				free(buffer);
				return NULL;
			}
		} else {
			if (length + 2 > capacity) {
				size_t new_cap = capacity ? capacity * 2 : 64;
				char *grown = (char *)realloc(buffer, new_cap);
				if (!grown) {
					free(buffer);
					return NULL;
				}
				buffer = grown;
				capacity = new_cap;
			}
			buffer[length++] = c;
		}
	}
	free(buffer);
	return NULL;
}

static sid_json_t *parse_value(struct parser *p, int depth);

static sid_json_t *parse_number(struct parser *p)
{
	size_t start = p->position;
	int is_negative = 0;
	int is_integer = 1;
	char *copy;
	char *end = NULL;
	sid_json_t *json;

	if (p->text[p->position] == '-') {
		is_negative = 1;
		p->position++;
	}
	while (p->position < p->length && isdigit((unsigned char)p->text[p->position])) {
		p->position++;
	}
	if (p->position < p->length && p->text[p->position] == '.') {
		is_integer = 0;
		p->position++;
		while (p->position < p->length && isdigit((unsigned char)p->text[p->position])) {
			p->position++;
		}
	}
	if (p->position < p->length && (p->text[p->position] == 'e' || p->text[p->position] == 'E')) {
		is_integer = 0;
		p->position++;
		if (p->position < p->length && (p->text[p->position] == '+' || p->text[p->position] == '-')) {
			p->position++;
		}
		while (p->position < p->length && isdigit((unsigned char)p->text[p->position])) {
			p->position++;
		}
	}
	copy = strndup(p->text + start, p->position - start);
	if (!copy) {
		return NULL;
	}
	if (is_integer) {
		if (is_negative) {
			long long value = strtoll(copy, &end, 10);
			json = (*end == '\0') ? sid_json_new_int((int64_t)value) : NULL;
		} else {
			unsigned long long value = strtoull(copy, &end, 10);
			json = (*end == '\0') ? sid_json_new_uint((uint64_t)value) : NULL;
		}
	} else {
		double value = strtod(copy, &end);
		json = (*end == '\0') ? json_alloc(SID_JSON_DOUBLE) : NULL;
		if (json) {
			json->value.number = value;
		}
	}
	free(copy);
	return json;
}

static sid_json_t *parse_value(struct parser *p, int depth)
{
	char c;

	if (depth > 64) {
		return NULL;
	}
	skip_ws(p);
	if (p->position >= p->length) {
		return NULL;
	}
	c = p->text[p->position];
	if (c == '"') {
		char *string = parse_string_raw(p);
		sid_json_t *json;
		if (!string) {
			return NULL;
		}
		json = sid_json_new_string(string);
		free(string);
		return json;
	}
	if (c == '{') {
		sid_json_t *object = sid_json_new_object();
		if (!object) {
			return NULL;
		}
		p->position++;
		skip_ws(p);
		if (p->position < p->length && p->text[p->position] == '}') {
			p->position++;
			return object;
		}
		for (;;) {
			char *key;
			sid_json_t *value;
			skip_ws(p);
			key = parse_string_raw(p);
			if (!key) {
				sid_json_free(object);
				return NULL;
			}
			skip_ws(p);
			if (p->position >= p->length || p->text[p->position] != ':') {
				free(key);
				sid_json_free(object);
				return NULL;
			}
			p->position++;
			value = parse_value(p, depth + 1);
			if (!value) {
				free(key);
				sid_json_free(object);
				return NULL;
			}
			sid_json_object_set(object, key, value);
			free(key);
			skip_ws(p);
			if (p->position < p->length && p->text[p->position] == ',') {
				p->position++;
				continue;
			}
			if (p->position < p->length && p->text[p->position] == '}') {
				p->position++;
				return object;
			}
			sid_json_free(object);
			return NULL;
		}
	}
	if (c == '[') {
		sid_json_t *array = sid_json_new_array();
		if (!array) {
			return NULL;
		}
		p->position++;
		skip_ws(p);
		if (p->position < p->length && p->text[p->position] == ']') {
			p->position++;
			return array;
		}
		for (;;) {
			sid_json_t *value = parse_value(p, depth + 1);
			if (!value) {
				sid_json_free(array);
				return NULL;
			}
			sid_json_array_append(array, value);
			skip_ws(p);
			if (p->position < p->length && p->text[p->position] == ',') {
				p->position++;
				continue;
			}
			if (p->position < p->length && p->text[p->position] == ']') {
				p->position++;
				return array;
			}
			sid_json_free(array);
			return NULL;
		}
	}
	if (c == 't' && p->position + 4 <= p->length
	    && memcmp(p->text + p->position, "true", 4) == 0) {
		p->position += 4;
		return sid_json_new_bool(1);
	}
	if (c == 'f' && p->position + 5 <= p->length
	    && memcmp(p->text + p->position, "false", 5) == 0) {
		p->position += 5;
		return sid_json_new_bool(0);
	}
	if (c == 'n' && p->position + 4 <= p->length
	    && memcmp(p->text + p->position, "null", 4) == 0) {
		p->position += 4;
		return sid_json_new_null();
	}
	if (c == '-' || isdigit((unsigned char)c)) {
		return parse_number(p);
	}
	return NULL;
}

sid_json_t *sid_json_parse(const char *text, size_t length)
{
	struct parser p;
	sid_json_t *json;

	if (!text || length == 0) {
		return NULL;
	}
	p.text = text;
	p.length = length;
	p.position = 0;
	json = parse_value(&p, 0);
	if (!json) {
		return NULL;
	}
	skip_ws(&p);
	if (p.position != p.length) {
		sid_json_free(json);
		return NULL;
	}
	return json;
}

/* ---- builder ----------------------------------------------------------- */

struct buffer {
	char *data;
	size_t length;
	size_t capacity;
};

static int buffer_append(struct buffer *b, const void *data, size_t length)
{
	if (b->length + length + 1 > b->capacity) {
		size_t new_cap = b->capacity ? b->capacity * 2 : 256;
		char *grown;
		while (new_cap < b->length + length + 1) {
			new_cap *= 2;
		}
		grown = (char *)realloc(b->data, new_cap);
		if (!grown) {
			return -1;
		}
		b->data = grown;
		b->capacity = new_cap;
	}
	memcpy(b->data + b->length, data, length);
	b->length += length;
	b->data[b->length] = '\0';
	return 0;
}

static int buffer_append_char(struct buffer *b, char c)
{
	return buffer_append(b, &c, 1);
}

static int dump_string(struct buffer *b, const char *string)
{
	const unsigned char *p = (const unsigned char *)string;

	if (buffer_append_char(b, '"') != 0) {
		return -1;
	}
	while (*p) {
		const char *escape = NULL;
		char escape_buf[8];
		switch (*p) {
		case '"': escape = "\\\""; break;
		case '\\': escape = "\\\\"; break;
		case '\b': escape = "\\b"; break;
		case '\f': escape = "\\f"; break;
		case '\n': escape = "\\n"; break;
		case '\r': escape = "\\r"; break;
		case '\t': escape = "\\t"; break;
		default:
			if (*p < 0x20) {
				snprintf(escape_buf, sizeof(escape_buf), "\\u%04x", *p);
				escape = escape_buf;
			}
			break;
		}
		if (escape) {
			if (buffer_append(b, escape, strlen(escape)) != 0) {
				return -1;
			}
		} else if (buffer_append_char(b, (char)*p) != 0) {
			return -1;
		}
		p++;
	}
	return buffer_append_char(b, '"');
}

static int dump_value(struct buffer *b, const sid_json_t *json)
{
	char number[64];
	size_t i;

	if (!json) {
		return buffer_append(b, "null", 4);
	}
	switch (json->type) {
	case SID_JSON_NULL:
		return buffer_append(b, "null", 4);
	case SID_JSON_BOOL:
		return buffer_append(b, json->value.boolean ? "true" : "false",
		                     json->value.boolean ? 4 : 5);
	case SID_JSON_INT:
		snprintf(number, sizeof(number), "%lld", (long long)json->value.integer);
		return buffer_append(b, number, strlen(number));
	case SID_JSON_UINT:
		snprintf(number, sizeof(number), "%llu",
		         (unsigned long long)json->value.uinteger);
		return buffer_append(b, number, strlen(number));
	case SID_JSON_DOUBLE:
		snprintf(number, sizeof(number), "%.17g", json->value.number);
		return buffer_append(b, number, strlen(number));
	case SID_JSON_STRING:
		return dump_string(b, json->value.string);
	case SID_JSON_ARRAY:
		if (buffer_append_char(b, '[') != 0) {
			return -1;
		}
		for (i = 0; i < json->value.array.count; i++) {
			if (i && buffer_append_char(b, ',') != 0) {
				return -1;
			}
			if (dump_value(b, json->value.array.items[i]) != 0) {
				return -1;
			}
		}
		return buffer_append_char(b, ']');
	case SID_JSON_OBJECT:
		if (buffer_append_char(b, '{') != 0) {
			return -1;
		}
		for (i = 0; i < json->value.object.count; i++) {
			if (i && buffer_append_char(b, ',') != 0) {
				return -1;
			}
			if (dump_string(b, json->value.object.keys[i]) != 0
			    || buffer_append_char(b, ':') != 0
			    || dump_value(b, json->value.object.values[i]) != 0) {
				return -1;
			}
		}
		return buffer_append_char(b, '}');
	default:
		break;
	}
	return -1;
}

char *sid_json_dump(const sid_json_t *json, size_t *length)
{
	struct buffer b = {0};

	if (!json) {
		return NULL;
	}
	if (dump_value(&b, json) != 0) {
		free(b.data);
		return NULL;
	}
	if (length) {
		*length = b.length;
	}
	return b.data ? b.data : strdup("");
}
