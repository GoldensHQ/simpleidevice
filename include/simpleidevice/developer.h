/**
 * @file simpleidevice/developer.h
 * @brief Apple Developer Portal (developerservices2.apple.com) support for
 *        free-account sideloading: teams, device registration, development
 *        certificates.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_DEVELOPER_H
#define SIMPLEIDEVICE_DEVELOPER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

#include <plist/plist.h>

#include <simpleidevice/common.h>
#include <simpleidevice/apple_id.h>

/** Opaque handle to a Developer Portal session. */
typedef struct sid_developer sid_developer_t;

/**
 * Creates a session from the pieces already obtained through GrandSlam:
 * the Apple ID's adsid, the Xcode app token and the anisette provider.
 * The anisette provider is borrowed, not owned.
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_new(
                                sid_developer_t **out,
                                const char *adsid,
                                const char *xcode_token,
                                sid_anisette_t *anisette);

/**
 * Convenience constructor that extracts the adsid and the Xcode token from a
 * signed-in Apple ID.  The account must already be logged in.
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_new_from_apple_id(
                                sid_developer_t **out,
                                sid_apple_id_t *account);

SIMPLEIDEVICE_API void sid_developer_free(sid_developer_t *developer);

/**
 * Fetches the teams available to this account.  On success, @p teams_out
 * receives a plist array of dictionaries with keys "teamId", "name" and
 * "type" (caller frees with plist_free()).
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_list_teams(sid_developer_t *developer,
                                                       plist_t *teams_out);

/**
 * Registers a device (by UDID) with the given team.  @p platform may be
 * NULL (defaults to "ios"); @p name may be NULL (defaults to "iPhone").
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_register_device(
                                sid_developer_t *developer,
                                const char *team_id,
                                const char *udid,
                                const char *name,
                                const char *platform);

/**
 * Creates (or re-issues) a free development certificate for @p team_id.
 * Generates a 2048-bit RSA key locally, submits its CSR to the portal and
 * returns the signed certificate and the private key as PEM strings (caller
 * frees with sid_developer_free_string()).  @p machine_name may be NULL.
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_create_certificate(
                                sid_developer_t *developer,
                                const char *team_id,
                                const char *machine_name,
                                char **cert_pem_out,
                                char **key_pem_out);

/**
 * Lists the team's development certificates.  On success @p certificates_out
 * receives a plist array of dictionaries from the developer portal (for
 * example with keys "name", "machineName" and "serialNumber").  The caller
 * frees it with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_list_certificates(
                                sid_developer_t *developer,
                                const char *team_id,
                                plist_t *certificates_out);

/**
 * Revokes a development certificate by its serial number.
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_revoke_certificate(
                                sid_developer_t *developer,
                                const char *team_id,
                                const char *serial_number);

/**
 * Makes sure the team has an explicit App ID for @p identifier and returns
 * its portal appIdId (free with sid_developer_free_string()).  @p name may be
 * NULL.  A free account needs one explicit App ID per bundle identifier.
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_ensure_app_id(
                                sid_developer_t *developer,
                                const char *team_id,
                                const char *identifier,
                                const char *name,
                                char **app_id_out);

/**
 * Downloads the team provisioning profile (a binary .mobileprovision) for
 * @p app_id_id.  On success @p profile_out receives the bytes and
 * @p profile_len their length; free @p profile_out with
 * sid_developer_free_string().
 */
SIMPLEIDEVICE_API sid_error_t sid_developer_download_profile(
                                sid_developer_t *developer,
                                const char *team_id,
                                const char *app_id_id,
                                char **profile_out,
                                size_t *profile_len);

SIMPLEIDEVICE_API void sid_developer_free_string(char *value);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_DEVELOPER_H */