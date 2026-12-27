/*
 * sid_rppair.c
 * RemotePairing pair-verify, host-initiated pair-setup and the pairable-host
 * responder (device-initiated pairing).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"
#include "sid_crypto.h"
#include "sid_stream.h"
#include "sid_srp6a.h"
#include "sid_wirejson.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define sid_socket_close closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#define sid_socket_close close
#endif

#define RPPAIRING_MAGIC "RPPairing"
#define RPPAIRING_MAGIC_LEN 9
#define WIRE_PROTOCOL_VERSION 19
#define PAIRABLE_HOST_WIRE_VERSION 26

#define TLV_METHOD 0x00
#define TLV_IDENTIFIER 0x01
#define TLV_SALT 0x02
#define TLV_PUBLIC_KEY 0x03
#define TLV_PROOF 0x04
#define TLV_ENCRYPTED_DATA 0x05
#define TLV_STATE 0x06
#define TLV_ERROR 0x07
#define TLV_SIGNATURE 0x0a
#define TLV_INFO 0x11

/* ---- growable buffers -------------------------------------------------- */

typedef struct byte_buf {
	uint8_t *data;
	size_t length;
	size_t capacity;
} byte_buf_t;

static void buf_free(byte_buf_t *buf)
{
	free(buf->data);
	memset(buf, 0, sizeof(*buf));
}

static int buf_append(byte_buf_t *buf, const void *data, size_t length)
{
	if (buf->length + length > buf->capacity) {
		size_t capacity = buf->capacity ? buf->capacity * 2 : 256;
		uint8_t *grown;
		while (capacity < buf->length + length) {
			capacity *= 2;
		}
		grown = (uint8_t *)realloc(buf->data, capacity);
		if (!grown) {
			return -1;
		}
		buf->data = grown;
		buf->capacity = capacity;
	}
	if (length > 0) {
		memcpy(buf->data + buf->length, data, length);
		buf->length += length;
	}
	return 0;
}

static int buf_append_byte(byte_buf_t *buf, uint8_t value)
{
	return buf_append(buf, &value, 1);
}

static int tlv_buf_add(byte_buf_t *buf, uint8_t type, const void *data, size_t length)
{
	const uint8_t *bytes = (const uint8_t *)data;
	size_t offset = 0;

	if (length == 0) {
		uint8_t header[2] = {type, 0};
		return buf_append(buf, header, 2);
	}
	while (offset < length) {
		size_t chunk = length - offset;
		uint8_t header[2];
		if (chunk > 255) {
			chunk = 255;
		}
		header[0] = type;
		header[1] = (uint8_t)chunk;
		if (buf_append(buf, header, 2) != 0
		    || buf_append(buf, bytes + offset, chunk) != 0) {
			return -1;
		}
		offset += chunk;
	}
	return 0;
}

/* ---- TLV8 parsing ------------------------------------------------------ */

typedef struct tlv_field {
	uint8_t type;
	byte_buf_t value;
} tlv_field_t;

typedef struct tlv_list {
	tlv_field_t *fields;
	size_t count;
} tlv_list_t;

static void tlv_list_free(tlv_list_t *list)
{
	size_t i;
	for (i = 0; i < list->count; i++) {
		buf_free(&list->fields[i].value);
	}
	free(list->fields);
	memset(list, 0, sizeof(*list));
}

static tlv_field_t *tlv_list_find(tlv_list_t *list, uint8_t type)
{
	size_t i;
	for (i = 0; i < list->count; i++) {
		if (list->fields[i].type == type) {
			return &list->fields[i];
		}
	}
	return NULL;
}

static int tlv_list_parse(const uint8_t *data, size_t length, tlv_list_t *out)
{
	size_t index = 0;

	memset(out, 0, sizeof(*out));
	while (index + 2 <= length) {
		uint8_t type = data[index];
		size_t chunk = data[index + 1];
		tlv_field_t *field;
		size_t i;

		if (index + 2 + chunk > length) {
			tlv_list_free(out);
			return -1;
		}
		if (chunk > 0) {
			field = NULL;
			for (i = 0; i < out->count; i++) {
				if (out->fields[i].type == type) {
					field = &out->fields[i];
					break;
				}
			}
			if (!field) {
				tlv_field_t *grown = (tlv_field_t *)realloc(out->fields,
				    (out->count + 1) * sizeof(tlv_field_t));
				if (!grown) {
					tlv_list_free(out);
					return -1;
				}
				out->fields = grown;
				field = &out->fields[out->count++];
				memset(field, 0, sizeof(*field));
				field->type = type;
			}
			if (buf_append(&field->value, data + index + 2, chunk) != 0) {
				tlv_list_free(out);
				return -1;
			}
		}
		index += 2 + chunk;
	}
	if (index != length) {
		tlv_list_free(out);
		return -1;
	}
	return 0;
}

static sid_error_t tlv_expect_no_error(const tlv_list_t *list)
{
	if (tlv_list_find((tlv_list_t *)list, TLV_ERROR)) {
		return sid_fail(SID_E_PROTOCOL, "device returned a pairing error");
	}
	return SID_E_SUCCESS;
}

static sid_error_t tlv_expect_state(tlv_list_t *list, uint8_t expected)
{
	tlv_field_t *state = tlv_list_find(list, TLV_STATE);

	if (!state || state->value.length != 1 || state->value.data[0] != expected) {
		return sid_fail(SID_E_PROTOCOL, "unexpected pair-setup state (expected %u)",
		                (unsigned)expected);
	}
	return SID_E_SUCCESS;
}

/* ---- RPPairing JSON transport ------------------------------------------ */

typedef struct rp_channel {
	sid_stream_t *stream;
	const char *origin;
	uint64_t sequence;
} rp_channel_t;

static uint16_t read_be16(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static void write_be16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value >> 8);
	p[1] = (uint8_t)value;
}

static int rp_send_json(rp_channel_t *channel, const sid_json_t *json)
{
	size_t length = 0;
	char *body = sid_json_dump(json, &length);
	uint8_t header[RPPAIRING_MAGIC_LEN + 2];
	int result;

	if (!body || length > 65535) {
		free(body);
		return -1;
	}
	memcpy(header, RPPAIRING_MAGIC, RPPAIRING_MAGIC_LEN);
	write_be16(header + RPPAIRING_MAGIC_LEN, (uint16_t)length);
	result = sid_stream_write_all(channel->stream, header, sizeof(header));
	if (result == 0) {
		result = sid_stream_write_all(channel->stream, body, length);
	}
	free(body);
	return result;
}

static sid_json_t *rp_receive_json(rp_channel_t *channel)
{
	uint8_t header[RPPAIRING_MAGIC_LEN + 2];
	uint16_t length;
	uint8_t *body;
	sid_json_t *json;

	if (sid_stream_read_exact(channel->stream, header, sizeof(header)) != 0) {
		return NULL;
	}
	if (memcmp(header, RPPAIRING_MAGIC, RPPAIRING_MAGIC_LEN) != 0) {
		sid_log_write(2, "RPPairing: bad frame magic");
		return NULL;
	}
	length = read_be16(header + RPPAIRING_MAGIC_LEN);
	body = (uint8_t *)malloc((size_t)length + 1);
	if (!body) {
		return NULL;
	}
	if (length > 0 && sid_stream_read_exact(channel->stream, body, length) != 0) {
		free(body);
		return NULL;
	}
	body[length] = 0;
	json = sid_json_parse((const char *)body, length);
	free(body);
	return json;
}

static void rp_send_plain(rp_channel_t *channel, sid_json_t *payload)
{
	sid_json_t *envelope = sid_json_new_object();
	sid_json_t *plain = sid_json_new_object();
	sid_json_t *box = sid_json_new_object();
	const char *origin = channel->origin ? channel->origin : "host";

	sid_json_object_set(box, "_0", payload);
	sid_json_object_set(plain, "plain", box);
	sid_json_object_set(envelope, "message", plain);
	sid_json_object_set(envelope, "originatedBy", sid_json_new_string(origin));
	sid_json_object_set(envelope, "sequenceNumber", sid_json_new_uint(channel->sequence));
	if (rp_send_json(channel, envelope) != 0) {
		sid_log_write(2, "RPPairing: failed to send frame");
	}
	sid_json_free(envelope);
	channel->sequence++;
}

static sid_json_t *json_deep_copy(const sid_json_t *json)
{
	char *text;
	size_t length = 0;
	sid_json_t *copy;

	if (!json) {
		return NULL;
	}
	text = sid_json_dump(json, &length);
	if (!text) {
		return NULL;
	}
	copy = sid_json_parse(text, length);
	free(text);
	return copy;
}

static sid_json_t *rp_receive_plain(rp_channel_t *channel)
{
	sid_json_t *envelope = rp_receive_json(channel);
	sid_json_t *message;
	sid_json_t *plain;
	sid_json_t *box;
	sid_json_t *copy = NULL;

	if (!envelope) {
		return NULL;
	}
	message = sid_json_object_get(envelope, "message");
	plain = message ? sid_json_object_get(message, "plain") : NULL;
	box = plain ? sid_json_object_get(plain, "_0") : NULL;
	if (box) {
		copy = json_deep_copy(box);
	}
	sid_json_free(envelope);
	return copy;
}

/* Sends event._0.pairingData._0 = {data, kind, startNewSession[, sendingHost]}. */
static sid_error_t rp_send_pairing_data(rp_channel_t *channel,
                                        const uint8_t *tlv,
                                        size_t tlv_len,
                                        const char *kind,
                                        const char *sending_host,
                                        int start_new_session)
{
	char *b64 = sid_base64_encode(tlv, tlv_len);
	sid_json_t *event;
	sid_json_t *event_zero;
	sid_json_t *pairing_data;
	sid_json_t *pairing_zero;
	sid_json_t *data;

	if (!b64) {
		return sid_fail(SID_E_NO_MEMORY, "base64 allocation failed");
	}
	event = sid_json_new_object();
	event_zero = sid_json_new_object();
	pairing_data = sid_json_new_object();
	pairing_zero = sid_json_new_object();
	data = sid_json_new_object();
	sid_json_object_set(data, "data", sid_json_new_string(b64));
	free(b64);
	sid_json_object_set(data, "kind", sid_json_new_string(kind));
	if (sending_host) {
		sid_json_object_set(data, "sendingHost", sid_json_new_string(sending_host));
	}
	sid_json_object_set(data, "startNewSession", sid_json_new_bool(start_new_session));
	sid_json_object_set(pairing_zero, "_0", data);
	sid_json_object_set(pairing_data, "pairingData", pairing_zero);
	sid_json_object_set(event_zero, "_0", pairing_data);
	sid_json_object_set(event, "event", event_zero);
	rp_send_plain(channel, event);
	return SID_E_SUCCESS;
}

/* Receives event._0.pairingData._0.data and decodes its base64. */
static sid_error_t rp_receive_pairing_tlv(rp_channel_t *channel,
                                          uint8_t **bytes,
                                          size_t *bytes_len)
{
	sid_json_t *payload = rp_receive_plain(channel);
	sid_json_t *event;
	sid_json_t *event_zero;
	sid_json_t *pairing_data;
	sid_json_t *pairing_zero;
	sid_json_t *data;

	*bytes = NULL;
	*bytes_len = 0;
	if (!payload) {
		return sid_fail(SID_E_IO, "RPPairing: no pairing data response");
	}
	event = sid_json_object_get(payload, "event");
	event_zero = event ? sid_json_object_get(event, "_0") : NULL;
	pairing_data = event_zero ? sid_json_object_get(event_zero, "pairingData") : NULL;
	pairing_zero = pairing_data ? sid_json_object_get(pairing_data, "_0") : NULL;
	data = pairing_zero ? sid_json_object_get(pairing_zero, "data") : NULL;
	if (!data) {
		const char *reason = "unexpected pairing message";
		if (event_zero && sid_json_object_get(event_zero, "pairingRejectedWithError")) {
			reason = "device rejected pairing";
		}
		sid_json_free(payload);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: %s", reason);
	}
	*bytes = sid_json_string_base64(data, bytes_len);
	sid_json_free(payload);
	if (!*bytes) {
		return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid base64 pairing data");
	}
	return SID_E_SUCCESS;
}

static void rp_send_pair_verify_failed(rp_channel_t *channel)
{
	sid_json_t *event = sid_json_new_object();
	sid_json_t *zero = sid_json_new_object();
	sid_json_t *failed = sid_json_new_object();
	sid_json_t *box = sid_json_new_object();

	sid_json_object_set(failed, "pairVerifyFailed", box);
	sid_json_object_set(zero, "_0", failed);
	sid_json_object_set(event, "event", zero);
	rp_send_plain(channel, event);
}

/* ---- OPACK ------------------------------------------------------------- */

static int opack_put_le(byte_buf_t *buf, uint64_t value, size_t bytes)
{
	uint8_t tmp[8];
	size_t i;
	for (i = 0; i < bytes; i++) {
		tmp[i] = (uint8_t)(value >> (8 * i));
	}
	return buf_append(buf, tmp, bytes);
}

static int opack_encode_plist(plist_t node, byte_buf_t *buf)
{
	plist_type type;

	if (!node) {
		return buf_append_byte(buf, 0x01);
	}
	type = plist_get_node_type(node);
	switch (type) {
	case PLIST_BOOLEAN: {
		uint8_t value = 0;
		plist_get_bool_val(node, &value);
		return buf_append_byte(buf, value ? 0x01 : 0x02);
	}
	case PLIST_UINT: {
		uint64_t value = 0;
		plist_get_uint_val(node, &value);
		if (value <= 0x27) {
			return buf_append_byte(buf, (uint8_t)(value + 8));
		}
		if (value <= 0xff) {
			if (buf_append_byte(buf, 0x30) != 0) {
				return -1;
			}
			return opack_put_le(buf, value, 1);
		}
		if (value <= 0xffffffffULL) {
			if (buf_append_byte(buf, 0x32) != 0) {
				return -1;
			}
			return opack_put_le(buf, value, 4);
		}
		if (buf_append_byte(buf, 0x33) != 0) {
			return -1;
		}
		return opack_put_le(buf, value, 8);
	}
	case PLIST_STRING: {
		char *text = NULL;
		size_t length;
		plist_get_string_val(node, &text);
		if (!text) {
			return -1;
		}
		length = strlen(text);
		if (length > 0x20) {
			if (length <= 0xff) {
				if (buf_append_byte(buf, 0x61) != 0
				    || buf_append_byte(buf, (uint8_t)length) != 0) {
					free(text);
					return -1;
				}
			} else if (length <= 0xffff) {
				if (buf_append_byte(buf, 0x62) != 0
				    || opack_put_le(buf, length, 2) != 0) {
					free(text);
					return -1;
				}
			} else {
				if (buf_append_byte(buf, 0x63) != 0
				    || opack_put_le(buf, length, 4) != 0) {
					free(text);
					return -1;
				}
			}
		} else if (buf_append_byte(buf, (uint8_t)(0x40 + length)) != 0) {
			free(text);
			return -1;
		}
		if (buf_append(buf, text, length) != 0) {
			free(text);
			return -1;
		}
		free(text);
		return 0;
	}
	case PLIST_DATA: {
		char *data = NULL;
		uint64_t length = 0;
		int result;
		plist_get_data_val(node, &data, &length);
		if (!data) {
			return -1;
		}
		if (length > 0x20) {
			if (length <= 0xff) {
				result = buf_append_byte(buf, 0x91) == 0
				         && buf_append_byte(buf, (uint8_t)length) == 0 ? 0 : -1;
			} else if (length <= 0xffff) {
				result = buf_append_byte(buf, 0x92) == 0
				         && opack_put_le(buf, length, 2) == 0 ? 0 : -1;
			} else {
				result = buf_append_byte(buf, 0x93) == 0
				         && opack_put_le(buf, length, 4) == 0 ? 0 : -1;
			}
		} else {
			result = buf_append_byte(buf, (uint8_t)(0x70 + length)) == 0 ? 0 : -1;
		}
		if (result == 0) {
			result = buf_append(buf, data, (size_t)length);
		}
		free(data);
		return result;
	}
	case PLIST_ARRAY: {
		uint32_t count = plist_array_get_size(node);
		uint32_t i;
		if (count < 15) {
			if (buf_append_byte(buf, (uint8_t)(0xD0 + count)) != 0) {
				return -1;
			}
		} else if (buf_append_byte(buf, 0xDF) != 0) {
			return -1;
		}
		for (i = 0; i < count; i++) {
			if (opack_encode_plist(plist_array_get_item(node, i), buf) != 0) {
				return -1;
			}
		}
		if (count > 14) {
			return buf_append_byte(buf, 0x03);
		}
		return 0;
	}
	case PLIST_DICT: {
		uint32_t count = plist_dict_get_size(node);
		plist_dict_iter iter = NULL;
		char *key = NULL;
		plist_t value = NULL;
		if (count < 15) {
			if (buf_append_byte(buf, (uint8_t)(0xE0 + count)) != 0) {
				return -1;
			}
		} else if (buf_append_byte(buf, 0xEF) != 0) {
			return -1;
		}
		plist_dict_new_iter(node, &iter);
		while (iter) {
			plist_dict_next_item(node, iter, &key, &value);
			if (!key) {
				break;
			}
			{
				plist_t key_node = plist_new_string(key);
				free(key);
				key = NULL;
				if (!key_node || opack_encode_plist(key_node, buf) != 0
				    || opack_encode_plist(value, buf) != 0) {
					plist_free(key_node);
					free(iter);
					return -1;
				}
				plist_free(key_node);
			}
		}
		free(iter);
		if (count > 14) {
			return buf_append_byte(buf, 0x03);
		}
		return 0;
	}
	default:
		/* Skip unsupported scalar kinds rather than emitting a corrupt blob. */
		return 0;
	}
}

/* OPACK decoding with scalar back-reference support. */

typedef struct opack_scalar {
	plist_t value;
} opack_scalar_t;

typedef struct opack_objects {
	opack_scalar_t *items;
	size_t count;
} opack_objects_t;

static void opack_objects_free(opack_objects_t *objects)
{
	size_t i;
	for (i = 0; i < objects->count; i++) {
		plist_free(objects->items[i].value);
	}
	free(objects->items);
	memset(objects, 0, sizeof(*objects));
}

static int plist_scalar_equal(plist_t a, plist_t b)
{
	plist_type ta = plist_get_node_type(a);
	plist_type tb = plist_get_node_type(b);

	if (ta != tb) {
		return 0;
	}
	switch (ta) {
	case PLIST_BOOLEAN: {
		uint8_t va = 0, vb = 0;
		plist_get_bool_val(a, &va);
		plist_get_bool_val(b, &vb);
		return va == vb;
	}
	case PLIST_UINT: {
		uint64_t va = 0, vb = 0;
		plist_get_uint_val(a, &va);
		plist_get_uint_val(b, &vb);
		return va == vb;
	}
	case PLIST_STRING: {
		char *sa = NULL, *sb = NULL;
		int equal;
		plist_get_string_val(a, &sa);
		plist_get_string_val(b, &sb);
		equal = (sa && sb && strcmp(sa, sb) == 0) || (!sa && !sb);
		free(sa);
		free(sb);
		return equal;
	}
	case PLIST_DATA: {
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
	case PLIST_REAL: {
		double va = 0, vb = 0;
		plist_get_real_val(a, &va);
		plist_get_real_val(b, &vb);
		return memcmp(&va, &vb, sizeof(va)) == 0;
	}
	default:
		return 0;
	}
}

static int opack_remember(opack_objects_t *objects, plist_t value)
{
	size_t i;
	for (i = 0; i < objects->count; i++) {
		if (plist_scalar_equal(objects->items[i].value, value)) {
			return 0;
		}
	}
	{
		opack_scalar_t *grown = (opack_scalar_t *)realloc(objects->items,
		    (objects->count + 1) * sizeof(opack_scalar_t));
		if (!grown) {
			return -1;
		}
		objects->items = grown;
		objects->items[objects->count].value = plist_copy(value);
		if (!objects->items[objects->count].value) {
			return -1;
		}
		objects->count++;
	}
	return 0;
}

static int opack_read_le(const uint8_t *bytes, size_t end, size_t *offset,
                         size_t width, uint64_t *out)
{
	size_t i;
	uint64_t value = 0;
	if (*offset + width > end) {
		return -1;
	}
	for (i = 0; i < width; i++) {
		value |= (uint64_t)bytes[*offset + i] << (8 * i);
	}
	*offset += width;
	*out = value;
	return 0;
}

static plist_t opack_decode_value(const uint8_t *bytes, size_t end, size_t *offset,
                                  opack_objects_t *objects);

static int opack_read_sized_len(const uint8_t *bytes, size_t end, size_t *offset,
                                uint8_t tag, uint8_t inline_base,
                                uint8_t u8_tag, uint8_t u16_tag, uint8_t u32_tag,
                                uint8_t u64_tag, size_t *length)
{
	uint64_t value = 0;

	if (tag >= inline_base && tag < u8_tag) {
		*length = (size_t)(tag - inline_base);
		return 0;
	}
	if (tag == u8_tag) {
		if (opack_read_le(bytes, end, offset, 1, &value) != 0) {
			return -1;
		}
	} else if (tag == u16_tag) {
		if (opack_read_le(bytes, end, offset, 2, &value) != 0) {
			return -1;
		}
	} else if (tag == u32_tag) {
		if (opack_read_le(bytes, end, offset, 4, &value) != 0) {
			return -1;
		}
	} else if (tag == u64_tag) {
		if (opack_read_le(bytes, end, offset, 8, &value) != 0) {
			return -1;
		}
	} else {
		return -1;
	}
	if (value > end - *offset) {
		return -1;
	}
	*length = (size_t)value;
	return 0;
}

static plist_t opack_decode_value(const uint8_t *bytes, size_t end, size_t *offset,
                                  opack_objects_t *objects)
{
	uint8_t tag;
	uint64_t value = 0;

	if (*offset >= end) {
		return NULL;
	}
	tag = bytes[(*offset)++];
	/* Booleans are never added to the back-reference table (matches the
	 * device's OPACK encoder, BariStore and idevice). */
	if (tag == 0x01) {
		return plist_new_bool(1);
	}
	if (tag == 0x02) {
		return plist_new_bool(0);
	}
	if (tag == 0x35) {
		uint32_t bits = 0;
		float real_value;
		plist_t node;
		if (opack_read_le(bytes, end, offset, 4, &value) != 0) {
			return NULL;
		}
		bits = (uint32_t)value;
		memcpy(&real_value, &bits, sizeof(real_value));
		node = plist_new_real((double)real_value);
		if (node && opack_remember(objects, node) != 0) {
			plist_free(node);
			return NULL;
		}
		return node;
	}
	if (tag == 0x36) {
		double real_value;
		plist_t node;
		if (opack_read_le(bytes, end, offset, 8, &value) != 0) {
			return NULL;
		}
		memcpy(&real_value, &value, sizeof(real_value));
		node = plist_new_real(real_value);
		if (node && opack_remember(objects, node) != 0) {
			plist_free(node);
			return NULL;
		}
		return node;
	}
	if (tag >= 0x08 && tag <= 0x2F) {
		plist_t node = plist_new_uint((uint64_t)(tag - 8));
		return node;
	}
	if (tag >= 0x30 && tag <= 0x33) {
		size_t width = tag == 0x30 ? 1 : tag == 0x31 ? 2 : tag == 0x32 ? 4 : 8;
		plist_t node;
		if (opack_read_le(bytes, end, offset, width, &value) != 0) {
			return NULL;
		}
		node = plist_new_uint(value);
		if (node && opack_remember(objects, node) != 0) {
			plist_free(node);
			return NULL;
		}
		return node;
	}
	if (tag >= 0x40 && tag <= 0x64) {
		size_t length = 0;
		plist_t node;
		char *text;
		if (opack_read_sized_len(bytes, end, offset, tag, 0x40, 0x61, 0x62, 0x63, 0x64,
		                         &length) != 0 || *offset + length > end) {
			return NULL;
		}
		text = (char *)malloc(length + 1);
		if (!text) {
			return NULL;
		}
		memcpy(text, bytes + *offset, length);
		text[length] = '\0';
		*offset += length;
		node = plist_new_string(text);
		free(text);
		if (node && opack_remember(objects, node) != 0) {
			plist_free(node);
			return NULL;
		}
		return node;
	}
	if (tag >= 0x70 && tag <= 0x94) {
		size_t length = 0;
		plist_t node;
		if (opack_read_sized_len(bytes, end, offset, tag, 0x70, 0x91, 0x92, 0x93, 0x94,
		                         &length) != 0 || *offset + length > end) {
			return NULL;
		}
		node = plist_new_data((const char *)(bytes + *offset), length);
		*offset += length;
		if (node && opack_remember(objects, node) != 0) {
			plist_free(node);
			return NULL;
		}
		return node;
	}
	if (tag >= 0xA0 && tag <= 0xC0) {
		size_t index = (size_t)(tag - 0xA0);
		if (index >= objects->count) {
			return NULL;
		}
		return plist_copy(objects->items[index].value);
	}
	if (tag >= 0xC1 && tag <= 0xC4) {
		size_t width = tag == 0xC1 ? 1 : tag == 0xC2 ? 2 : tag == 0xC3 ? 4 : 8;
		if (opack_read_le(bytes, end, offset, width, &value) != 0
		    || value >= objects->count) {
			return NULL;
		}
		return plist_copy(objects->items[value].value);
	}
	if (tag >= 0xD0 && tag <= 0xDF) {
		plist_t array = plist_new_array();
		if (!array) {
			return NULL;
		}
		if (tag == 0xDF) {
			while (*offset < end && bytes[*offset] != 0x03) {
				plist_t item = opack_decode_value(bytes, end, offset, objects);
				if (!item) {
					plist_free(array);
					return NULL;
				}
				plist_array_append_item(array, item);
			}
			if (*offset >= end) {
				plist_free(array);
				return NULL;
			}
			(*offset)++;
		} else {
			size_t count = (size_t)(tag - 0xD0);
			size_t i;
			for (i = 0; i < count; i++) {
				plist_t item = opack_decode_value(bytes, end, offset, objects);
				if (!item) {
					plist_free(array);
					return NULL;
				}
				plist_array_append_item(array, item);
			}
		}
		return array;
	}
	if (tag >= 0xE0 && tag <= 0xEF) {
		plist_t dict = plist_new_dict();
		if (!dict) {
			return NULL;
		}
		if (tag == 0xEF) {
			while (*offset < end && bytes[*offset] != 0x03) {
				plist_t key = opack_decode_value(bytes, end, offset, objects);
				plist_t item;
				char *key_str = NULL;
				if (!key || plist_get_node_type(key) != PLIST_STRING) {
					plist_free(key);
					plist_free(dict);
					return NULL;
				}
				plist_get_string_val(key, &key_str);
				plist_free(key);
				item = opack_decode_value(bytes, end, offset, objects);
				if (!item || !key_str) {
					free(key_str);
					plist_free(item);
					plist_free(dict);
					return NULL;
				}
				plist_dict_set_item(dict, key_str, item);
				free(key_str);
			}
			if (*offset >= end) {
				plist_free(dict);
				return NULL;
			}
			(*offset)++;
		} else {
			size_t count = (size_t)(tag - 0xE0);
			size_t i;
			for (i = 0; i < count; i++) {
				plist_t key = opack_decode_value(bytes, end, offset, objects);
				plist_t item;
				char *key_str = NULL;
				if (!key || plist_get_node_type(key) != PLIST_STRING) {
					plist_free(key);
					plist_free(dict);
					return NULL;
				}
				plist_get_string_val(key, &key_str);
				plist_free(key);
				item = opack_decode_value(bytes, end, offset, objects);
				if (!item || !key_str) {
					free(key_str);
					plist_free(item);
					plist_free(dict);
					return NULL;
				}
				plist_dict_set_item(dict, key_str, item);
				free(key_str);
			}
		}
		return dict;
	}
	return NULL;
}

static plist_t opack_decode(const uint8_t *bytes, size_t length)
{
	opack_objects_t objects;
	size_t offset = 0;
	plist_t value;

	memset(&objects, 0, sizeof(objects));
	value = opack_decode_value(bytes, length, &offset, &objects);
	if (value && offset != length) {
		plist_free(value);
		value = NULL;
	}
	opack_objects_free(&objects);
	return value;
}

/* ---- peer device ------------------------------------------------------- */

void sid_rp_peer_device_free(sid_rp_peer_device_t *peer)
{
	if (!peer) {
		return;
	}
	free(peer->name);
	free(peer->model);
	free(peer->udid);
	free(peer->account_id);
	free(peer);
}

static char *plist_dup_string(plist_t dict, const char *key)
{
	plist_t node = plist_dict_get_item(dict, key);
	char *value = NULL;
	if (!node || plist_get_node_type(node) != PLIST_STRING) {
		return NULL;
	}
	plist_get_string_val(node, &value);
	return value;
}

static sid_rp_peer_device_t *peer_from_tlv(tlv_list_t *tlv)
{
	tlv_field_t *info_field;
	plist_t info = NULL;
	sid_rp_peer_device_t *peer;
	plist_t alt_node;
	char *alt = NULL;
	uint64_t alt_len = 0;

	if (tlv_list_find(tlv, TLV_ERROR)) {
		sid_fail(SID_E_PROTOCOL, "pairing TLV contained an error response");
		return NULL;
	}
	/* The device's info is optional and its OPACK decoding is best effort: a
	 * device that sends an unknown tag or malformed blob must still pair, as
	 * BariStore and idevice do. */
	info_field = tlv_list_find(tlv, TLV_INFO);
	if (info_field && info_field->value.length > 0) {
		info = opack_decode(info_field->value.data, info_field->value.length);
		if (info && plist_get_node_type(info) != PLIST_DICT) {
			plist_free(info);
			info = NULL;
		}
		if (!info) {
			sid_log_write(2, "RPPairing: peer device info is not OPACK; continuing without it");
		}
	}
	peer = (sid_rp_peer_device_t *)calloc(1, sizeof(*peer));
	if (!peer) {
		plist_free(info);
		sid_fail(SID_E_NO_MEMORY, "peer device allocation failed");
		return NULL;
	}
	if (info) {
		peer->name = plist_dup_string(info, "name");
		peer->model = plist_dup_string(info, "model");
		peer->udid = plist_dup_string(info, "remotepairing_udid");
		peer->account_id = plist_dup_string(info, "accountID");
		alt_node = plist_dict_get_item(info, "altIRK");
		if (alt_node && plist_get_node_type(alt_node) == PLIST_DATA) {
			plist_get_data_val(alt_node, &alt, &alt_len);
		}
		if (alt && alt_len == 16) {
			memcpy(peer->alt_irk, alt, 16);
		}
		free(alt);
		plist_free(info);
	}
	if (!peer->name) peer->name = strdup("");
	if (!peer->model) peer->model = strdup("");
	if (!peer->udid) peer->udid = strdup("");
	if (!peer->account_id) peer->account_id = strdup("");

	if (!peer->name || !peer->model || !peer->udid || !peer->account_id) {
		sid_rp_peer_device_free(peer);
		sid_fail(SID_E_NO_MEMORY, "peer device allocation failed");
		return NULL;
	}
	return peer;
}

/* ---- host-initiated pair-verify ---------------------------------------- */

/* Builds a peer record from the handshake's peerDeviceInfo, best effort:
 * missing fields stay empty strings rather than failing the pairing. */
static sid_rp_peer_device_t *peer_from_handshake_json(const sid_json_t *handshake_reply)
{
	const sid_json_t *info = handshake_reply
		? sid_json_object_get(handshake_reply, "peerDeviceInfo") : NULL;
	sid_rp_peer_device_t *peer;
	const char *value;

	if (!info) {
		return NULL;
	}
	peer = (sid_rp_peer_device_t *)calloc(1, sizeof(*peer));
	if (!peer) {
		return NULL;
	}
	value = sid_json_get_string(sid_json_object_get(info, "name"));
	peer->name = strdup(value ? value : "");
	value = sid_json_get_string(sid_json_object_get(info, "model"));
	peer->model = strdup(value ? value : "");
	value = sid_json_get_string(sid_json_object_get(info, "udid"));
	peer->udid = strdup(value ? value : "");
	value = sid_json_get_string(sid_json_object_get(info, "identifier"));
	peer->account_id = strdup(value ? value : "");
	if (!peer->name || !peer->model || !peer->udid || !peer->account_id) {
		sid_rp_peer_device_free(peer);
		return NULL;
	}
	return peer;
}

static sid_error_t rp_attempt_pair_verify(rp_channel_t *channel,
                                          sid_rp_peer_device_t **peer_out)
{
	sid_json_t *top = sid_json_new_object();
	sid_json_t *request = sid_json_new_object();
	sid_json_t *request_zero = sid_json_new_object();
	sid_json_t *handshake = sid_json_new_object();
	sid_json_t *handshake_zero = sid_json_new_object();
	sid_json_t *host_options = sid_json_new_object();
	sid_json_t *payload;
	sid_json_t *response;
	sid_json_t *resp_zero;
	sid_json_t *resp_value;
	sid_json_t *handshake_reply;
	sid_error_t result = SID_E_SUCCESS;

	sid_json_object_set(host_options, "attemptPairVerify", sid_json_new_bool(1));
	sid_json_object_set(handshake_zero, "hostOptions", host_options);
	sid_json_object_set(handshake_zero, "wireProtocolVersion", sid_json_new_int(WIRE_PROTOCOL_VERSION));
	sid_json_object_set(handshake, "_0", handshake_zero);
	sid_json_object_set(request_zero, "handshake", handshake);
	sid_json_object_set(request, "_0", request_zero);
	sid_json_object_set(top, "request", request);
	rp_send_plain(channel, top);

	payload = rp_receive_plain(channel);
	if (!payload) {
		return sid_fail(SID_E_IO, "RPPairing: no handshake response");
	}
	response = sid_json_object_get(payload, "response");
	resp_zero = response ? sid_json_object_get(response, "_1") : NULL;
	resp_value = resp_zero ? sid_json_object_get(resp_zero, "handshake") : NULL;
	handshake_reply = resp_value ? sid_json_object_get(resp_value, "_0") : NULL;
	if (!handshake_reply) {
		const char *err = resp_zero ? sid_json_get_string(sid_json_object_get(resp_zero, "error")) : NULL;
		result = sid_fail(SID_E_PROTOCOL, "RPPairing handshake rejected%s%s",
		                  err ? ": " : "", err ? err : "");
	} else if (peer_out) {
		*peer_out = peer_from_handshake_json(handshake_reply);
	}
	sid_json_free(payload);
	return result;
}

static sid_error_t rp_validate_pairing(rp_channel_t *channel, const sid_rp_pairing_t *pairing)
{
	uint8_t x_private[32];
	uint8_t x_public[32];
	uint8_t peer_public[32];
	uint8_t derived[32];
	uint8_t nonce[12] = {0, 0, 0, 0, 'P', 'V', '-', 'M', 's', 'g', '0', '3'};
	uint8_t signbuf[32 + 256 + 32];
	uint8_t signature[64];
	const char *identifier = sid_rp_pairing_identifier(pairing);
	const uint8_t *ed_private = sid_rp_pairing_private_key(pairing);
	size_t identifier_len;
	uint8_t *response_tlv = NULL;
	size_t response_len = 0;
	tlv_list_t response;
	tlv_field_t *pub;
	sid_error_t result;

	if (!identifier || !ed_private) {
		return sid_fail(SID_E_INVALID_ARG, "pairing has no identifier or key");
	}
	identifier_len = strlen(identifier);
	if (identifier_len > 256) {
		return sid_fail(SID_E_INVALID_ARG, "pairing identifier is too long");
	}
	memset(&response, 0, sizeof(response));
	if (sid_crypto_x25519_generate(x_private, x_public) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not generate X25519 key");
	}

	{
		byte_buf_t tlv;
		uint8_t state = 1;
		memset(&tlv, 0, sizeof(tlv));
		if (tlv_buf_add(&tlv, TLV_STATE, &state, 1) != 0
		    || tlv_buf_add(&tlv, TLV_PUBLIC_KEY, x_public, 32) != 0) {
			buf_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		result = rp_send_pairing_data(channel, tlv.data, tlv.length,
		                              "verifyManualPairing", NULL, 1);
		buf_free(&tlv);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	}
	result = rp_receive_pairing_tlv(channel, &response_tlv, &response_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(response_tlv, response_len, &response) != 0) {
		free(response_tlv);
		return sid_fail(SID_E_PROTOCOL, "invalid pairing TLV response");
	}
	free(response_tlv);
	if (tlv_list_find(&response, TLV_ERROR)) {
		rp_send_pair_verify_failed(channel);
		tlv_list_free(&response);
		return sid_fail(SID_E_PAIRING_REQUIRED, "device rejected pair-verify");
	}
	pub = tlv_list_find(&response, TLV_PUBLIC_KEY);
	if (!pub || pub->value.length != 32) {
		tlv_list_free(&response);
		return sid_fail(SID_E_PROTOCOL, "device public key missing or wrong size");
	}
	memcpy(peer_public, pub->value.data, 32);
	tlv_list_free(&response);

	/* The X25519 shared secret becomes the TLS-PSK key for the tunnel. */
	/* It is re-derived by sid_tunnel_create_rppairing; nothing to store here. */
	{
		uint8_t shared[32];
		uint8_t sk;
		byte_buf_t plain;
		byte_buf_t tlv;
		uint8_t *cipher = NULL;
		size_t cipher_len;

		if (sid_crypto_x25519_shared(x_private, peer_public, shared) != 0) {
			return sid_fail(SID_E_CRYPTO, "X25519 shared secret failed");
		}
		if (sid_crypto_hkdf_sha512("Pair-Verify-Encrypt-Salt", 24,
		                           shared, 32,
		                           "Pair-Verify-Encrypt-Info", 24,
		                           derived, 32) != 0) {
			return sid_fail(SID_E_CRYPTO, "HKDF failed");
		}
		memcpy(signbuf, x_public, 32);
		memcpy(signbuf + 32, identifier, identifier_len);
		memcpy(signbuf + 32 + identifier_len, peer_public, 32);
		if (sid_crypto_ed25519_sign(ed_private, signbuf, 32 + identifier_len + 32, signature) != 0) {
			return sid_fail(SID_E_CRYPTO, "Ed25519 sign failed");
		}
		memset(&plain, 0, sizeof(plain));
		memset(&tlv, 0, sizeof(tlv));
		if (tlv_buf_add(&plain, TLV_IDENTIFIER, identifier, identifier_len) != 0
		    || tlv_buf_add(&plain, TLV_SIGNATURE, signature, 64) != 0) {
			buf_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		cipher_len = plain.length + 16;
		cipher = (uint8_t *)malloc(cipher_len);
		if (!cipher) {
			buf_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "cipher allocation failed");
		}
		if (sid_crypto_chacha_encrypt(derived, nonce, NULL, 0, plain.data, plain.length, cipher) < 0) {
			free(cipher);
			buf_free(&plain);
			return sid_fail(SID_E_CRYPTO, "ChaCha20-Poly1305 encrypt failed");
		}
		buf_free(&plain);
		sk = 3;
		if (tlv_buf_add(&tlv, TLV_STATE, &sk, 1) != 0
		    || tlv_buf_add(&tlv, TLV_ENCRYPTED_DATA, cipher, cipher_len) != 0) {
			free(cipher);
			buf_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		free(cipher);
		result = rp_send_pairing_data(channel, tlv.data, tlv.length,
		                              "verifyManualPairing", NULL, 0);
		buf_free(&tlv);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	}

	result = rp_receive_pairing_tlv(channel, &response_tlv, &response_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(response_tlv, response_len, &response) != 0) {
		free(response_tlv);
		return sid_fail(SID_E_PROTOCOL, "invalid verify signature response TLV");
	}
	free(response_tlv);
	if (tlv_list_find(&response, TLV_ERROR)) {
		rp_send_pair_verify_failed(channel);
		tlv_list_free(&response);
		return sid_fail(SID_E_PAIRING_REQUIRED, "device rejected pair signature");
	}
	tlv_list_free(&response);
	return SID_E_SUCCESS;
}

/* ---- host-initiated pair-setup ----------------------------------------- */

static sid_error_t rp_client_pair_setup(rp_channel_t *channel,
                                        const char *host_name,
                                        sid_rp_pairing_t *pairing,
                                        sid_rp_pin_request_cb_t pin_callback,
                                        void *user,
                                        const char *pinless_pin,
                                        sid_rp_peer_device_t **peer_out)
{
	byte_buf_t tlv;
	uint8_t *incoming = NULL;
	size_t incoming_len = 0;
	tlv_list_t parsed;
	tlv_field_t *salt_field;
	tlv_field_t *pub_field;
	char pin[16] = {0};
	char *allocated_pin = NULL;
	uint8_t salt[64];
	size_t salt_len = 0;
	uint8_t *b_pub = NULL;
	size_t b_pub_len = 0;
	sid_srp_client_t client;
	sid_error_t result = SID_E_SUCCESS;
	sid_json_t *payload = NULL;
	sid_json_t *event_zero;
	sid_json_t *pairing_data;
	sid_json_t *pairing_zero;
	sid_json_t *data_node;

	/* M1: method=0, state=1. */
	memset(&tlv, 0, sizeof(tlv));
	{
		uint8_t method = 0;
		uint8_t state = 1;
		if (tlv_buf_add(&tlv, TLV_METHOD, &method, 1) != 0
		    || tlv_buf_add(&tlv, TLV_STATE, &state, 1) != 0) {
			buf_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
	}
	result = rp_send_pairing_data(channel, tlv.data, tlv.length,
	                              "setupManualPairing", host_name, 1);
	buf_free(&tlv);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	/* Consent response: event._0 may be awaitingUserConsent or pairingData. */
	payload = rp_receive_plain(channel);
	if (!payload) {
		return sid_fail(SID_E_IO, "RPPairing: no pair consent response");
	}
	{
		sid_json_t *event = sid_json_object_get(payload, "event");
		event_zero = event ? sid_json_object_get(event, "_0") : NULL;
	}
	if (!event_zero) {
		sid_json_free(payload);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: missing pair consent event");
	}
	if (sid_json_object_get(event_zero, "pairingRejectedWithError")) {
		sid_json_free(payload);
		return sid_fail(SID_E_PAIRING_REQUIRED, "device rejected pairing");
	}
	if (sid_json_object_get(event_zero, "awaitingUserConsent")) {
		strcpy(pin, "000000");
		sid_json_free(payload);
		payload = NULL;
		result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	} else {
		pairing_data = sid_json_object_get(event_zero, "pairingData");
		pairing_zero = pairing_data ? sid_json_object_get(pairing_data, "_0") : NULL;
		data_node = pairing_zero ? sid_json_object_get(pairing_zero, "data") : NULL;
		if (!data_node) {
			sid_json_free(payload);
			return sid_fail(SID_E_PROTOCOL, "RPPairing: missing consent pairing data");
		}
		incoming = sid_json_string_base64(data_node, &incoming_len);
		sid_json_free(payload);
		payload = NULL;
		if (!incoming) {
			return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid consent pairing data");
		}
	}
	if (tlv_list_parse(incoming, incoming_len, &parsed) != 0) {
		free(incoming);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid consent TLV");
	}
	free(incoming);
	incoming = NULL;
	if (tlv_list_find(&parsed, TLV_ERROR)) {
		tlv_list_free(&parsed);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: consent returned an error");
	}
	salt_field = tlv_list_find(&parsed, TLV_SALT);
	pub_field = tlv_list_find(&parsed, TLV_PUBLIC_KEY);
	if (!salt_field || !pub_field || salt_field->value.length == 0
	    || pub_field->value.length == 0) {
		tlv_list_free(&parsed);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: consent lacks salt or public key");
	}
	salt_len = salt_field->value.length;
	if (salt_len > sizeof(salt)) {
		salt_len = sizeof(salt);
	}
	memcpy(salt, salt_field->value.data, salt_len);
	b_pub_len = pub_field->value.length;
	b_pub = (uint8_t *)malloc(b_pub_len);
	if (!b_pub) {
		tlv_list_free(&parsed);
		return sid_fail(SID_E_NO_MEMORY, "public key allocation failed");
	}
	memcpy(b_pub, pub_field->value.data, b_pub_len);
	tlv_list_free(&parsed);

	if (pin[0] == '\0' && pinless_pin) {
		/* Promptless transport (lockdown): the device accepts the fixed
		 * iOS pair-setup PIN instead of asking the user to type one. */
		snprintf(pin, sizeof(pin), "%s", pinless_pin);
	}
	if (pin[0] == '\0') {
		if (!pin_callback) {
			free(b_pub);
			return sid_fail(SID_E_INVALID_ARG, "no PIN callback for pairing");
		}
		allocated_pin = pin_callback(user);
		if (!allocated_pin || strlen(allocated_pin) < 6) {
			free(allocated_pin);
			free(b_pub);
			return sid_fail(SID_E_CANCELLED, "pairing PIN was not provided");
		}
		memcpy(pin, allocated_pin, 6);
		pin[6] = '\0';
		free(allocated_pin);
	}

	if (sid_srp_client_start(&client) != 0
	    || sid_srp_client_process(&client, pin, salt, salt_len, b_pub, b_pub_len) != 0) {
		free(b_pub);
		return sid_fail(SID_E_AUTH_FAILED, "SRP authentication failed");
	}
	free(b_pub);

	/* M3: state=3, A split in two chunks, proof=M1. */
	memset(&tlv, 0, sizeof(tlv));
	{
		uint8_t state = 3;
		if (tlv_buf_add(&tlv, TLV_STATE, &state, 1) != 0
		    || tlv_buf_add(&tlv, TLV_PUBLIC_KEY, client.a_public, 254) != 0
		    || tlv_buf_add(&tlv, TLV_PUBLIC_KEY, client.a_public + 254, 130) != 0
		    || tlv_buf_add(&tlv, TLV_PROOF, client.m1, sizeof(client.m1)) != 0) {
			buf_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
	}
	result = rp_send_pairing_data(channel, tlv.data, tlv.length,
	                              "setupManualPairing", host_name, 0);
	buf_free(&tlv);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(incoming, incoming_len, &parsed) != 0) {
		free(incoming);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid SRP proof response TLV");
	}
	free(incoming);
	incoming = NULL;
	result = tlv_expect_no_error(&parsed);
	if (result == SID_E_SUCCESS) {
		tlv_field_t *proof = tlv_list_find(&parsed, TLV_PROOF);
		if (!proof || proof->value.length != SID_SRP_HASH_LEN
		    || memcmp(proof->value.data, client.m2, SID_SRP_HASH_LEN) != 0) {
			result = sid_fail(SID_E_AUTH_FAILED, "SRP server proof mismatch");
		}
	}
	tlv_list_free(&parsed);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	/* M5: save our identity encrypted with the SRP session key. */
	{
		uint8_t setup_key[32];
		uint8_t sign_key[32];
		uint8_t signbuf[32 + 256 + 32];
		uint8_t signature[64];
		uint8_t nonce[12] = {0, 0, 0, 0, 'P', 'S', '-', 'M', 's', 'g', '0', '5'};
		const char *identifier = sid_rp_pairing_identifier(pairing);
		uint8_t private_copy[32];
		plist_t info;
		byte_buf_t opack;
		byte_buf_t plain;
		byte_buf_t out;
		uint8_t *cipher = NULL;
		size_t cipher_len;
		static const uint8_t alt_irk[16] = {
			0xe9, 0xe8, 0x2d, 0xc0, 0x6a, 0x49, 0x79, 0x6b,
			0x56, 0x6f, 0x54, 0x00, 0x19, 0xb1, 0xc7, 0x7b
		};
		static const uint8_t mac[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
		size_t identifier_len;

		if (!identifier || !host_name) {
			return sid_fail(SID_E_INVALID_ARG, "missing host name or identifier");
		}
		identifier_len = strlen(identifier);
		if (identifier_len > 256) {
			return sid_fail(SID_E_INVALID_ARG, "pairing identifier is too long");
		}
		if (sid_crypto_hkdf_sha512("Pair-Setup-Encrypt-Salt", 23,
		                           client.key, sizeof(client.key),
		                           "Pair-Setup-Encrypt-Info", 23,
		                           setup_key, 32) != 0) {
			return sid_fail(SID_E_CRYPTO, "HKDF setup key failed");
		}
		result = sid_rp_pairing_recreate_keys(pairing);
		if (result != SID_E_SUCCESS) {
			return result;
		}
		/* sid_rp_pairing_recreate_keys replaces the key pair. */
		memcpy(private_copy, sid_rp_pairing_private_key(pairing), 32);
		if (sid_crypto_hkdf_sha512("Pair-Setup-Controller-Sign-Salt", 31,
		                           client.key, sizeof(client.key),
		                           "Pair-Setup-Controller-Sign-Info", 31,
		                           sign_key, 32) != 0) {
			return sid_fail(SID_E_CRYPTO, "HKDF controller sign key failed");
		}
		memcpy(signbuf, sign_key, 32);
		memcpy(signbuf + 32, identifier, identifier_len);
		memcpy(signbuf + 32 + identifier_len, sid_rp_pairing_public_key(pairing), 32);
		if (sid_crypto_ed25519_sign(private_copy, signbuf, 32 + identifier_len + 32,
		                            signature) != 0) {
			return sid_fail(SID_E_CRYPTO, "Ed25519 sign failed");
		}
		info = plist_new_dict();
		if (!info) {
			return sid_fail(SID_E_NO_MEMORY, "plist allocation failed");
		}
		plist_dict_set_item(info, "altIRK", plist_new_data((const char *)alt_irk, 16));
		plist_dict_set_item(info, "btAddr", plist_new_string("11:22:33:44:55:66"));
		plist_dict_set_item(info, "mac", plist_new_data((const char *)mac, 6));
		plist_dict_set_item(info, "remotepairing_serial_number", plist_new_string("AAAAAAAAAAAA"));
		plist_dict_set_item(info, "accountID", plist_new_string(identifier));
		plist_dict_set_item(info, "model", plist_new_string("computer-model"));
		plist_dict_set_item(info, "name", plist_new_string(host_name));
		memset(&opack, 0, sizeof(opack));
		if (opack_encode_plist(info, &opack) != 0) {
			plist_free(info);
			buf_free(&opack);
			return sid_fail(SID_E_NO_MEMORY, "OPACK encode failed");
		}
		plist_free(info);

		memset(&plain, 0, sizeof(plain));
		if (tlv_buf_add(&plain, TLV_IDENTIFIER, identifier, identifier_len) != 0
		    || tlv_buf_add(&plain, TLV_PUBLIC_KEY, sid_rp_pairing_public_key(pairing), 32) != 0
		    || tlv_buf_add(&plain, TLV_SIGNATURE, signature, 64) != 0
		    || tlv_buf_add(&plain, TLV_INFO, opack.data, opack.length) != 0) {
			buf_free(&opack);
			buf_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		buf_free(&opack);
		cipher_len = plain.length + 16;
		cipher = (uint8_t *)malloc(cipher_len);
		if (!cipher) {
			buf_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "cipher allocation failed");
		}
		if (sid_crypto_chacha_encrypt(setup_key, nonce, NULL, 0,
		                              plain.data, plain.length, cipher) < 0) {
			free(cipher);
			buf_free(&plain);
			return sid_fail(SID_E_CRYPTO, "ChaCha20-Poly1305 encrypt failed");
		}
		buf_free(&plain);

		memset(&out, 0, sizeof(out));
		{
			uint8_t state = 5;
			if (tlv_buf_add(&out, TLV_ENCRYPTED_DATA, cipher, 254) != 0
			    || tlv_buf_add(&out, TLV_ENCRYPTED_DATA, cipher + 254, cipher_len - 254) != 0
			    || tlv_buf_add(&out, TLV_STATE, &state, 1) != 0) {
				free(cipher);
				buf_free(&out);
				return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
			}
		}
		free(cipher);
		result = rp_send_pairing_data(channel, out.data, out.length,
		                              "setupManualPairing", host_name, 0);
		buf_free(&out);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	}

	/* M6: decrypt device's identity and parse the peer device. */
	result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(incoming, incoming_len, &parsed) != 0) {
		free(incoming);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid pair record response TLV");
	}
	free(incoming);
	incoming = NULL;
	{
		tlv_field_t *encrypted = tlv_list_find(&parsed, TLV_ENCRYPTED_DATA);
		uint8_t setup_key[32];
		uint8_t nonce[12] = {0, 0, 0, 0, 'P', 'S', '-', 'M', 's', 'g', '0', '6'};
		uint8_t *plaintext = NULL;
		tlv_list_t plain_tlv;
		sid_rp_peer_device_t *peer;

		if (tlv_list_find(&parsed, TLV_ERROR) || !encrypted
		    || encrypted->value.length < 16) {
			tlv_list_free(&parsed);
			return sid_fail(SID_E_PROTOCOL, "RPPairing: missing encrypted peer identity");
		}
		if (sid_crypto_hkdf_sha512("Pair-Setup-Encrypt-Salt", 23,
		                           client.key, sizeof(client.key),
		                           "Pair-Setup-Encrypt-Info", 23,
		                           setup_key, 32) != 0) {
			tlv_list_free(&parsed);
			return sid_fail(SID_E_CRYPTO, "HKDF setup key failed");
		}
		plaintext = (uint8_t *)malloc(encrypted->value.length);
		if (!plaintext) {
			tlv_list_free(&parsed);
			return sid_fail(SID_E_NO_MEMORY, "plaintext allocation failed");
		}
		if (sid_crypto_chacha_decrypt(setup_key, nonce, NULL, 0,
		                              encrypted->value.data, encrypted->value.length,
		                              plaintext) < 0) {
			free(plaintext);
			tlv_list_free(&parsed);
			return sid_fail(SID_E_CRYPTO, "ChaCha20-Poly1305 decrypt failed");
		}
		if (tlv_list_parse(plaintext, encrypted->value.length - 16, &plain_tlv) != 0) {
			free(plaintext);
			tlv_list_free(&parsed);
			return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid decrypted identity TLV");
		}
		free(plaintext);
		peer = peer_from_tlv(&plain_tlv);
		tlv_list_free(&plain_tlv);
		tlv_list_free(&parsed);
		if (!peer) {
			return SID_E_PROTOCOL;
		}
		if (sid_rp_pairing_set_alt_irk(pairing, peer->alt_irk, 16) != SID_E_SUCCESS) {
			sid_rp_peer_device_free(peer);
			return SID_E_CRYPTO;
		}
		if (peer_out) {
			*peer_out = peer;
		} else {
			sid_rp_peer_device_free(peer);
		}
	}
	return SID_E_SUCCESS;
}

/* Host-initiated pairing over an already-connected RPPairing channel:
 * pair-verify first, SRP pair-setup when the device does not know this host.
 * @p pinless_pin, when set, is the fixed PIN used (promptless transports such
 * as lockdown) instead of asking @p pin_callback for one. */
static sid_error_t rp_pair_on_channel(rp_channel_t *channel,
                                      const char *host_name,
                                      sid_rp_pairing_t *pairing,
                                      sid_rp_pin_request_cb_t pin_callback,
                                      void *user,
                                      const char *pinless_pin,
                                      sid_rp_peer_device_t **peer)
{
	sid_rp_peer_device_t *handshake_peer = NULL;
	sid_error_t result;

	result = rp_attempt_pair_verify(channel, &handshake_peer);
	if (result == SID_E_SUCCESS) {
		result = rp_validate_pairing(channel, pairing);
	}
	if (result == SID_E_SUCCESS) {
		if (peer) {
			*peer = handshake_peer;
		} else {
			sid_rp_peer_device_free(handshake_peer);
		}
		return SID_E_SUCCESS;
	}
	if (result == SID_E_PAIRING_REQUIRED) {
		sid_rp_peer_device_free(handshake_peer);
		return rp_client_pair_setup(channel, host_name, pairing,
		                            pin_callback, user, pinless_pin, peer);
	}
	sid_rp_peer_device_free(handshake_peer);
	return result;
}

sid_error_t sid_rp_pair_network(const char *host,
                                uint16_t port,
                                const char *host_name,
                                sid_rp_pairing_t *pairing,
                                sid_rp_pin_request_cb_t pin_callback,
                                void *user,
                                int timeout_ms,
                                sid_rp_peer_device_t **peer)
{
	sid_stream_t *stream = NULL;
	rp_channel_t channel;
	sid_error_t result;

	if (peer) {
		*peer = NULL;
	}
	if (!host || port == 0 || !host_name || !pairing) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_pair_network: invalid argument");
	}
	if (sid_stream_tcp_connect(host, port, timeout_ms > 0 ? timeout_ms : 10000, &stream) != 0) {
		return sid_fail(SID_E_IO, "could not connect to RPPairing at %s:%u",
		                host, (unsigned)port);
	}
	memset(&channel, 0, sizeof(channel));
	channel.stream = stream;
	channel.origin = "host";

	result = rp_pair_on_channel(&channel, host_name, pairing,
	                            pin_callback, user, NULL, peer);
	sid_stream_close(stream);
	return result;
}

/* ---- lockdown RemotePairing --------------------------------------------- */

#define SID_RP_LOCKDOWN_SERVICE "com.apple.dt.remotepairingdeviced.lockdown"

struct rp_lockdown_stream {
	sid_stream_t stream;
	idevice_connection_t connection;
	unsigned int timeout_ms;
};

static int rp_lockdown_read(sid_stream_t *stream, void *buffer, size_t length)
{
	struct rp_lockdown_stream *lk = (struct rp_lockdown_stream *)stream->context;
	uint32_t received = 0;

	if (idevice_connection_receive_timeout(lk->connection, buffer,
	                                       (uint32_t)length, &received,
	                                       lk->timeout_ms) != IDEVICE_E_SUCCESS
	    || received == 0) {
		return -1;
	}
	return (int)received;
}

static int rp_lockdown_write(sid_stream_t *stream, const void *buffer, size_t length)
{
	struct rp_lockdown_stream *lk = (struct rp_lockdown_stream *)stream->context;
	const uint8_t *data = (const uint8_t *)buffer;
	size_t done = 0;

	while (done < length) {
		uint32_t sent = 0;
		if (idevice_connection_send(lk->connection, data + done,
		                            (uint32_t)(length - done), &sent) != IDEVICE_E_SUCCESS
		    || sent == 0) {
			return -1;
		}
		done += sent;
	}
	return 0;
}

static void rp_lockdown_destroy(sid_stream_t *stream)
{
	struct rp_lockdown_stream *lk = (struct rp_lockdown_stream *)stream->context;

	if (lk && lk->connection) {
		idevice_disconnect(lk->connection);
	}
	free(stream);
}

sid_error_t sid_rp_pair_lockdown(sid_device_t *device,
                                 const char *host_name,
                                 sid_rp_pairing_t *pairing,
                                 int timeout_ms,
                                 sid_rp_peer_device_t **peer)
{
	lockdownd_service_descriptor_t service = NULL;
	idevice_connection_t connection = NULL;
	struct rp_lockdown_stream *lk = NULL;
	rp_channel_t channel;
	sid_error_t result;

	if (peer) {
		*peer = NULL;
	}
	if (!device || !host_name || !pairing) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_pair_lockdown: invalid argument");
	}
	if (device->rsd) {
		return sid_fail(SID_E_NOT_SUPPORTED,
		                "lockdown RemotePairing is not available over RSD; "
		                "pair over the network with sid_rp_pair_network instead");
	}
	result = sid_device_take_service(device, SID_RP_LOCKDOWN_SERVICE, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (idevice_connect(device->native, service->port, &connection) != IDEVICE_E_SUCCESS) {
		lockdownd_service_descriptor_free(service);
		return sid_fail(SID_E_CONNECTION,
		                "could not connect to %s on port %u",
		                SID_RP_LOCKDOWN_SERVICE, (unsigned)service->port);
	}
	if (service->ssl_enabled == 1
	    && idevice_connection_enable_ssl(connection) != IDEVICE_E_SUCCESS) {
		idevice_disconnect(connection);
		lockdownd_service_descriptor_free(service);
		return sid_fail(SID_E_CONNECTION,
		                "could not enable SSL for %s", SID_RP_LOCKDOWN_SERVICE);
	}
	lockdownd_service_descriptor_free(service);

	lk = (struct rp_lockdown_stream *)calloc(1, sizeof(*lk));
	if (!lk) {
		idevice_disconnect(connection);
		return sid_fail(SID_E_NO_MEMORY, "lockdown stream allocation failed");
	}
	lk->connection = connection;
	lk->timeout_ms = (unsigned int)(timeout_ms > 0 ? timeout_ms : 30000);
	lk->stream.read = rp_lockdown_read;
	lk->stream.write = rp_lockdown_write;
	lk->stream.destroy = rp_lockdown_destroy;
	lk->stream.context = lk;

	memset(&channel, 0, sizeof(channel));
	channel.stream = &lk->stream;
	channel.origin = "host";

	/* Over the already-trusted lockdown link the device accepts the fixed
	 * iOS pair-setup PIN, so no pin callback (and no user) is involved. */
	result = rp_pair_on_channel(&channel, host_name, pairing,
	                            NULL, NULL, "000000", peer);
	sid_stream_close(&lk->stream);
	return result;
}

/* ---- SipHash-2-4 auth tag ---------------------------------------------- */

static uint64_t rotl64(uint64_t x, int b)
{
	return (x << b) | (x >> (64 - b));
}

static uint64_t siphash24(const uint8_t key[16], const uint8_t *in, size_t inlen)
{
	uint64_t k0 = 0, k1 = 0;
	uint64_t v0 = 0x736f6d6570736575ULL;
	uint64_t v1 = 0x646f72616e646f6dULL;
	uint64_t v2 = 0x6c7967656e657261ULL;
	uint64_t v3 = 0x7465646279746573ULL;
	size_t i;

	for (i = 0; i < 8; i++) {
		k0 |= (uint64_t)key[i] << (8 * i);
		k1 |= (uint64_t)key[8 + i] << (8 * i);
	}
	v0 ^= k0;
	v1 ^= k1;
	v2 ^= k0;
	v3 ^= k1;

	#define SIPROUND() do { \
		v0 += v1; v1 = rotl64(v1, 13); v1 ^= v0; v0 = rotl64(v0, 32); \
		v2 += v3; v3 = rotl64(v3, 16); v3 ^= v2; \
		v0 += v3; v3 = rotl64(v3, 21); v3 ^= v0; \
		v2 += v1; v1 = rotl64(v1, 17); v1 ^= v2; v2 = rotl64(v2, 32); \
	} while (0)

	for (i = 0; i + 8 <= inlen; i += 8) {
		uint64_t m = 0;
		size_t j;
		for (j = 0; j < 8; j++) {
			m |= (uint64_t)in[i + j] << (8 * j);
		}
		v3 ^= m;
		SIPROUND();
		SIPROUND();
		v0 ^= m;
	}
	{
		uint64_t b = (uint64_t)inlen << 56;
		size_t j;
		for (j = 0; i + j < inlen; j++) {
			b |= (uint64_t)in[i + j] << (8 * j);
		}
		v3 ^= b;
		SIPROUND();
		SIPROUND();
		v0 ^= b;
	}
	v2 ^= 0xff;
	SIPROUND();
	SIPROUND();
	SIPROUND();
	SIPROUND();
	#undef SIPROUND
	return v0 ^ v1 ^ v2 ^ v3;
}

sid_error_t sid_rp_auth_tag(const uint8_t alt_irk[16],
                            const char *service_identifier,
                            uint8_t out_tag[6])
{
	uint64_t hash;
	uint8_t le[8];
	size_t i;

	if (!alt_irk || !service_identifier || !out_tag) {
		return sid_fail(SID_E_INVALID_ARG, "sid_rp_auth_tag: invalid argument");
	}
	hash = siphash24(alt_irk, (const uint8_t *)service_identifier,
	                 strlen(service_identifier));
	for (i = 0; i < 8; i++) {
		le[i] = (uint8_t)(hash >> (8 * i));
	}
	for (i = 0; i < 6; i++) {
		out_tag[i] = le[5 - i];
	}
	return SID_E_SUCCESS;
}

/* ---- device-initiated pairing (pairable host) -------------------------- */

static int rp_send_pairing_tlv(rp_channel_t *channel,
                               const uint8_t *tlv, size_t tlv_len)
{
	sid_error_t result = rp_send_pairing_data(channel, tlv, tlv_len,
	                                          "setupManualPairing", NULL, 0);
	return result == SID_E_SUCCESS ? 0 : -1;
}

static sid_error_t rp_responder_accept(rp_channel_t *channel,
                                       const char *name,
                                       const char *model,
                                       sid_rp_pairing_t *pairing,
                                       uint8_t host_alt_irk[16],
                                       sid_pairable_host_pin_cb_t pin_callback,
                                       void *pin_user,
                                       sid_rp_peer_device_t **peer_out,
                                       uint8_t session_key_out[64])
{
	sid_json_t *payload = NULL;
	sid_json_t *top;
	sid_json_t *response;
	sid_json_t *response_one;
	sid_json_t *request;
	sid_json_t *request_zero;
	sid_json_t *handshake;
	sid_json_t *handshake_zero;
	sid_json_t *device_options;
	sid_json_t *peer_info;
	tlv_list_t m1;
	uint8_t *incoming = NULL;
	size_t incoming_len = 0;
	uint8_t salt[16];
	sid_srp_server_t server;
	uint8_t verifier[SID_SRP_N_LEN];
	size_t verifier_len = 0;
	char pin[8];
	byte_buf_t out;
	sid_error_t result;
	tlv_field_t *field;

	memset(&m1, 0, sizeof(m1));
	memset(&out, 0, sizeof(out));

	/* Handshake request. */
	payload = rp_receive_plain(channel);
	if (!payload) {
		return sid_fail(SID_E_IO, "pairable host: no device handshake");
	}
	request = sid_json_object_get(payload, "request");
	request_zero = request ? sid_json_object_get(request, "_0") : NULL;
	handshake = request_zero ? sid_json_object_get(request_zero, "handshake") : NULL;
	handshake_zero = handshake ? sid_json_object_get(handshake, "_0") : NULL;
	if (!handshake_zero) {
		sid_json_free(payload);
		return sid_fail(SID_E_PROTOCOL, "pairable host: invalid handshake request");
	}
	{
		sid_json_t *opts = sid_json_object_get(handshake_zero, "hostOptions");
		sid_json_t *attempt = opts ? sid_json_object_get(opts, "attemptPairVerify") : NULL;
		if (attempt && attempt->type == SID_JSON_BOOL && attempt->value.boolean) {
			sid_json_free(payload);
			return sid_fail(SID_E_PROTOCOL,
			                "pairable host: device requested pair-verify");
		}
	}
	sid_json_free(payload);
	sid_log_write(2, "pairable host: handshake request received");

	/* Handshake response: response.{forRequestIdentifier, _1.handshake._0}. */
	top = sid_json_new_object();
	response = sid_json_new_object();
	response_one = sid_json_new_object();
	handshake = sid_json_new_object();
	handshake_zero = sid_json_new_object();
	device_options = sid_json_new_object();
	peer_info = sid_json_new_object();
	sid_json_object_set(handshake, "_0", handshake_zero);
	sid_json_object_set(handshake_zero, "wireProtocolVersion",
	                    sid_json_new_int(PAIRABLE_HOST_WIRE_VERSION));
	sid_json_object_set(handshake_zero, "minimumSupportedWireProtocolVersion",
	                    sid_json_new_int(8));
	sid_json_object_set(device_options, "allowsPairSetup", sid_json_new_bool(1));
	sid_json_object_set(device_options, "allowsPinlessPairing", sid_json_new_bool(0));
	sid_json_object_set(device_options, "allowsIncomingTunnelConnections",
	                    sid_json_new_bool(0));
	sid_json_object_set(device_options, "allowsUpgradeOfLockdownPairings",
	                    sid_json_new_bool(0));
	sid_json_object_set(device_options, "allowsSharingSensitiveInfo",
	                    sid_json_new_bool(0));
	sid_json_object_set(handshake_zero, "deviceOptions", device_options);
	sid_json_object_set(peer_info, "udid", sid_json_new_string(""));
	sid_json_object_set(peer_info, "deviceKVSIncludesSensitiveInfo",
	                    sid_json_new_bool(0));
	sid_json_object_set(peer_info, "identifier",
	                    sid_json_new_string(sid_rp_pairing_identifier(pairing)
	                                       ? sid_rp_pairing_identifier(pairing) : ""));
	sid_json_object_set(peer_info, "name", sid_json_new_string(name));
	sid_json_object_set(peer_info, "model", sid_json_new_string(model));
	sid_json_object_set(handshake_zero, "peerDeviceInfo", peer_info);
	sid_json_object_set(response_one, "handshake", handshake);
	sid_json_object_set(response, "forRequestIdentifier", sid_json_new_int(0));
	sid_json_object_set(response, "_1", response_one);
	sid_json_object_set(top, "response", response);
	rp_send_plain(channel, top);
	sid_log_write(2, "pairable host: handshake response sent");

	/* M1. */
	result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(incoming, incoming_len, &m1) != 0) {
		free(incoming);
		return sid_fail(SID_E_PROTOCOL, "pairable host: invalid M1 TLV");
	}
	free(incoming);
	result = tlv_expect_no_error(&m1);
	if (result == SID_E_SUCCESS) {
		result = tlv_expect_state(&m1, 1);
	}
	tlv_list_free(&m1);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	if (sid_crypto_random(salt, sizeof(salt)) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not generate SRP salt");
	}
	{
		unsigned value;
		if (sid_crypto_random(&value, sizeof(value)) != 0) {
			return sid_fail(SID_E_CRYPTO, "could not generate PIN");
		}
		snprintf(pin, sizeof(pin), "%06u", value % 1000000u);
	}
	if (sid_srp_verifier(pin, salt, sizeof(salt),
	                     verifier, sizeof(verifier), &verifier_len) != 0
	    || sid_srp_server_start(&server, verifier, verifier_len) != 0) {
		return sid_fail(SID_E_CRYPTO, "could not initialize SRP server");
	}
	if (pin_callback) {
		pin_callback(pin, pin_user);
	}

	/* M2: state=2, salt, B (384 bytes chunked). */
	memset(&out, 0, sizeof(out));
	{
		uint8_t state = 2;
		if (tlv_buf_add(&out, TLV_STATE, &state, 1) != 0
		    || tlv_buf_add(&out, TLV_SALT, salt, sizeof(salt)) != 0
		    || tlv_buf_add(&out, TLV_PUBLIC_KEY, server.b_public, sizeof(server.b_public)) != 0) {
			buf_free(&out);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
	}
	rp_send_pairing_tlv(channel, out.data, out.length);
	buf_free(&out);
	sid_log_write(2, "pairable host: M2 sent, pin %s", pin);

	/* M3. */
	result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_list_parse(incoming, incoming_len, &m1) != 0) {
		free(incoming);
		return sid_fail(SID_E_PROTOCOL, "pairable host: invalid M3 TLV");
	}
	free(incoming);
	result = tlv_expect_no_error(&m1);
	if (result == SID_E_SUCCESS) {
		result = tlv_expect_state(&m1, 3);
	}
	if (result != SID_E_SUCCESS) {
		tlv_list_free(&m1);
		return result;
	}
	{
		tlv_field_t *a_pub = tlv_list_find(&m1, TLV_PUBLIC_KEY);
		tlv_field_t *proof = tlv_list_find(&m1, TLV_PROOF);
		size_t a_log_len = a_pub ? a_pub->value.length : 0;
		size_t proof_log_len = proof ? proof->value.length : 0;
		int srp_ok = 0;
		sid_log_write(2, "pairable host: M3 received a_len=%zu proof_len=%zu",
		              a_log_len, proof_log_len);
		if (!a_pub || !a_pub->value.length || !proof || proof->value.length != SID_SRP_HASH_LEN
		    || sid_srp_server_process(&server, verifier, verifier_len,
		                              a_pub->value.data, a_pub->value.length,
		                              salt, sizeof(salt)) != 0
		    || sid_srp_server_verify_client(&server, proof->value.data,
		                                    proof->value.length) != 0) {
			uint8_t state = 4;
			uint8_t error = 2;
			sid_log_write(2, "pairable host: SRP auth failed (a_len=%zu proof_len=%zu)",
			              a_log_len, proof_log_len);
			tlv_list_free(&m1);
			memset(&out, 0, sizeof(out));
			tlv_buf_add(&out, TLV_STATE, &state, 1);
			tlv_buf_add(&out, TLV_ERROR, &error, 1);
			rp_send_pairing_tlv(channel, out.data, out.length);
			buf_free(&out);
			return sid_fail(SID_E_AUTH_FAILED, "pairable host: SRP auth failed");
		}
		srp_ok = 1;
		sid_log_write(2, "pairable host: SRP verified variant=%d",
		              server.matched_variant);
		(void)srp_ok;
	}
	tlv_list_free(&m1);

	/* M4: state=4, server proof M2. */
	memset(&out, 0, sizeof(out));
	{
		uint8_t state = 4;
		if (tlv_buf_add(&out, TLV_STATE, &state, 1) != 0
		    || tlv_buf_add(&out, TLV_PROOF, server.m2, sizeof(server.m2)) != 0) {
			buf_free(&out);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
	}
	rp_send_pairing_tlv(channel, out.data, out.length);
	buf_free(&out);
	sid_log_write(2, "pairable host: M4 sent");

	/* Setup encryption key for M5/M6. */
	{
		uint8_t setup_key[32];
		uint8_t nonce5[12] = {0, 0, 0, 0, 'P', 'S', '-', 'M', 's', 'g', '0', '5'};
		uint8_t nonce6[12] = {0, 0, 0, 0, 'P', 'S', '-', 'M', 's', 'g', '0', '6'};
		uint8_t *plaintext = NULL;
		tlv_list_t plain_tlv;
		sid_rp_peer_device_t *peer;
		byte_buf_t plain;
		byte_buf_t message;
		uint8_t *cipher = NULL;
		size_t cipher_len;

		if (sid_crypto_hkdf_sha512("Pair-Setup-Encrypt-Salt", 23,
		                           server.key, sizeof(server.key),
		                           "Pair-Setup-Encrypt-Info", 23,
		                           setup_key, 32) != 0) {
			return sid_fail(SID_E_CRYPTO, "HKDF setup key failed");
		}

		/* M5. */
		result = rp_receive_pairing_tlv(channel, &incoming, &incoming_len);
		if (result != SID_E_SUCCESS) {
			return result;
		}
		if (tlv_list_parse(incoming, incoming_len, &m1) != 0) {
			free(incoming);
			return sid_fail(SID_E_PROTOCOL, "pairable host: invalid M5 TLV");
		}
		free(incoming);
		result = tlv_expect_no_error(&m1);
		if (result == SID_E_SUCCESS) {
			result = tlv_expect_state(&m1, 5);
		}
		field = tlv_list_find(&m1, TLV_ENCRYPTED_DATA);
		if (result != SID_E_SUCCESS || !field || field->value.length < 16) {
			tlv_list_free(&m1);
			return result != SID_E_SUCCESS ? result
			       : sid_fail(SID_E_PROTOCOL, "pairable host: M5 lacks encrypted data");
		}
		plaintext = (uint8_t *)malloc(field->value.length);
		if (!plaintext) {
			tlv_list_free(&m1);
			return sid_fail(SID_E_NO_MEMORY, "plaintext allocation failed");
		}
		if (sid_crypto_chacha_decrypt(setup_key, nonce5, NULL, 0,
		                              field->value.data, field->value.length,
		                              plaintext) < 0) {
			free(plaintext);
			tlv_list_free(&m1);
			return sid_fail(SID_E_CRYPTO, "pairable host: M5 decrypt failed");
		}
		if (tlv_list_parse(plaintext, field->value.length - 16, &plain_tlv) != 0) {
			free(plaintext);
			tlv_list_free(&m1);
			return sid_fail(SID_E_PROTOCOL, "pairable host: invalid M5 plaintext");
		}
		free(plaintext);
		peer = peer_from_tlv(&plain_tlv);
		tlv_list_free(&plain_tlv);
		tlv_list_free(&m1);
		if (!peer) {
			sid_log_write(2, "pairable host: could not parse peer device info");
			return sid_fail(SID_E_PROTOCOL, "pairable host: invalid peer device info");
		}
		sid_log_write(2, "pairable host: M5 decrypted, peer=%s (%s)",
		              peer->name ? peer->name : "", peer->model ? peer->model : "");

		/* M6: accessory identity. */
		memset(&plain, 0, sizeof(plain));
		{
			uint8_t accessory_x[32];
			uint8_t signbuf[32 + 256 + 32];
			uint8_t signature[64];
			const char *identifier = sid_rp_pairing_identifier(pairing);
			const uint8_t *private_key = sid_rp_pairing_private_key(pairing);
			const uint8_t *public_key = sid_rp_pairing_public_key(pairing);
			size_t identifier_len = identifier ? strlen(identifier) : 0;
			static const uint8_t mac[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
			plist_t info;
			byte_buf_t opack;

			if (!identifier || !private_key || !public_key || identifier_len > 256) {
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_INVALID_ARG, "pairable host: invalid pairing");
			}
			if (sid_crypto_hkdf_sha512("Pair-Setup-Accessory-Sign-Salt", 30,
			                           server.key, sizeof(server.key),
			                           "Pair-Setup-Accessory-Sign-Info", 30,
			                           accessory_x, 32) != 0) {
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_CRYPTO, "HKDF accessory sign key failed");
			}
			memcpy(signbuf, accessory_x, 32);
			memcpy(signbuf + 32, identifier, identifier_len);
			memcpy(signbuf + 32 + identifier_len, public_key, 32);
			if (sid_crypto_ed25519_sign(private_key, signbuf,
			                            32 + identifier_len + 32, signature) != 0) {
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_CRYPTO, "Ed25519 sign failed");
			}
			info = plist_new_dict();
			if (!info) {
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_NO_MEMORY, "plist allocation failed");
			}
			plist_dict_set_item(info, "altIRK",
			                    plist_new_data((const char *)host_alt_irk, 16));
			plist_dict_set_item(info, "btAddr", plist_new_string("11:22:33:44:55:66"));
			plist_dict_set_item(info, "mac", plist_new_data((const char *)mac, 6));
			plist_dict_set_item(info, "remotepairing_serial_number",
			                    plist_new_string("AAAAAAAAAAAA"));
			plist_dict_set_item(info, "accountID", plist_new_string(identifier));
			plist_dict_set_item(info, "remotepairing_udid", plist_new_string(""));
			plist_dict_set_item(info, "model", plist_new_string(model));
			plist_dict_set_item(info, "name", plist_new_string(name));
			memset(&opack, 0, sizeof(opack));
			if (opack_encode_plist(info, &opack) != 0) {
				plist_free(info);
				sid_rp_peer_device_free(peer);
				buf_free(&opack);
				return sid_fail(SID_E_NO_MEMORY, "OPACK encode failed");
			}
			plist_free(info);
			if (tlv_buf_add(&plain, TLV_IDENTIFIER, identifier, identifier_len) != 0
			    || tlv_buf_add(&plain, TLV_PUBLIC_KEY, public_key, 32) != 0
			    || tlv_buf_add(&plain, TLV_SIGNATURE, signature, 64) != 0
			    || tlv_buf_add(&plain, TLV_INFO, opack.data, opack.length) != 0) {
				buf_free(&opack);
				buf_free(&plain);
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
			}
			buf_free(&opack);
		}
		cipher_len = plain.length + 16;
		cipher = (uint8_t *)malloc(cipher_len);
		if (!cipher) {
			buf_free(&plain);
			sid_rp_peer_device_free(peer);
			return sid_fail(SID_E_NO_MEMORY, "cipher allocation failed");
		}
		if (sid_crypto_chacha_encrypt(setup_key, nonce6, NULL, 0,
		                              plain.data, plain.length, cipher) < 0) {
			free(cipher);
			buf_free(&plain);
			sid_rp_peer_device_free(peer);
			return sid_fail(SID_E_CRYPTO, "ChaCha20-Poly1305 encrypt failed");
		}
		buf_free(&plain);
		memset(&message, 0, sizeof(message));
		{
			uint8_t state = 6;
			if (tlv_buf_add(&message, TLV_ENCRYPTED_DATA, cipher, cipher_len) != 0
			    || tlv_buf_add(&message, TLV_STATE, &state, 1) != 0) {
				free(cipher);
				buf_free(&message);
				sid_rp_peer_device_free(peer);
				return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
			}
		}
		free(cipher);
		rp_send_pairing_tlv(channel, message.data, message.length);
		buf_free(&message);
		sid_log_write(2, "pairable host: M6 sent");

		if (sid_rp_pairing_set_alt_irk(pairing, peer->alt_irk, 16) != SID_E_SUCCESS) {
			sid_rp_peer_device_free(peer);
			return sid_fail(SID_E_CRYPTO, "could not store peer altIRK");
		}
		if (session_key_out) {
			memcpy(session_key_out, server.key, 64);
		}
		if (peer_out) {
			*peer_out = peer;
		} else {
			sid_rp_peer_device_free(peer);
		}
	}
	return SID_E_SUCCESS;
}

/* ---- mDNS TXT records for the pairable-host service -------------------- */

typedef struct pairable_host_txt {
	const char *keys[7];
	const char *values[7];
	size_t count;
	char ver[8];
	char *auth_tag_b64;
} pairable_host_txt_t;

static sid_error_t pairable_host_build_txt(const char *name,
                                           const char *model,
                                           const char *identifier,
                                           const uint8_t host_alt_irk[16],
                                           pairable_host_txt_t *out)
{
	uint8_t auth_tag[6];
	sid_error_t result;

	memset(out, 0, sizeof(*out));
	result = sid_rp_auth_tag(host_alt_irk, identifier, auth_tag);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	out->auth_tag_b64 = sid_base64_encode(auth_tag, sizeof(auth_tag));
	if (!out->auth_tag_b64) {
		return sid_fail(SID_E_NO_MEMORY, "could not encode mDNS authTag");
	}
	snprintf(out->ver, sizeof(out->ver), "%u",
	         (unsigned)PAIRABLE_HOST_WIRE_VERSION);
	out->keys[0] = "name";
	out->values[0] = name;
	out->keys[1] = "identifier";
	out->values[1] = identifier;
	out->keys[2] = "authTag";
	out->values[2] = out->auth_tag_b64;
	out->keys[3] = "model";
	out->values[3] = model;
	out->keys[4] = "flags";
	out->values[4] = "1";
	out->keys[5] = "ver";
	out->values[5] = out->ver;
	out->keys[6] = "minVer";
	out->values[6] = "17";
	out->count = 7;
	return SID_E_SUCCESS;
}

#ifdef _WIN32
#define PAIRABLE_HOST_BACKLOG 1
#else
#define PAIRABLE_HOST_MAX_CONNECTIONS 8
#define PAIRABLE_HOST_BACKLOG PAIRABLE_HOST_MAX_CONNECTIONS

static int pairable_host_listen_ipv6(uint16_t port, int *out_fd, uint16_t *out_port)
{
	int fd;
	int one = 1;
	int zero = 0;
	struct sockaddr_in6 address;
	socklen_t address_len = sizeof(address);

	fd = socket(AF_INET6, SOCK_STREAM, 0);
	if (fd < 0) {
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
	memset(&address, 0, sizeof(address));
	address.sin6_family = AF_INET6;
	address.sin6_addr = in6addr_any;
	address.sin6_port = htons(port);
	if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0
	    || listen(fd, PAIRABLE_HOST_BACKLOG) != 0
	    || getsockname(fd, (struct sockaddr *)&address, &address_len) != 0) {
		sid_socket_close(fd);
		return -1;
	}
	*out_fd = fd;
	*out_port = ntohs(address.sin6_port);
	return 0;
}

static int pairable_host_listen_ipv4(const char *bind_address, uint16_t port,
                                     int *out_fd, uint16_t *out_port)
{
	int fd;
	int one = 1;
	struct sockaddr_in address;
	socklen_t address_len = sizeof(address);

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	if (inet_pton(AF_INET, bind_address, &address.sin_addr) != 1) {
		sid_socket_close(fd);
		return -2;
	}
	address.sin_port = htons(port);
	if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0
	    || listen(fd, PAIRABLE_HOST_BACKLOG) != 0
	    || getsockname(fd, (struct sockaddr *)&address, &address_len) != 0) {
		sid_socket_close(fd);
		return -1;
	}
	*out_fd = fd;
	*out_port = ntohs(address.sin_port);
	return 0;
}

/* Opens the listener.  With no explicit address it binds IPv6 dual-stack
 * (::, IPV6_V6ONLY=0) so the device can connect over IPv4 or IPv6, like
 * BariStore, and falls back to IPv4.  A zero port picks a random port in
 * 49200..61199. */
static int pairable_host_open_listener(const char *bind_address, int custom_bind,
                                       uint16_t requested_port, int *out_fd,
                                       uint16_t *out_port)
{
	int attempt;
	int need_random = requested_port == 0;
	int max_attempts = need_random ? 30 : 1;

	if (custom_bind) {
		struct in_addr parsed;
		if (inet_pton(AF_INET, bind_address, &parsed) != 1) {
			return -2;
		}
	}
	for (attempt = 0; attempt < max_attempts; attempt++) {
		uint16_t port = requested_port;
		unsigned value = 0;
		if (need_random) {
			if (sid_crypto_random(&value, sizeof(value)) != 0) {
				return -1;
			}
			port = (uint16_t)(49200u + (value % (61199u - 49200u + 1u)));
		}
		if (!custom_bind) {
			if (pairable_host_listen_ipv6(port, out_fd, out_port) == 0
			    || pairable_host_listen_ipv4("0.0.0.0", port, out_fd, out_port) == 0) {
				return 0;
			}
		} else {
			int result = pairable_host_listen_ipv4(bind_address, port, out_fd, out_port);
			if (result == 0) {
				return 0;
			}
			if (result == -2) {
				return -2;
			}
		}
	}
	return -1;
}
#endif
#ifndef _WIN32

typedef struct pairable_host_state {
	pthread_mutex_t lock;
	pthread_cond_t finished;
	int done;
	int failed;
	sid_error_t error;
	sid_rp_pairing_t *template_pairing;
	sid_rp_pairing_t *result_pairing;
	sid_rp_peer_device_t *result_peer;
	uint8_t host_alt_irk[16];
	const char *name;
	const char *model;
	const char *pairing_path;
	sid_pairable_host_pin_cb_t pin_callback;
	void *user;
	int active;
	int client_fds[PAIRABLE_HOST_MAX_CONNECTIONS];
	size_t client_count;
} pairable_host_state_t;

typedef struct pairable_worker_args {
	pairable_host_state_t *state;
	int fd;
} pairable_worker_args_t;

static sid_rp_pairing_t *pairable_clone_pairing(sid_rp_pairing_t *pairing)
{
	void *data = NULL;
	size_t size = 0;
	sid_rp_pairing_t *copy = NULL;

	if (sid_rp_pairing_to_bytes(pairing, &data, &size) != SID_E_SUCCESS) {
		return NULL;
	}
	if (sid_rp_pairing_from_bytes(data, size, &copy) != SID_E_SUCCESS) {
		copy = NULL;
	}
	free(data);
	return copy;
}

static void pairable_drop_pending_fd(pairable_host_state_t *state, int fd)
{
	size_t i;

	pthread_mutex_lock(&state->lock);
	for (i = 0; i < state->client_count; i++) {
		if (state->client_fds[i] == fd) {
			state->client_fds[i] = state->client_fds[state->client_count - 1];
			state->client_count--;
			break;
		}
	}
	state->active--;
	if (state->active == 0) {
		pthread_cond_broadcast(&state->finished);
	}
	pthread_mutex_unlock(&state->lock);
	sid_socket_close(fd);
}

static void *pairable_worker(void *argument)
{
	pairable_worker_args_t *args = (pairable_worker_args_t *)argument;
	pairable_host_state_t *state = args->state;
	int fd = args->fd;
	sid_stream_t *stream = NULL;
	sid_rp_pairing_t *pairing = NULL;
	sid_rp_peer_device_t *peer = NULL;
	sid_error_t result;
	rp_channel_t channel;
	int cancel[PAIRABLE_HOST_MAX_CONNECTIONS];
	size_t cancel_count = 0;
	size_t i;

	free(args);
	sid_log_write(2, "pairable host: connection accepted fd=%d", fd);

	pairing = pairable_clone_pairing(state->template_pairing);
	if (!pairing) {
		result = sid_fail(SID_E_NO_MEMORY, "could not copy pairable host pairing");
	} else {
		stream = sid_stream_from_tcp_fd(fd);
		if (!stream) {
			result = sid_fail(SID_E_NO_MEMORY, "stream allocation failed");
		} else {
			memset(&channel, 0, sizeof(channel));
			channel.stream = stream;
			channel.origin = "device";
			result = rp_responder_accept(&channel, state->name, state->model,
			                             pairing, state->host_alt_irk,
			                             state->pin_callback, state->user,
			                             &peer, NULL);
		}
	}
	if (result == SID_E_SUCCESS) {
		sid_log_write(2, "pairable host: connection completed");
	} else {
		sid_log_write(2, "pairable host: connection failed: %s",
		              sid_last_error() ? sid_last_error() : sid_strerror(result));
	}

	pthread_mutex_lock(&state->lock);
	for (i = 0; i < state->client_count; i++) {
		if (state->client_fds[i] == fd) {
			state->client_fds[i] = state->client_fds[state->client_count - 1];
			state->client_count--;
			break;
		}
	}
	if (result == SID_E_SUCCESS && !state->done && !state->failed) {
		if (state->pairing_path) {
			result = sid_rp_pairing_write(pairing, state->pairing_path);
		}
		if (result == SID_E_SUCCESS) {
			state->result_pairing = pairing;
			pairing = NULL;
			state->result_peer = peer;
			peer = NULL;
			state->done = 1;
			for (i = 0; i < state->client_count; i++) {
				cancel[cancel_count++] = state->client_fds[i];
			}
		} else {
			state->failed = 1;
			state->error = result;
		}
	}
	state->active--;
	if (state->active == 0) {
		pthread_cond_broadcast(&state->finished);
	}
	pthread_mutex_unlock(&state->lock);

	for (i = 0; i < cancel_count; i++) {
		shutdown(cancel[i], SHUT_RDWR);
	}
	if (stream) {
		sid_stream_close(stream);
	} else {
		sid_socket_close(fd);
	}
	if (pairing) {
		sid_rp_pairing_free(pairing);
	}
	if (peer) {
		sid_rp_peer_device_free(peer);
	}
	return NULL;
}
#endif

sid_error_t sid_pairable_host_accept_with_options(
    const sid_pairable_host_options_t *options,
    uint16_t *actual_port,
    uint8_t *out_host_alt_irk,
    sid_rp_peer_device_t **out_peer,
    sid_rp_pairing_t **out_pairing)
{
	int listener = -1;
	int client_fd = -1;
	int custom_bind;
	uint16_t bound_port = 0;
	uint8_t host_alt_irk[16];
	pairable_host_txt_t txt;
	const char *name;
	const char *model;
	const char *bind_address;
	const char *identifier;
	const char *pairing_path;
	uint16_t port;
	sid_rp_pairing_t *pairing = NULL;
	sid_rp_peer_device_t *peer = NULL;
	sid_error_t result;

	if (out_peer) {
		*out_peer = NULL;
	}
	if (out_pairing) {
		*out_pairing = NULL;
	}
	if (!options || !options->name || !options->name[0] || !out_pairing) {
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_pairable_host_accept_with_options: invalid argument");
	}
	name = options->name;
	model = (options->model && options->model[0]) ? options->model : "Mac17,7";
	bind_address = (options->bind_address && options->bind_address[0])
	               ? options->bind_address : "0.0.0.0";
	custom_bind = strcmp(bind_address, "0.0.0.0") != 0;
	port = options->port;
	pairing_path = (options->pairing_path && options->pairing_path[0])
	               ? options->pairing_path : NULL;

#ifdef _WIN32
	{
		int attempt;
		int need_random = port == 0;
		int max_attempts = need_random ? 30 : 1;
		if (custom_bind) {
			struct in_addr parsed;
			if (inet_pton(AF_INET, bind_address, &parsed) != 1) {
				return sid_fail(SID_E_INVALID_ARG, "invalid bind address %s", bind_address);
			}
		}
		for (attempt = 0; attempt < max_attempts && listener < 0; attempt++) {
			uint16_t try_port = port;
			struct sockaddr_in address;
			socklen_t address_len = sizeof(address);
			unsigned value = 0;
			int one = 1;
			if (need_random) {
				if (sid_crypto_random(&value, sizeof(value)) != 0) {
					return sid_fail(SID_E_CRYPTO, "could not choose a listen port");
				}
				try_port = (uint16_t)(49200u + (value % (61199u - 49200u + 1u)));
			}
			listener = socket(AF_INET, SOCK_STREAM, 0);
			if (listener < 0) {
				continue;
			}
			setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
			memset(&address, 0, sizeof(address));
			address.sin_family = AF_INET;
			if (inet_pton(AF_INET, custom_bind ? bind_address : "0.0.0.0",
			              &address.sin_addr) != 1) {
				sid_socket_close(listener);
				listener = -1;
				continue;
			}
			address.sin_port = htons(try_port);
			if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0
			    || listen(listener, PAIRABLE_HOST_BACKLOG) != 0
			    || getsockname(listener, (struct sockaddr *)&address, &address_len) != 0) {
				sid_socket_close(listener);
				listener = -1;
				continue;
			}
			bound_port = ntohs(address.sin_port);
		}
		if (listener < 0) {
			return sid_fail(SID_E_IO, "could not listen for pairable host connection");
		}
	}
#else
	{
		int opened = pairable_host_open_listener(bind_address, custom_bind, port,
		                                         &listener, &bound_port);
		if (opened == -2) {
			return sid_fail(SID_E_INVALID_ARG, "invalid bind address %s", bind_address);
		}
		if (opened != 0) {
			return sid_fail(SID_E_IO, "could not listen for pairable host connection");
		}
	}
#endif
	if (actual_port) {
		*actual_port = bound_port;
	}

	/* Always generate a fresh host identity (a random identifier and a new
	 * key pair). If the file at pairing_path held an earlier identity the
	 * device would ask for pair-verify, which a pairable host cannot answer,
	 * and close the connection. */
	result = sid_rp_pairing_generate(name, &pairing);
	if (result == SID_E_SUCCESS) {
		result = sid_rp_pairing_randomize_identifier(pairing);
	}
	if (result != SID_E_SUCCESS) {
		sid_socket_close(listener);
		sid_rp_pairing_free(pairing);
		return result;
	}
	if (options->host_alt_irk) {
		memcpy(host_alt_irk, options->host_alt_irk, 16);
	} else if (sid_crypto_random(host_alt_irk, sizeof(host_alt_irk)) != 0) {
		sid_socket_close(listener);
		sid_rp_pairing_free(pairing);
		return sid_fail(SID_E_CRYPTO, "could not generate host altIRK");
	}
	identifier = sid_rp_pairing_identifier(pairing);
	if (!identifier || !identifier[0]) {
		sid_socket_close(listener);
		sid_rp_pairing_free(pairing);
		return sid_fail(SID_E_INVALID_CONF, "pairable host pairing has no identifier");
	}
	result = pairable_host_build_txt(name, model, identifier, host_alt_irk, &txt);
	if (result != SID_E_SUCCESS) {
		sid_socket_close(listener);
		sid_rp_pairing_free(pairing);
		return result;
	}
	if (options->ready_callback) {
		options->ready_callback(identifier, bound_port,
		                        txt.keys, txt.values, txt.count, options->user);
	}
	free(txt.auth_tag_b64);
	txt.auth_tag_b64 = NULL;

#ifndef _WIN32
	{
		pairable_host_state_t state;
		sid_error_t failure = SID_E_IO;

		memset(&state, 0, sizeof(state));
		pthread_mutex_init(&state.lock, NULL);
		pthread_cond_init(&state.finished, NULL);
		state.template_pairing = pairing;
		memcpy(state.host_alt_irk, host_alt_irk, 16);
		state.name = name;
		state.model = model;
		state.pairing_path = pairing_path;
		state.pin_callback = options->pin_callback;
		state.user = options->user;

		for (;;) {
			fd_set read_set;
			struct timeval timeout;
			int ready;
			int stop;
			size_t i;

			pthread_mutex_lock(&state.lock);
			stop = state.done || state.failed;
			pthread_mutex_unlock(&state.lock);
			if (stop) {
				break;
			}
			FD_ZERO(&read_set);
			FD_SET(listener, &read_set);
			timeout.tv_sec = 0;
			timeout.tv_usec = 200000;
			ready = select(listener + 1, &read_set, NULL, NULL, &timeout);
			if (ready < 0) {
				if (errno == EINTR) {
					continue;
				}
				pthread_mutex_lock(&state.lock);
				state.failed = 1;
				state.error = SID_E_IO;
				pthread_mutex_unlock(&state.lock);
				break;
			}
			if (ready == 0) {
				continue;
			}
			client_fd = accept(listener, NULL, NULL);
			if (client_fd < 0) {
				if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
					continue;
				}
				pthread_mutex_lock(&state.lock);
				state.failed = 1;
				state.error = SID_E_IO;
				pthread_mutex_unlock(&state.lock);
				break;
			}
			pthread_mutex_lock(&state.lock);
			if (state.done || state.failed
			    || state.active >= PAIRABLE_HOST_MAX_CONNECTIONS) {
				pthread_mutex_unlock(&state.lock);
				sid_socket_close(client_fd);
				continue;
			}
			state.client_fds[state.client_count++] = client_fd;
			state.active++;
			pthread_mutex_unlock(&state.lock);

			{
				pairable_worker_args_t *args = (pairable_worker_args_t *)malloc(sizeof(*args));
				pthread_t thread;
				if (args) {
					args->state = &state;
					args->fd = client_fd;
					if (pthread_create(&thread, NULL, pairable_worker, args) == 0) {
						pthread_detach(thread);
						continue;
					}
					free(args);
				}
				pairable_drop_pending_fd(&state, client_fd);
			}
		}
		sid_socket_close(listener);
		listener = -1;

		pthread_mutex_lock(&state.lock);
		if (!state.done) {
			size_t i;
			for (i = 0; i < state.client_count; i++) {
				shutdown(state.client_fds[i], SHUT_RDWR);
			}
		}
		while (state.active > 0) {
			pthread_cond_wait(&state.finished, &state.lock);
		}
		if (state.done && !state.failed) {
			pairing = state.result_pairing;
			peer = state.result_peer;
		} else {
			failure = state.error ? state.error : SID_E_IO;
			sid_log_write(2, "pairable host: no connection completed (failure=%d)",
			              (int)failure);
		}
		pthread_mutex_unlock(&state.lock);
		pthread_mutex_destroy(&state.lock);
		pthread_cond_destroy(&state.finished);
		if (!state.done || state.failed) {
			pairing = NULL;
			peer = NULL;
		}
		sid_rp_pairing_free(state.template_pairing);
		if (!state.done || state.failed) {
			return sid_fail(failure, "pairable host did not complete");
		}
	}
#else
	{
		for (;;) {
			sid_stream_t *win_stream;
			sid_rp_peer_device_t *win_peer = NULL;
			sid_error_t win_result;
			rp_channel_t win_channel;

			do {
				client_fd = accept(listener, NULL, NULL);
			} while (client_fd < 0 && errno == EINTR);
			if (client_fd < 0) {
				sid_socket_close(listener);
				sid_rp_pairing_free(pairing);
				return sid_fail(SID_E_IO, "pairable host accept failed");
			}
			win_stream = sid_stream_from_tcp_fd(client_fd);
			if (!win_stream) {
				sid_socket_close(client_fd);
				continue;
			}
			memset(&win_channel, 0, sizeof(win_channel));
			win_channel.stream = win_stream;
			win_channel.origin = "device";
			win_result = rp_responder_accept(&win_channel, name, model, pairing,
			                                 host_alt_irk, options->pin_callback,
			                                 options->user, &win_peer, NULL);
			sid_stream_close(win_stream);
			if (win_result != SID_E_SUCCESS) {
				sid_rp_peer_device_free(win_peer);
				sid_rp_pairing_clear_alt_irk(pairing);
				continue;
			}
			peer = win_peer;
			break;
		}
		sid_socket_close(listener);
		listener = -1;
		if (pairing_path) {
			result = sid_rp_pairing_write(pairing, pairing_path);
			if (result != SID_E_SUCCESS) {
				sid_rp_pairing_free(pairing);
				sid_rp_peer_device_free(peer);
				return result;
			}
		}
	}
#endif
	if (out_host_alt_irk) {
		memcpy(out_host_alt_irk, host_alt_irk, 16);
	}
	if (out_peer) {
		*out_peer = peer;
	} else {
		sid_rp_peer_device_free(peer);
	}
	*out_pairing = pairing;
	return SID_E_SUCCESS;
}

sid_error_t sid_pairable_host_accept(const char *name,
                                     const char *model,
                                     uint16_t port,
                                     sid_pairable_host_pin_cb_t pin_callback,
                                     void *user,
                                     uint16_t *actual_port,
                                     uint8_t *out_host_alt_irk,
                                     sid_rp_peer_device_t **out_peer,
                                     sid_rp_pairing_t **out_pairing)
{
	sid_pairable_host_options_t options;

	memset(&options, 0, sizeof(options));
	options.name = name;
	options.model = model;
	options.port = port;
	options.pin_callback = pin_callback;
	options.user = user;
	return sid_pairable_host_accept_with_options(&options, actual_port,
	                                             out_host_alt_irk, out_peer,
	                                             out_pairing);
}
