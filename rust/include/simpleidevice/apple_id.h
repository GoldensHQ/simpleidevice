/**
 * @file simpleidevice/apple_id.h
 * @brief Apple ID sign-in and remote anisette for free-app sideloading.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * Free Apple-ID signing (the flow used by sideloaders) starts with a
 * GrandSlam sign-in.  Apple requires "anisette" machine headers for that
 * request; this module obtains them from a remote Anisette V3 server.  The
 * server list is the one published by SideStore at
 * https://github.com/SideStore/anisette-servers and is fetched at runtime,
 * with automatic failover to the next server on failure.
 *
 * No credential is ever written to disk: the password is passed straight to
 * Apple, and only the anisette provisioning state is cached locally.
 */

#ifndef SIMPLEIDEVICE_APPLE_ID_H
#define SIMPLEIDEVICE_APPLE_ID_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

#include <plist/plist.h>

#include <simpleidevice/common.h>

/** One entry of the SideStore anisette server list. */
typedef struct sid_anisette_server {
	char *name;    /**< Human readable name; free with sid_anisette_servers_free(). */
	char *address; /**< Base URL, e.g. https://ani.sidestore.io               */
	int kind;      /**< 0/2 = Anisette V3 (supported); 1 = Windows ADI (not)  */
} sid_anisette_server_t;

/**
 * Fetches https://raw.githubusercontent.com/SideStore/anisette-servers/...
 * and its GitHub Pages mirror.  Unsupported (kind 1) and duplicate entries
 * are omitted.  Set SID_ANISETTE_SERVERS_URL to override the list location, or
 * SID_ANISETTE_SERVER (also SID_ANISETTE_SERVER_URL, ALTSERVER_ANISETTE_SERVER,
 * ANISSETTE_SERVER) to force one server or a comma-separated list of servers.
 */
SIMPLEIDEVICE_API sid_error_t sid_anisette_fetch_servers(
                                sid_anisette_server_t **servers, size_t *count);

SIMPLEIDEVICE_API void sid_anisette_servers_free(sid_anisette_server_t *servers,
                                                 size_t count);

/** Remote Anisette V3 provider. */
typedef struct sid_anisette sid_anisette_t;

SIMPLEIDEVICE_API sid_error_t sid_anisette_new(sid_anisette_t **out);
SIMPLEIDEVICE_API void sid_anisette_free(sid_anisette_t *anisette);

/** Use explicit server URLs instead of fetching the SideStore list. */
SIMPLEIDEVICE_API sid_error_t sid_anisette_set_urls(sid_anisette_t *anisette,
                                                    const char *const *urls,
                                                    size_t count);
/** Load the SideStore list into this provider (done lazily by get_headers). */
SIMPLEIDEVICE_API sid_error_t sid_anisette_load_servers(sid_anisette_t *anisette);

/** Where the provisioning state is cached (default: ~/.simpleidevice/anisette_state.json). */
SIMPLEIDEVICE_API sid_error_t sid_anisette_set_state_path(sid_anisette_t *anisette,
                                                          const char *path);

/** GET /v3/client_info of the active server.  Strings must be freed with sid_anisette_free_string(). */
SIMPLEIDEVICE_API sid_error_t sid_anisette_get_client_info(sid_anisette_t *anisette,
                                                           char **client_info,
                                                           char **user_agent);

/** Obtain anisette headers, provisioning and failing over as needed.
 *  Returns a plist dict of header name -> string value.  Free with plist_free(). */
SIMPLEIDEVICE_API sid_error_t sid_anisette_get_headers(sid_anisette_t *anisette,
                                                       plist_t *headers);

/** Build the GrandSlam "client provided data" dict from the active headers. */
SIMPLEIDEVICE_API sid_error_t sid_anisette_get_cpd(sid_anisette_t *anisette, plist_t *cpd);

/** Refresh the machine data after Apple reports an anisette resync (hsc 434). */
SIMPLEIDEVICE_API sid_error_t sid_anisette_resync(sid_anisette_t *anisette,
                                                  const char *sim, plist_t *cpd);

SIMPLEIDEVICE_API void sid_anisette_free_string(char *value);

/** Reason a two-factor prompt is being shown. */
typedef enum sid_two_factor_kind {
	SID_2FA_DEVICE = 0, /**< code sent to a trusted device */
	SID_2FA_SMS = 1     /**< code sent to / to be sent to a trusted number */
} sid_two_factor_kind_t;

/**
 * Two-factor prompt.  ``details`` is a plist dict:
 *   - ``message``          last Apple error (may be empty)
 *   - ``code_already_sent`` boolean
 *   - ``trusted_numbers``  array of {id: integer, number: string} (SMS only)
 *
 * The callback writes an answer into ``answer`` (at most ``answer_len``
 * bytes): a 6-digit code, ``d`` (device: send to devices), ``p<id>`` (SMS:
 * send to that trusted number), ``r`` (resend) or ``q`` (abort).
 */
typedef struct sid_two_factor_request {
	sid_two_factor_kind_t kind;
	plist_t details;
} sid_two_factor_request_t;

typedef sid_error_t (*sid_two_factor_callback_t)(const sid_two_factor_request_t *request,
                                                 char *answer, size_t answer_len,
                                                 void *user_data);

/** A signed-in Apple ID, usable to request developer app tokens. */
typedef struct sid_apple_id sid_apple_id_t;

SIMPLEIDEVICE_API sid_error_t sid_apple_id_new(
                                sid_apple_id_t **out,
                                const char *apple_id,
                                sid_anisette_t *anisette,
                                sid_two_factor_callback_t two_factor,
                                void *user_data);
SIMPLEIDEVICE_API void sid_apple_id_free(sid_apple_id_t *account);

/** Performs the GrandSlam login, including any two-factor challenge. */
SIMPLEIDEVICE_API sid_error_t sid_apple_id_login(sid_apple_id_t *account,
                                                 const char *password);

/** Signs in and returns the App Store token used by the certificate flow. */
SIMPLEIDEVICE_API sid_error_t sid_apple_id_get_app_token(sid_apple_id_t *account,
                                                         const char *app,
                                                         char **token);

/** Signed-in personalisation data (plist dict).  Free with plist_free(). */
SIMPLEIDEVICE_API sid_error_t sid_apple_id_get_spd(sid_apple_id_t *account,
                                                   plist_t *spd);

SIMPLEIDEVICE_API void sid_apple_id_free_string(char *value);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_APPLE_ID_H */
