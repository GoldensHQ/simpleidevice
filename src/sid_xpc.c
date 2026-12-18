/*
 * sid_xpc.c
 * RemoteXPC (HTTP/2 + XPC) client and RSD handshake.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_xpc.h"
#include "sid_crypto.h"
#include "sid_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <unistd.h>
#endif
#include <openssl/evp.h>

#define HTTP2_MAGIC "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"
#define HTTP2_MAGIC_LEN 24

#define XPC_WRAPPER_MAGIC 0x29B00B92u
#define XPC_PAYLOAD_MAGIC 0x42133742u
#define XPC_PAYLOAD_VERSION 5u

#define XPC_TYPE_NULL 0x00001000u
#define XPC_TYPE_BOOL 0x00002000u
#define XPC_TYPE_INT64 0x00003000u
#define XPC_TYPE_UINT64 0x00004000u
#define XPC_TYPE_DOUBLE 0x00005000u
#define XPC_TYPE_DATE 0x00007000u
#define XPC_TYPE_DATA 0x00008000u
#define XPC_TYPE_STRING 0x00009000u
#define XPC_TYPE_UUID 0x0000A000u
#define XPC_TYPE_ARRAY 0x0000E000u
#define XPC_TYPE_DICTIONARY 0x0000F000u

#define XPC_FLAG_ALWAYS_SET 0x00000001u
#define XPC_FLAG_DATA_PRESENT 0x00000100u
#define XPC_FLAG_WANTING_REPLY 0x00010000u
#define XPC_FLAG_INIT_HANDSHAKE 0x00400000u

/* ---- byte buffer ------------------------------------------------------- */

struct xbuf {
	uint8_t *data;
	size_t len;
	size_t cap;
};

static int xb_reserve(struct xbuf *b, size_t extra)
{
	if (b->len + extra > b->cap) {
		size_t new_cap = b->cap ? b->cap * 2 : 256;
		uint8_t *grown;
		while (new_cap < b->len + extra) {
			new_cap *= 2;
		}
		grown = (uint8_t *)realloc(b->data, new_cap);
		if (!grown) {
			return -1;
		}
		b->data = grown;
		b->cap = new_cap;
	}
	return 0;
}

static int xb_append(struct xbuf *b, const void *data, size_t len)
{
	if (len == 0) {
		return 0;
	}
	if (xb_reserve(b, len) != 0) {
		return -1;
	}
	memcpy(b->data + b->len, data, len);
	b->len += len;
	return 0;
}

static int xb_zero(struct xbuf *b, size_t len)
{
	static const uint8_t zeros[8] = {0};
	while (len > sizeof(zeros)) {
		if (xb_append(b, zeros, sizeof(zeros)) != 0) {
			return -1;
		}
		len -= sizeof(zeros);
	}
	return xb_append(b, zeros, len);
}

static int xb_u32le(struct xbuf *b, uint32_t value)
{
	uint8_t bytes[4] = {
		(uint8_t)value, (uint8_t)(value >> 8),
		(uint8_t)(value >> 16), (uint8_t)(value >> 24)
	};
	return xb_append(b, bytes, 4);
}

static int xb_u64le(struct xbuf *b, uint64_t value)
{
	uint8_t bytes[8];
	int i;
	for (i = 0; i < 8; i++) {
		bytes[i] = (uint8_t)(value >> (i * 8));
	}
	return xb_append(b, bytes, 8);
}

static size_t pad4(size_t len)
{
	return (4 - (len % 4)) % 4;
}

/* Appends a complete encoded XPC object (type included). */
static int __attribute__((unused)) xpc_encode_plist_object(struct xbuf *out, plist_t node);

static int xpc_append_prefixed(struct xbuf *out, uint32_t type, const void *data, size_t len)
{
	if (xb_u32le(out, type) != 0 || xb_u32le(out, (uint32_t)len) != 0
	    || xb_append(out, data, len) != 0
	    || xb_zero(out, pad4(len)) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_dict_entry(struct xbuf *content, const char *key, const uint8_t *obj, size_t obj_len)
{
	size_t key_len = strlen(key) + 1;
	if (xb_append(content, key, key_len) != 0
	    || xb_zero(content, pad4(key_len)) != 0
	    || xb_append(content, obj, obj_len) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_wrap_dict(struct xbuf *out, const struct xbuf *content, uint32_t count)
{
	if (xb_u32le(out, XPC_TYPE_DICTIONARY) != 0
	    || xb_u32le(out, (uint32_t)(content->len + 4)) != 0
	    || xb_u32le(out, count) != 0
	    || xb_append(out, content->data, content->len) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_string_object(struct xbuf *out, const char *value, size_t len)
{
	char *copy = (char *)malloc(len + 1);
	int result;
	if (!copy) {
		return -1;
	}
	if (len) {
		memcpy(copy, value, len);
	}
	copy[len] = '\0';
	result = xpc_append_prefixed(out, XPC_TYPE_STRING, copy, len + 1);
	free(copy);
	return result;
}

static int xpc_encode_uint_object(struct xbuf *out, uint64_t value)
{
	if (xb_u32le(out, XPC_TYPE_UINT64) != 0 || xb_u64le(out, value) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_bool_object(struct xbuf *out, int value)
{
	uint8_t word[4] = {value ? 1 : 0, 0, 0, 0};
	if (xb_u32le(out, XPC_TYPE_BOOL) != 0 || xb_append(out, word, 4) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_empty_dict(struct xbuf *out)
{
	if (xb_u32le(out, XPC_TYPE_DICTIONARY) != 0
	    || xb_u32le(out, 4) != 0
	    || xb_u32le(out, 0) != 0) {
		return -1;
	}
	return 0;
}

static int xpc_encode_plist_object(struct xbuf *out, plist_t node)
{
	plist_type type;

	if (!node) {
		return xb_u32le(out, XPC_TYPE_NULL);
	}
	type = plist_get_node_type(node);
	switch (type) {
	case PLIST_STRING: {
		char *text = NULL;
		int result;
		plist_get_string_val(node, &text);
		if (!text) {
			return -1;
		}
		result = xpc_encode_string_object(out, text, strlen(text));
		free(text);
		return result;
	}
	case PLIST_UINT: {
		uint64_t value = 0;
		plist_get_uint_val(node, &value);
		return xpc_encode_uint_object(out, value);
	}
	case PLIST_BOOLEAN: {
		uint8_t value = 0;
		plist_get_bool_val(node, &value);
		return xpc_encode_bool_object(out, value != 0);
	}
	case PLIST_REAL: {
		double value = 0;
		uint64_t bits;
		plist_get_real_val(node, &value);
		memcpy(&bits, &value, sizeof(bits));
		if (xb_u32le(out, XPC_TYPE_DOUBLE) != 0 || xb_u64le(out, bits) != 0) {
			return -1;
		}
		return 0;
	}
	case PLIST_DATA: {
		char *data = NULL;
		uint64_t len = 0;
		int result;
		plist_get_data_val(node, &data, &len);
		if (!data && len > 0) {
			return -1;
		}
		result = xpc_append_prefixed(out, XPC_TYPE_DATA, data, (size_t)len);
		free(data);
		return result;
	}
	case PLIST_ARRAY: {
		struct xbuf content = {0};
		uint32_t count = plist_array_get_size(node);
		uint32_t i;
		for (i = 0; i < count; i++) {
			plist_t item = plist_array_get_item(node, i);
			if (xpc_encode_plist_object(&content, item) != 0) {
				free(content.data);
				return -1;
			}
		}
		if (xb_u32le(out, XPC_TYPE_ARRAY) != 0
		    || xb_u32le(out, (uint32_t)(content.len + 4)) != 0
		    || xb_u32le(out, count) != 0
		    || xb_append(out, content.data, content.len) != 0) {
			free(content.data);
			return -1;
		}
		free(content.data);
		return 0;
	}
	case PLIST_DICT: {
		struct xbuf content = {0};
		uint32_t count = plist_dict_get_size(node);
		plist_dict_iter iter = NULL;
		char *key = NULL;
		plist_t value = NULL;
		uint32_t encoded = 0;
		plist_dict_new_iter(node, &iter);
		if (iter) {
			for (;;) {
				struct xbuf obj = {0};
				key = NULL;
				value = NULL;
				plist_dict_next_item(node, iter, &key, &value);
				if (!key) {
					break;
				}
				if (xpc_encode_plist_object(&obj, value) != 0
				    || xpc_encode_dict_entry(&content, key, obj.data, obj.len) != 0) {
					free(obj.data);
					free(content.data);
					free(iter);
					return -1;
				}
				free(obj.data);
				free(key);
				encoded++;
			}
		}
		free(iter);
		if (xpc_encode_wrap_dict(out, &content, encoded != count ? encoded : count) != 0) {
			free(content.data);
			return -1;
		}
		free(content.data);
		return 0;
	}
	default:
		return xb_u32le(out, XPC_TYPE_NULL);
	}
}

/* ---- XPC decode to plist ----------------------------------------------- */

static int read_unaligned_u32(const uint8_t **cursor, const uint8_t *end, uint32_t *out)
{
	if (*cursor + 4 > end) {
		return -1;
	}
	*out = (uint32_t)(*cursor)[0]
	       | ((uint32_t)(*cursor)[1] << 8)
	       | ((uint32_t)(*cursor)[2] << 16)
	       | ((uint32_t)(*cursor)[3] << 24);
	*cursor += 4;
	return 0;
}

static int read_unaligned_u64(const uint8_t **cursor, const uint8_t *end, uint64_t *out)
{
	uint64_t value = 0;
	int i;
	if (*cursor + 8 > end) {
		return -1;
	}
	for (i = 0; i < 8; i++) {
		value |= (uint64_t)(*cursor)[i] << (i * 8);
	}
	*cursor += 8;
	*out = value;
	return 0;
}

static void format_uuid(const uint8_t bytes[16], char out[37])
{
	snprintf(out, 37,
	         "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
	         bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5],
	         bytes[6], bytes[7], bytes[8], bytes[9], bytes[10], bytes[11],
	         bytes[12], bytes[13], bytes[14], bytes[15]);
}

static int xpc_decode_object(const uint8_t **cursor, const uint8_t *end, plist_t *out, int depth)
{
	uint32_t type;
	uint32_t length;
	uint32_t count;
	uint32_t i;

	if (depth > 64 || read_unaligned_u32(cursor, end, &type) != 0) {
		return -1;
	}
	switch (type) {
	case XPC_TYPE_NULL:
		*out = plist_new_string("");
		return *out ? 0 : -1;
	case XPC_TYPE_BOOL: {
		uint32_t word;
		if (read_unaligned_u32(cursor, end, &word) != 0) {
			return -1;
		}
		*out = plist_new_bool(word != 0);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_INT64: {
		uint64_t value;
		if (read_unaligned_u64(cursor, end, &value) != 0) {
			return -1;
		}
		*out = plist_new_int((int64_t)value);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_UINT64: {
		uint64_t value;
		if (read_unaligned_u64(cursor, end, &value) != 0) {
			return -1;
		}
		*out = plist_new_uint(value);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_DOUBLE: {
		uint64_t bits;
		double value;
		if (read_unaligned_u64(cursor, end, &bits) != 0) {
			return -1;
		}
		memcpy(&value, &bits, sizeof(value));
		*out = plist_new_real(value);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_DATE: {
		uint64_t value;
		if (read_unaligned_u64(cursor, end, &value) != 0) {
			return -1;
		}
		*out = plist_new_uint(value);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_STRING: {
		const char *text;
		size_t text_len;
		if (read_unaligned_u32(cursor, end, &length) != 0 || *cursor + length > end) {
			return -1;
		}
		text = (const char *)*cursor;
		text_len = length;
		if (text_len > 0 && text[text_len - 1] == '\0') {
			text_len--;
		}
		{
			char *copy = (char *)malloc(text_len + 1);
			if (!copy) {
				return -1;
			}
			memcpy(copy, text, text_len);
			copy[text_len] = '\0';
			*out = plist_new_string(copy);
			free(copy);
		}
		*cursor += length + pad4(length);
		if (!*out) {
			return -1;
		}
		return 0;
	}
	case XPC_TYPE_DATA: {
		if (read_unaligned_u32(cursor, end, &length) != 0 || *cursor + length > end) {
			return -1;
		}
		*out = plist_new_data((const char *)*cursor, length);
		*cursor += length + pad4(length);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_UUID: {
		char text[37];
		if (*cursor + 16 > end) {
			return -1;
		}
		format_uuid(*cursor, text);
		*cursor += 16;
		*out = plist_new_string(text);
		return *out ? 0 : -1;
	}
	case XPC_TYPE_ARRAY: {
		if (read_unaligned_u32(cursor, end, &length) != 0 || read_unaligned_u32(cursor, end, &count) != 0) {
			return -1;
		}
		*out = plist_new_array();
		if (!*out) {
			return -1;
		}
		for (i = 0; i < count; i++) {
			plist_t item = NULL;
			if (xpc_decode_object(cursor, end, &item, depth + 1) != 0) {
				plist_free(*out);
				*out = NULL;
				return -1;
			}
			plist_array_append_item(*out, item);
		}
		return 0;
	}
	case XPC_TYPE_DICTIONARY: {
		if (read_unaligned_u32(cursor, end, &length) != 0 || read_unaligned_u32(cursor, end, &count) != 0) {
			return -1;
		}
		*out = plist_new_dict();
		if (!*out) {
			return -1;
		}
		for (i = 0; i < count; i++) {
			const char *key = (const char *)*cursor;
			const uint8_t *nul;
			size_t key_len;
			plist_t value = NULL;
			nul = (const uint8_t *)memchr(key, 0, (size_t)(end - *cursor));
			if (!nul) {
				plist_free(*out);
				*out = NULL;
				return -1;
			}
			key_len = (size_t)(nul - (const uint8_t *)key) + 1;
			*cursor += key_len + pad4(key_len);
			if (*cursor > end || xpc_decode_object(cursor, end, &value, depth + 1) != 0) {
				plist_free(*out);
				*out = NULL;
				return -1;
			}
			plist_dict_set_item(*out, key, value);
		}
		return 0;
	}
	default:
		/* Types we do not decode have no payload in this protocol. */
		*out = plist_new_string("");
		return *out ? 0 : -1;
	}
}

/* ---- HTTP/2 framing ---------------------------------------------------- */

static int http2_write_frame(sid_stream_t *stream, uint8_t type, uint8_t flags,
                             uint32_t stream_id, const void *payload, size_t length)
{
	uint8_t header[9];
	header[0] = (uint8_t)(length >> 16);
	header[1] = (uint8_t)(length >> 8);
	header[2] = (uint8_t)length;
	header[3] = type;
	header[4] = flags;
	header[5] = (uint8_t)((stream_id >> 24) & 0x7f);
	header[6] = (uint8_t)(stream_id >> 16);
	header[7] = (uint8_t)(stream_id >> 8);
	header[8] = (uint8_t)stream_id;
	if (sid_stream_write_all(stream, header, sizeof(header)) != 0) {
		return -1;
	}
	if (length > 0 && sid_stream_write_all(stream, payload, length) != 0) {
		return -1;
	}
	return 0;
}

static int http2_send_settings(sid_stream_t *stream, uint8_t flags)
{
	uint8_t payload[12];
	if (flags & 0x01) {
		return http2_write_frame(stream, 0x04, flags, 0, NULL, 0);
	}
	payload[0] = 0x00; payload[1] = 0x03; /* MAX_CONCURRENT_STREAMS */
	payload[2] = 0; payload[3] = 0; payload[4] = 0; payload[5] = 100;
	payload[6] = 0x00; payload[7] = 0x04; /* INITIAL_WINDOW_SIZE */
	payload[8] = 0x01; payload[9] = 0x00; payload[10] = 0x00; payload[11] = 0x00;
	return http2_write_frame(stream, 0x04, 0, 0, payload, sizeof(payload));
}

static int http2_send_window_update(sid_stream_t *stream, uint32_t stream_id, uint32_t increment)
{
	uint8_t payload[4];
	payload[0] = (uint8_t)(increment >> 24);
	payload[1] = (uint8_t)(increment >> 16);
	payload[2] = (uint8_t)(increment >> 8);
	payload[3] = (uint8_t)increment;
	return http2_write_frame(stream, 0x08, 0, stream_id, payload, 4);
}

static int http2_send_headers(sid_stream_t *stream, uint32_t stream_id)
{
	return http2_write_frame(stream, 0x01, 0x04, stream_id, NULL, 0);
}

static int http2_send_data(sid_stream_t *stream, uint32_t stream_id, const uint8_t *data, size_t length)
{
	size_t offset = 0;
	if (length == 0) {
		return http2_write_frame(stream, 0x00, 0, stream_id, NULL, 0);
	}
	while (offset < length) {
		size_t chunk = length - offset;
		if (chunk > 16384) {
			chunk = 16384;
		}
		if (http2_write_frame(stream, 0x00, 0, stream_id, data + offset, chunk) != 0) {
			return -1;
		}
		offset += chunk;
	}
	return 0;
}

struct frame_header {
	uint32_t length;
	uint8_t type;
	uint8_t flags;
	uint32_t stream_id;
};

static int http2_read_frame(sid_stream_t *stream, struct frame_header *header, uint8_t **payload)
{
	uint8_t raw[9];
	*payload = NULL;
	if (sid_stream_read_exact(stream, raw, 9) != 0) {
		return -1;
	}
	header->length = ((uint32_t)raw[0] << 16) | ((uint32_t)raw[1] << 8) | raw[2];
	header->type = raw[3];
	header->flags = raw[4];
	header->stream_id = (((uint32_t)raw[5] & 0x7f) << 24)
	                    | ((uint32_t)raw[6] << 16)
	                    | ((uint32_t)raw[7] << 8)
	                    | raw[8];
	if (header->length > (16u * 1024u * 1024u)) {
		return -1;
	}
	if (header->length > 0) {
		*payload = (uint8_t *)malloc(header->length + 1);
		if (!*payload) {
			return -1;
		}
		if (sid_stream_read_exact(stream, *payload, header->length) != 0) {
			free(*payload);
			*payload = NULL;
			return -1;
		}
		(*payload)[header->length] = 0;
	}
	return 0;
}

/* ---- XPC wrapper ------------------------------------------------------- */

static int xpc_send_frame(sid_stream_t *stream, uint32_t stream_id, uint32_t flags,
                          uint64_t message_id, const uint8_t *payload, size_t payload_len)
{
	struct xbuf wrapper = {0};
	struct xbuf body = {0};
	int result = -1;

	if (payload && payload_len > 0) {
		if (xb_u32le(&body, XPC_PAYLOAD_MAGIC) != 0
		    || xb_u32le(&body, XPC_PAYLOAD_VERSION) != 0
		    || xb_append(&body, payload, payload_len) != 0) {
			goto done;
		}
	}
	if (xb_u32le(&wrapper, XPC_WRAPPER_MAGIC) != 0
	    || xb_u32le(&wrapper, flags) != 0
	    || xb_u64le(&wrapper, body.len) != 0
	    || xb_u64le(&wrapper, message_id) != 0
	    || xb_append(&wrapper, body.data, body.len) != 0) {
		goto done;
	}
	result = http2_send_data(stream, stream_id, wrapper.data, wrapper.len);
done:
	free(wrapper.data);
	free(body.data);
	return result;
}

/* Handshake object with a raw XPC UUID field. */
static int xpc_build_device_handshake(struct xbuf *out, const uint8_t uuid[16])
{
	struct xbuf entries = {0};
	struct xbuf obj = {0};
	struct xbuf props_entries = {0};
	struct xbuf props_obj = {0};
	int result = -1;

	/* MessageType: "Handshake" */
	if (xpc_encode_string_object(&obj, "Handshake", 9) != 0
	    || xpc_encode_dict_entry(&entries, "MessageType", obj.data, obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	/* MessagingProtocolVersion: UInt64 7 */
	if (xpc_encode_uint_object(&obj, 7) != 0
	    || xpc_encode_dict_entry(&entries, "MessagingProtocolVersion", obj.data, obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	/* UUID: raw 16 bytes */
	if (xb_u32le(&obj, XPC_TYPE_UUID) != 0 || xb_append(&obj, uuid, 16) != 0
	    || xpc_encode_dict_entry(&entries, "UUID", obj.data, obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	/* Properties dictionary. */
	if (xpc_encode_uint_object(&obj, 0x0100000000000006ULL) != 0
	    || xpc_encode_dict_entry(&props_entries, "RemoteXPCVersionFlags", obj.data, obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	if (xpc_encode_bool_object(&obj, 1) != 0
	    || xpc_encode_dict_entry(&props_entries, "SensitivePropertiesVisible", obj.data, obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	if (xpc_encode_wrap_dict(&props_obj, &props_entries, 2) != 0
	    || xpc_encode_dict_entry(&entries, "Properties", props_obj.data, props_obj.len) != 0) {
		goto done;
	}
	obj.len = 0;
	/* Services: empty dictionary. */
	if (xpc_encode_empty_dict(&obj) != 0
	    || xpc_encode_dict_entry(&entries, "Services", obj.data, obj.len) != 0) {
		goto done;
	}
	if (xpc_encode_wrap_dict(out, &entries, 5) != 0) {
		goto done;
	}
	result = 0;
done:
	free(entries.data);
	free(obj.data);
	free(props_entries.data);
	free(props_obj.data);
	return result;
}

static int xpc_build_empty_dict(struct xbuf *out)
{
	return xpc_encode_empty_dict(out);
}

/* ---- stream reassembly ------------------------------------------------- */

struct stream_buffer {
	uint32_t stream_id;
	struct xbuf data;
};

struct xpc_reader {
	struct stream_buffer buffers[8];
	size_t count;
};

static struct xbuf *xpc_reader_buffer(struct xpc_reader *reader, uint32_t stream_id)
{
	size_t i;
	for (i = 0; i < reader->count; i++) {
		if (reader->buffers[i].stream_id == stream_id) {
			return &reader->buffers[i].data;
		}
	}
	if (reader->count >= 8) {
		return NULL;
	}
	reader->buffers[reader->count].stream_id = stream_id;
	return &reader->buffers[reader->count++].data;
}

static void xpc_reader_free(struct xpc_reader *reader)
{
	size_t i;
	for (i = 0; i < reader->count; i++) {
		free(reader->buffers[i].data.data);
	}
	reader->count = 0;
}

/*
 * Extract one complete XPC wrapper from the front of the buffer.
 * Returns 1 if extracted (sets *plist_out to decoded payload or NULL for
 * bodyless/empty), 0 if incomplete, -1 on malformed data.
 */
static int xpc_take_message(struct xbuf *buffer, plist_t *plist_out)
{
	uint32_t magic;
	uint64_t body_len;
	const uint8_t *cursor;
	const uint8_t *end;
	size_t total;
	plist_t value = NULL;

	*plist_out = NULL;
	if (buffer->len < 24) {
		return 0;
	}
	memcpy(&magic, buffer->data, 4);
	memcpy(&body_len, buffer->data + 8, 8);
	if (magic != XPC_WRAPPER_MAGIC) {
		return -1;
	}
	if (body_len > (16u * 1024u * 1024u)) {
		return -1;
	}
	total = 24 + (size_t)body_len;
	if (buffer->len < total) {
		return 0;
	}
	if (body_len >= 8) {
		uint32_t payload_magic;
		uint32_t version;
		memcpy(&payload_magic, buffer->data + 24, 4);
		memcpy(&version, buffer->data + 28, 4);
		if (payload_magic != XPC_PAYLOAD_MAGIC || version != XPC_PAYLOAD_VERSION) {
			return -1;
		}
		cursor = buffer->data + 32;
		end = buffer->data + total;
		if (xpc_decode_object(&cursor, end, &value, 0) != 0) {
			return -1;
		}
	}
	if (total < buffer->len) {
		memmove(buffer->data, buffer->data + total, buffer->len - total);
	}
	buffer->len -= total;
	*plist_out = value;
	return 1;
}

sid_error_t sid_xpc_rsd_handshake(sid_stream_t *stream, plist_t *peer_info_out)
{
	struct xpc_reader reader;
	struct xbuf obj = {0};
	uint8_t uuid[16];
	uint64_t root_message_id = 0;
	int got_settings = 0;
	int got_peer_info = 0;
	sid_error_t result = SID_E_SUCCESS;
	plist_t peer_info = NULL;

	if (!stream || !peer_info_out) {
		return sid_fail(SID_E_INVALID_ARG, "invalid XPC handshake argument");
	}
	*peer_info_out = NULL;
	memset(&reader, 0, sizeof(reader));

	if (sid_stream_write_all(stream, HTTP2_MAGIC, HTTP2_MAGIC_LEN) != 0
	    || http2_send_settings(stream, 0) != 0
	    || http2_send_window_update(stream, 0, 16u * 1024u * 1024u - 65535u) != 0
	    || http2_send_headers(stream, 1) != 0) {
		result = sid_fail(SID_E_IO, "RemoteXPC handshake write failed");
		goto done;
	}
	if (xpc_build_empty_dict(&obj) != 0
	    || xpc_send_frame(stream, 1, XPC_FLAG_ALWAYS_SET,
	                      0, obj.data, obj.len) != 0
	    || http2_send_headers(stream, 3) != 0
	    || xpc_send_frame(stream, 1, 0x0201, 0, NULL, 0) != 0
	    || xpc_send_frame(stream, 3, XPC_FLAG_ALWAYS_SET | XPC_FLAG_INIT_HANDSHAKE,
	                      0, NULL, 0) != 0) {
		result = sid_fail(SID_E_IO, "RemoteXPC handshake frames failed");
		goto done;
	}
	root_message_id = (root_message_id + 1) | 1;

	while (!got_settings) {
		struct frame_header header;
		uint8_t *payload = NULL;
		if (http2_read_frame(stream, &header, &payload) != 0) {
			result = sid_fail(SID_E_IO, "RemoteXPC handshake read failed");
			goto done;
		}
		if (header.type == 0x04 && (header.flags & 0x01) == 0) {
			got_settings = 1;
			if (http2_send_settings(stream, 0x01) != 0) {
				free(payload);
				result = sid_fail(SID_E_IO, "RemoteXPC SETTINGS ACK failed");
				goto done;
			}
		} else if (header.type == 0x07) {
			free(payload);
			result = sid_fail(SID_E_PROTOCOL, "RemoteXPC GOAWAY during handshake");
			goto done;
		}
		free(payload);
	}

	/* Match the host id used by pymobiledevice3: UUIDv3(NAMESPACE_DNS, hostname).
	 * iOS 27.2+ remoted re-attaches peers when the handshake UUID changes, so a
	 * random UUID breaks the RSD session. */
	{
		static const uint8_t dns_namespace[16] = {
			0x6b, 0xa7, 0xb8, 0x10, 0x9d, 0xad, 0x11, 0xd1,
			0x80, 0xb4, 0x00, 0xc0, 0x4f, 0xd4, 0x30, 0xc8
		};
		char hostname[256];
		uint8_t digest[EVP_MAX_MD_SIZE];
		unsigned int digest_len = 0;
		EVP_MD_CTX *md = EVP_MD_CTX_new();
		size_t host_len;
		if (!md || gethostname(hostname, sizeof(hostname)) != 0) {
			if (md) {
				EVP_MD_CTX_free(md);
			}
			result = sid_fail(SID_E_CRYPTO, "could not resolve host UUID");
			goto done;
		}
		hostname[sizeof(hostname) - 1] = '\0';
		host_len = strlen(hostname);
		if (EVP_DigestInit_ex(md, EVP_md5(), NULL) != 1
		    || EVP_DigestUpdate(md, dns_namespace, sizeof(dns_namespace)) != 1
		    || EVP_DigestUpdate(md, hostname, host_len) != 1
		    || EVP_DigestFinal_ex(md, digest, &digest_len) != 1
		    || digest_len < 16) {
			EVP_MD_CTX_free(md);
			result = sid_fail(SID_E_CRYPTO, "could not compute host UUID");
			goto done;
		}
		EVP_MD_CTX_free(md);
		memcpy(uuid, digest, 16);
		uuid[6] = (uint8_t)((uuid[6] & 0x0f) | 0x30);
		uuid[8] = (uint8_t)((uuid[8] & 0x3f) | 0x80);
	}
	obj.len = 0;
	if (xpc_build_device_handshake(&obj, uuid) != 0
	    || xpc_send_frame(stream, 1, XPC_FLAG_ALWAYS_SET | XPC_FLAG_DATA_PRESENT,
	                      root_message_id, obj.data, obj.len) != 0) {
		result = sid_fail(SID_E_IO, "RemoteXPC device handshake send failed");
		goto done;
	}
	root_message_id = (root_message_id + 1) | 1;

	while (!got_peer_info) {
		struct frame_header header;
		uint8_t *payload = NULL;
		struct xbuf *buffer;

		if (http2_read_frame(stream, &header, &payload) != 0) {
			result = sid_fail(SID_E_IO, "RemoteXPC peer info read failed");
			goto done;
		}
		switch (header.type) {
		case 0x00: { /* DATA */
			buffer = xpc_reader_buffer(&reader, header.stream_id);
			if (!buffer || (header.length && xb_append(buffer, payload, header.length) != 0)) {
				free(payload);
				result = sid_fail(SID_E_NO_MEMORY, "RemoteXPC buffer allocation failed");
				goto done;
			}
			if (header.length > 0) {
				http2_send_window_update(stream, 0, header.length);
				http2_send_window_update(stream, header.stream_id, header.length);
			}
			if (header.stream_id == 1) {
				for (;;) {
					plist_t message = NULL;
					int took = xpc_take_message(buffer, &message);
					if (took < 0) {
						result = sid_fail(SID_E_PROTOCOL, "malformed RemoteXPC message");
						free(payload);
						goto done;
					}
					if (took == 0) {
						break;
					}
					if (message) {
						if (plist_get_node_type(message) == PLIST_DICT
						    && plist_dict_get_size(message) > 0) {
							peer_info = message;
							got_peer_info = 1;
							break;
						}
						plist_free(message);
					}
				}
			}
			break;
		}
		case 0x04: /* SETTINGS */
			if ((header.flags & 0x01) == 0) {
				http2_send_settings(stream, 0x01);
			}
			break;
		case 0x07: /* GOAWAY */
			free(payload);
			result = sid_fail(SID_E_PROTOCOL, "RemoteXPC GOAWAY while waiting for peer info");
			goto done;
		case 0x03: /* RST_STREAM */
			free(payload);
			result = sid_fail(SID_E_PROTOCOL, "RemoteXPC RST_STREAM while waiting for peer info");
			goto done;
		default:
			break;
		}
		free(payload);
	}

done:
	free(obj.data);
	xpc_reader_free(&reader);
	if (result != SID_E_SUCCESS) {
		if (peer_info) {
			plist_free(peer_info);
		}
		return result;
	}
	*peer_info_out = peer_info;
	return SID_E_SUCCESS;
}
