/**
 * @file simpleidevice/tunnel.h
 * @brief RemotePairing (RPPairing) tunnel and Remote Service Discovery.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_TUNNEL_H
#define SIMPLEIDEVICE_TUNNEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/pairing.h>

/** An established RemotePairing tunnel to a device's RSD network. */
typedef struct sid_tunnel sid_tunnel_t;

/**
 * Connects to the device's RPPairing service, performs pair-verify with the
 * RemotePairing pairing file, creates a TCP listener, negotiates the TLS-PSK
 * CDTunnel and returns a tunnel ready for RSD.
 *
 * @param host       device address (e.g. "192.168.1.20" or "fd00::1")
 * @param port       RPPairing service port (usually 49152)
 * @param pairing    RemotePairing pairing file
 * @param timeout_ms connect timeout in milliseconds (0 = 10000)
 */
SIMPLEIDEVICE_API sid_error_t sid_tunnel_create_rppairing(const char *host,
                                                          uint16_t port,
                                                          const sid_rp_pairing_t *pairing,
                                                          int timeout_ms,
                                                          sid_tunnel_t **out);

/**
 * Creates a tunnel over USB using the device's CoreDeviceProxy lockdown service
 * (iOS 17.4+).
 *
 * No pairing file is needed: the service is reached through the existing
 * lockdown session and speaks the CDTunnel protocol directly, so it also works
 * without root and without a kernel TUN device.
 */
struct sid_device;
SIMPLEIDEVICE_API sid_error_t sid_tunnel_create_core_device(struct sid_device *device,
                                                            sid_tunnel_t **out);

/** RSD port reported by the device's CDTunnel handshake. */
SIMPLEIDEVICE_API uint16_t sid_tunnel_rsd_port(const sid_tunnel_t *tunnel);

/** Closes the tunnel and releases all resources. NULL is ignored. */
SIMPLEIDEVICE_API void sid_tunnel_free(sid_tunnel_t *tunnel);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_TUNNEL_H */
