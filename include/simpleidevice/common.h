/**
 * @file simpleidevice/common.h
 * @brief Shared types, errors and helpers for the simpleidevice API.
 *
 * simpleidevice is a fork of libimobiledevice that adds a high-level,
 * synchronous API shaped like pymobiledevice3's service classes.  The
 * low-level libimobiledevice API stays available next to it; this layer only
 * removes the boilerplate (service handshakes, descriptor lifetime, protocol
 * dispatch) that every consumer otherwise repeats.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#ifndef SIMPLEIDEVICE_COMMON_H
#define SIMPLEIDEVICE_COMMON_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#include <plist/plist.h>

#ifndef SIMPLEIDEVICE_API
#  ifdef SIMPLEIDEVICE_STATIC
#    define SIMPLEIDEVICE_API
#  elif defined(_WIN32)
#    if defined(SIMPLEIDEVICE_BUILD) || defined(DLL_EXPORT)
#      define SIMPLEIDEVICE_API __declspec(dllexport)
#    else
#      define SIMPLEIDEVICE_API __declspec(dllimport)
#    endif
#  elif defined(__GNUC__) || defined(__clang__)
#    define SIMPLEIDEVICE_API __attribute__((visibility("default")))
#  else
#    define SIMPLEIDEVICE_API
#  endif
#endif

#define SIMPLEIDEVICE_VERSION "1.4.0"

#ifndef SIMPLEIDEVICE_GIT_COMMIT
#define SIMPLEIDEVICE_GIT_COMMIT "dd227d6f1213b4df2594105158f8e0548778743f"
#endif
#define SIMPLEIDEVICE_VERSION_MAJOR 1
#define SIMPLEIDEVICE_VERSION_MINOR 4
#define SIMPLEIDEVICE_VERSION_PATCH 0

/**
 * One error space for every simpleidevice call.
 *
 * The codes are deliberately coarse: a consumer acts on what kind of failure
 * happened, not on which of the dozens of upstream enums produced it.  The
 * untouched upstream error text is available through sid_last_error().
 */
typedef enum {
	SID_E_SUCCESS = 0,
	SID_E_INVALID_ARG,        /**< NULL/invalid argument */
	SID_E_NO_MEMORY,          /**< allocation failed */
	SID_E_NOT_FOUND,          /**< device, file, app or key does not exist */
	SID_E_INVALID_CONF,       /**< malformed pair record / configuration */
	SID_E_PAIRING_REQUIRED,   /**< device is not paired with this host */
	SID_E_PASSWORD_REQUIRED,  /**< a backup password is needed */
	SID_E_DEVICE_LOCKED,      /**< device is locked / passcode required */
	SID_E_PERMISSION_DENIED,  /**< access denied */
	SID_E_NOT_SUPPORTED,      /**< operation unavailable on this device/service */
	SID_E_TIMEOUT,            /**< the device did not answer in time */
	SID_E_CONNECTION,         /**< connection lost or could not be established */
	SID_E_IO,                 /**< local or device I/O failed */
	SID_E_NO_SPACE,           /**< not enough space on the target */
	SID_E_ALREADY_EXISTS,     /**< object already exists */
	SID_E_DIR_NOT_EMPTY,      /**< directory removal target is not empty */
	SID_E_BACKUP_PASSWORD,    /**< backup password missing or wrong */
	SID_E_CRYPTO,             /**< encryption/decryption failed */
	SID_E_CANCELLED,          /**< aborted by the caller */
	SID_E_PROTOCOL,           /**< device answered with an unexpected message */
	SID_E_UNKNOWN,            /**< unclassified upstream failure */
	SID_E_AUTH_FAILED         /**< Apple ID / GrandSlam sign-in was rejected */
} sid_error_t;

/** How the device is (or should be) reached. */
typedef enum {
	SID_CONNECTION_ANY = 0,   /**< USB first, network as a fallback */
	SID_CONNECTION_USB,       /**< usbmuxd only */
	SID_CONNECTION_NETWORK    /**< network (Wi-Fi) only */
} sid_connection_t;

/**
 * Progress callback.
 *
 * @param done  units completed so far (bytes for transfers, items otherwise)
 * @param total total units, or 0 when the total is not known
 * @param user  caller pointer
 */
typedef void (*sid_progress_cb_t)(uint64_t done, uint64_t total, void *user);

/**
 * Diagnostic log callback.
 *
 * @param level 0 = error, 1 = warning, 2 = info, 3 = debug
 */
typedef void (*sid_log_cb_t)(int level, const char *message, void *user);

/** Returns a static description of an error code. */
SIMPLEIDEVICE_API const char *sid_strerror(sid_error_t error);

/**
 * Configures library logging.
 *
 * @param console_level 0 = off, 1 = error, 2 = warning, 3 = info, 4 = debug, 5 = trace
 * @param file_level    same scale for the file sink; 0 disables the file
 * @param path          log file path appended to, or NULL to disable it
 */
SIMPLEIDEVICE_API sid_error_t sid_log_configure(int console_level,
                                                int file_level,
                                                const char *path);

/** Installs a log callback (levels use the same scale as sid_log_configure). */
SIMPLEIDEVICE_API void sid_log_set_callback(sid_log_cb_t callback, void *user);

/**
 * Returns the upstream error text for the last failure on this thread.
 *
 * The buffer is overwritten by the next failure on the same thread.  It is
 * meant for logs and error dialogs, never for branching.
 */
SIMPLEIDEVICE_API const char *sid_last_error(void);

/** Clears the thread-local last-error text. */
SIMPLEIDEVICE_API void sid_clear_error(void);

/** Frees memory returned by this library (never pass device-owned strings). */
SIMPLEIDEVICE_API void sid_free(void *pointer);

/** Frees a NULL-terminated string list returned by this library. */
SIMPLEIDEVICE_API void sid_free_string_list(char **list);

/** Library version, e.g. "1.4.0". */
SIMPLEIDEVICE_API const char *sid_version(void);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_COMMON_H */
