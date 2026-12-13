/**
 * @file simpleidevice/keyring.h
 * @brief Optional system keyring storage for secrets (e.g. Apple ID passwords).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * This API is always present in the ABI.  Whether it actually works depends on
 * the build: the library uses libsecret on Linux/BSD, the Keychain on macOS and
 * the Credential Manager on Windows.  Call sid_keyring_available() (or check
 * sid_keyring_backend()) before relying on it.  Without a backend every setter
 * returns SID_E_NOT_SUPPORTED and sid_keyring_get() returns SID_E_NOT_FOUND.
 *
 * Secrets are addressed by a (service, account) pair.  A conventional service
 * for this library is "simpleidevice.appleid" and the account is the Apple ID.
 */

#ifndef SIMPLEIDEVICE_KEYRING_H
#define SIMPLEIDEVICE_KEYRING_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>

/** Non-zero when this build has a usable system keyring backend. */
SIMPLEIDEVICE_API int sid_keyring_available(void);

/** Backend name ("libsecret", "keychain", "wincred") or NULL when unavailable.
 *  The returned string is static and must not be freed. */
SIMPLEIDEVICE_API const char *sid_keyring_backend(void);

/** Stores @p secret under (service, account), replacing an existing item. */
SIMPLEIDEVICE_API sid_error_t sid_keyring_set(const char *service,
                                              const char *account,
                                              const char *secret);

/** Retrieves a secret.  Free the result with sid_keyring_free_string(). */
SIMPLEIDEVICE_API sid_error_t sid_keyring_get(const char *service,
                                              const char *account,
                                              char **secret);

/** Removes a secret; SID_E_NOT_FOUND when the item does not exist. */
SIMPLEIDEVICE_API sid_error_t sid_keyring_delete(const char *service,
                                                 const char *account);

/** Frees a string returned by sid_keyring_get(). */
SIMPLEIDEVICE_API void sid_keyring_free_string(char *value);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_KEYRING_H */
