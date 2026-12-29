/**
 * @file simpleidevice/mounter.h
 * @brief Disk image mounting (com.apple.mobile.mobile_image_mounter).
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_MOUNTER_H
#define SIMPLEIDEVICE_MOUNTER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open mobile_image_mounter connection. */
typedef struct sid_mounter sid_mounter_t;

/** Opens com.apple.mobile.mobile_image_mounter. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_new(sid_device_t *device,
                                              sid_mounter_t **mounter);

/** Frees a mounter connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_mounter_free(sid_mounter_t *mounter);

/**
 * Lists the mounted images.
 *
 * @param devices set to a plist array of mounted image dictionaries; free with
 *                plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_copy_devices(sid_mounter_t *mounter,
                                                       plist_t *devices);

/**
 * Looks up an image by type (for example "Developer" or "Personalized").
 *
 * @param result set to the reply plist; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_lookup_image(sid_mounter_t *mounter,
                                                       const char *image_type,
                                                       plist_t *result);

/** Sets @p mounted to 1 when an image of @p image_type is mounted. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_is_image_mounted(sid_mounter_t *mounter,
                                                           const char *image_type,
                                                           int *mounted);

/**
 * Uploads an image to the device.
 *
 * The image is sent from memory.  @p signature may be NULL when
 * @p signature_size is 0.
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_upload_image(sid_mounter_t *mounter,
                                                       const char *image_type,
                                                       const void *image,
                                                       size_t image_size,
                                                       const void *signature,
                                                       size_t signature_size,
                                                       sid_progress_cb_t progress,
                                                       void *user);

/**
 * Mounts an image that was uploaded with sid_mounter_upload_image().
 *
 * @param signature      image signature or manifest data
 * @param trust_cache    optional trust cache (may be NULL)
 * @param info_plist     optional ImageInfoPlist value (may be NULL)
 * @param options        optional additional MountImage keys (may be NULL)
 * @param result         optional reply plist; free with plist_free()
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_mount_image(sid_mounter_t *mounter,
                                                      const char *image_type,
                                                      const void *signature,
                                                      size_t signature_size,
                                                      const void *trust_cache,
                                                      size_t trust_cache_size,
                                                      plist_t info_plist,
                                                      plist_t options,
                                                      plist_t *result);

/**
 * Mounts an image from a path on the device (legacy MountImage format).
 *
 * @param options optional additional MountImage keys (may be NULL)
 * @param result  optional reply plist; free with plist_free()
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_mount_path(sid_mounter_t *mounter,
                                                     const char *image_path,
                                                     const char *image_type,
                                                     const void *signature,
                                                     size_t signature_size,
                                                     plist_t options,
                                                     plist_t *result);

/** Unmounts the image at @p mount_path. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_unmount_image(sid_mounter_t *mounter,
                                                        const char *mount_path);

/** Hangs up the connection. Call this before sid_mounter_free(). */
SIMPLEIDEVICE_API sid_error_t sid_mounter_hangup(sid_mounter_t *mounter);

/** Sets @p enabled to 1 when Developer Mode is enabled on the device. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_query_developer_mode(sid_mounter_t *mounter,
                                                               int *enabled);

/**
 * Reads the personalization nonce for an image type.
 *
 * @param nonce set to a malloc'd buffer; free with sid_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_query_nonce(sid_mounter_t *mounter,
                                                      const char *image_type,
                                                      void **nonce,
                                                      size_t *nonce_size);

/**
 * Reads the personalization identifiers.
 *
 * @param result set to a plist dictionary; free with plist_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_query_personalization_identifiers(sid_mounter_t *mounter,
                                                                            const char *image_type,
                                                                            plist_t *result);

/**
 * Reads the personalization manifest for an image signature.
 *
 * On failure the service socket may need to be reopened.
 *
 * @param manifest set to a malloc'd buffer; free with sid_free().
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_query_personalization_manifest(sid_mounter_t *mounter,
                                                                         const char *image_type,
                                                                         const void *signature,
                                                                         size_t signature_size,
                                                                         void **manifest,
                                                                         size_t *manifest_size);

/** Rolls the personalization nonce on the device. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_roll_personalization_nonce(sid_mounter_t *mounter);

/** Rolls the cryptex nonce on the device. */
SIMPLEIDEVICE_API sid_error_t sid_mounter_roll_cryptex_nonce(sid_mounter_t *mounter);

/**
 * Mounts a personalized Developer Disk Image.
 *
 * Queries the personalization manifest from the device; when the device does
 * not have one, reconnects the mounter and requests an ApImg4Ticket from
 * Apple's TSS server using @p build_manifest and @p unique_chip_id. The
 * resulting manifest is uploaded as ImageSignature and used to mount the
 * image together with @p trust_cache and optional @p info_plist.
 *
 * @param build_manifest BuildManifest.plist bytes (used only on the TSS path)
 * @param info_plist     optional ImageInfoPlist (may be NULL)
 */
SIMPLEIDEVICE_API sid_error_t sid_mounter_mount_personalized(sid_mounter_t *mounter,
                                                             const void *image,
                                                             size_t image_size,
                                                             const void *trust_cache,
                                                             size_t trust_cache_size,
                                                             const void *build_manifest,
                                                             size_t build_manifest_size,
                                                             plist_t info_plist,
                                                             uint64_t unique_chip_id,
                                                             sid_progress_cb_t progress,
                                                             void *user);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_MOUNTER_H */
