/*
 * sid_rsd.h
 * Remote Service Discovery session over a RemotePairing tunnel.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_RSD_H
#define SIMPLEIDEVICE_RSD_H

#include <stdint.h>

#include <simpleidevice/common.h>
#include "sid_stream.h"
#include "sid_tunnel.h"

typedef struct sid_rsd sid_rsd_t;

sid_error_t sid_rsd_connect(sid_tunnel_t *tunnel, sid_rsd_t **out);
void sid_rsd_free(sid_rsd_t *rsd);

const char *sid_rsd_udid(const sid_rsd_t *rsd);
const char *sid_rsd_product_type(const sid_rsd_t *rsd);
plist_t sid_rsd_peer_info(const sid_rsd_t *rsd);

int sid_rsd_service_port(const sid_rsd_t *rsd, const char *service_name, uint16_t *port);
int sid_rsd_service_uses_remote_xpc(const sid_rsd_t *rsd, const char *service_name);

sid_error_t sid_rsd_open_service_stream(sid_rsd_t *rsd,
                                        const char *service_name,
                                        sid_stream_t **out);
sid_error_t sid_rsd_open_port_stream(sid_rsd_t *rsd,
                                     uint16_t port,
                                     int checkin,
                                     sid_stream_t **out);

/* Remote lockdown RPCs over the RSD tunnel. */
sid_error_t sid_rsd_lockdown_get_value(sid_rsd_t *rsd,
                                       const char *domain,
                                       const char *key,
                                       plist_t *value_out);
sid_error_t sid_rsd_lockdown_set_value(sid_rsd_t *rsd,
                                       const char *domain,
                                       const char *key,
                                       plist_t value);
sid_error_t sid_rsd_lockdown_remove_value(sid_rsd_t *rsd,
                                          const char *domain,
                                          const char *key);

/* Internal idevice transport hook; used by sid_device.c. */
struct idevice_custom_ops;
const struct idevice_custom_ops *sid_rsd_custom_ops(void);

#endif /* SIMPLEIDEVICE_RSD_H */
