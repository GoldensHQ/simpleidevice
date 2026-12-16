/*
 * sid_xpc.h
 * RemoteXPC (HTTP/2 + XPC) client and RSD handshake.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_XPC_H
#define SIMPLEIDEVICE_XPC_H

#include <stdint.h>

#include <simpleidevice/common.h>
#include "sid_stream.h"

/**
 * Performs HTTP/2 + XPC RemoteXPC handshake on @p stream, sends the device
 * handshake and receives the RSD peer info dictionary.
 *
 * @param stream        Connected TCP stream to the RSD port. Not owned.
 * @param peer_info_out Receives the peer info plist dictionary (caller frees).
 */
sid_error_t sid_xpc_rsd_handshake(sid_stream_t *stream, plist_t *peer_info_out);

#endif /* SIMPLEIDEVICE_XPC_H */
