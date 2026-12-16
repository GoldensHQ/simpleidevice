/*
 * sid_tcpstack.h
 * Minimal user-space IPv6/TCP client over a RemotePairing tunnel stream.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_TCPSTACK_H
#define SIMPLEIDEVICE_TCPSTACK_H

#include <stddef.h>
#include <stdint.h>

#include <simpleidevice/common.h>
#include "sid_stream.h"

typedef struct sid_tcp_adapter sid_tcp_adapter_t;
typedef struct sid_tcp_conn sid_tcp_conn_t;

sid_error_t sid_tcp_adapter_new(sid_stream_t *tunnel,
                                const uint8_t client_ipv6[16],
                                const uint8_t server_ipv6[16],
                                sid_tcp_adapter_t **out);
void sid_tcp_adapter_free(sid_tcp_adapter_t *adapter);
sid_error_t sid_tcp_connect(sid_tcp_adapter_t *adapter,
                            uint16_t port,
                            int timeout_ms,
                            sid_tcp_conn_t **out);
ssize_t sid_tcp_read(sid_tcp_conn_t *conn, void *buffer, size_t length);
ssize_t sid_tcp_write(sid_tcp_conn_t *conn, const void *buffer, size_t length);
void sid_tcp_close(sid_tcp_conn_t *conn);
sid_error_t sid_tcp_stream_new(sid_tcp_adapter_t *adapter,
                               uint16_t port,
                               int timeout_ms,
                               sid_stream_t **out);

#endif /* SIMPLEIDEVICE_TCPSTACK_H */
