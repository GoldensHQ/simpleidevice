/**
 * @file simpleidevice/zsign.h
 * @brief IPA signing via the vendored zsign engine.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * Signing identities (certificate, private key, provisioning profile) are
 * supplied by the caller; this module does not touch any keychain.
 */

#ifndef SIMPLEIDEVICE_ZSIGN_H
#define SIMPLEIDEVICE_ZSIGN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>

/**
 * Signing options.  All string fields are owned by the caller and must stay
 * valid for the duration of the call.  NULL means "not provided".
 */
typedef struct sid_zsign_options {
	const char *cert_file;        /* certificate (PEM or DER)            */
	const char *pkey_file;        /* private key or PKCS#12 bundle       */
	const char *prov_file;        /* mobile provisioning profile         */
	const char *password;         /* password for the private key / p12   */
	int adhoc;                    /* perform ad-hoc signing only         */
	const char *bundle_id;        /* override bundle identifier           */
	const char *bundle_version;   /* override bundle version              */
	const char *display_name;     /* override display name                */
	const char *entitlements_file;/* override entitlements file           */
	const char *temp_folder;      /* scratch space (NULL = system temp)  */
	int sha256_only;              /* 1 = SHA256 code directory (default) */
	int legacy_sha1;              /* 1 = also emit SHA1 for old iOS       */
} sid_zsign_options_t;

/**
 * Signs @p input_path (an .ipa archive or an extracted .app directory) and
 * writes the signed result to @p output_path.
 *
 * Keychain access is deliberately not performed: the caller supplies the
 * signing material through @p options.
 */
SIMPLEIDEVICE_API sid_error_t sid_zsign_sign(const char *input_path,
                                             const char *output_path,
                                             const sid_zsign_options_t *options);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_ZSIGN_H */
