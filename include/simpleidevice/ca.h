/**
 * @file simpleidevice/ca.h
 * @brief Configuration-authority helpers (supervision keybag/certificate).
 *
 * The RSA key and the self-signed certificate are generated inside the
 * library with OpenSSL, so consumers never need a Python crypto package.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_CA_H
#define SIMPLEIDEVICE_CA_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#include <simpleidevice/common.h>

/**
 * Creates a supervision keybag at @p path: a 2048-bit RSA private key and a
 * self-signed certificate, both PEM-encoded (private key first, certificate
 * second), matching pymobiledevice3's ``ca.create_keybag_file`` format.
 *
 * @param path               Destination file path.
 * @param organization_name  Common Name embedded in the certificate; may be
 *                           NULL or empty for a subject with no attributes.
 * @param certificate_out    Receives the certificate's DER encoding, malloc'd
 *                           (free with sid_free()).
 * @param certificate_len    Receives the DER length.
 */
SIMPLEIDEVICE_API sid_error_t sid_ca_create_keybag_file(const char *path,
                                                        const char *organization_name,
                                                        uint8_t **certificate_out,
                                                        size_t *certificate_len);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_CA_H */
