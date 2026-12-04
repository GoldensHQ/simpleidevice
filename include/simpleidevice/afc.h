/**
 * @file simpleidevice/afc.h
 * @brief High-level AFC file access.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_AFC_H
#define SIMPLEIDEVICE_AFC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** An open AFC connection. */
typedef struct sid_afc sid_afc_t;

/** Metadata for one device file. */
typedef struct {
	int is_dir;        /**< non-zero for directories */
	uint64_t size;     /**< file size in bytes */
	uint64_t mtime;    /**< modification time (Unix epoch) */
	uint32_t mode;     /**< POSIX mode bits, when reported by the device */
} sid_afc_file_info_t;

/** Opens the root AFC service (com.apple.afc). */
SIMPLEIDEVICE_API sid_error_t sid_afc_new(sid_device_t *device, sid_afc_t **afc);

/** Frees an AFC connection. NULL is ignored. */
SIMPLEIDEVICE_API void sid_afc_free(sid_afc_t *afc);

/**
 * Lists a device directory.
 *
 * @param entries set to a NULL-terminated string list; free with
 *                sid_free_string_list().  "." and ".." are not included.
 */
SIMPLEIDEVICE_API sid_error_t sid_afc_listdir(sid_afc_t *afc,
                                              const char *path,
                                              char ***entries);

/** Reads a whole file into a malloc'd buffer. Free with sid_free(). */
SIMPLEIDEVICE_API sid_error_t sid_afc_read_file(sid_afc_t *afc,
                                                const char *path,
                                                void **data,
                                                uint64_t *size);

/** Writes a whole file, truncating it first. */
SIMPLEIDEVICE_API sid_error_t sid_afc_write_file(sid_afc_t *afc,
                                                 const char *path,
                                                 const void *data,
                                                 uint64_t size);

/** Downloads a device file to the local filesystem. */
SIMPLEIDEVICE_API sid_error_t sid_afc_read_to_file(sid_afc_t *afc,
                                                   const char *path,
                                                   const char *local_path);

/** Uploads a local file to the device, truncating the target. */
SIMPLEIDEVICE_API sid_error_t sid_afc_write_from_file(sid_afc_t *afc,
                                                      const char *path,
                                                      const char *local_path);

/** Removes a file or an empty directory. */
SIMPLEIDEVICE_API sid_error_t sid_afc_remove(sid_afc_t *afc, const char *path);

/** Removes a path and, for a directory, everything below it. */
SIMPLEIDEVICE_API sid_error_t sid_afc_remove_recursive(sid_afc_t *afc, const char *path);

/** Creates one directory. */
SIMPLEIDEVICE_API sid_error_t sid_afc_mkdir(sid_afc_t *afc, const char *path);

/** Creates a directory and every missing parent. */
SIMPLEIDEVICE_API sid_error_t sid_afc_mkdir_p(sid_afc_t *afc, const char *path);

/** Renames (or moves) a device path. */
SIMPLEIDEVICE_API sid_error_t sid_afc_rename(sid_afc_t *afc,
                                             const char *from,
                                             const char *to);

/** Reads file metadata. */
SIMPLEIDEVICE_API sid_error_t sid_afc_stat(sid_afc_t *afc,
                                           const char *path,
                                           sid_afc_file_info_t *info);

/** Sets @p exists to 1 when @p path is present on the device. */
SIMPLEIDEVICE_API sid_error_t sid_afc_exists(sid_afc_t *afc,
                                             const char *path,
                                             int *exists);

/** Reads the size of a device file. */
SIMPLEIDEVICE_API sid_error_t sid_afc_get_size(sid_afc_t *afc,
                                               const char *path,
                                               uint64_t *size);

/**
 * Recursively uploads a local file or directory.
 *
 * @param remote destination path on the device
 * @param progress optional progress callback (bytes)
 */
SIMPLEIDEVICE_API sid_error_t sid_afc_push(sid_afc_t *afc,
                                           const char *local_path,
                                           const char *remote_path,
                                           sid_progress_cb_t progress,
                                           void *user);

/** Recursively downloads a device file or directory. */
SIMPLEIDEVICE_API sid_error_t sid_afc_pull(sid_afc_t *afc,
                                           const char *remote_path,
                                           const char *local_path,
                                           sid_progress_cb_t progress,
                                           void *user);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_AFC_H */
