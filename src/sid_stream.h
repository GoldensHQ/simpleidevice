/*
 * sid_stream.h
 * Internal byte-stream abstraction for TCP, TLS-PSK and tunnel connections.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_STREAM_H
#define SIMPLEIDEVICE_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include <simpleidevice/common.h>

typedef struct sid_stream sid_stream_t;

struct sid_stream {
	/* Returns bytes read (>0), 0 on EOF, or -1 on error. */
	int (*read)(sid_stream_t *stream, void *buffer, size_t length);
	/* Writes all bytes; returns 0 on success, -1 on error. */
	int (*write)(sid_stream_t *stream, const void *buffer, size_t length);
	/* Unblocks a blocked read from another thread. */
	void (*shutdown)(sid_stream_t *stream);
	/* Releases the stream and its context. */
	void (*destroy)(sid_stream_t *stream);
	void *context;
};

int sid_stream_read_exact(sid_stream_t *stream, void *buffer, size_t length);
int sid_stream_write_all(sid_stream_t *stream, const void *buffer, size_t length);
void sid_stream_close(sid_stream_t *stream);

int sid_stream_tcp_connect(const char *host,
                           uint16_t port,
                           int timeout_ms,
                           sid_stream_t **out);
int sid_stream_tcp_open(const char *host,
                        uint16_t port,
                        int timeout_ms,
                        int *fd_out);
int sid_stream_tcp_connect_addr(const void *sockaddr_storage,
                                size_t sockaddr_len,
                                int timeout_ms,
                                sid_stream_t **out);
int sid_stream_tls_psk(int fd, const uint8_t psk[32], sid_stream_t **out);
sid_stream_t *sid_stream_from_tcp_fd(int fd);

#endif /* SIMPLEIDEVICE_STREAM_H */
