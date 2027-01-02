/*
 * sid_stream.c
 * TCP and OpenSSL TLS-PSK byte streams.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_stream.h"
#include "sid_internal.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
#define sid_close_socket closesocket
#define SID_SOCKET_INVALID(fd) ((SOCKET)(intptr_t)(fd) == INVALID_SOCKET)
typedef int sid_socklen_t;
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#else
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#define sid_close_socket close
#define SID_SOCKET_INVALID(fd) ((fd) < 0)
typedef socklen_t sid_socklen_t;
#endif

#if defined(HAVE_OPENSSL)
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

int sid_stream_read_exact(sid_stream_t *stream, void *buffer, size_t length)
{
	uint8_t *out = (uint8_t *)buffer;
	size_t done = 0;

	if (!stream || !stream->read) {
		return -1;
	}
	while (done < length) {
		int chunk = stream->read(stream, out + done, length - done);
		if (chunk <= 0) {
			return -1;
		}
		done += (size_t)chunk;
	}
	return 0;
}

int sid_stream_write_all(sid_stream_t *stream, const void *buffer, size_t length)
{
	if (!stream || !stream->write) {
		return -1;
	}
	if (length == 0) {
		return 0;
	}
	return stream->write(stream, buffer, length);
}

void sid_stream_close(sid_stream_t *stream)
{
	if (!stream) {
		return;
	}
	if (stream->destroy) {
		stream->destroy(stream);
	} else {
		free(stream);
	}
}

struct tcp_stream {
	sid_stream_t stream;
	int fd;
};

static int tcp_read(sid_stream_t *stream, void *buffer, size_t length)
{
	struct tcp_stream *tcp = (struct tcp_stream *)stream->context;
#ifdef _WIN32
	int result;
	do {
		result = recv((SOCKET)tcp->fd, (char *)buffer, (int)length, 0);
	} while (result < 0 && WSAGetLastError() == WSAEINTR);
#else
	ssize_t result;
	do {
		result = recv(tcp->fd, buffer, length, 0);
	} while (result < 0 && errno == EINTR);
#endif
	if (result == 0) {
		return 0;
	}
	if (result < 0) {
		return -1;
	}
	return (int)result;
}

static int tcp_write(sid_stream_t *stream, const void *buffer, size_t length)
{
	struct tcp_stream *tcp = (struct tcp_stream *)stream->context;
	const uint8_t *data = (const uint8_t *)buffer;
	size_t done = 0;

	while (done < length) {
#ifdef _WIN32
		int result;
		do {
			result = send((SOCKET)tcp->fd, (const char *)(data + done), (int)(length - done), MSG_NOSIGNAL);
		} while (result < 0 && WSAGetLastError() == WSAEINTR);
#else
		ssize_t result;
		do {
			result = send(tcp->fd, data + done, length - done, MSG_NOSIGNAL);
		} while (result < 0 && errno == EINTR);
#endif
		if (result <= 0) {
			return -1;
		}
		done += (size_t)result;
	}
	return 0;
}

static void tcp_shutdown(sid_stream_t *stream)
{
	struct tcp_stream *tcp = (struct tcp_stream *)stream->context;
	if (tcp && !SID_SOCKET_INVALID(tcp->fd)) {
#ifdef _WIN32
		shutdown((SOCKET)tcp->fd, SD_BOTH);
#else
		shutdown(tcp->fd, SHUT_RDWR);
#endif
	}
}

static void tcp_destroy(sid_stream_t *stream)
{
	struct tcp_stream *tcp = (struct tcp_stream *)stream->context;
	if (tcp) {
		if (!SID_SOCKET_INVALID(tcp->fd)) {
			sid_close_socket(tcp->fd);
			tcp->fd = -1;
		}
	}
	free(stream);
}

static int connect_fd(int fd, const struct sockaddr *address, sid_socklen_t address_len, int timeout_ms)
{
	int result;
	int error = 0;
	sid_socklen_t error_len = sizeof(error);
#ifdef _WIN32
	u_long nonblock = 1;
	u_long blocking = 0;
	WSAPOLLFD pfd;
	if (ioctlsocket((SOCKET)fd, FIONBIO, &nonblock) != 0) {
		return -1;
	}
	result = connect((SOCKET)fd, address, address_len);
	if (result < 0 && WSAGetLastError() != WSAEWOULDBLOCK && WSAGetLastError() != WSAEINPROGRESS) {
		return -1;
	}
	if (result < 0) {
		pfd.fd = (SOCKET)fd;
		pfd.events = POLLOUT;
		do {
			result = WSAPoll(&pfd, 1, timeout_ms > 0 ? timeout_ms : 10000);
		} while (result < 0 && WSAGetLastError() == WSAEINTR);
		if (result <= 0) {
			return -1;
		}
		if (getsockopt((SOCKET)fd, SOL_SOCKET, SO_ERROR, (char *)&error, &error_len) < 0 || error != 0) {
			return -1;
		}
	}
	if (ioctlsocket((SOCKET)fd, FIONBIO, &blocking) != 0) {
		return -1;
	}
#else
	int flags;
	struct pollfd pfd;
	flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0) {
		return -1;
	}
	if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		return -1;
	}
	result = connect(fd, address, address_len);
	if (result < 0 && errno != EINPROGRESS) {
		return -1;
	}
	if (result < 0) {
		pfd.fd = fd;
		pfd.events = POLLOUT;
		do {
			result = poll(&pfd, 1, timeout_ms > 0 ? timeout_ms : 10000);
		} while (result < 0 && errno == EINTR);
		if (result <= 0) {
			errno = ETIMEDOUT;
			return -1;
		}
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0 || error != 0) {
			errno = error ? error : ECONNREFUSED;
			return -1;
		}
	}
	if (fcntl(fd, F_SETFL, flags) < 0) {
		return -1;
	}
#endif
	return 0;
}

static void tune_socket(int fd)
{
	int one = 1;
	int buf_size = 1024 * 1024;
#ifdef _WIN32
	setsockopt((SOCKET)fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
	setsockopt((SOCKET)fd, SOL_SOCKET, SO_KEEPALIVE, (const char *)&one, sizeof(one));
	setsockopt((SOCKET)fd, SOL_SOCKET, SO_SNDBUF, (const char *)&buf_size, sizeof(buf_size));
	setsockopt((SOCKET)fd, SOL_SOCKET, SO_RCVBUF, (const char *)&buf_size, sizeof(buf_size));
#else
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf_size, sizeof(buf_size));
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buf_size, sizeof(buf_size));
#endif
}

static sid_stream_t *wrap_tcp_fd(int fd)
{
	struct tcp_stream *tcp = (struct tcp_stream *)calloc(1, sizeof(struct tcp_stream));
	if (!tcp) {
		sid_close_socket(fd);
		return NULL;
	}
	tcp->fd = fd;
	tcp->stream.read = tcp_read;
	tcp->stream.write = tcp_write;
	tcp->stream.shutdown = tcp_shutdown;
	tcp->stream.destroy = tcp_destroy;
	tcp->stream.context = tcp;
	return &tcp->stream;
}

sid_stream_t *sid_stream_from_tcp_fd(int fd)
{
	if (SID_SOCKET_INVALID(fd)) {
		return NULL;
	}
	tune_socket(fd);
	return wrap_tcp_fd(fd);
}

int sid_stream_tcp_open(const char *host,
                        uint16_t port,
                        int timeout_ms,
                        int *fd_out)
{
	struct addrinfo hints;
	struct addrinfo *results = NULL;
	struct addrinfo *entry;
	char port_text[16];
	int fd = -1;
	int error;
	int saved_errno = 0;

	if (!host || !fd_out) {
		return -1;
	}
	*fd_out = -1;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(port_text, sizeof(port_text), "%u", (unsigned)port);
	error = getaddrinfo(host, port_text, &hints, &results);
	if (error != 0) {
		errno = EIO;
		return -1;
	}
	for (entry = results; entry; entry = entry->ai_next) {
		fd = (int)socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
		if (SID_SOCKET_INVALID(fd)) {
#ifdef _WIN32
			saved_errno = WSAGetLastError();
#else
			saved_errno = errno;
#endif
			continue;
		}
		if (connect_fd(fd, entry->ai_addr, (sid_socklen_t)entry->ai_addrlen, timeout_ms) == 0) {
			break;
		}
#ifdef _WIN32
		saved_errno = WSAGetLastError();
#else
		saved_errno = errno;
#endif
		sid_close_socket(fd);
		fd = -1;
	}
	freeaddrinfo(results);
	if (SID_SOCKET_INVALID(fd)) {
#ifndef _WIN32
		errno = saved_errno ? saved_errno : ECONNREFUSED;
#endif
		(void)saved_errno;
		return -1;
	}
	tune_socket(fd);
	*fd_out = fd;
	return 0;
}

int sid_stream_tcp_connect(const char *host,
                           uint16_t port,
                           int timeout_ms,
                           sid_stream_t **out)
{
	int fd = -1;

	if (!out) {
		return -1;
	}
	*out = NULL;
	if (sid_stream_tcp_open(host, port, timeout_ms, &fd) != 0) {
		return -1;
	}
	*out = wrap_tcp_fd(fd);
	if (!*out) {
		return -1;
	}
	return 0;
}

int sid_stream_tcp_connect_addr(const void *sockaddr_storage,
                                size_t sockaddr_len,
                                int timeout_ms,
                                sid_stream_t **out)
{
	const struct sockaddr *address = (const struct sockaddr *)sockaddr_storage;
	int fd;

	if (!sockaddr_storage || !out || sockaddr_len == 0) {
		return -1;
	}
	*out = NULL;
	fd = socket(address->sa_family, SOCK_STREAM, 0);
	if (SID_SOCKET_INVALID(fd)) {
		return -1;
	}
	if (connect_fd(fd, address, (sid_socklen_t)sockaddr_len, timeout_ms) != 0) {
		sid_close_socket(fd);
		return -1;
	}
	tune_socket(fd);
	*out = wrap_tcp_fd(fd);
	return *out ? 0 : -1;
}

#if defined(HAVE_OPENSSL)
#include <pthread.h>

static int set_fd_nonblocking(int fd, int enable)
{
#ifdef _WIN32
	u_long mode = enable ? 1 : 0;
	return ioctlsocket((SOCKET)fd, FIONBIO, &mode) == 0 ? 0 : -1;
#else
	int flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0) {
		return -1;
	}
	if (enable) {
		flags |= O_NONBLOCK;
	} else {
		flags &= ~O_NONBLOCK;
	}
	return fcntl(fd, F_SETFL, flags) < 0 ? -1 : 0;
#endif
}

static int wait_fd_ready(int fd, int want_write, int timeout_ms)
{
#ifdef _WIN32
	fd_set fds;
	struct timeval tv;
	int rc;

	FD_ZERO(&fds);
	FD_SET((SOCKET)fd, &fds);
	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;
	do {
		rc = select(0, want_write ? NULL : &fds, want_write ? &fds : NULL, NULL, &tv);
	} while (rc < 0 && WSAGetLastError() == WSAEINTR);
	return rc < 0 ? -1 : rc;
#else
	struct pollfd pfd;
	int rc;

	pfd.fd = fd;
	pfd.events = want_write ? POLLOUT : POLLIN;
	pfd.revents = 0;
	do {
		rc = poll(&pfd, 1, timeout_ms);
	} while (rc < 0 && errno == EINTR);
	if (rc < 0) {
		return -1;
	}
	if (rc > 0 && (pfd.revents & POLLNVAL)) {
		return -1;
	}
	return rc;
#endif
}

struct tls_psk_stream {
	sid_stream_t stream;
	SSL_CTX *ctx;
	SSL *ssl;
	int fd;
	int closed;
	pthread_mutex_t io_lock;
	pthread_mutex_t write_lock;
};

static unsigned int psk_client_cb(SSL *ssl,
                                  const char *hint,
                                  char *identity,
                                  unsigned int max_identity_len,
                                  unsigned char *psk,
                                  unsigned int max_psk_len)
{
	const uint8_t *key = (const uint8_t *)SSL_get_ex_data(ssl, 0);
	(void)hint;
	if (!key || max_psk_len < 32) {
		return 0;
	}
	if (max_identity_len > 0) {
		identity[0] = '\0';
	}
	memcpy(psk, key, 32);
	return 32;
}

static int tls_read(sid_stream_t *stream, void *buffer, size_t length)
{
	struct tls_psk_stream *tls = (struct tls_psk_stream *)stream->context;

	for (;;) {
		int result;
		int err;
		int saved_errno;

		pthread_mutex_lock(&tls->io_lock);
		if (tls->closed) {
			pthread_mutex_unlock(&tls->io_lock);
			return -1;
		}
		result = SSL_read(tls->ssl, buffer, (int)(length > 0x7fffffff ? 0x7fffffff : length));
		if (result > 0) {
			pthread_mutex_unlock(&tls->io_lock);
			return result;
		}
		err = SSL_get_error(tls->ssl, result);
		saved_errno = errno;
		pthread_mutex_unlock(&tls->io_lock);

		if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
			if (wait_fd_ready(tls->fd, err == SSL_ERROR_WANT_WRITE, 100) < 0) {
				return -1;
			}
			continue;
		}
		if (err == SSL_ERROR_SYSCALL && saved_errno == EINTR) {
			continue;
		}
		return -1;
	}
}

static int tls_write(sid_stream_t *stream, const void *buffer, size_t length)
{
	struct tls_psk_stream *tls = (struct tls_psk_stream *)stream->context;
	const uint8_t *data = (const uint8_t *)buffer;
	size_t done = 0;

	pthread_mutex_lock(&tls->write_lock);
	while (done < length) {
		int chunk = (int)((length - done) > 65536 ? 65536 : (length - done));
		int result;
		int err;
		int saved_errno;

		pthread_mutex_lock(&tls->io_lock);
		if (tls->closed) {
			pthread_mutex_unlock(&tls->io_lock);
			pthread_mutex_unlock(&tls->write_lock);
			return -1;
		}
		result = SSL_write(tls->ssl, data + done, chunk);
		if (result > 0) {
			done += (size_t)result;
			pthread_mutex_unlock(&tls->io_lock);
			continue;
		}
		err = SSL_get_error(tls->ssl, result);
		saved_errno = errno;
		pthread_mutex_unlock(&tls->io_lock);

		if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
			if (wait_fd_ready(tls->fd, err == SSL_ERROR_WANT_WRITE, 100) < 0) {
				pthread_mutex_unlock(&tls->write_lock);
				return -1;
			}
			continue;
		}
		if (err == SSL_ERROR_SYSCALL && saved_errno == EINTR) {
			continue;
		}
		pthread_mutex_unlock(&tls->write_lock);
		return -1;
	}
	pthread_mutex_unlock(&tls->write_lock);
	return 0;
}

static void tls_shutdown(sid_stream_t *stream)
{
	struct tls_psk_stream *tls = (struct tls_psk_stream *)stream->context;
	if (!tls) {
		return;
	}
	pthread_mutex_lock(&tls->io_lock);
	tls->closed = 1;
	pthread_mutex_unlock(&tls->io_lock);
	if (!SID_SOCKET_INVALID(tls->fd)) {
#ifdef _WIN32
		shutdown((SOCKET)tls->fd, SD_BOTH);
#else
		shutdown(tls->fd, SHUT_RDWR);
#endif
	}
}

static void tls_destroy(sid_stream_t *stream)
{
	struct tls_psk_stream *tls = (struct tls_psk_stream *)stream->context;
	if (tls) {
		if (tls->ssl) {
			SSL_free(tls->ssl);
		}
		if (tls->ctx) {
			SSL_CTX_free(tls->ctx);
		}
		if (!SID_SOCKET_INVALID(tls->fd)) {
			sid_close_socket(tls->fd);
		}
		pthread_mutex_destroy(&tls->io_lock);
		pthread_mutex_destroy(&tls->write_lock);
	}
	free(stream);
}

int sid_stream_tls_psk(int fd, const uint8_t psk[32], sid_stream_t **out)
{
	struct tls_psk_stream *tls = NULL;
	SSL_CTX *ctx = NULL;
	SSL *ssl = NULL;
	uint8_t *key_copy = NULL;
	int locks_init = 0;

	if (SID_SOCKET_INVALID(fd) || !psk || !out) {
		if (!SID_SOCKET_INVALID(fd)) {
			sid_close_socket(fd);
		}
		return -1;
	}
	*out = NULL;
	tls = (struct tls_psk_stream *)calloc(1, sizeof(struct tls_psk_stream));
	if (!tls) {
		sid_close_socket(fd);
		return -1;
	}
	tls->fd = fd;
	if (pthread_mutex_init(&tls->io_lock, NULL) != 0) {
		sid_close_socket(fd);
		free(tls);
		return -1;
	}
	if (pthread_mutex_init(&tls->write_lock, NULL) != 0) {
		pthread_mutex_destroy(&tls->io_lock);
		sid_close_socket(fd);
		free(tls);
		return -1;
	}
	locks_init = 1;
	ctx = SSL_CTX_new(TLS_client_method());
	if (!ctx) {
		goto fail;
	}
	tls->ctx = ctx;
	SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
	SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);
	SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
	if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1
	    || SSL_CTX_set_max_proto_version(ctx, TLS1_2_VERSION) != 1) {
		goto fail;
	}
	if (SSL_CTX_set_cipher_list(ctx,
	        "PSK-AES256-CBC-SHA384:PSK-AES128-CBC-SHA256:PSK-AES256-CBC-SHA:PSK-AES128-CBC-SHA") != 1) {
		goto fail;
	}
	SSL_CTX_set_security_level(ctx, 0);
	key_copy = (uint8_t *)malloc(32);
	if (!key_copy) {
		goto fail;
	}
	memcpy(key_copy, psk, 32);
	SSL_CTX_set_ex_data(ctx, 0, key_copy);
	SSL_CTX_set_psk_client_callback(ctx, psk_client_cb);

	ssl = SSL_new(ctx);
	if (!ssl) {
		goto fail;
	}
	tls->ssl = ssl;
	SSL_set_ex_data(ssl, 0, key_copy);
	SSL_set_fd(ssl, fd);
	if (SSL_connect(ssl) != 1) {
		sid_log_write(2, "TLS-PSK handshake failed: %s",
		              ERR_error_string(ERR_get_error(), NULL));
		goto fail;
	}
	SSL_set_ex_data(ssl, 0, NULL);
	SSL_CTX_set_ex_data(ctx, 0, NULL);
	if (set_fd_nonblocking(fd, 1) != 0) {
		goto fail;
	}
	tls->stream.read = tls_read;
	tls->stream.write = tls_write;
	tls->stream.shutdown = tls_shutdown;
	tls->stream.destroy = tls_destroy;
	tls->stream.context = tls;
	*out = &tls->stream;
	free(key_copy);
	return 0;
fail:
	if (ssl) {
		SSL_set_ex_data(ssl, 0, NULL);
		SSL_free(ssl);
	}
	if (ctx) {
		SSL_CTX_set_ex_data(ctx, 0, NULL);
		SSL_CTX_free(ctx);
	}
	sid_close_socket(fd);
	free(key_copy);
	if (locks_init) {
		pthread_mutex_destroy(&tls->io_lock);
		pthread_mutex_destroy(&tls->write_lock);
	}
	free(tls);
	return -1;
}
#else
int sid_stream_tls_psk(int fd, const uint8_t psk[32], sid_stream_t **out)
{
	(void)psk;
	(void)out;
	if (!SID_SOCKET_INVALID(fd)) {
		sid_close_socket(fd);
	}
	return -1;
}
#endif
