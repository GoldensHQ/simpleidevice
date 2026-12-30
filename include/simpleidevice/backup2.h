/**
 * @file simpleidevice/backup2.h
 * @brief Mobilebackup2 backup/restore engine.
 *
 * This is the library form of the ``idevicebackup2`` command line tool.  It
 * speaks the full mobilebackup2 protocol (manifest exchange, file streaming,
 * password handling, restore flags) so an application no longer has to spawn
 * the tool and scrape its terminal output.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#ifndef SIMPLEIDEVICE_BACKUP2_H
#define SIMPLEIDEVICE_BACKUP2_H

#ifdef __cplusplus
extern "C" {
#endif

#include <simpleidevice/common.h>
#include <simpleidevice/device.h>

/** The operation sid_backup2_run() performs. */
typedef enum {
	SID_BACKUP2_BACKUP = 0,          /**< back up the device */
	SID_BACKUP2_RESTORE,             /**< restore a backup */
	SID_BACKUP2_INFO,                /**< read Info.plist of an existing backup */
	SID_BACKUP2_LIST,                /**< list backup files (CSV) */
	SID_BACKUP2_UNBACK,              /**< unpack a backup into _unback_/ */
	SID_BACKUP2_ENCRYPTION_ENABLE,   /**< turn backup encryption on */
	SID_BACKUP2_ENCRYPTION_DISABLE,  /**< turn backup encryption off */
	SID_BACKUP2_CHANGE_PASSWORD,     /**< change the backup password */
	SID_BACKUP2_CLOUD_ENABLE,        /**< enable iCloud backup */
	SID_BACKUP2_CLOUD_DISABLE        /**< disable iCloud backup */
} sid_backup2_command_t;

/**
 * Options for sid_backup2_run().
 *
 * Zero-initialise the struct; every field defaults to the tool's default.
 * ``udid`` may be NULL to use the first connected device.  ``device`` is an
 * optional already-open handle: when set, the engine reuses it instead of
 * opening (and closing) its own connection.
 */
/** Structured status events emitted by sid_backup2_run(). */
typedef enum {
	SID_BACKUP2_EVENT_AUTH_PRESENTED = 1, /**< device shows a passcode prompt */
	SID_BACKUP2_EVENT_AUTH_DISMISSED,     /**< device dismissed the passcode prompt */
	SID_BACKUP2_EVENT_ACTIVITY,           /**< data moved or operation progressed */
	SID_BACKUP2_EVENT_WAITING             /**< device not ready yet; retrying */
} sid_backup2_event_t;

/** Callback for structured status events. */
typedef void (*sid_backup2_event_cb_t)(sid_backup2_event_t event,
                                      const char *detail, void *user);

typedef struct {
	sid_backup2_command_t command;

	const char *udid;              /**< target device; NULL = first device */
	const char *source_udid;       /**< backup source UDID; NULL = udid */
	const char *backup_directory;  /**< parent directory holding <udid>/ */
	const char *password;          /**< backup password, or NULL */
	const char *new_password;      /**< new password for CHANGE_PASSWORD */

	sid_connection_t connection;   /**< transport for the target device */
	sid_device_t *device;          /**< optional open device handle */

	int force_full;                /**< BACKUP: ignore the existing backup */
	int restore_system_files;      /**< RESTORE: also restore system files */
	int no_reboot;                 /**< RESTORE: do not reboot the device */
	int copy_backup;               /**< RESTORE: work on a copy of the backup */
	int restore_settings;          /**< RESTORE: restore device settings */
	int remove_items;              /**< RESTORE: remove items not in the backup */
	int skip_apps;                 /**< RESTORE: skip app re-installation */
	int verbose;                   /**< emit informational log messages */

	/**
	 * Optional backup FactoryInfo dictionary. When non-NULL, replaces the
	 * automatically generated Info.plist for BACKUP. Pass an empty
	 * Applications dictionary to skip app containers.
	 */
	plist_t factory_info;

	/**
	 * Optional payload filter for BACKUP (and incremental refreshes).
	 *
	 * Called once per payload the device offers, before anything is written.
	 * Return non-zero to store the file, zero to drop it: the bytes are still
	 * drained from the socket (the protocol has no range skip), but no file
	 * and no directory is created for it, so a filtered backup never spends
	 * the rejected payload's size on disk.
	 *
	 * The backup metadata (``Manifest.db``, ``Manifest.plist``, ``Info.plist``,
	 * ``Status.plist``) is always kept because the restore needs it; the
	 * caller is expected to prune the manifest to the same keep-set after the
	 * backup (a row whose payload was dropped must not survive, or the restore
	 * fails with MBErrorDomain/205).
	 *
	 * @param file_name   backup-relative path, e.g. ``HomeDomain-Library/SMS/sms.db``
	 * @param device_name device-side path reported alongside it
	 * @param user        the ``filter_user`` pointer
	 */
	int (*filter)(const char *file_name, const char *device_name, void *user);
	void *filter_user;             /**< passed to @ref filter */

	sid_progress_cb_t progress;    /**< 0..total progress (percent x 100) */
	sid_log_cb_t log;              /**< diagnostic log sink */
	void *user;                    /**< passed to both callbacks */

	/**
	 * Optional cancellation flag.  The engine polls it between protocol
	 * steps and while streaming; set it to non-zero to abort and return
	 * SID_E_CANCELLED.  The device is left in a safe state.
	 */
	volatile int *cancel;

	/** Optional structured status-event callback. */
	sid_backup2_event_cb_t event;
} sid_backup2_options_t;

/**
 * Runs one backup2 operation.
 *
 * On success returns SID_E_SUCCESS.  On failure the reason is available via
 * sid_last_error() and, when a log callback is installed, in the log.
 */
SIMPLEIDEVICE_API sid_error_t sid_backup2_run(const sid_backup2_options_t *options);

/**
 * Reads the local Info.plist of a backup directory for @p udid.
 *
 * @param backup_directory parent directory holding ``<udid>/Info.plist``
 */
SIMPLEIDEVICE_API sid_error_t sid_backup2_read_info(const char *backup_directory,
                                                    const char *udid,
                                                    plist_t *info);

/**
 * Reads the manifest of a backup.
 *
 * @param backup_directory parent directory holding ``<udid>/Manifest.plist``
 */
SIMPLEIDEVICE_API sid_error_t sid_backup2_read_manifest(const char *backup_directory,
                                                        const char *udid,
                                                        plist_t *manifest);

#ifdef __cplusplus
}
#endif

#endif /* SIMPLEIDEVICE_BACKUP2_H */
