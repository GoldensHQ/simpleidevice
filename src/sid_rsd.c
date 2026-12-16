/*
 * sid_rsd.c
 * Remote Service Discovery session over a RemotePairing tunnel.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "idevice.h"
#include "sid_rsd.h"
#include "sid_internal.h"
#include "sid_stream.h"
#include "sid_xpc.h"

#include <stdlib.h>
#include <string.h>

#define RSD_LOCKDOWN_TRUSTED "com.apple.mobile.lockdown.remote.trusted"
#define RSD_LOCKDOWN_UNTRUSTED "com.apple.mobile.lockdown.remote.untrusted"
#define RSD_DEBUG_PROXY "com.apple.internal.dt.remote.debugproxy"
#define PLIST_MAX_SIZE (16u * 1024u * 1024u)
#define RSD_LABEL "simpleidevice"

struct sid_rsd {
	sid_tunnel_t *tunnel;
	sid_stream_t *control_stream;
	plist_t peer_info;
	char *udid;
	char *product_type;
};

static int stream_write_u32be(sid_stream_t *stream, uint32_t value)
{
	uint8_t header[4];
	header[0] = (uint8_t)(value >> 24);
	header[1] = (uint8_t)(value >> 16);
	header[2] = (uint8_t)(value >> 8);
	header[3] = (uint8_t)value;
	return sid_stream_write_all(stream, header, sizeof(header));
}

static int stream_read_u32be(sid_stream_t *stream, uint32_t *out)
{
	uint8_t header[4];
	if (sid_stream_read_exact(stream, header, sizeof(header)) != 0) {
		return -1;
	}
	*out = ((uint32_t)header[0] << 24) | ((uint32_t)header[1] << 16)
	       | ((uint32_t)header[2] << 8) | header[3];
	return 0;
}

static sid_error_t stream_send_plist(sid_stream_t *stream, plist_t plist)
{
	char *xml = NULL;
	uint32_t length = 0;

	plist_to_xml(plist, &xml, &length);
	if (!xml || length == 0) {
		free(xml);
		return sid_fail(SID_E_PROTOCOL, "could not serialise service plist");
	}
	if (stream_write_u32be(stream, length) != 0
	    || sid_stream_write_all(stream, xml, length) != 0) {
		free(xml);
		return sid_fail(SID_E_IO, "could not send service plist");
	}
	free(xml);
	return SID_E_SUCCESS;
}

static sid_error_t stream_receive_plist(sid_stream_t *stream, plist_t *out)
{
	uint32_t length = 0;
	char *data;
	plist_t plist = NULL;

	*out = NULL;
	if (stream_read_u32be(stream, &length) != 0) {
		return sid_fail(SID_E_IO, "could not read service plist length");
	}
	if (length == 0 || length > PLIST_MAX_SIZE) {
		return sid_fail(SID_E_PROTOCOL, "invalid service plist length %u", (unsigned)length);
	}
	data = (char *)malloc((size_t)length + 1);
	if (!data) {
		return sid_fail(SID_E_NO_MEMORY, "service plist allocation failed");
	}
	if (sid_stream_read_exact(stream, data, length) != 0) {
		free(data);
		return sid_fail(SID_E_IO, "could not read service plist body");
	}
	data[length] = '\0';
	plist_from_memory(data, length, &plist, NULL);
	free(data);
	if (!plist) {
		return sid_fail(SID_E_PROTOCOL, "service plist could not be parsed");
	}
	*out = plist;
	return SID_E_SUCCESS;
}

static char *plist_dict_dup_string(plist_t dict, const char *key)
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

static int plist_get_port(plist_t dict, const char *key, uint16_t *port)
{
	plist_t node;
	uint64_t value = 0;

	if (!dict || !key || !port) {
		return -1;
	}
	node = plist_dict_get_item(dict, key);
	if (!node) {
		return -1;
	}
	switch (plist_get_node_type(node)) {
	case PLIST_STRING: {
		char *text = NULL;
		char *end = NULL;
		unsigned long parsed;
		plist_get_string_val(node, &text);
		if (!text) {
			return -1;
		}
		parsed = strtoul(text, &end, 10);
		if (end == text || *end != '\0' || parsed == 0 || parsed > 65535) {
			free(text);
			return -1;
		}
		*port = (uint16_t)parsed;
		free(text);
		return 0;
	}
	case PLIST_UINT:
		plist_get_uint_val(node, &value);
		if (value == 0 || value > 65535) {
			return -1;
		}
		*port = (uint16_t)value;
		return 0;
	default:
		return -1;
	}
}

int sid_rsd_service_port(const sid_rsd_t *rsd, const char *service_name, uint16_t *port)
{
	plist_t services;
	plist_t service;

	if (!rsd || !rsd->peer_info || !service_name || !port) {
		return -1;
	}
	services = plist_dict_get_item(rsd->peer_info, "Services");
	if (!services || plist_get_node_type(services) != PLIST_DICT) {
		return -1;
	}
	service = plist_dict_get_item(services, service_name);
	if (!service || plist_get_node_type(service) != PLIST_DICT) {
		return -1;
	}
	return plist_get_port(service, "Port", port);
}

int sid_rsd_service_uses_remote_xpc(const sid_rsd_t *rsd, const char *service_name)
{
	plist_t services;
	plist_t service;
	plist_t properties;
	plist_t node;
	uint8_t value = 0;

	if (!rsd || !rsd->peer_info || !service_name) {
		return 0;
	}
	services = plist_dict_get_item(rsd->peer_info, "Services");
	service = services ? plist_dict_get_item(services, service_name) : NULL;
	properties = service ? plist_dict_get_item(service, "Properties") : NULL;
	node = properties ? plist_dict_get_item(properties, "UsesRemoteXPC") : NULL;
	if (node && plist_get_node_type(node) == PLIST_BOOLEAN) {
		plist_get_bool_val(node, &value);
	}
	return value != 0;
}

static const char *service_name_for_port(const sid_rsd_t *rsd, uint16_t port)
{
	plist_t services;
	plist_dict_iter iter = NULL;
	char *key = NULL;
	plist_t value = NULL;
	const char *found = NULL;

	if (!rsd || !rsd->peer_info) {
		return NULL;
	}
	services = plist_dict_get_item(rsd->peer_info, "Services");
	if (!services || plist_get_node_type(services) != PLIST_DICT) {
		return NULL;
	}
	plist_dict_new_iter(services, &iter);
	if (iter) {
		for (;;) {
			uint16_t service_port = 0;
			key = NULL;
			value = NULL;
			plist_dict_next_item(services, iter, &key, &value);
			if (!key) {
				break;
			}
			if (value && plist_get_port(value, "Port", &service_port) == 0
			    && service_port == port) {
				found = key;
				free(iter);
				return found; /* key intentionally kept for the caller */
			}
			free(key);
		}
	}
	free(iter);
	return found;
}

static sid_error_t rsd_checkin_stream(sid_stream_t *stream)
{
	plist_t request = plist_new_dict();
	plist_t response = NULL;
	sid_error_t result;
	char *field;

	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "checkin plist allocation failed");
	}
	plist_dict_set_item(request, "Label", plist_new_string(RSD_LABEL));
	plist_dict_set_item(request, "ProtocolVersion", plist_new_string("2"));
	plist_dict_set_item(request, "Request", plist_new_string("RSDCheckin"));
	result = stream_send_plist(stream, request);
	plist_free(request);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = stream_receive_plist(stream, &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	field = plist_dict_dup_string(response, "Request");
	if (!field || strcmp(field, "RSDCheckin") != 0) {
		free(field);
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "unexpected RSDCheckin reply");
	}
	free(field);
	field = NULL;
	plist_free(response);
	response = NULL;
	result = stream_receive_plist(stream, &response);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	field = plist_dict_dup_string(response, "Request");
	if (!field || strcmp(field, "StartService") != 0) {
		free(field);
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "unexpected StartService reply");
	}
	free(field);
	if (plist_dict_get_item(response, "Error") != NULL) {
		char *error = plist_dict_dup_string(response, "Error");
		sid_error_t mapped = sid_fail(SID_E_UNKNOWN, "service start failed: %s",
		                              error ? error : "unknown error");
		free(error);
		plist_free(response);
		return mapped;
	}
	plist_free(response);
	return SID_E_SUCCESS;
}

sid_error_t sid_rsd_open_port_stream(sid_rsd_t *rsd,
                                     uint16_t port,
                                     int checkin,
                                     sid_stream_t **out)
{
	sid_error_t result;
	sid_stream_t *stream = NULL;

	if (!rsd || !out || port == 0) {
		return sid_fail(SID_E_INVALID_ARG, "invalid RSD service port request");
	}
	*out = NULL;
	result = sid_tcp_stream_new(sid_tunnel_adapter(rsd->tunnel), port, 10000, &stream);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	if (checkin) {
		result = rsd_checkin_stream(stream);
		if (result != SID_E_SUCCESS) {
			sid_stream_close(stream);
			return result;
		}
	}
	*out = stream;
	return SID_E_SUCCESS;
}

sid_error_t sid_rsd_open_service_stream(sid_rsd_t *rsd,
                                        const char *service_name,
                                        sid_stream_t **out)
{
	uint16_t port = 0;

	if (!rsd || !service_name || !out) {
		return sid_fail(SID_E_INVALID_ARG, "invalid RSD service request");
	}
	if (sid_rsd_service_port(rsd, service_name, &port) != 0) {
		return sid_fail(SID_E_NOT_FOUND, "RSD service %s is not available", service_name);
	}
	return sid_rsd_open_port_stream(rsd, port, 1, out);
}

sid_error_t sid_rsd_connect(sid_tunnel_t *tunnel, sid_rsd_t **out)
{
	sid_stream_t *control = NULL;
	plist_t peer_info = NULL;
	sid_error_t result;
	plist_t properties;
	char *udid;
	char *product_type;
	sid_rsd_t *rsd;

	if (!tunnel || !out) {
		return sid_fail(SID_E_INVALID_ARG, "invalid RSD connect argument");
	}
	*out = NULL;
	result = sid_tcp_stream_new(sid_tunnel_adapter(tunnel), sid_tunnel_rsd_port(tunnel),
	                            10000, &control);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = sid_xpc_rsd_handshake(control, &peer_info);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(control);
		return result;
	}
	if (!peer_info || plist_get_node_type(peer_info) != PLIST_DICT) {
		plist_free(peer_info);
		sid_stream_close(control);
		return sid_fail(SID_E_PROTOCOL, "RSD handshake did not return a dictionary");
	}
	properties = plist_dict_get_item(peer_info, "Properties");
		udid = properties ? plist_dict_dup_string(properties, "UniqueDeviceID") : NULL;
	product_type = properties ? plist_dict_dup_string(properties, "ProductType") : NULL;
	if (!udid || !product_type) {
		free(udid);
		free(product_type);
		plist_free(peer_info);
		sid_stream_close(control);
		return sid_fail(SID_E_PROTOCOL, "RSD peer info lacks device properties");
	}
	rsd = (sid_rsd_t *)calloc(1, sizeof(struct sid_rsd));
	if (!rsd) {
		free(udid);
		free(product_type);
		plist_free(peer_info);
		sid_stream_close(control);
		return sid_fail(SID_E_NO_MEMORY, "RSD session allocation failed");
	}
	rsd->tunnel = tunnel;
	rsd->control_stream = control;
	rsd->peer_info = peer_info;
	rsd->udid = udid;
	rsd->product_type = product_type;
	*out = rsd;
	return SID_E_SUCCESS;

}

void sid_rsd_free(sid_rsd_t *rsd)
{
	if (!rsd) {
		return;
	}
	if (rsd->control_stream) {
		sid_stream_close(rsd->control_stream);
	}
	if (rsd->peer_info) {
		plist_free(rsd->peer_info);
	}
	if (rsd->tunnel) {
		sid_tunnel_free(rsd->tunnel);
	}
	free(rsd->udid);
	free(rsd->product_type);
	free(rsd);
}

const char *sid_rsd_udid(const sid_rsd_t *rsd)
{
	return rsd ? rsd->udid : NULL;
}

const char *sid_rsd_product_type(const sid_rsd_t *rsd)
{
	return rsd ? rsd->product_type : NULL;
}

plist_t sid_rsd_peer_info(const sid_rsd_t *rsd)
{
	return rsd ? rsd->peer_info : NULL;
}

/* ---- remote lockdown RPCs ---------------------------------------------- */

static sid_error_t rsd_open_lockdown_stream(sid_rsd_t *rsd, sid_stream_t **out)
{
	const char *names[2] = { RSD_LOCKDOWN_TRUSTED, RSD_LOCKDOWN_UNTRUSTED };
	sid_error_t last = sid_fail(SID_E_NOT_FOUND, "no RSD lockdown service");
	int i;

	for (i = 0; i < 2; i++) {
		uint16_t port = 0;
		sid_stream_t *stream = NULL;
		if (sid_rsd_service_port(rsd, names[i], &port) != 0) {
			continue;
		}
		last = sid_rsd_open_port_stream(rsd, port, 1, &stream);
		if (last == SID_E_SUCCESS) {
			*out = stream;
			return SID_E_SUCCESS;
		}
	}
	return last;
}

static sid_error_t rsd_lockdown_rpc(sid_rsd_t *rsd,
                                    plist_t request,
                                    plist_t *response_out)
{
	sid_stream_t *stream = NULL;
	sid_error_t result;
	plist_t query = plist_new_dict();
	plist_t query_response = NULL;
	plist_t response = NULL;

	if (!rsd || !request) {
		return sid_fail(SID_E_INVALID_ARG, "invalid lockdown request");
	}
	if (response_out) {
		*response_out = NULL;
	}
	result = rsd_open_lockdown_stream(rsd, &stream);
	if (result != SID_E_SUCCESS) {
		plist_free(query);
		return result;
	}
	if (!query) {
		sid_stream_close(stream);
		return sid_fail(SID_E_NO_MEMORY, "lockdown query allocation failed");
	}
	plist_dict_set_item(query, "Label", plist_new_string(RSD_LABEL));
	plist_dict_set_item(query, "Request", plist_new_string("QueryType"));
	result = stream_send_plist(stream, query);
	plist_free(query);
	if (result == SID_E_SUCCESS) {
		result = stream_receive_plist(stream, &query_response);
	}
	plist_free(query_response);
	if (result != SID_E_SUCCESS) {
		sid_stream_close(stream);
		return result;
	}
	result = stream_send_plist(stream, request);
	if (result == SID_E_SUCCESS) {
		result = stream_receive_plist(stream, &response);
	}
	sid_stream_close(stream);
	if (result != SID_E_SUCCESS) {
		plist_free(response);
		return result;
	}
	if (response && plist_get_node_type(response) == PLIST_DICT) {
		if (plist_dict_get_item(response, "Error") != NULL) {
			char *error = plist_dict_dup_string(response, "Error");
			result = sid_fail(SID_E_UNKNOWN, "lockdown error: %s",
			                  error ? error : "unknown error");
			free(error);
			plist_free(response);
			return result;
		}
	}
	if (response_out) {
		*response_out = response;
	} else {
		plist_free(response);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_rsd_lockdown_get_value(sid_rsd_t *rsd,
                                       const char *domain,
                                       const char *key,
                                       plist_t *value_out)
{
	plist_t request;
	plist_t response = NULL;
	plist_t value;
	sid_error_t result;

	if (!value_out) {
		return sid_fail(SID_E_INVALID_ARG, "value output is NULL");
	}
	*value_out = NULL;
	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "lockdown request allocation failed");
	}
	plist_dict_set_item(request, "Label", plist_new_string(RSD_LABEL));
	plist_dict_set_item(request, "Request", plist_new_string("GetValue"));
	if (domain) {
		plist_dict_set_item(request, "Domain", plist_new_string(domain));
	}
	if (key) {
		plist_dict_set_item(request, "Key", plist_new_string(key));
	}
	result = rsd_lockdown_rpc(rsd, request, &response);
	plist_free(request);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	value = response ? plist_dict_get_item(response, "Value") : NULL;
	if (value) {
		*value_out = plist_copy(value);
		plist_free(response);
		if (!*value_out) {
			return sid_fail(SID_E_NO_MEMORY, "lockdown value copy failed");
		}
		return SID_E_SUCCESS;
	}
	/* Some responses return the whole dictionary. */
	plist_free(response);
	return sid_fail(SID_E_PROTOCOL, "lockdown GetValue returned no value");
}

sid_error_t sid_rsd_lockdown_set_value(sid_rsd_t *rsd,
                                       const char *domain,
                                       const char *key,
                                       plist_t value)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	if (!value) {
		return sid_fail(SID_E_INVALID_ARG, "value is NULL");
	}
	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "lockdown request allocation failed");
	}
	plist_dict_set_item(request, "Label", plist_new_string(RSD_LABEL));
	plist_dict_set_item(request, "Request", plist_new_string("SetValue"));
	if (domain) {
		plist_dict_set_item(request, "Domain", plist_new_string(domain));
	}
	if (key) {
		plist_dict_set_item(request, "Key", plist_new_string(key));
	}
	plist_dict_set_item(request, "Value", plist_copy(value));
	result = rsd_lockdown_rpc(rsd, request, &response);
	plist_free(request);
	plist_free(response);
	return result;
}

sid_error_t sid_rsd_lockdown_remove_value(sid_rsd_t *rsd,
                                          const char *domain,
                                          const char *key)
{
	plist_t request;
	plist_t response = NULL;
	sid_error_t result;

	request = plist_new_dict();
	if (!request) {
		return sid_fail(SID_E_NO_MEMORY, "lockdown request allocation failed");
	}
	plist_dict_set_item(request, "Label", plist_new_string(RSD_LABEL));
	plist_dict_set_item(request, "Request", plist_new_string("RemoveValue"));
	if (domain) {
		plist_dict_set_item(request, "Domain", plist_new_string(domain));
	}
	if (key) {
		plist_dict_set_item(request, "Key", plist_new_string(key));
	}
	result = rsd_lockdown_rpc(rsd, request, &response);
	plist_free(request);
	plist_free(response);
	return result;
}

/* ---- idevice custom transport ------------------------------------------ */

struct rsd_service_connection {
	sid_stream_t *stream;
};

static int rsd_custom_connect(void *ctx, uint16_t port, void **connection_ctx)
{
	sid_rsd_t *rsd = (sid_rsd_t *)ctx;
	const char *service_name;
	int checkin = 1;
	sid_stream_t *stream = NULL;
	struct rsd_service_connection *connection;

	*connection_ctx = NULL;
	service_name = service_name_for_port(rsd, port);
	if (service_name && strcmp(service_name, RSD_DEBUG_PROXY) == 0) {
		checkin = 0;
	}
	if (sid_rsd_open_port_stream(rsd, port, checkin, &stream) != SID_E_SUCCESS) {
		return -1;
	}
	connection = (struct rsd_service_connection *)calloc(1, sizeof(*connection));
	if (!connection) {
		sid_stream_close(stream);
		return -1;
	}
	connection->stream = stream;
	*connection_ctx = connection;
	return 0;
}

static long rsd_custom_read(void *connection_ctx, char *buffer, size_t length)
{
	struct rsd_service_connection *connection = (struct rsd_service_connection *)connection_ctx;
	int result;
	if (!connection || !connection->stream) {
		return -1;
	}
	result = connection->stream->read(connection->stream, buffer, length);
	return (long)result;
}

static int rsd_custom_write(void *connection_ctx, const char *buffer, size_t length)
{
	struct rsd_service_connection *connection = (struct rsd_service_connection *)connection_ctx;
	if (!connection || !connection->stream) {
		return -1;
	}
	return connection->stream->write(connection->stream, buffer, length);
}

static void rsd_custom_close(void *connection_ctx)
{
	struct rsd_service_connection *connection = (struct rsd_service_connection *)connection_ctx;
	if (!connection) {
		return;
	}
	if (connection->stream) {
		sid_stream_close(connection->stream);
	}
	free(connection);
}

static const struct idevice_custom_ops rsd_operations = {
	.connect = rsd_custom_connect,
	.read = rsd_custom_read,
	.write = rsd_custom_write,
	.close = rsd_custom_close
};

const struct idevice_custom_ops *sid_rsd_custom_ops(void)
{
	return &rsd_operations;
}
