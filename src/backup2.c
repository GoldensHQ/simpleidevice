/*
 * idevicebackup2.c
 * Command line interface to use the device's backup and restore service
 *
 * Copyright (c) 2010-2022 Nikias Bassen, All Rights Reserved.
 * Copyright (c) 2009-2010 Martin Szulecki, All Rights Reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "sid_internal.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include <libgen.h>
#include <ctype.h>
#include <time.h>

#include <libimobiledevice/libimobiledevice.h>
#include <libimobiledevice/lockdown.h>
#include <libimobiledevice/mobilebackup2.h>
#include <libimobiledevice/notification_proxy.h>
#include <libimobiledevice/afc.h>
#include <libimobiledevice/installation_proxy.h>
#include <libimobiledevice/sbservices.h>
#include <libimobiledevice/diagnostics_relay.h>
#include <libimobiledevice-glue/utils.h>
#include <plist/plist.h>

#include <endianness.h>

#define SID_BACKUP2_LABEL "simpleidevice"

#define LOCK_ATTEMPTS 50
#define LOCK_WAIT 200000

#ifdef _WIN32
#include <windows.h>
#define sleep(x) Sleep(x*1000)
#ifndef ELOOP
#define ELOOP 114
#endif
#else
#include <sys/statvfs.h>
#endif
#include <sys/stat.h>

#define CODE_SUCCESS 0x00
#define CODE_ERROR_LOCAL 0x06
#define CODE_ERROR_REMOTE 0x0b
#define CODE_FILE_DATA 0x0c

/* Buffer size for file transfers to/from the device and for local file
 * copies. Larger chunks greatly reduce the per-chunk protocol and syscall
 * overhead; devices accept much larger CODE_FILE_DATA chunks than this. */
#define FILE_TRANSFER_BUFFER_SIZE (1024 * 1024)

/* The engine handles one transfer at a time, exactly like the CLI it came
 * from: mobilebackup2 mirrors one device connection and the protocol handlers
 * share transfer-wide state (progress, cancellation, device notifications).
 * sid_backup2_run() therefore rejects a concurrent call. */
static sid_backup2_options_t *g_options = NULL;
static int g_running = 0;
static int verbose = 1;
static int quit_flag = 0;
static int passcode_requested = 0;
static int backup_domain_changed = 0;
static double overall_progress = 0;
/* Highest percentage already handed to the host.
 *
 * A backup arrives as a series of upload batches: the device sends one
 * DLMessageUploadFiles per batch, the engine stores that batch's payloads and
 * only then reads the next message. The byte counter of a batch starts at 0
 * again for every batch, so reporting it as the operation percentage made the
 * host bar jump back to 0 once per file group and made a remaining-time
 * estimate impossible. Only the device's own overall percentage (carried by
 * every transfer message) covers the whole operation, so that is what the
 * progress callback receives, and a high-water mark keeps the bar monotonic. */
static double progress_high_water = 0;

static void sid_log_printf(int level, const char *format, ...)
{
	va_list args;
	char buffer[2048];

	if (!g_options || !g_options->log) {
		return;
	}
	if (level > 0 && verbose < level) {
		return;
	}
	va_start(args, format);
	vsnprintf(buffer, sizeof(buffer), format, args);
	va_end(args);
	g_options->log(level <= 0 ? 0 : (level == 1 ? 1 : 2), buffer, g_options->user);
}

static int sid_cancelled(void)
{
	if (quit_flag) {
		return 1;
	}
	if (g_options && g_options->cancel && *g_options->cancel) {
		quit_flag = 1;
	}
	return quit_flag != 0;
}

static void sid_emit_event(sid_backup2_event_t event, const char *detail);

static void sid_emit_progress(double percent)
{
	if (percent < 0.0) {
		return;
	}
	if (percent > 100.0) {
		percent = 100.0;
	}
	if (g_options && g_options->progress) {
		g_options->progress((uint64_t)(percent * 100.0), 10000, g_options->user);
	}
	sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "progress");
}

/* Emits a whole-operation percentage, never a lower one than already sent.
 *
 * The device reports its overall progress with each transfer message, so the
 * values are monotonic in practice; the guard also covers a stage boundary
 * (an authentication wait, a retry) that would otherwise move the bar back
 * and restart the host's remaining-time estimate. */
static void sid_emit_progress_monotonic(double percent)
{
	if (!(percent > 0.0)) {
		return;
	}
	if (percent > 100.0) {
		percent = 100.0;
	}
	if (percent <= progress_high_water) {
		return;
	}
	progress_high_water = percent;
	sid_emit_progress(percent);
}

static void sid_emit_event(sid_backup2_event_t event, const char *detail)
{
	if (g_options && g_options->event) {
		g_options->event(event, detail ? detail : "", g_options->user);
	}
}

#define PRINT_VERBOSE(min_level, ...) sid_log_printf(min_level, __VA_ARGS__)

enum cmd_mode {
	CMD_BACKUP,
	CMD_RESTORE,
	CMD_INFO,
	CMD_LIST,
	CMD_UNBACK,
	CMD_CHANGEPW,
	CMD_LEAVE,
	CMD_CLOUD
};

enum cmd_flags {
	CMD_FLAG_RESTORE_SYSTEM_FILES       = (1 << 1),
	CMD_FLAG_RESTORE_NO_REBOOT          = (1 << 2),
	CMD_FLAG_RESTORE_COPY_BACKUP        = (1 << 3),
	CMD_FLAG_RESTORE_SETTINGS           = (1 << 4),
	CMD_FLAG_RESTORE_REMOVE_ITEMS       = (1 << 5),
	CMD_FLAG_ENCRYPTION_ENABLE          = (1 << 6),
	CMD_FLAG_ENCRYPTION_DISABLE         = (1 << 7),
	CMD_FLAG_ENCRYPTION_CHANGEPW        = (1 << 8),
	CMD_FLAG_FORCE_FULL_BACKUP          = (1 << 9),
	CMD_FLAG_CLOUD_ENABLE               = (1 << 10),
	CMD_FLAG_CLOUD_DISABLE              = (1 << 11),
	CMD_FLAG_RESTORE_SKIP_APPS          = (1 << 12)
};


static void notify_cb(const char *notification, void *userdata)
{
	if (strlen(notification) == 0) {
		return;
	}
	if (!strcmp(notification, NP_SYNC_CANCEL_REQUEST)) {
		PRINT_VERBOSE(1, "User has cancelled the backup process on the device.\n");
		quit_flag++;
	} else if (!strcmp(notification, NP_BACKUP_DOMAIN_CHANGED)) {
		backup_domain_changed = 1;
	} else if (!strcmp(notification, "com.apple.LocalAuthentication.ui.presented")) {
		passcode_requested = 1;
		sid_emit_event(SID_BACKUP2_EVENT_AUTH_PRESENTED, "passcode");
	} else if (!strcmp(notification, "com.apple.LocalAuthentication.ui.dismissed")) {
		passcode_requested = 0;
		sid_emit_event(SID_BACKUP2_EVENT_AUTH_DISMISSED, "passcode");
	} else {
		PRINT_VERBOSE(1, "Unhandled notification '%s' (TODO: implement)\n", notification);
	}
}

static void mobilebackup_afc_get_file_contents(afc_client_t afc, const char *filename, char **data, uint64_t *size)
{
	if (!afc || !data || !size) {
		return;
	}

	plist_t fileinfo = NULL;
	uint32_t fsize = 0;

	afc_get_file_info_plist(afc, filename, &fileinfo);
	if (!fileinfo) {
		return;
	}
	fsize = plist_dict_get_uint(fileinfo, "st_size");
	plist_free(fileinfo);

	if (fsize == 0) {
		return;
	}

	uint64_t f = 0;
	afc_file_open(afc, filename, AFC_FOPEN_RDONLY, &f);
	if (!f) {
		return;
	}
	char *buf = (char*)malloc((uint32_t)fsize);
	uint32_t done = 0;
	while (done < fsize) {
		uint32_t bread = 0;
		afc_file_read(afc, f, buf+done, 256 * 1024, &bread);
		if (bread > 0) {
			done += bread;
		} else {
			break;
		}
	}
	if (done == fsize) {
		*size = fsize;
		*data = buf;
	} else {
		free(buf);
	}
	afc_file_close(afc, f);
}

static int __mkdir(const char* path, int mode)
{
#ifdef _WIN32
	return mkdir(path);
#else
	return mkdir(path, mode);
#endif
}

static int mkdir_with_parents(const char *dir, int mode)
{
	if (!dir) return -1;
	if (__mkdir(dir, mode) == 0) {
		return 0;
	}
	if (errno == EEXIST) return 0;
	int res;
	char *parent = strdup(dir);
	char *parentdir = dirname(parent);
	if (parentdir) {
		res = mkdir_with_parents(parentdir, mode);
	} else {
		res = -1;
	}
	free(parent);
	if (res == 0) {
		mkdir_with_parents(dir, mode);
	}
	return res;
}

#ifdef _WIN32
static int win32err_to_errno(int err_value)
{
	switch (err_value) {
		case ERROR_FILE_NOT_FOUND:
			return ENOENT;
		case ERROR_ALREADY_EXISTS:
			return EEXIST;
		default:
			return EFAULT;
	}
}
#endif

static int remove_file(const char* path)
{
	int e = 0;
#ifdef _WIN32
	if (!DeleteFile(path)) {
		e = win32err_to_errno(GetLastError());
	}
#else
	if (remove(path) < 0) {
		e = errno;
	}
#endif
	return e;
}

static int remove_directory(const char* path)
{
	int e = 0;
#ifdef _WIN32
	if (!RemoveDirectory(path)) {
		e = win32err_to_errno(GetLastError());
	}
#else
	if (remove(path) < 0) {
		e = errno;
	}
#endif
	return e;
}

struct entry {
	char *name;
	struct entry *next;
};

static void scan_directory(const char *path, struct entry **files, struct entry **directories)
{
	DIR* cur_dir = opendir(path);
	if (cur_dir) {
		struct dirent* ep;
		while ((ep = readdir(cur_dir))) {
			if ((strcmp(ep->d_name, ".") == 0) || (strcmp(ep->d_name, "..") == 0)) {
				continue;
			}
			char *fpath = string_build_path(path, ep->d_name, NULL);
			if (fpath) {
#ifdef HAVE_DIRENT_D_TYPE
				if (ep->d_type & DT_DIR) {
#else
				struct stat st;
				if (stat(fpath, &st) != 0) return;
				if (S_ISDIR(st.st_mode)) {
#endif
					struct entry *ent = malloc(sizeof(struct entry));
					if (!ent) return;
					ent->name = fpath;
					ent->next = *directories;
					*directories = ent;
					scan_directory(fpath, files, directories);
					fpath = NULL;
				} else {
					struct entry *ent = malloc(sizeof(struct entry));
					if (!ent) return;
					ent->name = fpath;
					ent->next = *files;
					*files = ent;
					fpath = NULL;
				}
			}
		}
		closedir(cur_dir);
	}
}

static int rmdir_recursive(const char* path)
{
	int res = 0;
	struct entry *files = NULL;
	struct entry *directories = NULL;
	struct entry *ent;

	ent = malloc(sizeof(struct entry));
	if (!ent) return ENOMEM;
	ent->name = strdup(path);
	ent->next = NULL;
	directories = ent;

	scan_directory(path, &files, &directories);

	ent = files;
	while (ent) {
		struct entry *del = ent;
		res = remove_file(ent->name);
		free(ent->name);
		ent = ent->next;
		free(del);
	}
	ent = directories;
	while (ent) {
		struct entry *del = ent;
		res = remove_directory(ent->name);
		free(ent->name);
		ent = ent->next;
		free(del);
	}

	return res;
}

static char* get_uuid()
{
	const char *chars = "ABCDEF0123456789";
	int i = 0;
	char *uuid = (char*)malloc(sizeof(char) * 33);

	srand(time(NULL));

	for (i = 0; i < 32; i++) {
		uuid[i] = chars[rand() % 16];
	}

	uuid[32] = '\0';

	return uuid;
}

static plist_t mobilebackup_factory_info_plist_new(const char* udid, sid_device_t *sid_dev, afc_client_t afc)
{
	/* gather data from lockdown */
	plist_t value_node = NULL;
	plist_t root_node = NULL;
	plist_t itunes_settings = NULL;
	plist_t min_itunes_version = NULL;
	char *udid_uppercase = NULL;

	/* get basic device information in one go */
	sid_device_get_value(sid_dev, NULL, NULL, &root_node);
	if (!root_node) {
		return NULL;
	}

	plist_t ret = plist_new_dict();

	/* get iTunes settings */
	sid_device_get_value(sid_dev, "com.apple.iTunes", NULL, &itunes_settings);

	/* get minimum iTunes version */
	sid_device_get_value(sid_dev, "com.apple.mobile.iTunes", "MinITunesVersion", &min_itunes_version);

	/* get a list of installed user applications */
	plist_t app_dict = plist_new_dict();
	plist_t installed_apps = plist_new_array();
	instproxy_client_t ip = NULL;
	lockdownd_service_descriptor_t ip_service = NULL;
	if (sid_device_take_service(sid_dev, "com.apple.mobile.installation_proxy", 0, &ip_service) == SID_E_SUCCESS
	    && ip_service && ip_service->port
	    && instproxy_client_new(sid_device_native(sid_dev), ip_service, &ip) == INSTPROXY_E_SUCCESS) {
		plist_t client_opts = instproxy_client_options_new();
		instproxy_client_options_add(client_opts, "ApplicationType", "User", NULL);
		instproxy_client_options_set_return_attributes(client_opts, "CFBundleIdentifier", "ApplicationSINF", "iTunesMetadata", NULL);

		plist_t apps = NULL;
		instproxy_browse(ip, client_opts, &apps);

		sbservices_client_t sbs = NULL;
		lockdownd_service_descriptor_t sbs_service = NULL;
		if (sid_device_take_service(sid_dev, SBSERVICES_SERVICE_NAME, 0, &sbs_service) != SID_E_SUCCESS
		    || !sbs_service || !sbs_service->port
		    || sbservices_client_new(sid_device_native(sid_dev), sbs_service, &sbs) != SBSERVICES_E_SUCCESS) {
			sid_log_printf(2, "Couldn't establish sbservices connection. Continuing anyway.\n");
		}
		if (sbs_service) {
			lockdownd_service_descriptor_free(sbs_service);
		}

		if (apps && (plist_get_node_type(apps) == PLIST_ARRAY)) {
			uint32_t app_count = plist_array_get_size(apps);
			uint32_t i;
			for (i = 0; i < app_count; i++) {
				plist_t app_entry = plist_array_get_item(apps, i);
				plist_t bundle_id = plist_dict_get_item(app_entry, "CFBundleIdentifier");
				if (bundle_id) {
					char *bundle_id_str = NULL;
					plist_array_append_item(installed_apps, plist_copy(bundle_id));

					plist_get_string_val(bundle_id, &bundle_id_str);
					plist_t sinf = plist_dict_get_item(app_entry, "ApplicationSINF");
					plist_t meta = plist_dict_get_item(app_entry, "iTunesMetadata");
					if (sinf && meta) {
						plist_t adict = plist_new_dict();
						plist_dict_set_item(adict, "ApplicationSINF", plist_copy(sinf));
						if (sbs) {
							char *pngdata = NULL;
							uint64_t pngsize = 0;
							sbservices_get_icon_pngdata(sbs, bundle_id_str, &pngdata, &pngsize);
							if (pngdata) {
								plist_dict_set_item(adict, "PlaceholderIcon", plist_new_data(pngdata, pngsize));
								free(pngdata);
							}
						}
						plist_dict_set_item(adict, "iTunesMetadata", plist_copy(meta));
						plist_dict_set_item(app_dict, bundle_id_str, adict);
					}
					free(bundle_id_str);
				}
			}
		}
		plist_free(apps);

		if (sbs) {
			sbservices_client_free(sbs);
		}

		instproxy_client_options_free(client_opts);

		instproxy_client_free(ip);
	}
	if (ip_service) {
		lockdownd_service_descriptor_free(ip_service);
	}

	/* Applications */
	plist_dict_set_item(ret, "Applications", app_dict);

	/* set fields we understand */
	value_node = plist_dict_get_item(root_node, "BuildVersion");
	plist_dict_set_item(ret, "Build Version", value_node ? plist_copy(value_node) : plist_new_string(""));

	value_node = plist_dict_get_item(root_node, "DeviceName");
	plist_dict_set_item(ret, "Device Name", value_node ? plist_copy(value_node) : plist_new_string(""));
	plist_dict_set_item(ret, "Display Name", value_node ? plist_copy(value_node) : plist_new_string(""));

	char *uuid = get_uuid();
	plist_dict_set_item(ret, "GUID", plist_new_string(uuid));
	free(uuid);

	value_node = plist_dict_get_item(root_node, "IntegratedCircuitCardIdentity");
	if (value_node)
		plist_dict_set_item(ret, "ICCID", plist_copy(value_node));

	value_node = plist_dict_get_item(root_node, "InternationalMobileEquipmentIdentity");
	if (value_node)
		plist_dict_set_item(ret, "IMEI", plist_copy(value_node));

	/* Installed Applications */
	plist_dict_set_item(ret, "Installed Applications", installed_apps);

	plist_dict_set_item(ret, "Last Backup Date",
#ifdef HAVE_PLIST_UNIX_DATE
		plist_new_unix_date(time(NULL))
#else
		plist_new_date(time(NULL) - MAC_EPOCH, 0)
#endif
	);

	value_node = plist_dict_get_item(root_node, "MobileEquipmentIdentifier");
	if (value_node)
		plist_dict_set_item(ret, "MEID", plist_copy(value_node));

	value_node = plist_dict_get_item(root_node, "PhoneNumber");
	if (value_node && (plist_get_node_type(value_node) == PLIST_STRING)) {
		plist_dict_set_item(ret, "Phone Number", plist_copy(value_node));
	}

	/* FIXME Product Name */

	value_node = plist_dict_get_item(root_node, "ProductType");
	plist_dict_set_item(ret, "Product Type", value_node ? plist_copy(value_node) : plist_new_string(""));

	value_node = plist_dict_get_item(root_node, "ProductVersion");
	plist_dict_set_item(ret, "Product Version", value_node ? plist_copy(value_node) : plist_new_string(""));

	value_node = plist_dict_get_item(root_node, "SerialNumber");
	plist_dict_set_item(ret, "Serial Number", value_node ? plist_copy(value_node) : plist_new_string(""));

	/* FIXME Sync Settings? */

	value_node = plist_dict_get_item(root_node, "UniqueDeviceID");
	plist_dict_set_item(ret, "Target Identifier", plist_new_string(udid));

	plist_dict_set_item(ret, "Target Type", plist_new_string("Device"));

	/* uppercase */
	udid_uppercase = string_toupper((char*)udid);
	plist_dict_set_item(ret, "Unique Identifier", plist_new_string(udid_uppercase));
	free(udid_uppercase);

	char *data_buf = NULL;
	uint64_t data_size = 0;
	mobilebackup_afc_get_file_contents(afc, "/Books/iBooksData2.plist", &data_buf, &data_size);
	if (data_buf) {
		plist_dict_set_item(ret, "iBooks Data 2", plist_new_data(data_buf, data_size));
		free(data_buf);
	}

	plist_t files = plist_new_dict();
	const char *itunesfiles[] = {
		"ApertureAlbumPrefs",
		"IC-Info.sidb",
		"IC-Info.sidv",
		"PhotosFolderAlbums",
		"PhotosFolderName",
		"PhotosFolderPrefs",
		"VoiceMemos.plist",
		"iPhotoAlbumPrefs",
		"iTunesApplicationIDs",
		"iTunesPrefs",
		"iTunesPrefs.plist",
		NULL
	};
	int i = 0;
	for (i = 0; itunesfiles[i]; i++) {
		data_buf = NULL;
		data_size = 0;
		char *fname = (char*)malloc(strlen("/iTunes_Control/iTunes/") + strlen(itunesfiles[i]) + 1);
		strcpy(fname, "/iTunes_Control/iTunes/");
		strcat(fname, itunesfiles[i]);
		mobilebackup_afc_get_file_contents(afc, fname, &data_buf, &data_size);
		free(fname);
		if (data_buf) {
			plist_dict_set_item(files, itunesfiles[i], plist_new_data(data_buf, data_size));
			free(data_buf);
		}
	}
	plist_dict_set_item(ret, "iTunes Files", files);

	plist_dict_set_item(ret, "iTunes Settings", itunes_settings ? plist_copy(itunes_settings) : plist_new_dict());

	/* since we usually don't have iTunes, let's get the minimum required iTunes version from the device */
	if (min_itunes_version) {
		plist_dict_set_item(ret, "iTunes Version", plist_copy(min_itunes_version));
	} else {
		plist_dict_set_item(ret, "iTunes Version", plist_new_string("10.0.1"));
	}

	plist_free(itunes_settings);
	plist_free(min_itunes_version);
	plist_free(root_node);

	return ret;
}

static int write_restore_applications(plist_t info_plist, afc_client_t afc)
{
	int res = -1;
	uint64_t restore_applications_file = 0;
	char * applications_plist_xml = NULL;
	uint32_t applications_plist_xml_length = 0;

	plist_t applications_plist = plist_dict_get_item(info_plist, "Applications");
	if (!applications_plist) {
		sid_log_printf(2, "No Applications in Info.plist, skipping creation of RestoreApplications.plist\n");
		return 0;
	}
	plist_to_xml(applications_plist, &applications_plist_xml, &applications_plist_xml_length);
	if (!applications_plist_xml) {
		sid_log_printf(0, "Error preparing RestoreApplications.plist\n");
		goto leave;
	}

	afc_error_t afc_err = 0;
	afc_err = afc_make_directory(afc, "/iTunesRestore");
	if (afc_err != AFC_E_SUCCESS) {
		sid_log_printf(0, "Error creating directory /iTunesRestore, error code %d\n", afc_err);
		goto leave;
	}

	afc_err = afc_file_open(afc, "/iTunesRestore/RestoreApplications.plist", AFC_FOPEN_WR, &restore_applications_file);
	if (afc_err != AFC_E_SUCCESS  || !restore_applications_file) {
		sid_log_printf(0, "Error creating /iTunesRestore/RestoreApplications.plist, error code %d\n", afc_err);
		goto leave;
	}

	uint32_t bytes_written = 0;
	afc_err = afc_file_write(afc, restore_applications_file, applications_plist_xml, applications_plist_xml_length, &bytes_written);
	if (afc_err != AFC_E_SUCCESS  || bytes_written != applications_plist_xml_length) {
		sid_log_printf(0, "Error writing /iTunesRestore/RestoreApplications.plist, error code %d, wrote %u of %u bytes\n", afc_err, bytes_written, applications_plist_xml_length);
		goto leave;
	}

	afc_err = afc_file_close(afc, restore_applications_file);
	restore_applications_file = 0;
	if (afc_err != AFC_E_SUCCESS) {
		goto leave;
	}
	/* success */
	res = 0;

leave:
	free(applications_plist_xml);

	if (restore_applications_file) {
		afc_file_close(afc, restore_applications_file);
		restore_applications_file = 0;
	}

	return res;
}

static int mb2_status_check_snapshot_state(const char *path, const char *udid, const char *matches)
{
	int ret = 0;
	plist_t status_plist = NULL;
	char *file_path = string_build_path(path, udid, "Status.plist", NULL);

	plist_read_from_file(file_path, &status_plist, NULL);
	free(file_path);
	if (!status_plist) {
		sid_log_printf(2, "Could not read Status.plist!\n");
		return ret;
	}
	plist_t node = plist_dict_get_item(status_plist, "SnapshotState");
	if (node && (plist_get_node_type(node) == PLIST_STRING)) {
		char* sval = NULL;
		plist_get_string_val(node, &sval);
		if (sval) {
			ret = (strcmp(sval, matches) == 0) ? 1 : 0;
			free(sval);
		}
	} else {
		sid_log_printf(2, "%s: ERROR could not get SnapshotState key from Status.plist!\n", __func__);
	}
	plist_free(status_plist);
	return ret;
}

static void do_post_notification(sid_device_t *sid_dev, const char *notification)
{
	lockdownd_service_descriptor_t service = NULL;
	np_client_t np = NULL;
	sid_error_t error;

	if (!sid_dev) {
		return;
	}
	error = sid_device_take_service(sid_dev, NP_SERVICE_NAME, 0, &service);
	if (error == SID_E_SUCCESS && service && service->port) {
		if (np_client_new(sid_device_native(sid_dev), service, &np) == NP_E_SUCCESS && np) {
			np_post_notification(np, notification);
			np_client_free(np);
		}
	} else {
		sid_log_printf(0, "ERROR: Could not start service %s\n", NP_SERVICE_NAME);
	}

	if (service) {
		lockdownd_service_descriptor_free(service);
		service = NULL;
	}
}

static void print_progress(uint64_t current, uint64_t total)
{
	double progress;

	if (total == 0) {
		return;
	}
	progress = ((double)current / (double)total) * 100.0;
	/* `current`/`total` are the bytes of ONE upload batch, not of the backup:
	 * this is transfer detail for the log only. The percentage the host shows
	 * comes from the device's overall value (overall_progress). */
	PRINT_VERBOSE(2, "Receiving batch: %.1f%%\n", progress);
}

static void mb2_set_overall_progress(double progress)
{
	if (progress > 0.0)
		overall_progress = progress;
}

static void mb2_set_overall_progress_from_message(plist_t message, char* identifier)
{
	plist_t node = NULL;
	double progress = 0.0;

	if (!strcmp(identifier, "DLMessageDownloadFiles")) {
		node = plist_array_get_item(message, 3);
	} else if (!strcmp(identifier, "DLMessageUploadFiles")) {
		node = plist_array_get_item(message, 2);
	} else if (!strcmp(identifier, "DLMessageMoveFiles") || !strcmp(identifier, "DLMessageMoveItems")) {
		node = plist_array_get_item(message, 3);
	} else if (!strcmp(identifier, "DLMessageRemoveFiles") || !strcmp(identifier, "DLMessageRemoveItems")) {
		node = plist_array_get_item(message, 3);
	}

	if (node != NULL) {
		plist_get_real_val(node, &progress);
		mb2_set_overall_progress(progress);
	}
}

static void mb2_multi_status_add_file_error(plist_t status_dict, const char *path, int error_code, const char *error_message)
{
	if (!status_dict) return;
	plist_t filedict = plist_new_dict();
	plist_dict_set_item(filedict, "DLFileErrorString", plist_new_string(error_message));
	plist_dict_set_item(filedict, "DLFileErrorCode", plist_new_uint(error_code));
	plist_dict_set_item(status_dict, path, filedict);
}

static int errno_to_device_error(int errno_value)
{
	switch (errno_value) {
		case ENOENT:
			return -6;
		case EEXIST:
			return -7;
		case ENOTDIR:
			return -8;
		case EISDIR:
			return -9;
		case ELOOP:
			return -10;
		case EIO:
			return -11;
		case ENOSPC:
			return -15;
		default:
			return -1;
	}
}

static int mb2_handle_send_file(mobilebackup2_client_t mobilebackup2, const char *backup_dir, const char *path, plist_t *errplist)
{
	uint32_t nlen = 0;
	uint32_t pathlen = strlen(path);
	uint32_t bytes = 0;
	char *localfile = string_build_path(backup_dir, path, NULL);
	char *buf = malloc(FILE_TRANSFER_BUFFER_SIZE);
#ifdef _WIN32
	struct _stati64 fst;
#else
	struct stat fst;
#endif

	FILE *f = NULL;
	uint32_t slen = 0;
	int errcode = -1;
	int result = -1;
	uint32_t length;
#ifdef _WIN32
	uint64_t total;
	uint64_t sent;
#else
	off_t total;
	off_t sent;
#endif

	mobilebackup2_error_t err;

	if (!buf) {
		sid_log_printf(0, "%s: Out of memory\n", __func__);
		free(localfile);
		return -1;
	}

	/* send path length */
	nlen = htobe32(pathlen);
	err = mobilebackup2_send_raw(mobilebackup2, (const char*)&nlen, sizeof(nlen), &bytes);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		goto leave_proto_err;
	}
	if (bytes != (uint32_t)sizeof(nlen)) {
		err = MOBILEBACKUP2_E_MUX_ERROR;
		goto leave_proto_err;
	}

	/* send path */
	err = mobilebackup2_send_raw(mobilebackup2, path, pathlen, &bytes);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		goto leave_proto_err;
	}
	if (bytes != pathlen) {
		err = MOBILEBACKUP2_E_MUX_ERROR;
		goto leave_proto_err;
	}

#ifdef _WIN32
	if (_stati64(localfile, &fst) < 0)
#else
	if (stat(localfile, &fst) < 0)
#endif
	{
		if (errno != ENOENT)
			sid_log_printf(2, "%s: stat failed on '%s': %d\n", __func__, localfile, errno);
		errcode = errno;
		goto leave;
	}

	total = fst.st_size;

	char *format_size = string_format_size(total);
	PRINT_VERBOSE(1, "Sending '%s' (%s)\n", path, format_size);
	free(format_size);

	if (total == 0) {
		errcode = 0;
		goto leave;
	}

	f = fopen(localfile, "rb");
	if (!f) {
		sid_log_printf(2, "%s: Error opening local file '%s': %d\n", __func__, localfile, errno);
		errcode = errno;
		goto leave;
	}
	setvbuf(f, NULL, _IOFBF, FILE_TRANSFER_BUFFER_SIZE);

	sent = 0;
	do {
		length = ((total-sent) < (long long)FILE_TRANSFER_BUFFER_SIZE) ? (uint32_t)(total-sent) : (uint32_t)FILE_TRANSFER_BUFFER_SIZE;
		/* send data size (file size + 1) */
		nlen = htobe32(length+1);
		memcpy(buf, &nlen, sizeof(nlen));
		buf[4] = CODE_FILE_DATA;
		err = mobilebackup2_send_raw(mobilebackup2, (const char*)buf, 5, &bytes);
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			goto leave_proto_err;
		}
		if (bytes != 5) {
			goto leave_proto_err;
		}

		/* send file contents */
		size_t r = fread(buf, 1, length, f);
		if (r <= 0) {
			sid_log_printf(2, "%s: read error\n", __func__);
			errcode = errno;
			goto leave;
		}
		err = mobilebackup2_send_raw(mobilebackup2, buf, r, &bytes);
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			goto leave_proto_err;
		}
		if (bytes != (uint32_t)r) {
			sid_log_printf(0, "Error: sent only %d of %d bytes\n", bytes, (int)r);
			goto leave_proto_err;
		}
		sent += r;
	} while (sent < total);
	fclose(f);
	f = NULL;
	errcode = 0;

leave:
	if (errcode == 0) {
		result = 0;
		nlen = 1;
		nlen = htobe32(nlen);
		memcpy(buf, &nlen, 4);
		buf[4] = CODE_SUCCESS;
		mobilebackup2_send_raw(mobilebackup2, buf, 5, &bytes);
	} else {
		if (!*errplist) {
			*errplist = plist_new_dict();
		}
		char *errdesc = strerror(errcode);
		mb2_multi_status_add_file_error(*errplist, path, errno_to_device_error(errcode), errdesc);

		length = strlen(errdesc);
		nlen = htobe32(length+1);
		memcpy(buf, &nlen, 4);
		buf[4] = CODE_ERROR_LOCAL;
		slen = 5;
		memcpy(buf+slen, errdesc, length);
		slen += length;
		err = mobilebackup2_send_raw(mobilebackup2, (const char*)buf, slen, &bytes);
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(2, "could not send message\n");
		}
		if (bytes != slen) {
			sid_log_printf(2, "could only send %d from %d\n", bytes, slen);
		}
	}

leave_proto_err:
	if (f)
		fclose(f);
	free(localfile);
	free(buf);
	return result;
}

static void mb2_handle_send_files(mobilebackup2_client_t mobilebackup2, plist_t message, const char *backup_dir)
{
	uint32_t cnt;
	uint32_t i = 0;
	uint32_t sent;
	plist_t errplist = NULL;

	if (!message || (plist_get_node_type(message) != PLIST_ARRAY) || (plist_array_get_size(message) < 2) || !backup_dir) return;

	plist_t files = plist_array_get_item(message, 1);
	cnt = plist_array_get_size(files);

	for (i = 0; i < cnt; i++) {
		plist_t val = plist_array_get_item(files, i);
		if (plist_get_node_type(val) != PLIST_STRING) {
			continue;
		}
		char *str = NULL;
		plist_get_string_val(val, &str);
		if (!str)
			continue;

		if (mb2_handle_send_file(mobilebackup2, backup_dir, str, &errplist) < 0) {
			free(str);
			//sid_log_printf(0, "Error when sending file '%s' to device\n", str);
			// TODO: perhaps we can continue, we've got a multi status response?!
			break;
		}
		free(str);
	}

	/* send terminating 0 dword */
	uint32_t zero = 0;
	mobilebackup2_send_raw(mobilebackup2, (char*)&zero, 4, &sent);

	if (!errplist) {
		plist_t emptydict = plist_new_dict();
		mobilebackup2_send_status_response(mobilebackup2, 0, NULL, emptydict);
		plist_free(emptydict);
	} else {
		mobilebackup2_send_status_response(mobilebackup2, -13, "Multi status", errplist);
		plist_free(errplist);
	}
}

static int mb2_receive_filename(mobilebackup2_client_t mobilebackup2, char** filename)
{
	uint32_t nlen = 0;
	uint32_t rlen = 0;

	do {
		nlen = 0;
		rlen = 0;
		mobilebackup2_receive_raw(mobilebackup2, (char*)&nlen, 4, &rlen);
		nlen = be32toh(nlen);

		if ((nlen == 0) && (rlen == 4)) {
			// a zero length means no more files to receive
			return 0;
		}
		if (rlen == 0) {
			// device needs more time, waiting...
			continue;
		}
		if (nlen > 4096) {
			// filename length is too large
			sid_log_printf(0, "ERROR: %s: too large filename length (%d)!\n", __func__, nlen);
			return 0;
		}

		if (*filename != NULL) {
			free(*filename);
			*filename = NULL;
		}

		*filename = (char*)malloc(nlen+1);

		rlen = 0;
		mobilebackup2_receive_raw(mobilebackup2, *filename, nlen, &rlen);
		if (rlen != nlen) {
			sid_log_printf(0, "ERROR: %s: could not read filename\n", __func__);
			return 0;
		}

		char* p = *filename;
		p[rlen] = 0;

		break;
	} while(1 && !sid_cancelled());

	return nlen;
}

/* Backup metadata the host may never drop: the restore reads it directly. */
static int mb2_is_metadata_file(const char *file_name)
{
	const char *base;

	if (!file_name) {
		return 1;
	}
	base = strrchr(file_name, '/');
	base = base ? base + 1 : file_name;

	return (!strcmp(base, "Manifest.db") ||
	        !strcmp(base, "Manifest.plist") ||
	        !strcmp(base, "Manifest.mbdx") ||
	        !strcmp(base, "Info.plist") ||
	        !strcmp(base, "Status.plist"));
}

/* Create a zero-byte placeholder for a payload the keep-set filter drained.
 * The device still moves and validates its manifest entry, and a missing file
 * makes it fail with "Manifest references files not in backup". */
static void mb2_touch_placeholder(const char *path)
{
	char *copy;
	char *slash;
	FILE *fp;

	if (!path) {
		return;
	}
	copy = strdup(path);
	if (!copy) {
		return;
	}
	slash = strrchr(copy, '/');
	if (slash) {
		*slash = '\0';
		mkdir_with_parents(copy, 0755);
	}
	free(copy);
	fp = fopen(path, "wb");
	if (fp) {
		fclose(fp);
	}
}

static int mb2_handle_receive_files(mobilebackup2_client_t mobilebackup2, plist_t message, const char *backup_dir)
{
	uint64_t backup_real_size = 0;
	uint64_t backup_total_size = 0;
	uint32_t blocksize;
	uint32_t bdone;
	uint32_t rlen;
	uint32_t nlen = 0;
	uint32_t r;
	char *buf = NULL;
	char *fname = NULL;
	char *dname = NULL;
	char *bname = NULL;
	char code = 0;
	char last_code = 0;
	plist_t node = NULL;
	FILE *f = NULL;
	unsigned int file_count = 0;
	unsigned int skipped_count = 0;
	int keep_file = 1;
	int errcode = 0;
	char *errdesc = NULL;

	if (!message || (plist_get_node_type(message) != PLIST_ARRAY) || plist_array_get_size(message) < 4 || !backup_dir) return 0;

	buf = malloc(FILE_TRANSFER_BUFFER_SIZE);
	if (!buf) {
		sid_log_printf(0, "%s: Out of memory\n", __func__);
		return 0;
	}

	node = plist_array_get_item(message, 3);
	if (plist_get_node_type(node) == PLIST_UINT) {
		plist_get_uint_val(node, &backup_total_size);
	}
	if (backup_total_size > 0) {
		PRINT_VERBOSE(1, "Receiving files\n");
		sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "receiving files");
	}

	do {
		if (sid_cancelled())
			break;

		nlen = mb2_receive_filename(mobilebackup2, &dname);
		if (nlen == 0) {
			break;
		}

		nlen = mb2_receive_filename(mobilebackup2, &fname);
		if (!nlen) {
			break;
		}

		if (bname != NULL) {
			free(bname);
			bname = NULL;
		}

		bname = string_build_path(backup_dir, fname, NULL);

		keep_file = 1;
		if (g_options && g_options->filter && !mb2_is_metadata_file(fname)) {
			keep_file = g_options->filter(fname, dname ? dname : "",
			                              g_options->filter_user) ? 1 : 0;
			if (!keep_file) {
				skipped_count++;
			}
		}

		if (fname != NULL) {
			free(fname);
			fname = NULL;
		}

		r = 0;
		nlen = 0;
		mobilebackup2_receive_raw(mobilebackup2, (char*)&nlen, 4, &r);
		if (r != 4) {
			sid_log_printf(0, "ERROR: %s: could not receive code length!\n", __func__);
			break;
		}
		nlen = be32toh(nlen);

		last_code = code;
		code = 0;

		mobilebackup2_receive_raw(mobilebackup2, &code, 1, &r);
		if (r != 1) {
			sid_log_printf(0, "ERROR: %s: could not receive code!\n", __func__);
			break;
		}

		/* TODO remove this */
		if ((code != CODE_SUCCESS) && (code != CODE_FILE_DATA) && (code != CODE_ERROR_REMOTE)) {
			PRINT_VERBOSE(1, "Found new flag %02x\n", code);
		}

		if (keep_file) {
			remove_file(bname);
			f = fopen(bname, "wb");
			if (!f) {
				errcode = errno_to_device_error(errno);
				errdesc = strerror(errno);
				sid_log_printf(0, "Error opening '%s' for writing: %s\n", bname, errdesc);
				break;
			}
			setvbuf(f, NULL, _IOFBF, FILE_TRANSFER_BUFFER_SIZE);
		} else {
			mb2_touch_placeholder(bname);
		}
		while (code == CODE_FILE_DATA) {
			blocksize = nlen-1;
			bdone = 0;
			rlen = 0;
			while (bdone < blocksize) {
				if ((blocksize - bdone) < FILE_TRANSFER_BUFFER_SIZE) {
					rlen = blocksize - bdone;
				} else {
					rlen = FILE_TRANSFER_BUFFER_SIZE;
				}
				mobilebackup2_receive_raw(mobilebackup2, buf, rlen, &r);
				if ((int)r <= 0) {
					break;
				}
				if (f) {
					fwrite(buf, 1, r, f);
				}
				bdone += r;
			}
			if (bdone == blocksize) {
				backup_real_size += blocksize;
			}
			if (backup_total_size > 0) {
				print_progress(backup_real_size, backup_total_size);
			}
			if (quit_flag)
				break;
			nlen = 0;
			mobilebackup2_receive_raw(mobilebackup2, (char*)&nlen, 4, &r);
			nlen = be32toh(nlen);
			if (nlen > 0) {
				last_code = code;
				mobilebackup2_receive_raw(mobilebackup2, &code, 1, &r);
			} else {
				break;
			}
		}
		if (f) {
			fclose(f);
			f = NULL;
			file_count++;
		}
		if (nlen == 0) {
			break;
		}

		/* check if an error message was received */
		if (code == CODE_ERROR_REMOTE) {
			/* error message */
			char *msg = (char*)malloc(nlen);
			mobilebackup2_receive_raw(mobilebackup2, msg, nlen-1, &r);
			msg[r] = 0;
			/* If sent using CODE_FILE_DATA, end marker will be CODE_ERROR_REMOTE which is not an error! */
			if (last_code != CODE_FILE_DATA) {
				sid_log_printf(2, "\nReceived an error message from device: %s\n", msg);
			}
			free(msg);
		}
	} while (1);

	if (fname != NULL)
		free(fname);

	/* if there are leftovers to read, finish up cleanly */
	if ((int)nlen-1 > 0) {
		PRINT_VERBOSE(1, "\nDiscarding current data hunk.\n");
		fname = (char*)malloc(nlen-1);
		mobilebackup2_receive_raw(mobilebackup2, fname, nlen-1, &r);
		free(fname);
		remove_file(bname);
	}

	/* clean up */
	if (bname != NULL)
		free(bname);

	if (dname != NULL)
		free(dname);

	free(buf);

	if (skipped_count > 0) {
		sid_log_printf(1, "Backup filter skipped %u payload%s\n",
		               skipped_count, skipped_count == 1 ? "" : "s");
		sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "backup filter skipped");
	}

	plist_t empty_plist = plist_new_dict();
	mobilebackup2_send_status_response(mobilebackup2, errcode, errdesc, empty_plist);
	plist_free(empty_plist);

	return file_count;
}

static void mb2_handle_list_directory(mobilebackup2_client_t mobilebackup2, plist_t message, const char *backup_dir)
{
	if (!message || (plist_get_node_type(message) != PLIST_ARRAY) || plist_array_get_size(message) < 2 || !backup_dir) return;

	plist_t node = plist_array_get_item(message, 1);
	char *str = NULL;
	if (plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &str);
	}
	if (!str) {
		sid_log_printf(0, "ERROR: Malformed DLContentsOfDirectory message\n");
		// TODO error handling
		return;
	}

	char *path = string_build_path(backup_dir, str, NULL);
	free(str);

	plist_t dirlist = plist_new_dict();

	DIR* cur_dir = opendir(path);
	if (cur_dir) {
		struct dirent* ep;
		while ((ep = readdir(cur_dir))) {
			if ((strcmp(ep->d_name, ".") == 0) || (strcmp(ep->d_name, "..") == 0)) {
				continue;
			}
			char *fpath = string_build_path(path, ep->d_name, NULL);
			if (fpath) {
				plist_t fdict = plist_new_dict();
				struct stat st;
				stat(fpath, &st);
				const char *ftype = "DLFileTypeUnknown";
				if (S_ISDIR(st.st_mode)) {
					ftype = "DLFileTypeDirectory";
				} else if (S_ISREG(st.st_mode)) {
					ftype = "DLFileTypeRegular";
				}
				plist_dict_set_item(fdict, "DLFileType", plist_new_string(ftype));
				plist_dict_set_item(fdict, "DLFileSize", plist_new_uint(st.st_size));
				plist_dict_set_item(fdict, "DLFileModificationDate",
#ifdef HAVE_PLIST_UNIX_DATE
						    plist_new_unix_date(st.st_mtime)
#else
						    plist_new_date(st.st_mtime - MAC_EPOCH, 0)
#endif
				);

				plist_dict_set_item(dirlist, ep->d_name, fdict);
				free(fpath);
			}
		}
		closedir(cur_dir);
	}
	free(path);

	/* TODO error handling */
	mobilebackup2_error_t err = mobilebackup2_send_status_response(mobilebackup2, 0, NULL, dirlist);
	plist_free(dirlist);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		sid_log_printf(2, "Could not send status response, error %d\n", err);
	}
}

static void mb2_handle_make_directory(mobilebackup2_client_t mobilebackup2, plist_t message, const char *backup_dir)
{
	if (!message || (plist_get_node_type(message) != PLIST_ARRAY) || plist_array_get_size(message) < 2 || !backup_dir) return;

	plist_t dir = plist_array_get_item(message, 1);
	char *str = NULL;
	int errcode = 0;
	char *errdesc = NULL;
	plist_get_string_val(dir, &str);

	char *newpath = string_build_path(backup_dir, str, NULL);
	free(str);

	if (mkdir_with_parents(newpath, 0755) < 0) {
		errdesc = strerror(errno);
		if (errno != EEXIST) {
			sid_log_printf(2, "mkdir: %s (%d)\n", errdesc, errno);
		}
		errcode = errno_to_device_error(errno);
	}
	free(newpath);
	mobilebackup2_error_t err = mobilebackup2_send_status_response(mobilebackup2, errcode, errdesc, NULL);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		sid_log_printf(2, "Could not send status response, error %d\n", err);
	}
}

static void mb2_copy_file_by_path(const char *src, const char *dst)
{
	FILE *from, *to;
	char *buf;
	size_t length;

	buf = malloc(FILE_TRANSFER_BUFFER_SIZE);
	if (!buf) {
		sid_log_printf(0, "%s: Out of memory\n", __func__);
		return;
	}

	/* open source file */
	if ((from = fopen(src, "rb")) == NULL) {
		sid_log_printf(2, "Cannot open source path '%s'.\n", src);
		free(buf);
		return;
	}
	setvbuf(from, NULL, _IOFBF, FILE_TRANSFER_BUFFER_SIZE);

	/* open destination file */
	if ((to = fopen(dst, "wb")) == NULL) {
		sid_log_printf(2, "Cannot open destination file '%s'.\n", dst);
		fclose(from);
		free(buf);
		return;
	}
	setvbuf(to, NULL, _IOFBF, FILE_TRANSFER_BUFFER_SIZE);

	/* copy the file */
	while ((length = fread(buf, 1, FILE_TRANSFER_BUFFER_SIZE, from)) != 0) {
		fwrite(buf, 1, length, to);
	}

	free(buf);

	if(fclose(from) == EOF) {
		sid_log_printf(0, "Error closing source file.\n");
	}

	if(fclose(to) == EOF) {
		sid_log_printf(0, "Error closing destination file.\n");
	}
}

static void mb2_copy_directory_by_path(const char *src, const char *dst)
{
	if (!src || !dst) {
		return;
	}

	struct stat st;

	/* if src does not exist */
	if ((stat(src, &st) < 0) || !S_ISDIR(st.st_mode)) {
		sid_log_printf(0, "ERROR: Source directory does not exist '%s': %s (%d)\n", src, strerror(errno), errno);
		return;
	}

	/* if dst directory does not exist */
	if ((stat(dst, &st) < 0) || !S_ISDIR(st.st_mode)) {
		/* create it */
		if (mkdir_with_parents(dst, 0755) < 0) {
			sid_log_printf(0, "ERROR: Unable to create destination directory '%s': %s (%d)\n", dst, strerror(errno), errno);
			return;
		}
	}

	/* loop over src directory contents */
	DIR *cur_dir = opendir(src);
	if (cur_dir) {
		struct dirent* ep;
		while ((ep = readdir(cur_dir))) {
			if ((strcmp(ep->d_name, ".") == 0) || (strcmp(ep->d_name, "..") == 0)) {
				continue;
			}
			char *srcpath = string_build_path(src, ep->d_name, NULL);
			char *dstpath = string_build_path(dst, ep->d_name, NULL);
			if (srcpath && dstpath) {
				/* copy file */
				mb2_copy_file_by_path(srcpath, dstpath);
			}

			if (srcpath)
				free(srcpath);
			if (dstpath)
				free(dstpath);
		}
		closedir(cur_dir);
	}
}


/* ------------------------------------------------------------------ */
/* Public entry points                                                */
/* ------------------------------------------------------------------ */

static void backup2_free_string(char **value)
{
	if (*value) {
		free(*value);
		*value = NULL;
	}
}

/* The device's own ErrorDescription for the last failed DLMessageProcessMessage.
 * It carries the actionable text ("Find My iPhone must be turned off", ...),
 * which a caller has to be able to classify without scraping the log. */
static char g_device_error[512];

static void sid_record_device_error(const char *description)
{
	if (!description) {
		g_device_error[0] = 0;
		return;
	}
	strncpy(g_device_error, description, sizeof(g_device_error) - 1);
	g_device_error[sizeof(g_device_error) - 1] = 0;
}

static int sid_text_contains_ci(const char *haystack, const char *needle)
{
	size_t nlen;

	if (!haystack || !needle) {
		return 0;
	}
	nlen = strlen(needle);
	if (nlen == 0) {
		return 1;
	}
	for (; *haystack; haystack++) {
		size_t i;
		for (i = 0; i < nlen; i++) {
			char a = haystack[i];
			char b = needle[i];
			if (a >= 'A' && a <= 'Z') {
				a = (char)(a + ('a' - 'A'));
			}
			if (b >= 'A' && b <= 'Z') {
				b = (char)(b + ('a' - 'A'));
			}
			if (a != b) {
				break;
			}
			if (haystack[i] == '\0') {
				break;
			}
		}
		if (i == nlen) {
			return 1;
		}
	}
	return 0;
}

static sid_error_t sid_backup2_result(int result_code, sid_backup2_command_t command)
{
	const char *detail = g_device_error[0] ? ": " : "";
	const char *reason = g_device_error;
	int code = result_code < 0 ? -result_code : result_code;
	sid_error_t kind = SID_E_IO;
	const char *verb;

	if (result_code == 0) {
		return SID_E_SUCCESS;
	}
	if (sid_cancelled()) {
		return sid_fail(SID_E_CANCELLED, "the operation was cancelled");
	}
	if (result_code == -1) {
		kind = SID_E_CONNECTION;
	} else if (code == 1 && command == SID_BACKUP2_RESTORE) {
		kind = SID_E_CONNECTION;
	} else if (code == 208 ||
	           sid_text_contains_ci(reason, "PasswordProtected") ||
	           sid_text_contains_ci(reason, "device is locked") ||
	           sid_text_contains_ci(reason, "passcode")) {
		kind = SID_E_DEVICE_LOCKED;
	} else if (code == 105 ||
	           sid_text_contains_ci(reason, "not enough space") ||
	           sid_text_contains_ci(reason, "no space")) {
		kind = SID_E_NO_SPACE;
	}

	if (command == SID_BACKUP2_RESTORE) {
		verb = "restore failed";
	} else if (command == SID_BACKUP2_BACKUP) {
		verb = "backup failed";
	} else {
		verb = "backup2 operation failed";
	}
	return sid_fail(kind, "%s (device error code %d)%s%s", verb, code, detail, reason);
}

sid_error_t sid_backup2_run(const sid_backup2_options_t *options)
{
	int i = 0;
	char *udid = NULL;
	char *source_udid = NULL;
	lockdownd_service_descriptor_t service = NULL;
	int cmd = -1;
	int cmd_flags = 0;
	int is_full_backup = 0;
	int result_code = -1;
	const char *backup_directory = NULL;
	char *backup_password = NULL;
	char *newpw = NULL;
	struct stat st;
	plist_t node_tmp = NULL;
	plist_t info_plist = NULL;
	plist_t opts = NULL;

	sid_device_t *sid_dev = NULL;
	idevice_t device = NULL;
	afc_client_t afc = NULL;
	np_client_t np = NULL;
	mobilebackup2_client_t mobilebackup2 = NULL;
	mobilebackup2_error_t err;
	uint64_t lockfile = 0;
	uint8_t is_encrypted = 0;
	uint8_t willEncrypt = 0;
	int device_version = 0;
	char *info_path = NULL;
	int owns_device = 0;
	sid_error_t result = SID_E_UNKNOWN;

	if (!options) {
		return sid_fail(SID_E_INVALID_ARG, "sid_backup2_run: options is NULL");
	}
	if (g_running) {
		return sid_fail(SID_E_ALREADY_EXISTS, "another backup2 operation is already running");
	}

	g_options = (sid_backup2_options_t *)options;
	g_running = 1;
	verbose = options->verbose ? 2 : 1;
	quit_flag = 0;
	passcode_requested = 0;
	backup_domain_changed = 0;
	overall_progress = 0;
	progress_high_water = 0;
	sid_record_device_error(NULL);

	switch (options->command) {
	case SID_BACKUP2_BACKUP:
		cmd = CMD_BACKUP;
		if (options->force_full) {
			cmd_flags |= CMD_FLAG_FORCE_FULL_BACKUP;
		}
		break;
	case SID_BACKUP2_RESTORE:
		cmd = CMD_RESTORE;
		if (options->restore_system_files) {
			cmd_flags |= CMD_FLAG_RESTORE_SYSTEM_FILES;
		}
		if (options->no_reboot) {
			cmd_flags |= CMD_FLAG_RESTORE_NO_REBOOT;
		}
		if (options->copy_backup) {
			cmd_flags |= CMD_FLAG_RESTORE_COPY_BACKUP;
		}
		if (options->restore_settings) {
			cmd_flags |= CMD_FLAG_RESTORE_SETTINGS;
		}
		if (options->remove_items) {
			cmd_flags |= CMD_FLAG_RESTORE_REMOVE_ITEMS;
		}
		if (options->skip_apps) {
			cmd_flags |= CMD_FLAG_RESTORE_SKIP_APPS;
		}
		break;
	case SID_BACKUP2_INFO:
		cmd = CMD_INFO;
		break;
	case SID_BACKUP2_LIST:
		cmd = CMD_LIST;
		break;
	case SID_BACKUP2_UNBACK:
		cmd = CMD_UNBACK;
		break;
	case SID_BACKUP2_ENCRYPTION_ENABLE:
		cmd = CMD_CHANGEPW;
		cmd_flags |= CMD_FLAG_ENCRYPTION_ENABLE;
		break;
	case SID_BACKUP2_ENCRYPTION_DISABLE:
		cmd = CMD_CHANGEPW;
		cmd_flags |= CMD_FLAG_ENCRYPTION_DISABLE;
		break;
	case SID_BACKUP2_CHANGE_PASSWORD:
		cmd = CMD_CHANGEPW;
		cmd_flags |= CMD_FLAG_ENCRYPTION_CHANGEPW;
		break;
	case SID_BACKUP2_CLOUD_ENABLE:
		cmd = CMD_CLOUD;
		cmd_flags |= CMD_FLAG_CLOUD_ENABLE;
		break;
	case SID_BACKUP2_CLOUD_DISABLE:
		cmd = CMD_CLOUD;
		cmd_flags |= CMD_FLAG_CLOUD_DISABLE;
		break;
	default:
		result = sid_fail(SID_E_INVALID_ARG, "unknown backup2 command %d", (int)options->command);
		goto cleanup;
	}

	backup_directory = options->backup_directory;
	if (cmd == CMD_CHANGEPW || cmd == CMD_CLOUD) {
		if (!backup_directory) {
			backup_directory = ".this_folder_is_not_present_on_purpose";
		}
	} else {
		if (!backup_directory) {
			result = sid_fail(SID_E_INVALID_ARG, "no backup directory was given");
			goto cleanup;
		}
		if (stat(backup_directory, &st) != 0) {
			result = sid_fail(SID_E_NOT_FOUND, "backup directory \"%s\" does not exist",
			                  backup_directory);
			goto cleanup;
		}
	}

	/* Open (or adopt) the device handle. */
	if (options->device) {
		sid_dev = options->device;
		device = sid_device_native(sid_dev);
		if (!device) {
			result = sid_fail(SID_E_INVALID_ARG, "the supplied device handle is not open");
			goto cleanup;
		}
	} else {
		sid_error_t dev_error = sid_device_new(&sid_dev, options->udid, options->connection);
		if (dev_error != SID_E_SUCCESS) {
			result = sid_fail(dev_error, "no device found%s%s",
			                  options->udid ? " with udid " : "",
			                  options->udid ? options->udid : "");
			goto cleanup;
		}
		device = sid_device_native(sid_dev);
		owns_device = 1;
	}

	if (options->udid) {
		udid = strdup(options->udid);
	} else {
		char *native_udid = NULL;
		if (idevice_get_udid(device, &native_udid) != IDEVICE_E_SUCCESS || !native_udid) {
			result = sid_fail(SID_E_INVALID_CONF, "could not read the device UDID");
			goto cleanup;
		}
		udid = native_udid;
	}
	if (!udid) {
		result = sid_fail(SID_E_NO_MEMORY, "UDID allocation failed");
		goto cleanup;
	}

	source_udid = strdup(options->source_udid ? options->source_udid : udid);
	if (!source_udid) {
		result = sid_fail(SID_E_NO_MEMORY, "source UDID allocation failed");
		goto cleanup;
	}
	if (options->password) {
		backup_password = strdup(options->password);
	}
	if (options->new_password) {
		newpw = strdup(options->new_password);
	}

	if (cmd == CMD_CHANGEPW) {
		if ((cmd_flags & CMD_FLAG_ENCRYPTION_ENABLE) && !newpw) {
			result = sid_fail(SID_E_PASSWORD_REQUIRED,
			                  "a new backup password is required to enable encryption");
			goto cleanup;
		}
		if ((cmd_flags & CMD_FLAG_ENCRYPTION_DISABLE) && !backup_password) {
			result = sid_fail(SID_E_PASSWORD_REQUIRED,
			                  "the current backup password is required to disable encryption");
			goto cleanup;
		}
		if ((cmd_flags & CMD_FLAG_ENCRYPTION_CHANGEPW) && (!backup_password || !newpw)) {
			result = sid_fail(SID_E_PASSWORD_REQUIRED,
			                  "the old and the new backup password are required to change it");
			goto cleanup;
		}
	} else if (cmd != CMD_CLOUD) {
		info_path = string_build_path(backup_directory, source_udid, "Info.plist", NULL);
		if (!info_path) {
			result = sid_fail(SID_E_NO_MEMORY, "path allocation failed");
			goto cleanup;
		}
		if (cmd == CMD_RESTORE || cmd == CMD_UNBACK) {
			if (stat(info_path, &st) != 0) {
				result = sid_fail(SID_E_NOT_FOUND,
				                  "backup directory \"%s\" is invalid: no Info.plist for UDID %s",
				                  backup_directory, source_udid);
				goto cleanup;
			}
			{
				char *manifest_path = string_build_path(backup_directory, source_udid, "Manifest.plist", NULL);
				plist_t manifest_plist = NULL;

				plist_read_from_file(manifest_path, &manifest_plist, NULL);
				if (!manifest_plist) {
					free(manifest_path);
					result = sid_fail(SID_E_INVALID_CONF,
					                  "backup directory \"%s\" is invalid: no Manifest.plist for UDID %s",
					                  backup_directory, source_udid);
					goto cleanup;
				}
				node_tmp = plist_dict_get_item(manifest_plist, "IsEncrypted");
				if (node_tmp && (plist_get_node_type(node_tmp) == PLIST_BOOLEAN)) {
					plist_get_bool_val(node_tmp, &is_encrypted);
				}
				plist_free(manifest_plist);
				free(manifest_path);
			}
		}
		sid_log_printf(1, "Backup directory is \"%s\"\n", backup_directory);
	}

	if (cmd != CMD_CLOUD && is_encrypted) {
		sid_log_printf(1, "This is an encrypted backup.\n");
		if (!backup_password) {
			result = sid_fail(SID_E_PASSWORD_REQUIRED,
			                  "a backup password is required to restore an encrypted backup");
			goto cleanup;
		}
	}

	node_tmp = NULL;
	if (sid_device_get_value(sid_dev, "com.apple.mobile.backup", "WillEncrypt", &node_tmp) == SID_E_SUCCESS
	    && node_tmp) {
		if (plist_get_node_type(node_tmp) == PLIST_BOOLEAN) {
			plist_get_bool_val(node_tmp, &willEncrypt);
		}
		plist_free(node_tmp);
		node_tmp = NULL;
	}

	device_version = 0;
	if (sid_device_get_value(sid_dev, NULL, "ProductVersion", &node_tmp) == SID_E_SUCCESS
	    && node_tmp && plist_get_node_type(node_tmp) == PLIST_STRING) {
		char *version_text = NULL;
		int major = 0, minor = 0, patch = 0;
		plist_get_string_val(node_tmp, &version_text);
		if (version_text) {
			if (sscanf(version_text, "%d.%d.%d", &major, &minor, &patch) >= 2) {
				device_version = IDEVICE_DEVICE_VERSION(major, minor, patch);
			}
			free(version_text);
		}
	}
	plist_free(node_tmp);
	node_tmp = NULL;

	/* start notification_proxy */
	sid_error_t svc_error = sid_device_take_service(sid_dev, NP_SERVICE_NAME, 0, &service);
	if (svc_error == SID_E_SUCCESS && service && service->port) {
		np_client_new(device, service, &np);
		np_set_notify_callback(np, notify_cb, NULL);
		const char *noties[7] = {
			NP_SYNC_CANCEL_REQUEST,
			NP_SYNC_SUSPEND_REQUEST,
			NP_SYNC_RESUME_REQUEST,
			NP_BACKUP_DOMAIN_CHANGED,
			"com.apple.LocalAuthentication.ui.presented",
			"com.apple.LocalAuthentication.ui.dismissed",
			NULL
		};
		np_observe_notifications(np, noties);
	} else {
		sid_log_printf(0, "ERROR: Could not start service %s\n", NP_SERVICE_NAME);
		result = sid_fail(svc_error != SID_E_SUCCESS ? svc_error : SID_E_PROTOCOL,
		                  "could not start %s", NP_SERVICE_NAME);
		goto cleanup;
	}
	if (service) {
		lockdownd_service_descriptor_free(service);
		service = NULL;
	}

	if (cmd == CMD_BACKUP || cmd == CMD_RESTORE) {
		/* start AFC, we need this for the lock file */
		svc_error = sid_device_take_service(sid_dev, AFC_SERVICE_NAME, 0, &service);
		if (svc_error == SID_E_SUCCESS && service && service->port) {
			afc_client_new(device, service, &afc);
		} else {
			sid_log_printf(0, "ERROR: Could not start service %s\n", AFC_SERVICE_NAME);
			result = sid_fail(svc_error != SID_E_SUCCESS ? svc_error : SID_E_PROTOCOL,
			                  "could not start %s", AFC_SERVICE_NAME);
			goto cleanup;
		}
	}

	if (service) {
		lockdownd_service_descriptor_free(service);
		service = NULL;
	}

	/* start mobilebackup service and retrieve port */
	svc_error = sid_device_take_service(sid_dev, MOBILEBACKUP2_SERVICE_NAME, 1, &service);
	if (svc_error != SID_E_SUCCESS || !service || !service->port) {
		/* A fresh re-pair (the device wiped itself) carries no EscrowBag, so
		 * the escrow-bag start is refused. The service itself is still
		 * available; retry without the bag, like the desktop tools do. */
		if (service) {
			lockdownd_service_descriptor_free(service);
			service = NULL;
		}
		svc_error = sid_device_take_service(sid_dev, MOBILEBACKUP2_SERVICE_NAME, 0, &service);
	}
	if (svc_error != SID_E_SUCCESS || !service || !service->port) {
		sid_log_printf(0, "ERROR: Could not start service %s\n", MOBILEBACKUP2_SERVICE_NAME);
		result = sid_fail(svc_error != SID_E_SUCCESS ? svc_error : SID_E_PROTOCOL,
		                  "could not start %s", MOBILEBACKUP2_SERVICE_NAME);
		goto cleanup;
	}

	sid_log_printf(1, "Started \"%s\" service on port %d.\n", MOBILEBACKUP2_SERVICE_NAME, service->port);
	err = mobilebackup2_client_new(device, service, &mobilebackup2);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		/* Without this check the version exchange below runs on a NULL client
		 * and reports only its own MOBILEBACKUP2_E_INVALID_ARG (-1), hiding the
		 * real handshake error (-2 unexpected reply, -3 transport, -4 SSL,
		 * -5 timeout, -6 bad version, -256 device closed the connection). */
		sid_log_printf(0, "Could not create mobilebackup2 client, error code %d\n", err);
		result = sid_fail(SID_E_PROTOCOL,
		                  "Could not create mobilebackup2 client, error code %d", (int)err);
		goto cleanup;
	}

	lockdownd_service_descriptor_free(service);
	service = NULL;

	/* send Hello message */
	double local_versions[2] = {2.0, 2.1};
	double remote_version = 0.0;
	err = mobilebackup2_version_exchange(mobilebackup2, local_versions, 2, &remote_version);
	if (err != MOBILEBACKUP2_E_SUCCESS) {
		sid_log_printf(0, "Could not perform backup protocol version exchange, error code %d\n", err);
		result = sid_fail(SID_E_PROTOCOL,
		                  "backup protocol version exchange failed (%d)", (int)err);
		goto cleanup;
	}

	sid_log_printf(1, "Negotiated Protocol Version %.1f\n", remote_version);

	if (sid_cancelled()) {
		sid_log_printf(1, "Aborting as requested...\n");
		result = sid_fail(SID_E_CANCELLED, "the operation was cancelled");
		goto cleanup;
	}

	/* verify existing Info.plist */
	if (info_path && (stat(info_path, &st) == 0) && cmd != CMD_CLOUD) {
		sid_log_printf(1, "Reading Info.plist from backup.\n");
		plist_read_from_file(info_path, &info_plist, NULL);

		if (!info_plist) {
			sid_log_printf(0, "Could not read Info.plist\n");
			is_full_backup = 1;
		}
	} else {
		if (cmd == CMD_RESTORE) {
			sid_log_printf(0, "Aborting restore. Info.plist is missing.\n");
			result = sid_fail(SID_E_INVALID_CONF, "the backup is missing its Info.plist");
			goto cleanup;
		}
		is_full_backup = 1;
	}

	if (cmd == CMD_BACKUP || cmd == CMD_RESTORE) {
		do_post_notification(sid_dev, NP_SYNC_WILL_START);
		afc_file_open(afc, "/com.apple.itunes.lock_sync", AFC_FOPEN_RW, &lockfile);
	}
	if (lockfile) {
		afc_error_t aerr;
		do_post_notification(sid_dev, NP_SYNC_LOCK_REQUEST);
		for (i = 0; i < LOCK_ATTEMPTS; i++) {
			aerr = afc_file_lock(afc, lockfile, AFC_LOCK_EX);
			if (aerr == AFC_E_SUCCESS) {
				do_post_notification(sid_dev, NP_SYNC_DID_START);
				break;
			}
			if (aerr == AFC_E_OP_WOULD_BLOCK) {
				usleep(LOCK_WAIT);
				continue;
			}

			sid_log_printf(0, "ERROR: could not lock file! error code: %d\n", aerr);
			afc_file_close(afc, lockfile);
			lockfile = 0;
			result = sid_fail(SID_E_IO, "could not acquire the sync lock (error %d)", (int)aerr);
			goto cleanup;
		}
		if (i == LOCK_ATTEMPTS) {
			sid_log_printf(0, "ERROR: timeout while locking for sync\n");
			afc_file_close(afc, lockfile);
			lockfile = 0;
			result = sid_fail(SID_E_TIMEOUT, "timeout while waiting for the sync lock");
			goto cleanup;
		}
	}

	switch (cmd) {
	case CMD_CLOUD:
		opts = plist_new_dict();
		plist_dict_set_item(opts, "CloudBackupState", plist_new_bool(cmd_flags & CMD_FLAG_CLOUD_ENABLE ? 1 : 0));
		err = mobilebackup2_send_request(mobilebackup2, "EnableCloudBackup", udid, source_udid, opts);
		plist_free(opts);
		opts = NULL;
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(0, "Error setting cloud backup state on device, error code %d\n", err);
			result = sid_fail(SID_E_PROTOCOL, "could not change the cloud backup state (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_BACKUP:
		sid_log_printf(1, "Starting backup...\n");

		/* make sure backup device sub-directory exists */
		char *devbackupdir = string_build_path(backup_directory, source_udid, NULL);
		__mkdir(devbackupdir, 0755);
		free(devbackupdir);

		if (strcmp(source_udid, udid) != 0) {
			/* handle different source backup directory */
			devbackupdir = string_build_path(backup_directory, udid, NULL);
			__mkdir(devbackupdir, 0755);
			free(devbackupdir);

			free(info_path);
			info_path = string_build_path(backup_directory, udid, "Info.plist", NULL);
		}

		if (info_plist) {
			plist_free(info_plist);
			info_plist = NULL;
		}
		if (options->factory_info) {
			info_plist = plist_copy(options->factory_info);
		} else {
			info_plist = mobilebackup_factory_info_plist_new(udid, sid_dev, afc);
		}
		if (!info_plist) {
			sid_log_printf(0, "Failed to generate Info.plist - aborting\n");
			result = sid_fail(SID_E_IO, "could not generate the backup Info.plist");
			goto cleanup;
		}
		remove_file(info_path);
		plist_write_to_file(info_plist, info_path, PLIST_FORMAT_XML, 0);
		free(info_path);
		info_path = NULL;

		plist_free(info_plist);
		info_plist = NULL;

		if (cmd_flags & CMD_FLAG_FORCE_FULL_BACKUP) {
			sid_log_printf(1, "Enforcing full backup from device.\n");
			opts = plist_new_dict();
			plist_dict_set_item(opts, "ForceFullBackup", plist_new_bool(1));
		}
		if (willEncrypt) {
			sid_log_printf(1, "Backup will be encrypted.\n");
		} else {
			sid_log_printf(1, "Backup will be unencrypted.\n");
		}
		sid_log_printf(1, "Requesting backup from device...\n");
		err = mobilebackup2_send_request(mobilebackup2, "Backup", udid, source_udid, opts);
		if (opts) {
			plist_free(opts);
			opts = NULL;
		}
		if (err == MOBILEBACKUP2_E_SUCCESS) {
			if (is_full_backup) {
				sid_log_printf(1, "Full backup mode.\n");
			} else {
				sid_log_printf(1, "Incremental backup mode.\n");
			}
			if (device_version >= IDEVICE_DEVICE_VERSION(16, 1, 0)) {
				int retries = 20;
				while (retries-- > 0 && !passcode_requested) {
					usleep(100000);
				}
				if (passcode_requested) {
					sid_log_printf(1, "*** Waiting for passcode to be entered on the device ***\n");
					sid_emit_event(SID_BACKUP2_EVENT_AUTH_PRESENTED, "waiting");
				}
			}
		} else {
			if (err == MOBILEBACKUP2_E_BAD_VERSION) {
				sid_log_printf(0, "ERROR: Could not start backup process: backup protocol version mismatch!\n");
			} else if (err == MOBILEBACKUP2_E_REPLY_NOT_OK) {
				sid_log_printf(0, "ERROR: Could not start backup process: device refused to start the backup process.\n");
			} else {
				sid_log_printf(0, "ERROR: Could not start backup process: unspecified error occurred\n");
			}
			result = sid_fail(SID_E_PROTOCOL, "the device refused to start the backup (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_RESTORE:
		if (!mb2_status_check_snapshot_state(backup_directory, source_udid, "finished")) {
			sid_log_printf(0, "ERROR: Cannot ensure we restore from a successful backup. Aborting.\n");
			result = sid_fail(SID_E_INVALID_CONF,
			                  "the backup is not in a finished state; restore it from a completed backup");
			goto cleanup;
		}

		sid_log_printf(1, "Starting Restore...\n");

		opts = plist_new_dict();
		plist_dict_set_item(opts, "RestoreSystemFiles", plist_new_bool(cmd_flags & CMD_FLAG_RESTORE_SYSTEM_FILES));
		sid_log_printf(1, "Restoring system files: %s\n", (cmd_flags & CMD_FLAG_RESTORE_SYSTEM_FILES ? "Yes" : "No"));
		if (cmd_flags & CMD_FLAG_RESTORE_NO_REBOOT) {
			plist_dict_set_item(opts, "RestoreShouldReboot", plist_new_bool(0));
		}
		sid_log_printf(1, "Rebooting after restore: %s\n", (cmd_flags & CMD_FLAG_RESTORE_NO_REBOOT ? "No" : "Yes"));
		if ((cmd_flags & CMD_FLAG_RESTORE_COPY_BACKUP) == 0) {
			plist_dict_set_item(opts, "RestoreDontCopyBackup", plist_new_bool(1));
		}
		sid_log_printf(1, "Don't copy backup: %s\n", ((cmd_flags & CMD_FLAG_RESTORE_COPY_BACKUP) == 0 ? "Yes" : "No"));
		plist_dict_set_item(opts, "RestorePreserveSettings", plist_new_bool((cmd_flags & CMD_FLAG_RESTORE_SETTINGS) == 0));
		sid_log_printf(1, "Preserve settings of device: %s\n", ((cmd_flags & CMD_FLAG_RESTORE_SETTINGS) == 0 ? "Yes" : "No"));
		plist_dict_set_item(opts, "RemoveItemsNotRestored", plist_new_bool(cmd_flags & CMD_FLAG_RESTORE_REMOVE_ITEMS));
		sid_log_printf(1, "Remove items that are not restored: %s\n", ((cmd_flags & CMD_FLAG_RESTORE_REMOVE_ITEMS) ? "Yes" : "No"));
		if (backup_password != NULL) {
			plist_dict_set_item(opts, "Password", plist_new_string(backup_password));
		}
		sid_log_printf(1, "Backup password: %s\n", (backup_password == NULL ? "No" : "Yes"));

		if (cmd_flags & CMD_FLAG_RESTORE_SKIP_APPS) {
			sid_log_printf(1, "Not writing RestoreApplications.plist - apps will not be re-installed after restore\n");
		} else {
			if (write_restore_applications(info_plist, afc) < 0) {
				plist_free(opts);
				opts = NULL;
				result = sid_fail(SID_E_IO, "could not write RestoreApplications.plist");
				goto cleanup;
			}
			sid_log_printf(1, "Wrote RestoreApplications.plist\n");
		}

		err = mobilebackup2_send_request(mobilebackup2, "Restore", udid, source_udid, opts);
		plist_free(opts);
		opts = NULL;
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			if (err == MOBILEBACKUP2_E_BAD_VERSION) {
				sid_log_printf(0, "ERROR: Could not start restore process: backup protocol version mismatch!\n");
			} else if (err == MOBILEBACKUP2_E_REPLY_NOT_OK) {
				sid_log_printf(0, "ERROR: Could not start restore process: device refused to start the restore process.\n");
			} else {
				sid_log_printf(0, "ERROR: Could not start restore process: unspecified error occurred\n");
			}
			result = sid_fail(SID_E_PROTOCOL, "the device refused to start the restore (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_INFO:
		sid_log_printf(1, "Requesting backup info from device...\n");
		err = mobilebackup2_send_request(mobilebackup2, "Info", udid, source_udid, NULL);
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(0, "Error requesting backup info from device, error code %d\n", err);
			result = sid_fail(SID_E_PROTOCOL, "could not request backup info (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_LIST:
		sid_log_printf(1, "Requesting backup list from device...\n");
		err = mobilebackup2_send_request(mobilebackup2, "List", udid, source_udid, NULL);
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(0, "Error requesting backup list from device, error code %d\n", err);
			result = sid_fail(SID_E_PROTOCOL, "could not request the backup list (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_UNBACK:
		sid_log_printf(1, "Starting to unpack backup...\n");
		if (backup_password != NULL) {
			opts = plist_new_dict();
			plist_dict_set_item(opts, "Password", plist_new_string(backup_password));
		}
		sid_log_printf(1, "Backup password: %s\n", (backup_password == NULL ? "No" : "Yes"));
		err = mobilebackup2_send_request(mobilebackup2, "Unback", udid, source_udid, opts);
		if (backup_password != NULL) {
			plist_free(opts);
			opts = NULL;
		}
		if (err != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(0, "Error requesting unback operation from device, error code %d\n", err);
			result = sid_fail(SID_E_PROTOCOL, "could not unpack the backup (%d)", (int)err);
			goto cleanup;
		}
		break;
	case CMD_CHANGEPW:
		opts = plist_new_dict();
		plist_dict_set_item(opts, "TargetIdentifier", plist_new_string(udid));
		if (cmd_flags & CMD_FLAG_ENCRYPTION_ENABLE) {
			if (willEncrypt) {
				sid_log_printf(0, "ERROR: Backup encryption is already enabled. Aborting.\n");
				result = sid_fail(SID_E_ALREADY_EXISTS, "backup encryption is already enabled");
				plist_free(opts);
				goto cleanup;
			}
		} else if (cmd_flags & CMD_FLAG_ENCRYPTION_DISABLE) {
			if (!willEncrypt) {
				sid_log_printf(0, "ERROR: Backup encryption is not enabled. Aborting.\n");
				result = sid_fail(SID_E_INVALID_CONF, "backup encryption is not enabled");
				plist_free(opts);
				goto cleanup;
			}
		} else if (cmd_flags & CMD_FLAG_ENCRYPTION_CHANGEPW) {
			if (!willEncrypt) {
				sid_log_printf(0, "ERROR: Backup encryption is not enabled so can't change password. Aborting.\n");
				result = sid_fail(SID_E_INVALID_CONF, "backup encryption is not enabled");
				plist_free(opts);
				goto cleanup;
			}
		}
		if (newpw) {
			plist_dict_set_item(opts, "NewPassword", plist_new_string(newpw));
		}
		if (backup_password) {
			plist_dict_set_item(opts, "OldPassword", plist_new_string(backup_password));
		}
		if (newpw || backup_password) {
			mobilebackup2_send_message(mobilebackup2, "ChangePassword", opts);
			uint8_t passcode_hint = 0;
			if (device_version >= IDEVICE_DEVICE_VERSION(13, 0, 0)) {
				diagnostics_relay_client_t diag = NULL;
				if (diagnostics_relay_client_start_service(device, &diag, SID_BACKUP2_LABEL) == DIAGNOSTICS_RELAY_E_SUCCESS) {
					plist_t dict = NULL;
					plist_t keys = plist_new_array();
					plist_array_append_item(keys, plist_new_string("PasswordConfigured"));
					if (diagnostics_relay_query_mobilegestalt(diag, keys, &dict) == DIAGNOSTICS_RELAY_E_SUCCESS) {
						plist_t node = plist_access_path(dict, 2, "MobileGestalt", "PasswordConfigured");
						plist_get_bool_val(node, &passcode_hint);
					}
					plist_free(keys);
					plist_free(dict);
					diagnostics_relay_goodbye(diag);
					diagnostics_relay_client_free(diag);
				}
			}
			if (passcode_hint) {
				if (cmd_flags & CMD_FLAG_ENCRYPTION_CHANGEPW) {
					sid_log_printf(1, "Please confirm changing the backup password by entering the passcode on the device.\n");
				} else if (cmd_flags & CMD_FLAG_ENCRYPTION_ENABLE) {
					sid_log_printf(1, "Please confirm enabling the backup encryption by entering the passcode on the device.\n");
				} else if (cmd_flags & CMD_FLAG_ENCRYPTION_DISABLE) {
					sid_log_printf(1, "Please confirm disabling the backup encryption by entering the passcode on the device.\n");
				}
			}
		} else {
			result = sid_fail(SID_E_PASSWORD_REQUIRED, "a backup password is required");
			plist_free(opts);
			goto cleanup;
		}
		plist_free(opts);
		opts = NULL;
		break;
	default:
		break;
	}

	/* reset operation success status */
	int operation_ok = 0;
	plist_t message = NULL;

	mobilebackup2_error_t mberr;
	char *dlmsg = NULL;
	int file_count = 0;
	int errcode = 0;
	const char *errdesc = NULL;
	int progress_finished = 0;

	/* process series of DLMessage* operations */
	do {
		free(dlmsg);
		dlmsg = NULL;
		mberr = mobilebackup2_receive_message(mobilebackup2, &message, &dlmsg);
		if (mberr == MOBILEBACKUP2_E_RECEIVE_TIMEOUT) {
			sid_log_printf(2, "Device is not ready yet, retrying...\n");
			sid_emit_event(SID_BACKUP2_EVENT_WAITING, "device not ready");
			goto files_out;
		} else if (mberr != MOBILEBACKUP2_E_SUCCESS) {
			sid_log_printf(0, "ERROR: Could not receive from mobilebackup2 (%d)\n", mberr);
			operation_ok = 0;
			result_code = -1;
			break;
		}

		if (!strcmp(dlmsg, "DLMessageDownloadFiles")) {
			mb2_set_overall_progress_from_message(message, dlmsg);
			mb2_handle_send_files(mobilebackup2, message, backup_directory);
		} else if (!strcmp(dlmsg, "DLMessageUploadFiles")) {
			mb2_set_overall_progress_from_message(message, dlmsg);
			file_count += mb2_handle_receive_files(mobilebackup2, message, backup_directory);
		} else if (!strcmp(dlmsg, "DLMessageGetFreeDiskSpace")) {
			uint64_t freespace = 0;
			uint64_t free_bytes = 0;
			uint64_t total_bytes = 0;
			int res = -1;
#ifdef _WIN32
			ULARGE_INTEGER free_avail, total_avail;
			if (GetDiskFreeSpaceEx(backup_directory, &free_avail, &total_avail, NULL)) {
				free_bytes = (uint64_t)free_avail.QuadPart;
				total_bytes = (uint64_t)total_avail.QuadPart;
				res = 0;
			}
#else
			struct statvfs fs;
			memset(&fs, '\0', sizeof(fs));
			res = statvfs(backup_directory, &fs);
			if (res == 0) {
				free_bytes = (uint64_t)fs.f_bavail * (uint64_t)fs.f_frsize;
				total_bytes = (uint64_t)fs.f_blocks * (uint64_t)fs.f_frsize;
			}
#endif
			if (res == 0) {
				/* BackupAgent2 compares its whole planned upload (+ 128 MiB)
				 * against this answer before streaming a single file.  On a
				 * same-device selective backup the plan is data already on
				 * this volume and the keep-filter drains almost all of it
				 * (the final protective backup is only a few hundred MB).
				 * Reporting free bytes makes the device refuse with
				 * MBErrorDomain/105 when the volume's used capacity exceeds
				 * its free bytes.  Report capacity for selective runs, as
				 * the old gateway did (issue #18); the filter and the 5 GB
				 * preflight bound what is actually written. */
				if (options->filter != NULL) {
					freespace = total_bytes > free_bytes ? total_bytes : free_bytes;
					sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "free disk space");
					sid_log_printf(1, "DLMessageGetFreeDiskSpace: selective backup reports "
						"capacity %.2f GB (free %.2f GB of %.2f GB)\n",
						(double)freespace / 1073741824.0,
						(double)free_bytes / 1073741824.0,
						(double)total_bytes / 1073741824.0);
				} else {
					freespace = free_bytes;
				}
			}
			plist_t freespace_item = plist_new_uint(freespace);
			mobilebackup2_send_status_response(mobilebackup2, res, NULL, freespace_item);
			plist_free(freespace_item);
		} else if (!strcmp(dlmsg, "DLMessagePurgeDiskSpace")) {
			/* Answer the device's purge request the way Apple's DeviceLink
			 * does when it has no purge backend (status -1, "failed to
			 * purge", zero bytes reclaimed) instead of leaving the device
			 * without a response it understands. */
			plist_t reclaimed_item = plist_new_uint(0);
			sid_log_printf(1, "DLMessagePurgeDiskSpace: no purge backend, answering failed\n");
			err = mobilebackup2_send_status_response(mobilebackup2, -1, "DLPurgeDiskSpace failed to purge", reclaimed_item);
			plist_free(reclaimed_item);
		} else if (!strcmp(dlmsg, "DLContentsOfDirectory")) {
			mb2_handle_list_directory(mobilebackup2, message, backup_directory);
		} else if (!strcmp(dlmsg, "DLMessageCreateDirectory")) {
			mb2_handle_make_directory(mobilebackup2, message, backup_directory);
		} else if (!strcmp(dlmsg, "DLMessageMoveFiles") || !strcmp(dlmsg, "DLMessageMoveItems")) {
			mb2_set_overall_progress_from_message(message, dlmsg);
			plist_t moves = plist_array_get_item(message, 1);
			uint32_t cnt = plist_dict_get_size(moves);
			sid_log_printf(1, "Moving %d file%s\n", cnt, (cnt == 1) ? "" : "s");
	sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "moving");
			plist_dict_iter iter = NULL;
			plist_dict_new_iter(moves, &iter);
			errcode = 0;
			errdesc = NULL;
			if (iter) {
				char *key = NULL;
				plist_t val = NULL;
				do {
					plist_dict_next_item(moves, iter, &key, &val);
					if (key && (plist_get_node_type(val) == PLIST_STRING)) {
						char *str = NULL;
						plist_get_string_val(val, &str);
						if (str) {
							char *newpath = string_build_path(backup_directory, str, NULL);
							free(str);
							char *oldpath = string_build_path(backup_directory, key, NULL);

							struct stat st_old;
							if (stat(oldpath, &st_old) < 0 && errno == ENOENT) {
								/* A payload drained by the keep-set filter was never
								 * written, but the device still asks to move it out of
								 * the snapshot. Apple's host treats a missing item as
								 * already handled instead of failing the whole backup. */
								sid_log_printf(2, "Skipping missing move source '%s'\n", oldpath);
								free(oldpath);
								free(newpath);
								free(key);
								key = NULL;
								continue;
							}

							if ((stat(newpath, &st) == 0) && S_ISDIR(st.st_mode)) {
								rmdir_recursive(newpath);
							} else {
								remove_file(newpath);
							}
							if (rename(oldpath, newpath) < 0) {
								sid_log_printf(0, "Renaming '%s' to '%s' failed: %s (%d)\n", oldpath, newpath, strerror(errno), errno);
								errcode = errno_to_device_error(errno);
								errdesc = strerror(errno);
								free(oldpath);
								free(newpath);
								free(key);
								break;
							}
							free(oldpath);
							free(newpath);
						}
						free(key);
						key = NULL;
					}
				} while (val);
				free(iter);
			} else {
				errcode = -1;
				errdesc = "Could not create dict iterator";
				sid_log_printf(0, "Could not create dict iterator\n");
			}
			plist_t empty_dict = plist_new_dict();
			err = mobilebackup2_send_status_response(mobilebackup2, errcode, errdesc, empty_dict);
			plist_free(empty_dict);
			if (err != MOBILEBACKUP2_E_SUCCESS) {
				sid_log_printf(0, "Could not send status response, error %d\n", err);
			}
		} else if (!strcmp(dlmsg, "DLMessageRemoveFiles") || !strcmp(dlmsg, "DLMessageRemoveItems")) {
			mb2_set_overall_progress_from_message(message, dlmsg);
			plist_t removes = plist_array_get_item(message, 1);
			uint32_t cnt = plist_array_get_size(removes);
			sid_log_printf(1, "Removing %d file%s\n", cnt, (cnt == 1) ? "" : "s");
	sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "removing");
			uint32_t ii = 0;
			errcode = 0;
			errdesc = NULL;
			for (ii = 0; ii < cnt; ii++) {
				plist_t val = plist_array_get_item(removes, ii);
				if (plist_get_node_type(val) == PLIST_STRING) {
					char *str = NULL;
					plist_get_string_val(val, &str);
					if (str) {
						const char *checkfile = strchr(str, '/');
						int suppress_warning = 0;
						if (checkfile) {
							if (strcmp(checkfile + 1, "Manifest.mbdx") == 0) {
								suppress_warning = 1;
							}
						}
						char *newpath = string_build_path(backup_directory, str, NULL);
						free(str);
						int res = 0;
						if ((stat(newpath, &st) == 0) && S_ISDIR(st.st_mode)) {
							res = rmdir_recursive(newpath);
						} else {
							res = remove_file(newpath);
						}
						if (res != 0 && res != ENOENT) {
							if (!suppress_warning) {
								sid_log_printf(0, "Could not remove '%s': %s (%d)\n", newpath, strerror(res), res);
							}
							errcode = errno_to_device_error(res);
							errdesc = strerror(res);
						}
						free(newpath);
					}
				}
			}
			plist_t empty_dict = plist_new_dict();
			err = mobilebackup2_send_status_response(mobilebackup2, errcode, errdesc, empty_dict);
			plist_free(empty_dict);
			if (err != MOBILEBACKUP2_E_SUCCESS) {
				sid_log_printf(0, "Could not send status response, error %d\n", err);
			}
		} else if (!strcmp(dlmsg, "DLMessageCopyItem")) {
			plist_t srcpath = plist_array_get_item(message, 1);
			plist_t dstpath = plist_array_get_item(message, 2);
			errcode = 0;
			errdesc = NULL;
			if ((plist_get_node_type(srcpath) == PLIST_STRING) && (plist_get_node_type(dstpath) == PLIST_STRING)) {
				char *src = NULL;
				char *dst = NULL;
				plist_get_string_val(srcpath, &src);
				plist_get_string_val(dstpath, &dst);
				if (src && dst) {
					char *oldpath = string_build_path(backup_directory, src, NULL);
					char *newpath = string_build_path(backup_directory, dst, NULL);

					sid_log_printf(1, "Copying '%s' to '%s'\n", src, dst);
					sid_emit_event(SID_BACKUP2_EVENT_ACTIVITY, "copying");

					if ((stat(oldpath, &st) == 0) && S_ISDIR(st.st_mode)) {
						mb2_copy_directory_by_path(oldpath, newpath);
					} else if ((stat(oldpath, &st) == 0) && S_ISREG(st.st_mode)) {
						mb2_copy_file_by_path(oldpath, newpath);
					}

					free(newpath);
					free(oldpath);
				}
				free(src);
				free(dst);
			}
			plist_t empty_dict = plist_new_dict();
			err = mobilebackup2_send_status_response(mobilebackup2, errcode, errdesc, empty_dict);
			plist_free(empty_dict);
			if (err != MOBILEBACKUP2_E_SUCCESS) {
				sid_log_printf(0, "Could not send status response, error %d\n", err);
			}
		} else if (!strcmp(dlmsg, "DLMessageDisconnect")) {
			break;
		} else if (!strcmp(dlmsg, "DLMessageProcessMessage")) {
			node_tmp = plist_array_get_item(message, 1);
			if (plist_get_node_type(node_tmp) != PLIST_DICT) {
				sid_log_printf(0, "Unknown message received!\n");
			}
			plist_t nn;
			int error_code = -1;
			nn = plist_dict_get_item(node_tmp, "ErrorCode");
			if (nn && (plist_get_node_type(nn) == PLIST_UINT)) {
				uint64_t ec = 0;
				plist_get_uint_val(nn, &ec);
				error_code = (uint32_t)ec;
				if (error_code == 0) {
					operation_ok = 1;
					result_code = 0;
				} else {
					result_code = -error_code;
				}
			}
			nn = plist_dict_get_item(node_tmp, "ErrorDescription");
			char *str = NULL;
			if (nn && (plist_get_node_type(nn) == PLIST_STRING)) {
				plist_get_string_val(nn, &str);
			}
			if (error_code != 0) {
				sid_record_device_error(str);
				if (str) {
					sid_log_printf(0, "ErrorCode %d: %s\n", error_code, str);
				} else {
					sid_log_printf(0, "ErrorCode %d: (Unknown)\n", error_code);
				}
			}
			if (str) {
				free(str);
			}
			nn = plist_dict_get_item(node_tmp, "Content");
			if (nn && (plist_get_node_type(nn) == PLIST_STRING)) {
				str = NULL;
				plist_get_string_val(nn, &str);
				sid_log_printf(1, "Content:\n");
				sid_log_printf(1, "%s", str ? str : "");
				free(str);
			}
			break;
		}

		/* report overall progress */
		if ((overall_progress > 0) && !progress_finished) {
			if (overall_progress >= 100.0F) {
				progress_finished = 1;
			}
			sid_emit_progress_monotonic(overall_progress);
		}

files_out:
		plist_free(message);
		message = NULL;
		free(dlmsg);
		dlmsg = NULL;

		if (sid_cancelled()) {
			break;
		}
	} while (1);

	plist_free(message);
	free(dlmsg);

	switch (cmd) {
	case CMD_CLOUD:
		if (cmd_flags & CMD_FLAG_CLOUD_ENABLE) {
			if (operation_ok) {
				sid_log_printf(1, "Cloud backup has been enabled successfully.\n");
			} else {
				sid_log_printf(1, "Could not enable cloud backup.\n");
			}
		} else if (cmd_flags & CMD_FLAG_CLOUD_DISABLE) {
			if (operation_ok) {
				sid_log_printf(1, "Cloud backup has been disabled successfully.\n");
			} else {
				sid_log_printf(1, "Could not disable cloud backup.\n");
			}
		}
		break;
	case CMD_BACKUP:
		sid_log_printf(1, "Received %d files from device.\n", file_count);
		if (operation_ok && mb2_status_check_snapshot_state(backup_directory, udid, "finished")) {
			sid_log_printf(1, "Backup Successful.\n");
			/* The device's last report is usually a little under 100 (it is
			 * sent before the final batch); close the bar on success. */
			sid_emit_progress_monotonic(100.0);
		} else {
			if (sid_cancelled()) {
				sid_log_printf(1, "Backup Aborted.\n");
			} else {
				sid_log_printf(1, "Backup Failed (Error Code %d).\n", -result_code);
			}
		}
		break;
	case CMD_UNBACK:
		if (sid_cancelled()) {
			sid_log_printf(1, "Unback Aborted.\n");
		} else {
			sid_log_printf(1, "The files can now be found in the \"_unback_\" directory.\n");
			sid_log_printf(1, "Unback Successful.\n");
		}
		break;
	case CMD_CHANGEPW:
		if (cmd_flags & CMD_FLAG_ENCRYPTION_ENABLE) {
			if (operation_ok) {
				sid_log_printf(1, "Backup encryption has been enabled successfully.\n");
			} else {
				sid_log_printf(1, "Could not enable backup encryption.\n");
			}
		} else if (cmd_flags & CMD_FLAG_ENCRYPTION_DISABLE) {
			if (operation_ok) {
				sid_log_printf(1, "Backup encryption has been disabled successfully.\n");
			} else {
				sid_log_printf(1, "Could not disable backup encryption.\n");
			}
		} else if (cmd_flags & CMD_FLAG_ENCRYPTION_CHANGEPW) {
			if (operation_ok) {
				sid_log_printf(1, "Backup encryption password has been changed successfully.\n");
			} else {
				sid_log_printf(1, "Could not change backup encryption password.\n");
			}
		}
		break;
	case CMD_RESTORE:
		if (operation_ok) {
			if ((cmd_flags & CMD_FLAG_RESTORE_NO_REBOOT) == 0) {
				sid_log_printf(1, "The device should reboot now.\n");
			}
			sid_log_printf(1, "Restore Successful.\n");
		} else {
			afc_remove_path(afc, "/iTunesRestore/RestoreApplications.plist");
			afc_remove_path(afc, "/iTunesRestore");
			if (sid_cancelled()) {
				sid_log_printf(1, "Restore Aborted.\n");
			} else {
				sid_log_printf(1, "Restore Failed (Error Code %d).\n", -result_code);
			}
		}
		break;
	case CMD_INFO:
	case CMD_LIST:
	case CMD_LEAVE:
	default:
		if (sid_cancelled()) {
			sid_log_printf(1, "Operation Aborted.\n");
		} else if (cmd == CMD_LEAVE) {
			sid_log_printf(1, "Operation Failed.\n");
		} else {
			sid_log_printf(1, "Operation Successful.\n");
		}
		break;
	}

	if (lockfile) {
		afc_file_lock(afc, lockfile, AFC_LOCK_UN);
		afc_file_close(afc, lockfile);
		lockfile = 0;
		if (cmd == CMD_BACKUP || cmd == CMD_RESTORE) {
			do_post_notification(sid_dev, NP_SYNC_DID_FINISH);
		}
	}

cleanup:
	if (mobilebackup2) {
		mobilebackup2_client_free(mobilebackup2);
		mobilebackup2 = NULL;
	}
	if (afc) {
		afc_client_free(afc);
		afc = NULL;
	}
	if (np) {
		np_client_free(np);
		np = NULL;
	}
	if (service) {
		lockdownd_service_descriptor_free(service);
		service = NULL;
	}
	if (info_plist) {
		plist_free(info_plist);
		info_plist = NULL;
	}
	if (opts) {
		plist_free(opts);
		opts = NULL;
	}
	if (owns_device && sid_dev) {
		sid_device_free(sid_dev);
	}
	sid_dev = NULL;
	device = NULL;

	backup2_free_string(&backup_password);
	backup2_free_string(&newpw);
	backup2_free_string(&udid);
	backup2_free_string(&source_udid);
	if (info_path) {
		free(info_path);
		info_path = NULL;
	}

	if (result == SID_E_UNKNOWN) {
		result = sid_backup2_result(result_code, options->command);
	}

	g_running = 0;
	g_options = NULL;
	return result;
}

sid_error_t sid_backup2_read_info(const char *backup_directory, const char *udid, plist_t *info)
{
	char *path;
	sid_error_t result = SID_E_SUCCESS;

	if (!backup_directory || !udid || !info) {
		return sid_fail(SID_E_INVALID_ARG, "sid_backup2_read_info: invalid argument");
	}
	*info = NULL;

	path = string_build_path(backup_directory, udid, "Info.plist", NULL);
	if (!path) {
		return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
	}
	plist_read_from_file(path, info, NULL);
	if (!*info) {
		result = sid_fail(SID_E_NOT_FOUND, "could not read %s", path);
	}
	free(path);
	return result;
}

sid_error_t sid_backup2_read_manifest(const char *backup_directory, const char *udid, plist_t *manifest)
{
	char *path;
	sid_error_t result = SID_E_SUCCESS;

	if (!backup_directory || !udid || !manifest) {
		return sid_fail(SID_E_INVALID_ARG, "sid_backup2_read_manifest: invalid argument");
	}
	*manifest = NULL;

	path = string_build_path(backup_directory, udid, "Manifest.plist", NULL);
	if (!path) {
		return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
	}
	plist_read_from_file(path, manifest, NULL);
	if (!*manifest) {
		result = sid_fail(SID_E_NOT_FOUND, "could not read %s", path);
	}
	free(path);
	return result;
}
