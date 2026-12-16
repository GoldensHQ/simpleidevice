/*
 * sid_tunnel.c
 * RemotePairing RPPairing session and CDTunnel TCP tunnel.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_tunnel.h"
#include "sid_crypto.h"
#include "sid_internal.h"
#include "sid_wirejson.h"
#include "sid_stream.h"
#include "sid_tcpstack.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <libimobiledevice/service.h>

#define RPPAIRING_MAGIC "RPPairing"
#define RPPAIRING_MAGIC_LEN 9
#define CDTUNNEL_MAGIC "CDTunnel"
#define CDTUNNEL_MAGIC_LEN 8
#define WIRE_PROTOCOL_VERSION 19

#define TLV_IDENTIFIER 0x01
#define TLV_PUBLIC_KEY 0x03
#define TLV_ENCRYPTED_DATA 0x05
#define TLV_STATE 0x06
#define TLV_ERROR 0x07
#define TLV_SIGNATURE 0x0a

struct sid_tunnel {
	sid_stream_t *pairing_stream;
	sid_tcp_adapter_t *adapter;
	uint16_t rsd_port;
};

struct rp_session {
	sid_stream_t *stream;
	uint64_t sequence;
	uint64_t encrypted_sequence;
	uint8_t shared_secret[32];
	uint8_t client_key[32];
	uint8_t server_key[32];
};

/* ---- helpers ----------------------------------------------------------- */

static uint16_t read_be16_bytes(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static void write_be16_bytes(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value >> 8);
	p[1] = (uint8_t)value;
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

/* ---- TLV8 -------------------------------------------------------------- */

typedef struct tlv_entries {
	uint8_t *data;
	size_t length;
	size_t capacity;
	uint8_t *public_key;
	size_t public_key_len;
	uint8_t *encrypted;
	size_t encrypted_len;
	int has_error;
} tlv_entries_t;

static void tlv_entries_free(tlv_entries_t *entries)
{
	free(entries->data);
	free(entries->public_key);
	free(entries->encrypted);
	memset(entries, 0, sizeof(*entries));
}

static int tlv_buffer_append(tlv_entries_t *entries, const uint8_t *data, size_t length)
{
	if (entries->length + length > entries->capacity) {
		size_t new_cap = entries->capacity ? entries->capacity * 2 : 256;
		uint8_t *grown;
		while (new_cap < entries->length + length) {
			new_cap *= 2;
		}
		grown = (uint8_t *)realloc(entries->data, new_cap);
		if (!grown) {
			return -1;
		}
		entries->data = grown;
		entries->capacity = new_cap;
	}
	memcpy(entries->data + entries->length, data, length);
	entries->length += length;
	return 0;
}

static int tlv_add(tlv_entries_t *entries, uint8_t type, const void *data, size_t length)
{
	const uint8_t *bytes = (const uint8_t *)data;
	size_t offset = 0;

	if (length == 0) {
		uint8_t header[2] = {type, 0};
		return tlv_buffer_append(entries, header, 2);
	}
	while (offset < length) {
		size_t chunk = length - offset;
		uint8_t header[2];
		if (chunk > 255) {
			chunk = 255;
		}
		header[0] = type;
		header[1] = (uint8_t)chunk;
		if (tlv_buffer_append(entries, header, 2) != 0
		    || tlv_buffer_append(entries, bytes + offset, chunk) != 0) {
			return -1;
		}
		offset += chunk;
	}
	return 0;
}

static void append_field_data(uint8_t **buffer, size_t *length, const uint8_t *data, size_t chunk)
{
	uint8_t *grown;

	if (chunk == 0) {
		return;
	}
	grown = (uint8_t *)realloc(*buffer, *length + chunk);
	if (!grown) {
		return;
	}
	*buffer = grown;
	memcpy(grown + *length, data, chunk);
	*length += chunk;
}

static int tlv_parse(const uint8_t *data, size_t length, tlv_entries_t *out)
{
	size_t index = 0;

	memset(out, 0, sizeof(*out));
	while (index + 2 <= length) {
		uint8_t type = data[index];
		uint8_t chunk = data[index + 1];
		const uint8_t *value = data + index + 2;
		if (index + 2 + chunk > length) {
			tlv_entries_free(out);
			return -1;
		}
		index += 2 + chunk;
		switch (type) {
		case TLV_PUBLIC_KEY:
			append_field_data(&out->public_key, &out->public_key_len, value, chunk);
			break;
		case TLV_ENCRYPTED_DATA:
			append_field_data(&out->encrypted, &out->encrypted_len, value, chunk);
			break;
		case TLV_ERROR:
			out->has_error = 1;
			break;
		default:
			break;
		}
	}
	if (index != length) {
		tlv_entries_free(out);
		return -1;
	}
	return 0;
}

/* ---- RPPairing transport ----------------------------------------------- */

static int rp_send_json(struct rp_session *session, const sid_json_t *json)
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
	write_be16_bytes(header + RPPAIRING_MAGIC_LEN, (uint16_t)length);
	result = sid_stream_write_all(session->stream, header, sizeof(header));
	if (result == 0) {
		result = sid_stream_write_all(session->stream, body, length);
	}
	free(body);
	return result;
}

static sid_json_t *rp_receive_json(struct rp_session *session)
{
	uint8_t header[RPPAIRING_MAGIC_LEN + 2];
	uint16_t length;
	uint8_t *body;
	sid_json_t *json;

	if (sid_stream_read_exact(session->stream, header, sizeof(header)) != 0) {
		return NULL;
	}
	if (memcmp(header, RPPAIRING_MAGIC, RPPAIRING_MAGIC_LEN) != 0) {
		sid_log_write(2, "RPPairing: bad frame magic");
		return NULL;
	}
	length = read_be16_bytes(header + RPPAIRING_MAGIC_LEN);
	body = (uint8_t *)malloc((size_t)length + 1);
	if (!body) {
		return NULL;
	}
	if (length > 0 && sid_stream_read_exact(session->stream, body, length) != 0) {
		free(body);
		return NULL;
	}
	body[length] = 0;
	json = sid_json_parse((const char *)body, length);
	free(body);
	return json;
}

/* Sends {"message":{"plain":{"_0":payload}},"originatedBy":"host","sequenceNumber":...}. */
static void rp_send_plain(struct rp_session *session, sid_json_t *payload)
{
	sid_json_t *envelope = sid_json_new_object();
	sid_json_t *message = sid_json_new_object();
	sid_json_t *plain = sid_json_new_object();
	sid_json_t *box = sid_json_new_object();

	sid_json_object_set(box, "_0", payload);
	sid_json_object_set(plain, "plain", box);
	sid_json_object_set(message, "message", plain);
	sid_json_object_set(envelope, "message", message);
	sid_json_object_set(envelope, "originatedBy", sid_json_new_string("host"));
	sid_json_object_set(envelope, "sequenceNumber", sid_json_new_uint(session->sequence));
	if (rp_send_json(session, envelope) != 0) {
		sid_log_write(2, "RPPairing: failed to send frame");
	}
	sid_json_free(envelope);
	session->sequence++;
}

/* Sends {"message":{"streamEncrypted":{"_0":base64(ciphertext)}},...}. */
static void rp_send_encrypted(struct rp_session *session, const uint8_t *ciphertext, size_t length)
{
	char *b64 = sid_base64_encode(ciphertext, length);
	sid_json_t *envelope;
	sid_json_t *message;
	sid_json_t *stream;
	sid_json_t *box;

	if (!b64) {
		return;
	}
	envelope = sid_json_new_object();
	message = sid_json_new_object();
	stream = sid_json_new_object();
	box = sid_json_new_object();
	sid_json_object_set(box, "_0", sid_json_new_string(b64));
	free(b64);
	sid_json_object_set(stream, "streamEncrypted", box);
	sid_json_object_set(message, "message", stream);
	sid_json_object_set(envelope, "message", message);
	sid_json_object_set(envelope, "originatedBy", sid_json_new_string("host"));
	sid_json_object_set(envelope, "sequenceNumber", sid_json_new_uint(session->sequence));
	if (rp_send_json(session, envelope) != 0) {
		sid_log_write(2, "RPPairing: failed to send encrypted frame");
	}
	sid_json_free(envelope);
	session->sequence++;
}

/* Receives a plain frame and returns message.plain._0. */
static sid_json_t *rp_receive_plain(struct rp_session *session)
{
	sid_json_t *envelope = rp_receive_json(session);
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

static sid_error_t rp_send_pairing_data(struct rp_session *session,
                                        const uint8_t *tlv,
                                        size_t tlv_len,
                                        const char *kind,
                                        int start_new_session)
{
	char *b64 = sid_base64_encode(tlv, tlv_len);
	sid_json_t *request;
	sid_json_t *event;
	sid_json_t *event_zero;
	sid_json_t *pairing_data;
	sid_json_t *pairing_zero;
	sid_json_t *data;

	if (!b64) {
		return sid_fail(SID_E_NO_MEMORY, "base64 allocation failed");
	}
	request = sid_json_new_object();
	event = sid_json_new_object();
	event_zero = sid_json_new_object();
	pairing_data = sid_json_new_object();
	pairing_zero = sid_json_new_object();
	data = sid_json_new_object();
	sid_json_object_set(data, "data", sid_json_new_string(b64));
	sid_json_object_set(data, "kind", sid_json_new_string(kind));
	sid_json_object_set(data, "startNewSession", sid_json_new_bool(start_new_session));
	free(b64);
	sid_json_object_set(pairing_zero, "_0", data);
	sid_json_object_set(pairing_data, "pairingData", pairing_zero);
	sid_json_object_set(event_zero, "_0", pairing_data);
	sid_json_object_set(event, "event", event_zero);
	rp_send_plain(session, request ? event : event);
	/* `request` was an empty holder; free it without touching `event`. */
	sid_json_free(request);
	return SID_E_SUCCESS;
}

static sid_error_t rp_receive_pairing_data(struct rp_session *session, uint8_t **tlv, size_t *tlv_len)
{
	sid_json_t *payload = rp_receive_plain(session);
	sid_json_t *event;
	sid_json_t *event_zero;
	sid_json_t *pairing_data;
	sid_json_t *pairing_zero;
	sid_json_t *data;

	if (!payload) {
		return sid_fail(SID_E_IO, "RPPairing: no pairing data response");
	}
	event = sid_json_object_get(payload, "event");
	event_zero = event ? sid_json_object_get(event, "_0") : NULL;
	pairing_data = event_zero ? sid_json_object_get(event_zero, "pairingData") : NULL;
	pairing_zero = pairing_data ? sid_json_object_get(pairing_data, "_0") : NULL;
	data = pairing_zero ? sid_json_object_get(pairing_zero, "data") : NULL;
	if (!data) {
		const char *rejected = event_zero && sid_json_object_get(event_zero, "pairingRejectedWithError")
		                       ? "device rejected pairing" : "unexpected pairing message";
		sid_json_free(payload);
		return sid_fail(SID_E_PROTOCOL, "RPPairing: %s", rejected);
	}
	*tlv = sid_json_string_base64(data, tlv_len);
	sid_json_free(payload);
	if (!*tlv) {
		return sid_fail(SID_E_PROTOCOL, "RPPairing: invalid base64 pairing data");
	}
	return SID_E_SUCCESS;
}

static void rp_send_pair_verify_failed(struct rp_session *session)
{
	sid_json_t *event = sid_json_new_object();
	sid_json_t *zero = sid_json_new_object();
	sid_json_t *failed = sid_json_new_object();
	sid_json_t *box = sid_json_new_object();

	sid_json_object_set(failed, "pairVerifyFailed", box);
	sid_json_object_set(zero, "_0", failed);
	sid_json_object_set(event, "event", zero);
	rp_send_plain(session, event);
}

static sid_error_t rp_attempt_pair_verify(struct rp_session *session)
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
	rp_send_plain(session, top);

	payload = rp_receive_plain(session);
	if (!payload) {
		return sid_fail(SID_E_IO, "RPPairing: no handshake response");
	}
	response = sid_json_object_get(payload, "response");
	resp_zero = response ? sid_json_object_get(response, "_1") : NULL;
	resp_value = resp_zero ? sid_json_object_get(resp_zero, "handshake") : NULL;
	handshake_reply = resp_value ? sid_json_object_get(resp_value, "_0") : NULL;
	if (!handshake_reply) {
		const char *err = resp_zero ? sid_json_get_string(sid_json_object_get(resp_zero, "error")) : NULL;
		sid_log_write(2, "RPPairing handshake failed%s%s", err ? ": " : "", err ? err : "");
		result = sid_fail(SID_E_PROTOCOL, "RPPairing handshake rejected%s%s",
		                  err ? ": " : "", err ? err : "");
	}
	sid_json_free(payload);
	return result;
}

static sid_error_t rp_validate_pairing(struct rp_session *session, const sid_rp_pairing_t *pairing)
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
	tlv_entries_t response;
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

	/* Step 1: send state=1 and ephemeral public key. */
	{
		tlv_entries_t tlv;
		uint8_t state = 1;
		memset(&tlv, 0, sizeof(tlv));
		if (tlv_add(&tlv, TLV_STATE, &state, 1) != 0
		    || tlv_add(&tlv, TLV_PUBLIC_KEY, x_public, 32) != 0) {
			tlv_entries_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		result = rp_send_pairing_data(session, tlv.data, tlv.length, "verifyManualPairing", 1);
		tlv_entries_free(&tlv);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	}
	result = rp_receive_pairing_data(session, &response_tlv, &response_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_parse(response_tlv, response_len, &response) != 0) {
		free(response_tlv);
		return sid_fail(SID_E_PROTOCOL, "invalid pairing TLV response");
	}
	free(response_tlv);
	if (response.has_error) {
		rp_send_pair_verify_failed(session);
		tlv_entries_free(&response);
		return sid_fail(SID_E_PAIRING_REQUIRED, "device rejected pair-verify");
	}
	if (!response.public_key || response.public_key_len != 32) {
		tlv_entries_free(&response);
		return sid_fail(SID_E_PROTOCOL, "device public key missing or wrong size");
	}
	memcpy(peer_public, response.public_key, 32);
	tlv_entries_free(&response);

	if (sid_crypto_x25519_shared(x_private, peer_public, session->shared_secret) != 0) {
		return sid_fail(SID_E_CRYPTO, "X25519 shared secret failed");
	}
	if (sid_crypto_hkdf_sha512("Pair-Verify-Encrypt-Salt", 21,
	                           session->shared_secret, 32,
	                           "Pair-Verify-Encrypt-Info", 23,
	                           derived, 32) != 0) {
		return sid_fail(SID_E_CRYPTO, "HKDF failed");
	}

	memcpy(signbuf, x_public, 32);
	memcpy(signbuf + 32, identifier, identifier_len);
	memcpy(signbuf + 32 + identifier_len, peer_public, 32);
	if (sid_crypto_ed25519_sign(ed_private, signbuf, 32 + identifier_len + 32, signature) != 0) {
		return sid_fail(SID_E_CRYPTO, "Ed25519 sign failed");
	}

	/* Step 2: send state=3 and encrypted [identifier, signature]. */
	{
		tlv_entries_t plain;
		tlv_entries_t tlv;
		uint8_t state = 3;
		size_t cipher_len;
		uint8_t *cipher = NULL;
		memset(&plain, 0, sizeof(plain));
		memset(&tlv, 0, sizeof(tlv));
		if (tlv_add(&plain, TLV_IDENTIFIER, identifier, identifier_len) != 0
		    || tlv_add(&plain, TLV_SIGNATURE, signature, 64) != 0) {
			tlv_entries_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		cipher_len = plain.length + 16;
		cipher = (uint8_t *)malloc(cipher_len);
		if (!cipher) {
			tlv_entries_free(&plain);
			return sid_fail(SID_E_NO_MEMORY, "cipher allocation failed");
		}
		if (sid_crypto_chacha_encrypt(derived, nonce, NULL, 0, plain.data, plain.length, cipher) < 0) {
			free(cipher);
			tlv_entries_free(&plain);
			return sid_fail(SID_E_CRYPTO, "ChaCha20-Poly1305 encrypt failed");
		}
		tlv_entries_free(&plain);
		if (tlv_add(&tlv, TLV_STATE, &state, 1) != 0
		    || tlv_add(&tlv, TLV_ENCRYPTED_DATA, cipher, cipher_len) != 0) {
			free(cipher);
			tlv_entries_free(&tlv);
			return sid_fail(SID_E_NO_MEMORY, "TLV allocation failed");
		}
		free(cipher);
		result = rp_send_pairing_data(session, tlv.data, tlv.length, "verifyManualPairing", 0);
		tlv_entries_free(&tlv);
		if (result != SID_E_SUCCESS) {
			return result;
		}
	}

	result = rp_receive_pairing_data(session, &response_tlv, &response_len);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (tlv_parse(response_tlv, response_len, &response) != 0) {
		free(response_tlv);
		return sid_fail(SID_E_PROTOCOL, "invalid verify signature response TLV");
	}
	free(response_tlv);
	if (response.has_error) {
		rp_send_pair_verify_failed(session);
		tlv_entries_free(&response);
		return sid_fail(SID_E_PAIRING_REQUIRED, "device rejected pair signature");
	}
	tlv_entries_free(&response);
	return SID_E_SUCCESS;
}

static sid_error_t rp_derive_main_keys(struct rp_session *session)
{
	if (sid_crypto_hkdf_sha512(NULL, 0, session->shared_secret, 32,
	                           "ClientEncrypt-main", 18, session->client_key, 32) != 0
	    || sid_crypto_hkdf_sha512(NULL, 0, session->shared_secret, 32,
	                              "ServerEncrypt-main", 18, session->server_key, 32) != 0) {
		return sid_fail(SID_E_CRYPTO, "HKDF main key derivation failed");
	}
	return SID_E_SUCCESS;
}

/* Sends an encrypted request and returns response._1. Caller frees. */
static sid_json_t *rp_send_receive_encrypted(struct rp_session *session, const sid_json_t *request)
{
	uint8_t nonce[12] = {0};
	uint64_t seq_le = session->encrypted_sequence;
	char *plaintext = sid_json_dump(request, NULL);
	size_t plaintext_len;
	uint8_t *ciphertext = NULL;
	sid_json_t *envelope = NULL;
	sid_json_t *message;
	sid_json_t *stream;
	sid_json_t *box;
	uint8_t *encrypted_bytes = NULL;
	size_t encrypted_len = 0;
	uint8_t *decrypted = NULL;
	sid_json_t *decrypted_json = NULL;
	sid_json_t *result = NULL;

	if (!plaintext) {
		return NULL;
	}
	plaintext_len = strlen(plaintext);
	ciphertext = (uint8_t *)malloc(plaintext_len + 16);
	if (!ciphertext) {
		free(plaintext);
		return NULL;
	}
	memcpy(nonce, &seq_le, 8);
	if (sid_crypto_chacha_encrypt(session->client_key, nonce, NULL, 0,
	                              plaintext, plaintext_len, ciphertext) < 0) {
		free(plaintext);
		free(ciphertext);
		return NULL;
	}
	free(plaintext);
	rp_send_encrypted(session, ciphertext, plaintext_len + 16);
	free(ciphertext);

	envelope = rp_receive_json(session);
	if (!envelope) {
		return NULL;
	}
	message = sid_json_object_get(envelope, "message");
	stream = message ? sid_json_object_get(message, "streamEncrypted") : NULL;
	box = stream ? sid_json_object_get(stream, "_0") : NULL;
	if (!box) {
		sid_json_free(envelope);
		return NULL;
	}
	encrypted_bytes = sid_json_string_base64(box, &encrypted_len);
	sid_json_free(envelope);
	if (!encrypted_bytes || encrypted_len < 16) {
		free(encrypted_bytes);
		return NULL;
	}
	decrypted = (uint8_t *)malloc(encrypted_len);
	if (!decrypted) {
		free(encrypted_bytes);
		return NULL;
	}
	if (sid_crypto_chacha_decrypt(session->server_key, nonce, NULL, 0,
	                              encrypted_bytes, encrypted_len, decrypted) < 0) {
		free(encrypted_bytes);
		free(decrypted);
		return NULL;
	}
	free(encrypted_bytes);
	session->encrypted_sequence++;

	decrypted_json = sid_json_parse((const char *)decrypted, encrypted_len - 16);
	free(decrypted);
	if (!decrypted_json) {
		return NULL;
	}
	{
		sid_json_t *resp = sid_json_object_get(decrypted_json, "response");
		sid_json_t *value = resp ? sid_json_object_get(resp, "_1") : NULL;
		result = json_deep_copy(value);
	}
	sid_json_free(decrypted_json);
	return result;
}

static sid_error_t rp_create_listener(struct rp_session *session, uint16_t *port)
{
	sid_json_t *top = sid_json_new_object();
	sid_json_t *request = sid_json_new_object();
	sid_json_t *request_zero = sid_json_new_object();
	sid_json_t *create = sid_json_new_object();
	sid_json_t *create_zero = sid_json_new_object();
	sid_json_t *response;
	sid_json_t *listener;
	sid_json_t *port_node;
	uint64_t port_value;
	char *key_b64 = sid_base64_encode(session->shared_secret, 32);

	if (!key_b64) {
		sid_json_free(top);
		sid_json_free(request);
		sid_json_free(request_zero);
		sid_json_free(create);
		sid_json_free(create_zero);
		return sid_fail(SID_E_NO_MEMORY, "base64 allocation failed");
	}
	sid_json_object_set(create, "key", sid_json_new_string(key_b64));
	sid_json_object_set(create, "transportProtocolType", sid_json_new_string("tcp"));
	free(key_b64);
	sid_json_object_set(create_zero, "_0", create);
	sid_json_object_set(request_zero, "createListener", create_zero);
	sid_json_object_set(request, "_0", request_zero);
	sid_json_object_set(top, "request", request);
	response = rp_send_receive_encrypted(session, top);
	sid_json_free(top);
	if (!response) {
		return sid_fail(SID_E_PROTOCOL, "createListener request failed");
	}
	listener = sid_json_object_get(response, "createListener");
	port_node = listener ? sid_json_object_get(listener, "port") : NULL;
	if (!port_node || sid_json_get_u64(port_node, &port_value) != 0
	    || port_value == 0 || port_value > 65535) {
		sid_json_free(response);
		return sid_fail(SID_E_PROTOCOL, "createListener response has no port");
	}
	*port = (uint16_t)port_value;
	sid_json_free(response);
	return SID_E_SUCCESS;
}

/* ---- CDTunnel ---------------------------------------------------------- */

static sid_error_t cdtunnel_handshake(sid_stream_t *stream, sid_json_t **response_out)
{
	sid_json_t *request = sid_json_new_object();
	char *body;
	size_t body_len = 0;
	uint8_t header[CDTUNNEL_MAGIC_LEN + 2];
	uint8_t *response_body;
	uint16_t response_len;
	sid_json_t *response;

	sid_json_object_set(request, "type", sid_json_new_string("clientHandshakeRequest"));
	sid_json_object_set(request, "mtu", sid_json_new_uint(16000));
	body = sid_json_dump(request, &body_len);
	sid_json_free(request);
	if (!body || body_len > 65535) {
		free(body);
		return sid_fail(SID_E_UNKNOWN, "CDTunnel request serialisation failed");
	}
	memcpy(header, CDTUNNEL_MAGIC, CDTUNNEL_MAGIC_LEN);
	write_be16_bytes(header + CDTUNNEL_MAGIC_LEN, (uint16_t)body_len);
	if (sid_stream_write_all(stream, header, sizeof(header)) != 0
	    || sid_stream_write_all(stream, body, body_len) != 0) {
		free(body);
		return sid_fail(SID_E_IO, "CDTunnel request send failed");
	}
	free(body);
	if (sid_stream_read_exact(stream, header, sizeof(header)) != 0) {
		return sid_fail(SID_E_IO, "CDTunnel response read failed");
	}
	if (memcmp(header, CDTUNNEL_MAGIC, CDTUNNEL_MAGIC_LEN) != 0) {
		return sid_fail(SID_E_PROTOCOL, "bad CDTunnel response magic");
	}
	response_len = read_be16_bytes(header + CDTUNNEL_MAGIC_LEN);
	response_body = (uint8_t *)malloc((size_t)response_len + 1);
	if (!response_body) {
		return sid_fail(SID_E_NO_MEMORY, "CDTunnel response allocation failed");
	}
	if (response_len > 0 && sid_stream_read_exact(stream, response_body, response_len) != 0) {
		free(response_body);
		return sid_fail(SID_E_IO, "CDTunnel response body read failed");
	}
	response_body[response_len] = 0;
	response = sid_json_parse((const char *)response_body, response_len);
	free(response_body);
	if (!response) {
		return sid_fail(SID_E_PROTOCOL, "CDTunnel response is not valid JSON");
	}
	*response_out = response;
	return SID_E_SUCCESS;
}

/* ---- lockdown service stream (CoreDeviceProxy) ------------------------- */

struct service_stream {
	sid_stream_t stream;
	service_client_t client;
	volatile int closing;
};

static int service_stream_read(sid_stream_t *stream, void *buffer, size_t length)
{
	struct service_stream *s = (struct service_stream *)stream->context;

	while (!s->closing) {
		uint32_t received = 0;
		uint32_t want = (uint32_t)(length > 0xffffffffu ? 0xffffffffu : length);
		service_error_t err = service_receive_with_timeout(s->client, (char *)buffer,
		                                                   want, &received, 100);
		if (received > 0) {
			return (int)received;
		}
		if (err == SERVICE_E_SUCCESS) {
			return 0;
		}
		if (err == SERVICE_E_TIMEOUT) {
			continue;
		}
		return -1;
	}
	return -1;
}

static int service_stream_write(sid_stream_t *stream, const void *buffer, size_t length)
{
	struct service_stream *s = (struct service_stream *)stream->context;
	const char *data = (const char *)buffer;
	size_t done = 0;

	while (done < length) {
		uint32_t sent = 0;
		uint32_t chunk = (uint32_t)((length - done) > 0xffffffffu
		                            ? 0xffffffffu : (length - done));
		service_error_t err = service_send(s->client, data + done, chunk, &sent);
		if (err != SERVICE_E_SUCCESS || sent == 0) {
			return -1;
		}
		done += sent;
	}
	return 0;
}

static void service_stream_shutdown(sid_stream_t *stream)
{
	struct service_stream *s = (struct service_stream *)stream->context;
	s->closing = 1;
}

static void service_stream_destroy(sid_stream_t *stream)
{
	struct service_stream *s = (struct service_stream *)stream->context;
	if (s->client) {
		service_client_free(s->client);
		s->client = NULL;
	}
	free(s);
}

static sid_stream_t *sid_stream_from_service_client(service_client_t client)
{
	struct service_stream *s = (struct service_stream *)calloc(1, sizeof(*s));
	if (!s) {
		return NULL;
	}
	s->client = client;
	s->stream.read = service_stream_read;
	s->stream.write = service_stream_write;
	s->stream.shutdown = service_stream_shutdown;
	s->stream.destroy = service_stream_destroy;
	s->stream.context = s;
	return &s->stream;
}

/* ---- public API -------------------------------------------------------- */

sid_error_t sid_tunnel_create_rppairing(const char *host,
                                        uint16_t port,
                                        const sid_rp_pairing_t *pairing,
                                        int timeout_ms,
                                        sid_tunnel_t **out)
{
	sid_stream_t *pairing_stream = NULL;
	struct rp_session session;
	uint16_t listener_port = 0;
	sid_error_t result;
	sid_json_t *cd_response = NULL;
	sid_json_t *client_params;
	sid_json_t *address_node;
	sid_json_t *server_address_node;
	sid_json_t *rsd_port_node;
	uint64_t rsd_port_value;
	uint8_t client_ip[16];
	uint8_t server_ip[16];
	const char *client_address;
	const char *server_address;
	int raw_fd = -1;
	sid_stream_t *tls_stream = NULL;
	sid_tcp_adapter_t *adapter = NULL;
	sid_tunnel_t *tunnel = NULL;
	int connect_timeout = timeout_ms > 0 ? timeout_ms : 10000;

	if (!host || !pairing || !out || port == 0) {
		return sid_fail(SID_E_INVALID_ARG, "invalid tunnel argument");
	}
	*out = NULL;
	if (sid_stream_tcp_connect(host, port, connect_timeout, &pairing_stream) != 0) {
		return sid_fail(SID_E_IO, "could not connect to RPPairing service at %s:%u",
		                host, (unsigned)port);
	}
	memset(&session, 0, sizeof(session));
	session.stream = pairing_stream;

	result = rp_attempt_pair_verify(&session);
	if (result == SID_E_SUCCESS) {
		result = rp_validate_pairing(&session, pairing);
	}
	if (result == SID_E_SUCCESS) {
		result = rp_derive_main_keys(&session);
	}
	if (result == SID_E_SUCCESS) {
		result = rp_create_listener(&session, &listener_port);
	}
	if (result != SID_E_SUCCESS) {
		sid_stream_close(pairing_stream);
		return result;
	}

	if (sid_stream_tcp_open(host, listener_port, connect_timeout, &raw_fd) != 0) {
		sid_stream_close(pairing_stream);
		return sid_fail(SID_E_IO, "could not connect to tunnel listener port %u",
		                (unsigned)listener_port);
	}
	if (sid_stream_tls_psk(raw_fd, session.shared_secret, &tls_stream) != 0) {
		sid_stream_close(pairing_stream);
		return sid_fail(SID_E_IO, "TLS-PSK handshake with tunnel failed");
	}
	result = cdtunnel_handshake(tls_stream, &cd_response);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(tls_stream);
		sid_stream_close(pairing_stream);
		return result;
	}
	client_params = sid_json_object_get(cd_response, "clientParameters");
	address_node = client_params ? sid_json_object_get(client_params, "address") : NULL;
	server_address_node = sid_json_object_get(cd_response, "serverAddress");
	rsd_port_node = sid_json_object_get(cd_response, "serverRSDPort");
	client_address = sid_json_get_string(address_node);
	server_address = sid_json_get_string(server_address_node);
	if (!client_address || !server_address || !rsd_port_node
	    || sid_json_get_u64(rsd_port_node, &rsd_port_value) != 0
	    || rsd_port_value == 0 || rsd_port_value > 65535
	    || inet_pton(AF_INET6, client_address, client_ip) != 1
	    || inet_pton(AF_INET6, server_address, server_ip) != 1) {
		sid_json_free(cd_response);
		sid_stream_close(tls_stream);
		sid_stream_close(pairing_stream);
		return sid_fail(SID_E_PROTOCOL, "CDTunnel response lacks valid addresses or RSD port");
	}
	sid_json_free(cd_response);

	result = sid_tcp_adapter_new(tls_stream, client_ip, server_ip, &adapter);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(tls_stream);
		sid_stream_close(pairing_stream);
		return result;
	}
	tunnel = (sid_tunnel_t *)calloc(1, sizeof(struct sid_tunnel));
	if (!tunnel) {
		sid_tcp_adapter_free(adapter);
		sid_stream_close(pairing_stream);
		return sid_fail(SID_E_NO_MEMORY, "tunnel allocation failed");
	}
	tunnel->pairing_stream = pairing_stream;
	tunnel->adapter = adapter;
	tunnel->rsd_port = (uint16_t)rsd_port_value;
	*out = tunnel;
	return SID_E_SUCCESS;
}

sid_error_t sid_tunnel_create_core_device(sid_device_t *device, sid_tunnel_t **out)
{
	lockdownd_service_descriptor_t service = NULL;
	service_client_t client = NULL;
	sid_stream_t *stream = NULL;
	sid_json_t *cd_response = NULL;
	sid_json_t *client_params;
	sid_json_t *address_node;
	sid_json_t *server_address_node;
	sid_json_t *rsd_port_node;
	const char *client_address;
	const char *server_address;
	uint8_t client_ip[16];
	uint8_t server_ip[16];
	uint64_t rsd_port_value = 0;
	sid_tcp_adapter_t *adapter = NULL;
	sid_tunnel_t *tunnel;
	sid_error_t result;
	service_error_t service_error;

	if (!device || !out) {
		return sid_fail(SID_E_INVALID_ARG, "sid_tunnel_create_core_device: invalid argument");
	}
	*out = NULL;

	result = sid_device_take_service(device, "com.apple.internal.devicecompute.CoreDeviceProxy",
	                                 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	service_error = service_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (service_error != SERVICE_E_SUCCESS || !client) {
		return sid_fail(SID_E_CONNECTION,
		                "could not connect to CoreDeviceProxy: %s (%d)",
		                sid_strerror(SID_E_CONNECTION), (int)service_error);
	}
	stream = sid_stream_from_service_client(client);
	if (!stream) {
		service_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "CoreDeviceProxy stream allocation failed");
	}

	result = cdtunnel_handshake(stream, &cd_response);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(stream);
		return result;
	}
	client_params = sid_json_object_get(cd_response, "clientParameters");
	address_node = client_params ? sid_json_object_get(client_params, "address") : NULL;
	server_address_node = sid_json_object_get(cd_response, "serverAddress");
	rsd_port_node = sid_json_object_get(cd_response, "serverRSDPort");
	client_address = sid_json_get_string(address_node);
	server_address = sid_json_get_string(server_address_node);
	if (!client_address || !server_address || !rsd_port_node
	    || sid_json_get_u64(rsd_port_node, &rsd_port_value) != 0
	    || rsd_port_value == 0 || rsd_port_value > 65535
	    || inet_pton(AF_INET6, client_address, client_ip) != 1
	    || inet_pton(AF_INET6, server_address, server_ip) != 1) {
		sid_json_free(cd_response);
		sid_stream_close(stream);
		return sid_fail(SID_E_PROTOCOL, "CDTunnel response lacks valid addresses or RSD port");
	}
	sid_json_free(cd_response);

	result = sid_tcp_adapter_new(stream, client_ip, server_ip, &adapter);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(stream);
		return result;
	}
	tunnel = (sid_tunnel_t *)calloc(1, sizeof(struct sid_tunnel));
	if (!tunnel) {
		sid_tcp_adapter_free(adapter);
		return sid_fail(SID_E_NO_MEMORY, "tunnel allocation failed");
	}
	tunnel->pairing_stream = NULL;
	tunnel->adapter = adapter;
	tunnel->rsd_port = (uint16_t)rsd_port_value;
	*out = tunnel;
	return SID_E_SUCCESS;
}

uint16_t sid_tunnel_rsd_port(const sid_tunnel_t *tunnel)
{
	return tunnel ? tunnel->rsd_port : 0;
}

sid_tcp_adapter_t *sid_tunnel_adapter(sid_tunnel_t *tunnel)
{
	return tunnel ? tunnel->adapter : NULL;
}

void sid_tunnel_free(sid_tunnel_t *tunnel)
{
	if (!tunnel) {
		return;
	}
	if (tunnel->adapter) {
		sid_tcp_adapter_free(tunnel->adapter);
	}
	if (tunnel->pairing_stream) {
		sid_stream_close(tunnel->pairing_stream);
	}
	free(tunnel);
}
