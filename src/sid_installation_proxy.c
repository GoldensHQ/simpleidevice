/*
 * installation_proxy.c
 * App listing, installation and removal.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Vendored minizip (already compiled into libzsign) instead of system libzip:
 * the engine must not depend on any library the build does not produce. */
#include "../3rd_party/zsign/src/third-party/minizip/unzip.h"

#define SID_STAGING_DIR "PublicStaging"

struct sid_instproxy {
	idevice_t native;
	sid_device_t *device;
	instproxy_client_t client;
};

/* Adapts an installation_proxy status message to a sid_log_cb_t. */
struct instproxy_log_bridge {
	sid_log_cb_t log;
	void *user;
	int had_error;
	char error_text[1024];
};

static void instproxy_status_bridge(plist_t command, plist_t status, void *user_data)
{
	struct instproxy_log_bridge *bridge = (struct instproxy_log_bridge *)user_data;
	char *name = NULL;
	char *description = NULL;
	char *command_name = NULL;
	uint64_t code = 0;
	int percent = -1;

	(void)command;
	if (!status || !bridge) {
		return;
	}

	instproxy_command_get_name(command, &command_name);

	if (instproxy_status_get_error(status, &name, &description, &code) != INSTPROXY_E_SUCCESS) {
		bridge->had_error = 1;
		snprintf(bridge->error_text, sizeof(bridge->error_text), "%s (Error=%s, ErrorDetail=0x%llx)",
		         description ? description : (name ? name : "installation failed"),
		         name ? name : "unknown", (unsigned long long)code);
		if (bridge->log) {
			bridge->log(0, bridge->error_text, bridge->user);
		}
	} else if (bridge->log) {
		char line[512];
		instproxy_status_get_name(status, &name);
		instproxy_status_get_percent_complete(status, &percent);
		if (percent >= 0) {
			snprintf(line, sizeof(line), "%s: %s %d%%",
			         command_name ? command_name : "status",
			         name ? name : "working", percent);
		} else {
			snprintf(line, sizeof(line), "%s: %s",
			         command_name ? command_name : "status",
			         name ? name : "working");
		}
		bridge->log(2, line, bridge->user);
	}

	free(name);
	free(description);
	free(command_name);
}

sid_error_t sid_instproxy_new(sid_device_t *device, sid_instproxy_t **proxy)
{
	lockdownd_service_descriptor_t service = NULL;
	instproxy_client_t client = NULL;
	instproxy_error_t error;
	sid_error_t result;
	sid_instproxy_t *handle;

	if (!proxy) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_new: proxy is NULL");
	}
	*proxy = NULL;

	result = sid_device_take_service(device, "com.apple.mobile.installation_proxy", 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = instproxy_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not open installation_proxy: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}

	handle = (sid_instproxy_t *)calloc(1, sizeof(struct sid_instproxy));
	if (!handle) {
		instproxy_client_free(client);
		return sid_fail(SID_E_NO_MEMORY, "installation_proxy handle allocation failed");
	}
	handle->native = sid_device_native(device);
	handle->device = device;
	handle->client = client;
	*proxy = handle;
	return SID_E_SUCCESS;
}

void sid_instproxy_free(sid_instproxy_t *proxy)
{
	if (!proxy) {
		return;
	}
	if (proxy->client) {
		instproxy_client_free(proxy->client);
	}
	free(proxy);
}

sid_error_t sid_instproxy_list_apps(sid_instproxy_t *proxy, plist_t *apps)
{
	instproxy_error_t error;

	if (!proxy || !apps) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_list_apps: invalid argument");
	}
	*apps = NULL;

	plist_t options = plist_new_dict();
	plist_dict_set_item(options, "ApplicationType", plist_new_string("Any"));
	error = instproxy_browse(proxy->client, options, apps);
	plist_free(options);
	if (error != INSTPROXY_E_SUCCESS) {
		*apps = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "could not list applications: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_lookup(sid_instproxy_t *proxy,
                                 const char *const *bundle_ids,
                                 plist_t *result)
{
	instproxy_error_t error;

	if (!proxy || !bundle_ids || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_lookup: invalid argument");
	}
	*result = NULL;

	plist_t options = plist_new_dict();
	plist_dict_set_item(options, "ApplicationType", plist_new_string("Any"));
	error = instproxy_lookup(proxy->client, (const char **)bundle_ids, options, result);
	plist_free(options);
	if (error != INSTPROXY_E_SUCCESS) {
		*result = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "application lookup failed: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

static sid_error_t instproxy_package(instproxy_client_t client,
                                     const char *package_path,
                                     sid_log_cb_t log,
                                     void *user,
                                     int upgrade)
{
	struct instproxy_log_bridge bridge;
	instproxy_error_t error;

	bridge.log = log;
	bridge.user = user;
	bridge.had_error = 0;
	bridge.error_text[0] = '\0';

	if (upgrade) {
		error = instproxy_upgrade(client, package_path, NULL, instproxy_status_bridge, &bridge);
	} else {
		error = instproxy_install(client, package_path, NULL, instproxy_status_bridge, &bridge);
	}
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not %s %s: %s (%d)%s%s",
		                upgrade ? "upgrade" : "install", package_path,
		                sid_instproxy_strerror(error), (int)error,
		                bridge.had_error ? ": " : "", bridge.had_error ? bridge.error_text : "");
	}
	if (bridge.had_error) {
		return sid_fail(SID_E_PROTOCOL, "could not %s %s: %s",
		                upgrade ? "upgrade" : "install", package_path, bridge.error_text);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_install(sid_instproxy_t *proxy,
                                  const char *package_path,
                                  sid_log_cb_t log,
                                  void *user)
{
	if (!proxy || !package_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_install: invalid argument");
	}
	return instproxy_package(proxy->client, package_path, log, user, 0);
}

sid_error_t sid_instproxy_install_with_options(sid_instproxy_t *proxy,
                                               const char *package_path,
                                               plist_t options,
                                               sid_log_cb_t log,
                                               void *user)
{
	struct instproxy_log_bridge bridge;
	instproxy_error_t error;

	if (!proxy || !package_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_install_with_options: invalid argument");
	}
	bridge.log = log;
	bridge.user = user;
	bridge.had_error = 0;
	bridge.error_text[0] = '\0';
	error = instproxy_install(proxy->client, package_path, options, instproxy_status_bridge, &bridge);
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not install %s: %s (%d)%s%s", package_path,
		                sid_instproxy_strerror(error), (int)error,
		                bridge.had_error ? ": " : "", bridge.had_error ? bridge.error_text : "");
	}
	if (bridge.had_error) {
		return sid_fail(SID_E_PROTOCOL, "could not install %s: %s", package_path, bridge.error_text);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_upgrade(sid_instproxy_t *proxy,
                                  const char *package_path,
                                  sid_log_cb_t log,
                                  void *user)
{
	if (!proxy || !package_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_upgrade: invalid argument");
	}
	return instproxy_package(proxy->client, package_path, log, user, 1);
}

sid_error_t sid_instproxy_uninstall(sid_instproxy_t *proxy,
                                    const char *bundle_id,
                                    sid_log_cb_t log,
                                    void *user)
{
	struct instproxy_log_bridge bridge;
	instproxy_error_t error;

	if (!proxy || !bundle_id) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_uninstall: invalid argument");
	}

	bridge.log = log;
	bridge.user = user;
	bridge.had_error = 0;
	bridge.error_text[0] = '\0';
	error = instproxy_uninstall(proxy->client, bundle_id, NULL, instproxy_status_bridge, &bridge);
	if (error != INSTPROXY_E_SUCCESS) {
		return sid_fail(sid_map_instproxy_error(error),
		                "could not uninstall %s: %s (%d)%s%s",
		                bundle_id, sid_instproxy_strerror(error), (int)error,
		                bridge.had_error ? ": " : "", bridge.had_error ? bridge.error_text : "");
	}
	if (bridge.had_error) {
		return sid_fail(SID_E_PROTOCOL, "could not uninstall %s: %s", bundle_id, bridge.error_text);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_instproxy_get_path(sid_instproxy_t *proxy,
                                   const char *bundle_id,
                                   char **path)
{
	instproxy_error_t error;

	if (!proxy || !bundle_id || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_get_path: invalid argument");
	}
	*path = NULL;

	error = instproxy_client_get_path_for_bundle_identifier(proxy->client, bundle_id, path);
	if (error != INSTPROXY_E_SUCCESS) {
		*path = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "could not resolve the container of %s: %s (%d)",
		                bundle_id, sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Package installation (ideviceinstaller semantics)                  */
/* ------------------------------------------------------------------ */

static char *sid_path_join(const char *base, const char *name)
{
	size_t length = strlen(base) + strlen(name) + 2;
	char *joined = (char *)malloc(length);

	if (!joined) {
		return NULL;
	}
	snprintf(joined, length, "%s/%s", base, name);
	return joined;
}

static int sid_is_directory(const char *path)
{
	struct stat status;

	if (stat(path, &status) != 0) {
		return 0;
	}
	return S_ISDIR(status.st_mode) ? 1 : 0;
}

static sid_error_t sid_open_afc(sid_instproxy_t *proxy, sid_afc_t **afc)
{
	lockdownd_service_descriptor_t service = NULL;
	afc_client_t client = NULL;
	sid_error_t error;

	if (!proxy->device) {
		return sid_fail(SID_E_INVALID_ARG, "installation proxy has no device handle");
	}
	error = sid_device_take_service(proxy->device, AFC_SERVICE_NAME, 0, &service);
	if (error != SID_E_SUCCESS || !service) {
		return error != SID_E_SUCCESS ? error
		                              : sid_fail(SID_E_PROTOCOL, "could not start %s", AFC_SERVICE_NAME);
	}

	if (afc_client_new(sid_device_native(proxy->device), service, &client) != AFC_E_SUCCESS) {
		lockdownd_service_descriptor_free(service);
		return sid_fail(SID_E_CONNECTION, "could not connect to AFC for staging");
	}
	lockdownd_service_descriptor_free(service);

	*afc = sid_afc_wrap(proxy->native, client, NULL);
	if (!*afc) {
		return sid_fail(SID_E_NO_MEMORY, "AFC staging handle allocation failed");
	}
	return SID_E_SUCCESS;
}

static sid_error_t sid_prepare_staging(sid_afc_t *afc)
{
	sid_error_t result = sid_afc_mkdir_p(afc, SID_STAGING_DIR);

	if (result != SID_E_SUCCESS) {
		return sid_fail(result, "could not create %s on the device", SID_STAGING_DIR);
	}
	return SID_E_SUCCESS;
}

static sid_error_t sid_plist_file(const char *path, plist_t *out)
{
	FILE *file;
	char *buffer;
	struct stat status;
	size_t read;
	plist_t node = NULL;

	*out = NULL;
	if (stat(path, &status) != 0) {
		return sid_fail(SID_E_IO, "could not stat %s: %s", path, strerror(errno));
	}
	if (status.st_size <= 0) {
		return sid_fail(SID_E_INVALID_CONF, "%s is empty", path);
	}

	file = fopen(path, "rb");
	if (!file) {
		return sid_fail(SID_E_IO, "could not open %s: %s", path, strerror(errno));
	}
	buffer = (char *)malloc((size_t)status.st_size);
	if (!buffer) {
		fclose(file);
		return sid_fail(SID_E_NO_MEMORY, "Info.plist buffer allocation failed");
	}
	read = fread(buffer, 1, (size_t)status.st_size, file);
	fclose(file);
	if (read != (size_t)status.st_size) {
		free(buffer);
		return sid_fail(SID_E_IO, "could not read %s", path);
	}

	if (plist_from_memory(buffer, (uint32_t)read, &node, NULL) != PLIST_ERR_SUCCESS || !node) {
		free(buffer);
		return sid_fail(SID_E_INVALID_CONF, "could not parse %s", path);
	}
	free(buffer);
	*out = node;
	return SID_E_SUCCESS;
}

static char *sid_info_string(plist_t info, const char *key)
{
	plist_t node = plist_dict_get_item(info, key);
	char *value = NULL;

	if (!node) {
		return NULL;
	}
	plist_get_string_val(node, &value);
	return value;
}

static int sid_has_suffix_ci(const char *text, const char *suffix)
{
	size_t text_length = strlen(text);
	size_t suffix_length = strlen(suffix);
	size_t index;

	if (text_length < suffix_length) {
		return 0;
	}
	text += text_length - suffix_length;
	for (index = 0; index < suffix_length; index++) {
		char a = text[index], b = suffix[index];
		if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
		if (a != b) {
			return 0;
		}
	}
	return 1;
}

static sid_error_t sid_stage_directory(sid_afc_t *afc, const char *package_path,
                                       char **remote_out, plist_t options)
{
	const char *name = strrchr(package_path, '/');
	char *info_path;
	plist_t info = NULL;
	sid_error_t result;

	name = name ? name + 1 : package_path;
	*remote_out = sid_path_join(SID_STAGING_DIR, name);
	if (!*remote_out) {
		return sid_fail(SID_E_NO_MEMORY, "package path allocation failed");
	}

	info_path = sid_path_join(package_path, "Info.plist");
	if (!info_path) {
		free(*remote_out);
		*remote_out = NULL;
		return sid_fail(SID_E_NO_MEMORY, "Info.plist path allocation failed");
	}
	result = sid_plist_file(info_path, &info);
	free(info_path);
	if (result != SID_E_SUCCESS) {
		free(*remote_out);
		*remote_out = NULL;
		return result;
	}
	plist_free(info);

	plist_dict_set_item(options, "PackageType", plist_new_string("Developer"));

	result = sid_afc_push(afc, package_path, *remote_out, NULL, NULL);
	if (result != SID_E_SUCCESS) {
		free(*remote_out);
		*remote_out = NULL;
	}
	return result;
}

/* Reads one archive entry whole. Returns 0 on success. */
static int sid_zip_entry(unzFile archive, const char *name, char **out, size_t *size)
{
	unz_file_info status;
	char *buffer;
	size_t total = 0;

	*out = NULL;
	*size = 0;
	if (unzLocateFile(archive, name, 1) != UNZ_OK) {
		return -1;
	}
	if (unzGetCurrentFileInfo(archive, &status, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK ||
	    status.uncompressed_size == 0) {
		return -1;
	}
	if (unzOpenCurrentFile(archive) != UNZ_OK) {
		return -1;
	}
	buffer = (char *)malloc((size_t)status.uncompressed_size);
	if (!buffer) {
		unzCloseCurrentFile(archive);
		return -1;
	}
	while (total < (size_t)status.uncompressed_size) {
		int read = unzReadCurrentFile(archive, buffer + total,
		                              (unsigned)((size_t)status.uncompressed_size - total));
		if (read <= 0) {
			free(buffer);
			unzCloseCurrentFile(archive);
			return -1;
		}
		total += (size_t)read;
	}
	if (unzCloseCurrentFile(archive) != UNZ_OK) {
		free(buffer);
		return -1;
	}
	*out = buffer;
	*size = total;
	return 0;
}

/* Finds the "Payload/<name>.app/Info.plist" entry. Caller frees. */
static char *sid_zip_app_info(unzFile archive)
{
	unz_global_info global;
	char *found = NULL;
	uLong index;

	if (unzGetGlobalInfo(archive, &global) != UNZ_OK ||
	    unzGoToFirstFile(archive) != UNZ_OK) {
		return NULL;
	}

	for (index = 0; index < global.number_entry; index++) {
		unz_file_info status;
		char *name;
		const char *rest;

		if (unzGetCurrentFileInfo(archive, &status, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK) {
			break;
		}
		name = (char *)malloc((size_t)status.size_filename + 1);
		if (!name) {
			break;
		}
		if (unzGetCurrentFileInfo(archive, &status, name, (uLong)status.size_filename + 1,
		                          NULL, 0, NULL, 0) != UNZ_OK) {
			free(name);
			break;
		}
		name[status.size_filename] = '\0';

		rest = name;
		if (strncmp(rest, "Payload/", 8) == 0) {
			rest += 8;
			if (sid_has_suffix_ci(rest, ".app/Info.plist")) {
				const char *slash = strchr(rest, '/');
				size_t expected = strlen(rest) - strlen(".app/Info.plist") + 4;

				/* The app bundle itself must sit directly inside Payload/. */
				if (slash && (size_t)(slash - rest) == expected) {
					found = name;
					break;
				}
			}
		}
		free(name);

		if (index + 1 < global.number_entry && unzGoToNextFile(archive) != UNZ_OK) {
			break;
		}
	}
	return found;
}

static sid_error_t sid_stage_ipa(sid_afc_t *afc, const char *package_path,
                                 char **remote_out, plist_t options)
{
	unzFile archive;
	char *info_entry = NULL;
	char *info_bytes = NULL;
	size_t info_size = 0;
	char *metadata_bytes = NULL;
	size_t metadata_size = 0;
	char *sinf_bytes = NULL;
	size_t sinf_size = 0;
	char *sinf_entry = NULL;
	char *bundle_id = NULL;
	char *executable = NULL;
	plist_t info = NULL;
	sid_error_t result = SID_E_SUCCESS;

	archive = unzOpen(package_path);
	if (!archive) {
		return sid_fail(SID_E_INVALID_CONF, "could not open %s as a zip archive",
		                package_path);
	}

	info_entry = sid_zip_app_info(archive);
	if (!info_entry) {
		result = sid_fail(SID_E_INVALID_CONF,
		                  "%s has no Payload/<name>.app/Info.plist", package_path);
		goto done;
	}
	if (sid_zip_entry(archive, info_entry, &info_bytes, &info_size) != 0) {
		result = sid_fail(SID_E_INVALID_CONF, "could not read %s from %s",
		                  info_entry, package_path);
		goto done;
	}
	if (plist_from_memory(info_bytes, (uint32_t)info_size, &info, NULL) != PLIST_ERR_SUCCESS || !info) {
		result = sid_fail(SID_E_INVALID_CONF, "could not parse %s", info_entry);
		goto done;
	}

	bundle_id = sid_info_string(info, "CFBundleIdentifier");
	executable = sid_info_string(info, "CFBundleExecutable");
	if (!bundle_id || !*bundle_id) {
		result = sid_fail(SID_E_INVALID_CONF, "%s has no CFBundleIdentifier", info_entry);
		goto done;
	}

	*remote_out = sid_path_join(SID_STAGING_DIR, bundle_id);
	if (!*remote_out) {
		result = sid_fail(SID_E_NO_MEMORY, "package path allocation failed");
		goto done;
	}

	/* Thinning metadata travels alongside the archive, as in ideviceinstaller. */
	if (sid_zip_entry(archive, "iTunesMetadata.plist", &metadata_bytes, &metadata_size) == 0 &&
	    metadata_size > 0) {
		plist_dict_set_item(options, "iTunesMetadata",
		                    plist_new_data(metadata_bytes, (uint64_t)metadata_size));
	}
	if (executable && *executable) {
		size_t length = strlen(info_entry) - strlen("Info.plist") + strlen(executable) + 20;
		sinf_entry = (char *)malloc(length);
		if (sinf_entry) {
			snprintf(sinf_entry, length, "%.*sSC_Info/%s.sinf",
			         (int)(strlen(info_entry) - strlen("Info.plist")), info_entry,
			         executable);
			if (sid_zip_entry(archive, sinf_entry, &sinf_bytes, &sinf_size) == 0 && sinf_size > 0) {
				plist_dict_set_item(options, "ApplicationSINF",
				                    plist_new_data(sinf_bytes, (uint64_t)sinf_size));
			}
		}
	}

	plist_dict_set_item(options, "CFBundleIdentifier", plist_new_string(bundle_id));

	result = sid_afc_write_from_file(afc, *remote_out, package_path);
	if (result != SID_E_SUCCESS) {
		free(*remote_out);
		*remote_out = NULL;
	}

done:
	free(metadata_bytes);
	free(sinf_bytes);
	free(sinf_entry);
	free(info_bytes);
	free(info_entry);
	free(bundle_id);
	free(executable);
	if (info) {
		plist_free(info);
	}
	unzClose(archive);
	return result;
}

static sid_error_t sid_install_package(sid_instproxy_t *proxy,
                                       const char *package_path,
                                       int upgrade,
                                       sid_log_cb_t log,
                                       void *user)
{
	struct instproxy_log_bridge bridge;
	sid_afc_t *afc = NULL;
	plist_t options = NULL;
	char *remote = NULL;
	int is_directory;
	instproxy_error_t error;
	sid_error_t result;

	if (!proxy || !package_path || !*package_path) {
		return sid_fail(SID_E_INVALID_ARG, "install_package: invalid argument");
	}

	is_directory = sid_is_directory(package_path);
	if (!is_directory && !sid_has_suffix_ci(package_path, ".ipa")) {
		return sid_fail(SID_E_INVALID_ARG,
		                "%s is neither an .ipa archive nor an .app directory",
		                package_path);
	}

	result = sid_open_afc(proxy, &afc);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	result = sid_prepare_staging(afc);
	if (result != SID_E_SUCCESS) {
		goto done;
	}

	options = plist_new_dict();
	if (!options) {
		result = sid_fail(SID_E_NO_MEMORY, "install options allocation failed");
		goto done;
	}

	result = is_directory
	           ? sid_stage_directory(afc, package_path, &remote, options)
	           : sid_stage_ipa(afc, package_path, &remote, options);
	if (result != SID_E_SUCCESS) {
		goto done;
	}

	bridge.log = log;
	bridge.user = user;
	bridge.had_error = 0;
	bridge.error_text[0] = '\0';
	error = upgrade
	          ? instproxy_upgrade(proxy->client, remote, options, instproxy_status_bridge, &bridge)
	          : instproxy_install(proxy->client, remote, options, instproxy_status_bridge, &bridge);
	if (error != INSTPROXY_E_SUCCESS) {
		result = sid_fail(sid_map_instproxy_error(error),
		                  "could not %s %s: %s (%d)%s%s",
		                  upgrade ? "upgrade" : "install", package_path,
		                  sid_instproxy_strerror(error), (int)error,
		                  bridge.had_error ? ": " : "", bridge.had_error ? bridge.error_text : "");
	} else if (bridge.had_error) {
		result = sid_fail(SID_E_PROTOCOL, "could not %s %s: %s",
		                  upgrade ? "upgrade" : "install", package_path, bridge.error_text);
	}

done:
	if (options) {
		plist_free(options);
	}
	free(remote);
	if (afc) {
		sid_afc_free(afc);
	}
	return result;
}

sid_error_t sid_instproxy_install_package(sid_instproxy_t *proxy,
                                          const char *package_path,
                                          sid_log_cb_t log,
                                          void *user)
{
	return sid_install_package(proxy, package_path, 0, log, user);
}

sid_error_t sid_instproxy_upgrade_package(sid_instproxy_t *proxy,
                                          const char *package_path,
                                          sid_log_cb_t log,
                                          void *user)
{
	return sid_install_package(proxy, package_path, 1, log, user);
}

sid_error_t sid_instproxy_check_capabilities(sid_instproxy_t *proxy,
                                             const char *const *capabilities,
                                             plist_t *result)
{
	instproxy_error_t error;

	if (!proxy || !capabilities || !result) {
		return sid_fail(SID_E_INVALID_ARG, "sid_instproxy_check_capabilities: invalid argument");
	}
	*result = NULL;

	error = instproxy_check_capabilities_match(proxy->client, (const char **)capabilities, NULL, result);
	if (error != INSTPROXY_E_SUCCESS) {
		*result = NULL;
		return sid_fail(sid_map_instproxy_error(error),
		                "capability check failed: %s (%d)",
		                sid_instproxy_strerror(error), (int)error);
	}
	return SID_E_SUCCESS;
}
