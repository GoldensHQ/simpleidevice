/*
 * sid_tunnel.h
 * Internal declarations for the RemotePairing tunnel.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_TUNNEL_INTERNAL_H
#define SIMPLEIDEVICE_TUNNEL_INTERNAL_H

#include <simpleidevice/tunnel.h>
#include "sid_tcpstack.h"

sid_tcp_adapter_t *sid_tunnel_adapter(sid_tunnel_t *tunnel);

#endif /* SIMPLEIDEVICE_TUNNEL_INTERNAL_H */
