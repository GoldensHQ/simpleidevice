/**
 * @file simpleidevice/installation_proxy.h
 * @brief App listing, installation and removal.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_INSTALLATION_PROXY_H
#define SIMPLEIDEVICE_INSTALLATION_PROXY_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open installation_proxy connection. */
typedef struct sid_instproxy sid_instproxy_t;

/** Opens com.apple.mobile.installation_proxy. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_new(sid_device_t *device,
                                                sid_instproxy_t **proxy);

/** Frees an installation_proxy connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_instproxy_free(sid_instproxy_t *proxy);

/**
 * Lists installed applications.
 *
 * Equivalent to pymobiledevice3's ``list_apps()``.  @p apps is set to a plist
 * array of application dictionaries; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_list_apps(sid_instproxy_t *proxy,
                                                      plist_t *apps);

/**
 * Looks up specific bundles.
 *
 * @param bundle_ids NULL-terminated array of bundle identifiers
 */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_lookup(sid_instproxy_t *proxy,
                                                   const char *const *bundle_ids,
                                                   plist_t *result);

/** Installs a signed .ipa/.app. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_install(sid_instproxy_t *proxy,
                                                    const char *package_path,
                                                    sid_log_cb_t log,
                                                    void *user);

/** Installs a package path with explicit installation_proxy ClientOptions. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_install_with_options(sid_instproxy_t *proxy,
                                                                 const char *package_path,
                                                                 plist_t options,
                                                                 sid_log_cb_t log,
                                                                 void *user);

/** Upgrades an already installed bundle from a package. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_upgrade(sid_instproxy_t *proxy,
                                                    const char *package_path,
                                                    sid_log_cb_t log,
                                                    void *user);

/**
 * Installs a host-side package.
 *
 * Unlike sid_instproxy_install(), @p package_path is a path on this machine:
 * either a signed ``.ipa`` archive or an extracted ``.app`` directory.  The
 * bundle is staged into ``PublicStaging`` over AFC (archives are uploaded
 * whole, with their ``iTunesMetadata.plist``/``SINF`` attached as install
 * options) and then handed to installation_proxy, which is what
 * ``ideviceinstaller install`` does.
 */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_install_package(sid_instproxy_t *proxy,
                                                            const char *package_path,
                                                            sid_log_cb_t log,
                                                            void *user);

/** Upgrades an installed bundle from a host-side .ipa or .app package. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_upgrade_package(sid_instproxy_t *proxy,
                                                            const char *package_path,
                                                            sid_log_cb_t log,
                                                            void *user);

/** Uninstalls a bundle. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_uninstall(sid_instproxy_t *proxy,
                                                      const char *bundle_id,
                                                      sid_log_cb_t log,
                                                      void *user);

/** Returns the on-device container path of a bundle (caller frees). */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_get_path(sid_instproxy_t *proxy,
                                                     const char *bundle_id,
                                                     char **path);

/** Checks which capabilities the device supports. */
SIMPLEIDEVICE_API sid_error_t sid_instproxy_check_capabilities(sid_instproxy_t *proxy,
                                                               const char *const *capabilities,
                                                               plist_t *result);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_INSTALLATION_PROXY_H */
