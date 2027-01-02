/*
 * sid_tcpstack.c
 * Minimal user-space IPv6/TCP client over a RemotePairing tunnel stream.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_tcpstack.h"
#include "sid_crypto.h"
#include "sid_internal.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

#define TCP_STATE_SYN_SENT 0
#define TCP_STATE_ESTABLISHED 1
#define TCP_STATE_CLOSED 2
#define TCP_STATE_ERROR 3

#define TCP_SEND_WINDOW 262144
#define TCP_MAX_UNACKED 256
#define TCP_MAX_REORDER 64
#define TCP_MAX_REORDER_BYTES (4 * 1024 * 1024)
#define TCP_MSS 1220
#define TCP_MAX_MSS_SEND 16324
#define TCP_TX_BATCH (16 * 1024)
#define TCP_INITIAL_RTO_MS 200
#define TCP_MAX_RETRIES 8
#define TCP_WRITER_IDLE_MS 50

typedef struct tcp_segment {
	uint32_t seq;
	size_t length;
	uint64_t sent_ms;
	int retries;
} tcp_segment_t;

typedef struct byte_ring {
	uint8_t *data;
	size_t cap;
	size_t head;
	size_t len;
} byte_ring_t;

struct sid_tcp_conn {
	sid_tcp_adapter_t *adapter;
	struct sid_tcp_conn *next;
	struct sid_tcp_conn *dead_next;
	uint16_t host_port;
	uint16_t peer_port;

	int state;
	int closing;
	int fin_sent;
	int ack_pending;
	uint64_t syn_sent_ms;
	int syn_retries;

	uint32_t iss;
	uint32_t snd_una;
	uint32_t snd_nxt;
	uint32_t rcv_nxt;
	uint32_t peer_window;
	uint16_t peer_mss;

	byte_ring_t read_ring;
	byte_ring_t write_ring;

	tcp_segment_t unacked[TCP_MAX_UNACKED];
	size_t unacked_count;
	size_t unacked_bytes;

	struct {
		uint32_t seq;
		uint8_t *data;
		size_t length;
	} reorder[TCP_MAX_REORDER];
	size_t reorder_count;
	size_t reorder_bytes;
};

struct sid_tcp_adapter {
	sid_stream_t *tunnel;
	uint8_t client_ip[16];
	uint8_t server_ip[16];

	pthread_mutex_t lock;
	pthread_cond_t cond;
	pthread_t reader_thread;
	pthread_t writer_thread;
	int threads_started;
	int closing;

	uint8_t *tx_buf;
	size_t tx_len;

	sid_tcp_conn_t *conns;
	sid_tcp_conn_t *dead_conns;
};

static uint64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)(ts.tv_nsec / 1000000);
}

static uint16_t read_be16(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t read_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
	       | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void write_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void write_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static uint32_t checksum_add(uint32_t sum, const uint8_t *data, size_t length)
{
	while (length >= 2) {
		sum += ((uint32_t)data[0] << 8) | data[1];
		data += 2;
		length -= 2;
	}
	if (length) {
		sum += (uint32_t)data[0] << 8;
	}
	return sum;
}

static uint16_t tcp_checksum(const uint8_t src[16],
                             const uint8_t dst[16],
                             const uint8_t *segment,
                             size_t length)
{
	uint32_t sum = 0;
	uint8_t pseudo[40];

	memcpy(pseudo, src, 16);
	memcpy(pseudo + 16, dst, 16);
	write_be32(pseudo + 32, (uint32_t)length);
	pseudo[36] = 0;
	pseudo[37] = 0;
	pseudo[38] = 0;
	pseudo[39] = 6;
	sum = checksum_add(sum, pseudo, 40);
	sum = checksum_add(sum, segment, length);
	while (sum >> 16) {
		sum = (sum & 0xffff) + (sum >> 16);
	}
	return (uint16_t)(~sum);
}

static int reserve_buffer(uint8_t **buffer, size_t *cap, size_t needed)
{
	uint8_t *grown;
	size_t new_cap;
	if (needed <= *cap) {
		return 0;
	}
	new_cap = *cap ? *cap : 4096;
	while (new_cap < needed) {
		new_cap *= 2;
	}
	grown = (uint8_t *)realloc(*buffer, new_cap);
	if (!grown) {
		return -1;
	}
	*buffer = grown;
	*cap = new_cap;
	return 0;
}

static void ring_free(byte_ring_t *ring)
{
	free(ring->data);
	ring->data = NULL;
	ring->cap = 0;
	ring->head = 0;
	ring->len = 0;
}

static int ring_reserve(byte_ring_t *ring, size_t extra)
{
	size_t needed;
	size_t new_cap;
	uint8_t *grown;

	if (extra == 0 || ring->len + extra <= ring->cap) {
		return 0;
	}
	needed = ring->len + extra;
	new_cap = ring->cap ? ring->cap : 4096;
	while (new_cap < needed) {
		new_cap *= 2;
	}
	grown = (uint8_t *)malloc(new_cap);
	if (!grown) {
		return -1;
	}
	if (ring->len) {
		size_t first = ring->cap - ring->head;
		if (first > ring->len) {
			first = ring->len;
		}
		memcpy(grown, ring->data + ring->head, first);
		if (ring->len > first) {
			memcpy(grown + first, ring->data, ring->len - first);
		}
	}
	free(ring->data);
	ring->data = grown;
	ring->cap = new_cap;
	ring->head = 0;
	return 0;
}

static int ring_append(byte_ring_t *ring, const uint8_t *src, size_t length)
{
	size_t pos;
	size_t first;

	if (length == 0) {
		return 0;
	}
	if (ring_reserve(ring, length) != 0) {
		return -1;
	}
	pos = ring->head + ring->len;
	if (pos >= ring->cap) {
		pos -= ring->cap;
	}
	first = ring->cap - pos;
	if (first > length) {
		first = length;
	}
	memcpy(ring->data + pos, src, first);
	if (length > first) {
		memcpy(ring->data, src + first, length - first);
	}
	ring->len += length;
	return 0;
}

static void ring_copy_out(const byte_ring_t *ring, size_t offset, uint8_t *dst, size_t length)
{
	size_t pos;
	size_t first;

	if (length == 0) {
		return;
	}
	pos = ring->head + offset;
	if (pos >= ring->cap) {
		pos -= ring->cap;
	}
	first = ring->cap - pos;
	if (first > length) {
		first = length;
	}
	memcpy(dst, ring->data + pos, first);
	if (length > first) {
		memcpy(dst + first, ring->data, length - first);
	}
}

static void ring_consume(byte_ring_t *ring, size_t length)
{
	if (length == 0) {
		return;
	}
	if (length > ring->len) {
		length = ring->len;
	}
	ring->head += length;
	if (ring->head >= ring->cap) {
		ring->head -= ring->cap;
	}
	ring->len -= length;
}

static int append_to_conn(sid_tcp_conn_t *conn, const uint8_t *data, size_t length)
{
	return ring_append(&conn->read_ring, data, length);
}

static int flush_tx_locked(sid_tcp_adapter_t *adapter)
{
	int rc;
	if (adapter->tx_len == 0) {
		return 0;
	}
	rc = sid_stream_write_all(adapter->tunnel, adapter->tx_buf, adapter->tx_len);
	adapter->tx_len = 0;
	return rc == 0 ? 0 : -1;
}

static int build_tcp_packet(const sid_tcp_adapter_t *adapter,
                            const uint8_t dst_ip[16],
                            uint16_t src_port,
                            uint16_t dst_port,
                            uint32_t seq,
                            uint32_t ack,
                            uint8_t flags,
                            uint16_t window,
                            const uint8_t *payload,
                            size_t payload_len,
                            uint8_t *packet,
                            size_t *packet_len_out)
{
	size_t header_len = (flags & TCP_SYN) ? 24 : 20;
	size_t total_len = 40 + header_len + payload_len;
	uint8_t *tcp;
	uint16_t csum;

	if (total_len > 65535) {
		return -1;
	}
	memset(packet, 0, 40 + header_len);
	/* IPv6 header. */
	packet[0] = 0x60;
	write_be16(packet + 4, (uint16_t)(header_len + payload_len));
	packet[6] = 6;
	packet[7] = 64;
	memcpy(packet + 8, adapter->client_ip, 16);
	memcpy(packet + 24, dst_ip, 16);

	tcp = packet + 40;
	write_be16(tcp, src_port);
	write_be16(tcp + 2, dst_port);
	write_be32(tcp + 4, seq);
	write_be32(tcp + 8, ack);
	tcp[12] = (uint8_t)((header_len / 4) << 4);
	tcp[13] = flags;
	write_be16(tcp + 14, window);
	if (flags & TCP_SYN) {
		tcp[20] = 2; /* MSS option */
		tcp[21] = 4;
		write_be16(tcp + 22, (uint16_t)(TCP_MSS > 1460 ? 1460 : TCP_MSS));
	}
	if (payload_len) {
		memcpy(tcp + header_len, payload, payload_len);
	}
	csum = tcp_checksum(adapter->client_ip, dst_ip, tcp, header_len + payload_len);
	write_be16(tcp + 16, csum);
	*packet_len_out = total_len;
	return 0;
}

static int append_tcp_segment(sid_tcp_adapter_t *adapter,
                              const uint8_t dst_ip[16],
                              uint16_t src_port,
                              uint16_t dst_port,
                              uint32_t seq,
                              uint32_t ack,
                              uint8_t flags,
                              uint16_t window,
                              const uint8_t *payload,
                              size_t payload_len)
{
	size_t total_len = 40 + ((flags & TCP_SYN) ? 24 : 20) + payload_len;
	size_t built = 0;

	if (total_len > 65535) {
		return -1;
	}
	if (adapter->tx_len + total_len > TCP_TX_BATCH) {
		if (flush_tx_locked(adapter) != 0) {
			return -1;
		}
	}
	if (build_tcp_packet(adapter, dst_ip, src_port, dst_port, seq, ack, flags, window,
	                     payload, payload_len, adapter->tx_buf + adapter->tx_len, &built) != 0) {
		return -1;
	}
	adapter->tx_len += built;
	return 0;
}

static uint16_t conn_window(sid_tcp_conn_t *conn)
{
	if (conn->read_ring.len >= 65535) {
		return 0;
	}
	return (uint16_t)(65535 - conn->read_ring.len);
}

static int conn_send_ack(sid_tcp_adapter_t *adapter, sid_tcp_conn_t *conn)
{
	return append_tcp_segment(adapter, adapter->server_ip, conn->host_port, conn->peer_port,
	                          conn->snd_nxt, conn->rcv_nxt, TCP_ACK, conn_window(conn),
	                          NULL, 0);
}

static int conn_send_syn(sid_tcp_adapter_t *adapter, sid_tcp_conn_t *conn)
{
	return append_tcp_segment(adapter, adapter->server_ip, conn->host_port, conn->peer_port,
	                          conn->iss, 0, TCP_SYN, conn_window(conn), NULL, 0);
}

static int conn_send_data_segment(sid_tcp_adapter_t *adapter,
                                  sid_tcp_conn_t *conn,
                                  uint32_t seq,
                                  const uint8_t *data,
                                  size_t length,
                                  uint8_t flags)
{
	return append_tcp_segment(adapter, adapter->server_ip, conn->host_port, conn->peer_port,
	                          seq, conn->rcv_nxt, (uint8_t)(flags | TCP_ACK), conn_window(conn),
	                          data, length);
}

static int queue_unacked(sid_tcp_conn_t *conn, uint32_t seq, size_t length)
{
	tcp_segment_t *segment;
	if (conn->unacked_count >= TCP_MAX_UNACKED) {
		return -1;
	}
	segment = &conn->unacked[conn->unacked_count];
	segment->seq = seq;
	segment->length = length;
	segment->sent_ms = now_ms();
	segment->retries = 0;
	conn->unacked_count++;
	conn->unacked_bytes += length;
	return 0;
}

static void conn_fail(sid_tcp_adapter_t *adapter, sid_tcp_conn_t *conn)
{
	conn->state = TCP_STATE_ERROR;
	conn->closing = 1;
	pthread_cond_broadcast(&adapter->cond);
}

static void process_ack(sid_tcp_adapter_t *adapter, sid_tcp_conn_t *conn, uint32_t ack)
{
	int32_t diff = (int32_t)(ack - conn->snd_una);
	uint32_t old_snd_una = conn->snd_una;
	size_t i;
	size_t keep = 0;

	if (diff <= 0) {
		return;
	}
	if ((int32_t)(ack - conn->snd_nxt) > 0) {
		return;
	}
	conn->snd_una = ack;
	if (conn->state == TCP_STATE_SYN_SENT) {
		return;
	}
	for (i = 0; i < conn->unacked_count; i++) {
		tcp_segment_t segment = conn->unacked[i];
		int32_t end_diff = (int32_t)(ack - (segment.seq + (uint32_t)segment.length));
		if (end_diff >= 0) {
			conn->unacked_bytes -= segment.length;
			continue;
		}
		if ((int32_t)(ack - segment.seq) > 0) {
			size_t acked = (size_t)(ack - segment.seq);
			if (acked < segment.length) {
				segment.length -= acked;
				segment.seq = ack;
				conn->unacked_bytes -= acked;
				segment.sent_ms = now_ms();
				segment.retries = 0;
			}
		}
		conn->unacked[keep++] = segment;
	}
	conn->unacked_count = keep;
	if (conn->write_ring.len > 0) {
		size_t data_acked = (size_t)(ack - old_snd_una);
		if (data_acked > conn->write_ring.len) {
			data_acked = conn->write_ring.len;
		}
		ring_consume(&conn->write_ring, data_acked);
	}
	if (conn->fin_sent && conn->unacked_count == 0) {
		conn->state = TCP_STATE_CLOSED;
		pthread_cond_broadcast(&adapter->cond);
	}
}

static void store_reorder(sid_tcp_conn_t *conn, uint32_t seq, const uint8_t *data, size_t length)
{
	size_t i;
	uint8_t *copy;

	if (length == 0 || conn->reorder_count >= TCP_MAX_REORDER
	    || conn->reorder_bytes + length > TCP_MAX_REORDER_BYTES) {
		return;
	}
	for (i = 0; i < conn->reorder_count; i++) {
		if (conn->reorder[i].seq == seq) {
			return;
		}
	}
	copy = (uint8_t *)malloc(length);
	if (!copy) {
		return;
	}
	memcpy(copy, data, length);
	conn->reorder[conn->reorder_count].seq = seq;
	conn->reorder[conn->reorder_count].data = copy;
	conn->reorder[conn->reorder_count].length = length;
	conn->reorder_count++;
	conn->reorder_bytes += length;
}

static void drain_reorder(sid_tcp_conn_t *conn)
{
	int progressed = 1;

	while (progressed) {
		size_t i;
		progressed = 0;
		for (i = 0; i < conn->reorder_count; i++) {
			uint32_t seq = conn->reorder[i].seq;
			uint8_t *data = conn->reorder[i].data;
			size_t length = conn->reorder[i].length;
			int32_t diff = (int32_t)(conn->rcv_nxt - seq);

			if (diff == 0) {
				if (append_to_conn(conn, data, length) != 0) {
					conn->state = TCP_STATE_ERROR;
				}
				conn->rcv_nxt += (uint32_t)length;
				conn->reorder_bytes -= length;
				free(data);
				memmove(&conn->reorder[i], &conn->reorder[i + 1],
				        (conn->reorder_count - i - 1) * sizeof(conn->reorder[0]));
				conn->reorder_count--;
				progressed = 1;
				break;
			}
			if (diff > 0 && (size_t)diff < length) {
				size_t skip = (size_t)diff;
				size_t remaining = length - skip;
				if (append_to_conn(conn, data + skip, remaining) != 0) {
					conn->state = TCP_STATE_ERROR;
				}
				conn->rcv_nxt += (uint32_t)remaining;
				conn->reorder_bytes -= length;
				free(data);
				memmove(&conn->reorder[i], &conn->reorder[i + 1],
				        (conn->reorder_count - i - 1) * sizeof(conn->reorder[0]));
				conn->reorder_count--;
				progressed = 1;
				break;
			}
		}
	}
}

static void process_tcp_packet(sid_tcp_adapter_t *adapter, const uint8_t *packet, size_t length)
{
	const uint8_t *tcp;
	size_t tcp_length;
	size_t header_len;
	uint16_t src_port;
	uint16_t dst_port;
	uint32_t seq;
	uint32_t ack;
	uint8_t flags;
	uint16_t window;
	const uint8_t *payload;
	size_t payload_len;
	sid_tcp_conn_t *conn = NULL;
	sid_tcp_conn_t *iter;

	if (length < 40 + 20) {
		return;
	}
	if ((packet[0] >> 4) != 6 || packet[6] != 6) {
		return;
	}
	if (memcmp(packet + 8, adapter->server_ip, 16) != 0) {
		return;
	}
	if (memcmp(packet + 24, adapter->client_ip, 16) != 0) {
		return;
	}
	tcp = packet + 40;
	tcp_length = length - 40;
	header_len = (size_t)(tcp[12] >> 4) * 4;
	if (header_len < 20 || header_len > tcp_length) {
		return;
	}
	src_port = read_be16(tcp);
	dst_port = read_be16(tcp + 2);
	seq = read_be32(tcp + 4);
	ack = read_be32(tcp + 8);
	flags = tcp[13];
	window = read_be16(tcp + 14);
	payload = tcp + header_len;
	payload_len = tcp_length - header_len;

	for (iter = adapter->conns; iter; iter = iter->next) {
		if (iter->host_port == dst_port && iter->peer_port == src_port) {
			conn = iter;
			break;
		}
	}
	if (!conn) {
		return;
	}
	if (flags & TCP_RST) {
		conn_fail(adapter, conn);
		return;
	}
	conn->peer_window = window;
	if (conn->state == TCP_STATE_SYN_SENT) {
		if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)
		    && ack == conn->iss + 1) {
			uint16_t peer_mss = TCP_MSS;
			size_t opt_len = header_len - 20;
			const uint8_t *opt = tcp + 20;
			while (opt_len > 0) {
				if (opt[0] == 0) {
					break;
				}
				if (opt[0] == 1) {
					opt++;
					opt_len--;
					continue;
				}
				if (opt_len < 2 || opt[1] < 2 || opt[1] > opt_len) {
					break;
				}
				if (opt[0] == 2 && opt[1] == 4) {
					uint16_t value = read_be16(opt + 2);
					if (value >= 536) {
						peer_mss = value;
					}
					break;
				}
				opt += opt[1];
				opt_len -= opt[1];
			}
			if (peer_mss > TCP_MAX_MSS_SEND) {
				peer_mss = TCP_MAX_MSS_SEND;
			}
			conn->rcv_nxt = seq + 1;
			conn->snd_una = ack;
			conn->snd_nxt = ack;
			conn->state = TCP_STATE_ESTABLISHED;
			conn->peer_mss = peer_mss;
			conn->ack_pending = 1;
			pthread_cond_broadcast(&adapter->cond);
		}
		return;
	}
	if (conn->state != TCP_STATE_ESTABLISHED && conn->state != TCP_STATE_CLOSED) {
		return;
	}
	process_ack(adapter, conn, ack);
	if (payload_len > 0 || (flags & TCP_FIN)) {
		if (seq == conn->rcv_nxt) {
			if (payload_len > 0) {
				if (append_to_conn(conn, payload, payload_len) != 0) {
					conn_fail(adapter, conn);
					return;
				}
				conn->rcv_nxt += (uint32_t)payload_len;
			}
			if (flags & TCP_FIN) {
				conn->rcv_nxt += 1;
				if (conn->state == TCP_STATE_ESTABLISHED) {
					conn->state = TCP_STATE_CLOSED;
				}
			}
			drain_reorder(conn);
			conn->ack_pending = 1;
			pthread_cond_broadcast(&adapter->cond);
		} else if ((int32_t)(seq - conn->rcv_nxt) > 0) {
			store_reorder(conn, seq, payload, payload_len);
			conn->ack_pending = 1;
			pthread_cond_broadcast(&adapter->cond);
		} else {
			size_t skip = (size_t)(int32_t)(conn->rcv_nxt - seq);
			if (skip < payload_len) {
				if (append_to_conn(conn, payload + skip, payload_len - skip) != 0) {
					conn_fail(adapter, conn);
					return;
				}
				conn->rcv_nxt += (uint32_t)(payload_len - skip);
			}
			if ((flags & TCP_FIN) && seq + payload_len == conn->rcv_nxt) {
				conn->rcv_nxt += 1;
			}
			drain_reorder(conn);
			conn->ack_pending = 1;
			pthread_cond_broadcast(&adapter->cond);
		}
	}
}

static void *reader_main(void *arg)
{
	sid_tcp_adapter_t *adapter = (sid_tcp_adapter_t *)arg;
	uint8_t header[40];
	uint8_t *payload = NULL;
	size_t payload_cap = 0;

	for (;;) {
		uint16_t payload_len;
		if (sid_stream_read_exact(adapter->tunnel, header, 40) != 0) {
			break;
		}
		if ((header[0] >> 4) != 6) {
			break;
		}
		payload_len = read_be16(header + 4);
		if (reserve_buffer(&payload, &payload_cap, 40 + payload_len) != 0) {
			break;
		}
		memcpy(payload, header, 40);
		if (payload_len > 0 && sid_stream_read_exact(adapter->tunnel, payload + 40, payload_len) != 0) {
			break;
		}
		pthread_mutex_lock(&adapter->lock);
		if (!adapter->closing) {
			process_tcp_packet(adapter, payload, 40 + payload_len);
		}
		pthread_mutex_unlock(&adapter->lock);
	}
	free(payload);
	pthread_mutex_lock(&adapter->lock);
	adapter->closing = 1;
	for (sid_tcp_conn_t *conn = adapter->conns; conn; conn = conn->next) {
		if (conn->state != TCP_STATE_CLOSED) {
			conn->state = TCP_STATE_ERROR;
		}
	}
	pthread_cond_broadcast(&adapter->cond);
	pthread_mutex_unlock(&adapter->lock);
	return NULL;
}

static void free_conn_contents(sid_tcp_conn_t *conn)
{
	size_t i;
	for (i = 0; i < conn->reorder_count; i++) {
		free(conn->reorder[i].data);
		conn->reorder[i].data = NULL;
	}
	conn->reorder_count = 0;
	conn->reorder_bytes = 0;
	conn->unacked_count = 0;
	conn->unacked_bytes = 0;
	ring_free(&conn->read_ring);
	ring_free(&conn->write_ring);
}

static void remove_active_conn_locked(sid_tcp_adapter_t *adapter, sid_tcp_conn_t *conn)
{
	sid_tcp_conn_t **link = &adapter->conns;
	while (*link) {
		if (*link == conn) {
			*link = conn->next;
			conn->next = NULL;
			return;
		}
		link = &(*link)->next;
	}
}

static void reap_conns_locked(sid_tcp_adapter_t *adapter)
{
	sid_tcp_conn_t **link = &adapter->conns;

	while (*link) {
		sid_tcp_conn_t *conn = *link;
		if (conn->state == TCP_STATE_ERROR || conn->state == TCP_STATE_CLOSED) {
			if (conn->write_ring.len > 0) {
				ring_free(&conn->write_ring);
			}
			conn->unacked_count = 0;
			conn->unacked_bytes = 0;
			if (conn->read_ring.len == 0) {
				*link = conn->next;
				conn->next = NULL;
				free_conn_contents(conn);
				conn->dead_next = adapter->dead_conns;
				adapter->dead_conns = conn;
				continue;
			}
		}
		link = &conn->next;
	}
}

static int flush_or_fail(sid_tcp_adapter_t *adapter)
{
	sid_tcp_conn_t *conn;
	if (flush_tx_locked(adapter) == 0) {
		return 0;
	}
	for (conn = adapter->conns; conn; conn = conn->next) {
		if (conn->state != TCP_STATE_CLOSED) {
			conn->state = TCP_STATE_ERROR;
		}
		conn->closing = 1;
	}
	pthread_cond_broadcast(&adapter->cond);
	return -1;
}

static void writer_tick(sid_tcp_adapter_t *adapter)
{
	sid_tcp_conn_t *conn;
	uint64_t now = now_ms();
	uint8_t segment_data[TCP_MAX_MSS_SEND];

	for (conn = adapter->conns; conn; conn = conn->next) {
		size_t i;
		uint16_t mss;
		if (conn->state == TCP_STATE_SYN_SENT) {
			if (conn->syn_retries > 0 && now - conn->syn_sent_ms >= 500) {
				if (conn->syn_retries > TCP_MAX_RETRIES) {
					conn_fail(adapter, conn);
					continue;
				}
				conn->syn_retries++;
				conn->syn_sent_ms = now;
				if (conn_send_syn(adapter, conn) != 0) {
					conn_fail(adapter, conn);
				}
			}
			continue;
		}
		if (conn->state == TCP_STATE_ERROR) {
			continue;
		}
		if (conn->ack_pending && conn->state != TCP_STATE_SYN_SENT) {
			conn->ack_pending = 0;
			if (conn_send_ack(adapter, conn) != 0) {
				conn_fail(adapter, conn);
				continue;
			}
		}
		if (conn->state != TCP_STATE_ESTABLISHED) {
			continue;
		}
		mss = conn->peer_mss ? conn->peer_mss : TCP_MSS;
		if (mss < 536) {
			mss = 536;
		}
		if (mss > TCP_MAX_MSS_SEND) {
			mss = TCP_MAX_MSS_SEND;
		}
		/* Retransmissions. */
		for (i = 0; i < conn->unacked_count; i++) {
			tcp_segment_t *segment = &conn->unacked[i];
			uint64_t rto = (uint64_t)TCP_INITIAL_RTO_MS << (segment->retries > 6 ? 6 : segment->retries);
			if (now - segment->sent_ms >= rto) {
				if (segment->retries >= TCP_MAX_RETRIES) {
					conn_fail(adapter, conn);
					break;
				}
				segment->retries++;
				segment->sent_ms = now;
				if (segment->length == 0) {
					if (conn_send_data_segment(adapter, conn, segment->seq, NULL, 0, TCP_FIN) != 0) {
						conn_fail(adapter, conn);
						break;
					}
				} else {
					uint32_t offset = segment->seq - conn->snd_una;
					if ((size_t)offset + segment->length > conn->write_ring.len) {
						conn_fail(adapter, conn);
						break;
					}
					ring_copy_out(&conn->write_ring, offset, segment_data, segment->length);
					if (conn_send_data_segment(adapter, conn, segment->seq,
					                           segment_data, segment->length, TCP_PSH) != 0) {
						conn_fail(adapter, conn);
						break;
					}
				}
			}
		}
		if (conn->state != TCP_STATE_ESTABLISHED) {
			continue;
		}
		/* New data. */
		while (conn->unacked_count < TCP_MAX_UNACKED) {
			uint32_t in_flight = conn->snd_nxt - conn->snd_una;
			size_t unsent;
			int32_t window_left;
			uint32_t allowed;
			size_t chunk;
			if (conn->write_ring.len <= (size_t)in_flight) {
				break;
			}
			unsent = conn->write_ring.len - (size_t)in_flight;
			window_left = (int32_t)conn->peer_window - (int32_t)in_flight;
			if (window_left <= 0) {
				break;
			}
			allowed = (uint32_t)window_left;
			if (allowed > TCP_SEND_WINDOW - (uint32_t)conn->unacked_bytes) {
				allowed = TCP_SEND_WINDOW - (uint32_t)conn->unacked_bytes;
			}
			if (allowed == 0) {
				break;
			}
			chunk = unsent < (size_t)mss ? unsent : (size_t)mss;
			if (chunk > allowed) {
				chunk = allowed;
			}
			ring_copy_out(&conn->write_ring, in_flight, segment_data, chunk);
			if (queue_unacked(conn, conn->snd_nxt, chunk) != 0) {
				break;
			}
			if (conn_send_data_segment(adapter, conn, conn->snd_nxt, segment_data,
			                           chunk, TCP_PSH) != 0) {
				conn_fail(adapter, conn);
				break;
			}
			conn->snd_nxt += (uint32_t)chunk;
		}
		if (conn->closing && !conn->fin_sent && conn->write_ring.len == 0) {
			uint32_t fin_seq = conn->snd_nxt;
			if (conn->unacked_count < TCP_MAX_UNACKED
			    && queue_unacked(conn, fin_seq, 0) == 0) {
				if (conn_send_data_segment(adapter, conn, fin_seq, NULL, 0, TCP_FIN) != 0) {
					conn_fail(adapter, conn);
					continue;
				}
				conn->snd_nxt += 1;
				conn->fin_sent = 1;
				if (conn->state != TCP_STATE_CLOSED) {
					conn->state = TCP_STATE_CLOSED;
				}
				pthread_cond_broadcast(&adapter->cond);
			}
		}
	}
	if (flush_or_fail(adapter) != 0) {
		pthread_cond_broadcast(&adapter->cond);
	}
	reap_conns_locked(adapter);
}

static void *writer_main(void *arg)
{
	sid_tcp_adapter_t *adapter = (sid_tcp_adapter_t *)arg;

	pthread_mutex_lock(&adapter->lock);
	while (!adapter->closing) {
		struct timespec ts;
		clock_gettime(CLOCK_REALTIME, &ts);
		ts.tv_nsec += TCP_WRITER_IDLE_MS * 1000 * 1000;
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec++;
			ts.tv_nsec -= 1000000000L;
		}
		writer_tick(adapter);
		pthread_cond_timedwait(&adapter->cond, &adapter->lock, &ts);
	}
	pthread_mutex_unlock(&adapter->lock);
	return NULL;
}

sid_error_t sid_tcp_adapter_new(sid_stream_t *tunnel,
                                const uint8_t client_ipv6[16],
                                const uint8_t server_ipv6[16],
                                sid_tcp_adapter_t **out)
{
	sid_tcp_adapter_t *adapter;

	if (!tunnel || !client_ipv6 || !server_ipv6 || !out) {
		return sid_fail(SID_E_INVALID_ARG, "invalid TCP adapter argument");
	}
	*out = NULL;
	adapter = (sid_tcp_adapter_t *)calloc(1, sizeof(struct sid_tcp_adapter));
	if (!adapter) {
		return sid_fail(SID_E_NO_MEMORY, "TCP adapter allocation failed");
	}
	adapter->tx_buf = (uint8_t *)malloc(TCP_TX_BATCH);
	if (!adapter->tx_buf) {
		free(adapter);
		return sid_fail(SID_E_NO_MEMORY, "TCP adapter buffer allocation failed");
	}
	adapter->tunnel = tunnel;
	memcpy(adapter->client_ip, client_ipv6, 16);
	memcpy(adapter->server_ip, server_ipv6, 16);
	pthread_mutex_init(&adapter->lock, NULL);
	pthread_cond_init(&adapter->cond, NULL);
	if (pthread_create(&adapter->reader_thread, NULL, reader_main, adapter) != 0) {
		pthread_mutex_destroy(&adapter->lock);
		pthread_cond_destroy(&adapter->cond);
		free(adapter->tx_buf);
		free(adapter);
		return sid_fail(SID_E_UNKNOWN, "could not start TCP reader thread");
	}
	if (pthread_create(&adapter->writer_thread, NULL, writer_main, adapter) != 0) {
		adapter->closing = 1;
		if (adapter->tunnel && adapter->tunnel->shutdown) {
			adapter->tunnel->shutdown(adapter->tunnel);
		}
		pthread_join(adapter->reader_thread, NULL);
		if (adapter->tunnel) {
			sid_stream_close(adapter->tunnel);
		}
		pthread_mutex_destroy(&adapter->lock);
		pthread_cond_destroy(&adapter->cond);
		free(adapter->tx_buf);
		free(adapter);
		return sid_fail(SID_E_UNKNOWN, "could not start TCP writer thread");
	}
	adapter->threads_started = 1;
	*out = adapter;
	return SID_E_SUCCESS;
}

void sid_tcp_adapter_free(sid_tcp_adapter_t *adapter)
{
	sid_tcp_conn_t *conn;
	sid_tcp_conn_t *next;

	if (!adapter) {
		return;
	}
	if (adapter->threads_started) {
		pthread_mutex_lock(&adapter->lock);
		adapter->closing = 1;
		pthread_cond_broadcast(&adapter->cond);
		pthread_mutex_unlock(&adapter->lock);
		if (adapter->tunnel && adapter->tunnel->shutdown) {
			adapter->tunnel->shutdown(adapter->tunnel);
		}
		pthread_join(adapter->reader_thread, NULL);
		pthread_join(adapter->writer_thread, NULL);
	}
	if (adapter->tunnel) {
		sid_stream_close(adapter->tunnel);
	}
	for (conn = adapter->conns; conn; conn = next) {
		next = conn->next;
		free_conn_contents(conn);
		free(conn);
	}
	for (conn = adapter->dead_conns; conn; conn = next) {
		next = conn->dead_next;
		free(conn);
	}
	free(adapter->tx_buf);
	pthread_mutex_destroy(&adapter->lock);
	pthread_cond_destroy(&adapter->cond);
	free(adapter);
}

sid_error_t sid_tcp_connect(sid_tcp_adapter_t *adapter,
                            uint16_t port,
                            int timeout_ms,
                            sid_tcp_conn_t **out)
{
	sid_tcp_conn_t *conn;
	uint16_t host_port;
	uint64_t deadline;

	if (!adapter || !out || port == 0) {
		return sid_fail(SID_E_INVALID_ARG, "invalid TCP connect argument");
	}
	*out = NULL;
	conn = (sid_tcp_conn_t *)calloc(1, sizeof(struct sid_tcp_conn));
	if (!conn) {
		return sid_fail(SID_E_NO_MEMORY, "TCP connection allocation failed");
	}
	conn->adapter = adapter;
	conn->peer_port = port;
	if (sid_crypto_random(&host_port, sizeof(host_port)) != 0) {
		host_port = (uint16_t)(30000 + (now_ms() % 20000));
	}
	if (host_port < 1024) {
		host_port = (uint16_t)(host_port + 20000);
	}
	conn->host_port = host_port;
	if (sid_crypto_random(&conn->iss, sizeof(conn->iss)) != 0) {
		conn->iss = (uint32_t)now_ms();
	}
	conn->rcv_nxt = 0;
	conn->state = TCP_STATE_SYN_SENT;
	conn->peer_window = 65535;
	conn->peer_mss = TCP_MSS;
	conn->syn_sent_ms = now_ms();
	conn->syn_retries = 1;

	pthread_mutex_lock(&adapter->lock);
	conn->next = adapter->conns;
	adapter->conns = conn;
	if (conn_send_syn(adapter, conn) != 0 || flush_tx_locked(adapter) != 0) {
		remove_active_conn_locked(adapter, conn);
		free_conn_contents(conn);
		free(conn);
		pthread_cond_broadcast(&adapter->cond);
		pthread_mutex_unlock(&adapter->lock);
		return sid_fail(SID_E_IO, "could not send TCP SYN");
	}
	deadline = now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 10000);
	while (conn->state == TCP_STATE_SYN_SENT) {
		struct timespec ts;
		uint64_t remaining = deadline > now_ms() ? deadline - now_ms() : 0;
		if (remaining == 0) {
			conn->state = TCP_STATE_ERROR;
			break;
		}
		clock_gettime(CLOCK_REALTIME, &ts);
		ts.tv_sec += (time_t)(remaining / 1000);
		ts.tv_nsec += (long)((remaining % 1000) * 1000000);
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec++;
			ts.tv_nsec -= 1000000000L;
		}
		pthread_cond_timedwait(&adapter->cond, &adapter->lock, &ts);
	}
	if (conn->state != TCP_STATE_ESTABLISHED) {
		remove_active_conn_locked(adapter, conn);
		free_conn_contents(conn);
		free(conn);
		pthread_cond_broadcast(&adapter->cond);
		pthread_mutex_unlock(&adapter->lock);
		return sid_fail(SID_E_TIMEOUT, "TCP connection to port %u failed", (unsigned)port);
	}
	pthread_mutex_unlock(&adapter->lock);
	*out = conn;
	return SID_E_SUCCESS;
}

ssize_t sid_tcp_write(sid_tcp_conn_t *conn, const void *buffer, size_t length)
{
	sid_tcp_adapter_t *adapter;
	const uint8_t *data = (const uint8_t *)buffer;
	size_t done = 0;

	if (!conn || (!buffer && length)) {
		return -1;
	}
	adapter = conn->adapter;
	pthread_mutex_lock(&adapter->lock);
	while (done < length) {
		size_t pending;
		if (conn->state == TCP_STATE_ERROR || conn->state == TCP_STATE_CLOSED) {
			pthread_mutex_unlock(&adapter->lock);
			return -1;
		}
		pending = conn->write_ring.len;
		if (pending < TCP_SEND_WINDOW) {
			size_t chunk = length - done;
			if (pending + chunk > TCP_SEND_WINDOW) {
				chunk = TCP_SEND_WINDOW - pending;
			}
			if (ring_append(&conn->write_ring, data + done, chunk) != 0) {
				pthread_mutex_unlock(&adapter->lock);
				return -1;
			}
			done += chunk;
			pthread_cond_broadcast(&adapter->cond);
			continue;
		}
		{
			struct timespec ts;
			clock_gettime(CLOCK_REALTIME, &ts);
			ts.tv_nsec += 20 * 1000 * 1000;
			if (ts.tv_nsec >= 1000000000L) {
				ts.tv_sec++;
				ts.tv_nsec -= 1000000000L;
			}
			pthread_cond_timedwait(&adapter->cond, &adapter->lock, &ts);
		}
	}
	pthread_mutex_unlock(&adapter->lock);
	return (ssize_t)done;
}

ssize_t sid_tcp_read(sid_tcp_conn_t *conn, void *buffer, size_t length)
{
	sid_tcp_adapter_t *adapter;
	uint8_t *out = (uint8_t *)buffer;

	if (!conn || (!buffer && length)) {
		return -1;
	}
	if (length == 0) {
		return 0;
	}
	adapter = conn->adapter;
	pthread_mutex_lock(&adapter->lock);
	while (conn->read_ring.len == 0) {
		if (conn->state == TCP_STATE_ERROR || conn->state == TCP_STATE_CLOSED) {
			pthread_mutex_unlock(&adapter->lock);
			return conn->state == TCP_STATE_ERROR ? -1 : 0;
		}
		pthread_cond_wait(&adapter->cond, &adapter->lock);
	}
	{
		size_t take = conn->read_ring.len < length ? conn->read_ring.len : length;
		ring_copy_out(&conn->read_ring, 0, out, take);
		ring_consume(&conn->read_ring, take);
		pthread_cond_broadcast(&adapter->cond);
		pthread_mutex_unlock(&adapter->lock);
		return (ssize_t)take;
	}
}

void sid_tcp_close(sid_tcp_conn_t *conn)
{
	sid_tcp_adapter_t *adapter;
	if (!conn || !conn->adapter) {
		return;
	}
	adapter = conn->adapter;
	pthread_mutex_lock(&adapter->lock);
	conn->closing = 1;
	pthread_cond_broadcast(&adapter->cond);
	pthread_mutex_unlock(&adapter->lock);
}

struct tcp_conn_stream {
	sid_stream_t stream;
	sid_tcp_conn_t *conn;
};

static int tcp_conn_stream_read(sid_stream_t *stream, void *buffer, size_t length)
{
	struct tcp_conn_stream *context = (struct tcp_conn_stream *)stream->context;
	return (int)sid_tcp_read(context->conn, buffer, length);
}

static int tcp_conn_stream_write(sid_stream_t *stream, const void *buffer, size_t length)
{
	struct tcp_conn_stream *context = (struct tcp_conn_stream *)stream->context;
	return sid_tcp_write(context->conn, buffer, length) == (ssize_t)length ? 0 : -1;
}

static void tcp_conn_stream_shutdown(sid_stream_t *stream)
{
	struct tcp_conn_stream *context = (struct tcp_conn_stream *)stream->context;
	sid_tcp_close(context->conn);
}

static void tcp_conn_stream_destroy(sid_stream_t *stream)
{
	struct tcp_conn_stream *context = (struct tcp_conn_stream *)stream->context;
	if (context) {
		sid_tcp_close(context->conn);
	}
	free(stream);
}

sid_error_t sid_tcp_stream_new(sid_tcp_adapter_t *adapter,
                               uint16_t port,
                               int timeout_ms,
                               sid_stream_t **out)
{
	sid_tcp_conn_t *conn = NULL;
	sid_error_t result;
	struct tcp_conn_stream *context;

	if (!adapter || !out) {
		return sid_fail(SID_E_INVALID_ARG, "invalid TCP stream argument");
	}
	*out = NULL;
	result = sid_tcp_connect(adapter, port, timeout_ms, &conn);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	context = (struct tcp_conn_stream *)calloc(1, sizeof(struct tcp_conn_stream));
	if (!context) {
		return sid_fail(SID_E_NO_MEMORY, "TCP stream allocation failed");
	}
	context->conn = conn;
	context->stream.read = tcp_conn_stream_read;
	context->stream.write = tcp_conn_stream_write;
	context->stream.shutdown = tcp_conn_stream_shutdown;
	context->stream.destroy = tcp_conn_stream_destroy;
	context->stream.context = context;
	*out = &context->stream;
	return SID_E_SUCCESS;
}
