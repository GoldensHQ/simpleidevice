/*
 * afc.c
 * High-level AFC file access.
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

#define SID_AFC_CHUNK (1024u * 1024u)

#if defined(_WIN32)
#include <direct.h>
#define sid_mkdir(path) _mkdir(path)
#else
#define sid_mkdir(path) mkdir((path), 0755)
#endif

struct sid_afc {
	idevice_t native;
	afc_client_t client;
	house_arrest_client_t house_arrest;
	sid_guard_t guard;
	char *io_buffer;
};

/* Shared per-handle transfer buffer. Every transfer entry point holds the
 * recursive guard mutex for its whole duration, so nested calls never overlap. */
static char *sid_afc_io_buffer(sid_afc_t *afc)
{
	if (!afc->io_buffer) {
		afc->io_buffer = (char *)malloc(SID_AFC_CHUNK);
	}
	return afc->io_buffer;
}

struct sid_transfer {
	sid_progress_cb_t progress;
	void *user;
	uint64_t done;
	uint64_t total;
};

sid_afc_t *sid_afc_wrap(idevice_t native, afc_client_t client, house_arrest_client_t ha)
{
	sid_afc_t *afc = (sid_afc_t *)calloc(1, sizeof(struct sid_afc));

	if (!afc) {
		afc_client_free(client);
		if (ha) {
			house_arrest_client_free(ha);
		}
		return NULL;
	}
	afc->native = native;
	afc->client = client;
	afc->house_arrest = ha;
	sid_guard_init(&afc->guard);
	return afc;
}

afc_client_t sid_afc_native(sid_afc_t *afc)
{
	if (!afc) {
		return NULL;
	}
	SID_GUARD_ACQUIRE(afc->guard, NULL);
	return afc->client;
}

sid_error_t sid_afc_new(sid_device_t *device, sid_afc_t **afc)
{
	lockdownd_service_descriptor_t service = NULL;
	afc_client_t client = NULL;
	afc_error_t error;
	sid_error_t result;
	sid_afc_t *handle;

	if (!afc) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_new: afc is NULL");
	}
	*afc = NULL;
	if (!device) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_new: device is NULL");
	}
	SID_GUARD_ACQUIRE(device->guard, sid_fail(SID_E_INVALID_ARG, "device is closed"));

	result = sid_device_take_service(device, AFC_SERVICE_NAME, 0, &service);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	error = afc_client_new(sid_device_native(device), service, &client);
	lockdownd_service_descriptor_free(service);
	if (error != AFC_E_SUCCESS) {
		return sid_fail(sid_map_afc_error(error),
		                "could not open the AFC service: %s (%d)",
		                afc_strerror(error), (int)error);
	}

	handle = sid_afc_wrap(sid_device_native(device), client, NULL);
	if (!handle) {
		return sid_fail(SID_E_NO_MEMORY, "AFC handle allocation failed");
	}
	*afc = handle;
	return SID_E_SUCCESS;
}

void sid_afc_free(sid_afc_t *afc)
{
	if (!afc) {
		return;
	}
	sid_guard_close(&afc->guard);
	if (afc->client) {
		afc_client_free(afc->client);
	}
	if (afc->house_arrest) {
		house_arrest_client_free(afc->house_arrest);
	}
	sid_guard_destroy(&afc->guard);
	free(afc->io_buffer);
	free(afc);
}

static sid_error_t afc_failure(afc_error_t error, const char *what, const char *path)
{
	return sid_fail(sid_map_afc_error(error), "%s %s: %s (%d)",
	                what, path ? path : "", afc_strerror(error), (int)error);
}

sid_error_t sid_afc_listdir(sid_afc_t *afc, const char *path, char ***entries)
{
	char **native = NULL;
	char **result;
	size_t count = 0;
	size_t index;
	size_t out = 0;
	afc_error_t error;

	if (!afc || !path || !entries) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_listdir: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*entries = NULL;

	error = afc_read_directory(afc->client, path, &native);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not list", path);
	}

	for (index = 0; native && native[index]; index++) {
		if (strcmp(native[index], ".") == 0 || strcmp(native[index], "..") == 0) {
			continue;
		}
		count++;
	}

	result = (char **)calloc(count + 1, sizeof(char *));
	if (!result) {
		afc_dictionary_free(native);
		return sid_fail(SID_E_NO_MEMORY, "directory list allocation failed");
	}

	for (index = 0; native && native[index]; index++) {
		if (strcmp(native[index], ".") == 0 || strcmp(native[index], "..") == 0) {
			continue;
		}
		result[out] = strdup(native[index]);
		if (!result[out]) {
			sid_free_string_list(result);
			afc_dictionary_free(native);
			return sid_fail(SID_E_NO_MEMORY, "directory list allocation failed");
		}
		out++;
	}

	afc_dictionary_free(native);
	*entries = result;
	return SID_E_SUCCESS;
}

static sid_error_t afc_open(afc_client_t client, const char *path, afc_file_mode_t mode, uint64_t *handle)
{
	afc_error_t error = afc_file_open(client, path, mode, handle);

	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not open", path);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_read_file(sid_afc_t *afc,
                              const char *path,
                              void **data,
                              uint64_t *size)
{
	uint64_t handle = 0;
	char *buffer = NULL;
	size_t capacity = 0;
	size_t used = 0;
	afc_error_t error;
	sid_error_t result;

	if (!afc || !path || !data) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_read_file: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*data = NULL;
	if (size) {
		*size = 0;
	}

	result = afc_open(afc->client, path, AFC_FOPEN_RDONLY, &handle);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	for (;;) {
		uint32_t received = 0;

		if (capacity - used < SID_AFC_CHUNK) {
			size_t next = capacity ? capacity * 2 : SID_AFC_CHUNK * 4;
			char *grown = (char *)realloc(buffer, next);

			if (!grown) {
				free(buffer);
				afc_file_close(afc->client, handle);
				return sid_fail(SID_E_NO_MEMORY, "read buffer allocation failed");
			}
			buffer = grown;
			capacity = next;
		}

		error = afc_file_read(afc->client, handle, buffer + used, SID_AFC_CHUNK, &received);
		if (error != AFC_E_SUCCESS) {
			free(buffer);
			afc_file_close(afc->client, handle);
			return afc_failure(error, "could not read", path);
		}
		if (received == 0) {
			break;
		}
		used += received;
	}

	afc_file_close(afc->client, handle);

	if (!buffer) {
		buffer = (char *)malloc(1);
		if (!buffer) {
			return sid_fail(SID_E_NO_MEMORY, "read buffer allocation failed");
		}
	}
	*data = buffer;
	if (size) {
		*size = used;
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_write_file(sid_afc_t *afc,
                               const char *path,
                               const void *data,
                               uint64_t size)
{
	uint64_t handle = 0;
	uint64_t offset = 0;
	const char *bytes = (const char *)data;
	afc_error_t error;
	sid_error_t result;

	if (!afc || !path || (!data && size > 0)) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_write_file: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	result = afc_open(afc->client, path, AFC_FOPEN_WRONLY, &handle);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	while (offset < size) {
		uint32_t chunk = (uint32_t)((size - offset) > SID_AFC_CHUNK ? SID_AFC_CHUNK : (size - offset));
		uint32_t written = 0;

		error = afc_file_write(afc->client, handle, bytes + offset, chunk, &written);
		if (error != AFC_E_SUCCESS || written != chunk) {
			afc_file_close(afc->client, handle);
			if (error == AFC_E_SUCCESS) {
				return sid_fail(SID_E_IO, "short write to %s", path);
			}
			return afc_failure(error, "could not write", path);
		}
		offset += written;
	}

	afc_file_close(afc->client, handle);
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_read_to_file(sid_afc_t *afc,
                                 const char *path,
                                 const char *local_path)
{
	uint64_t handle = 0;
	FILE *output;
	afc_error_t error;
	sid_error_t result;
	char *buffer;

	if (!afc || !path || !local_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_read_to_file: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	buffer = sid_afc_io_buffer(afc);
	if (!buffer) {
		return sid_fail(SID_E_NO_MEMORY, "AFC read buffer allocation failed");
	}

	output = fopen(local_path, "wb");
	if (!output) {
		return sid_fail(SID_E_IO, "could not create %s: %s", local_path, strerror(errno));
	}
	setvbuf(output, NULL, _IONBF, 0);

	result = afc_open(afc->client, path, AFC_FOPEN_RDONLY, &handle);
	if (result != SID_E_SUCCESS) {
		fclose(output);
		return result;
	}

	for (;;) {
		uint32_t received = 0;

		error = afc_file_read(afc->client, handle, buffer, SID_AFC_CHUNK, &received);
		if (error != AFC_E_SUCCESS) {
			afc_file_close(afc->client, handle);
			fclose(output);
			return afc_failure(error, "could not read", path);
		}
		if (received == 0) {
			break;
		}
		if (fwrite(buffer, 1, received, output) != received) {
			afc_file_close(afc->client, handle);
			fclose(output);
			return sid_fail(SID_E_IO, "could not write %s: %s", local_path, strerror(errno));
		}
	}

	afc_file_close(afc->client, handle);
	if (fclose(output) != 0) {
		return sid_fail(SID_E_IO, "could not finish %s: %s", local_path, strerror(errno));
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_write_from_file(sid_afc_t *afc,
                                    const char *path,
                                    const char *local_path)
{
	uint64_t handle = 0;
	FILE *input;
	afc_error_t error;
	sid_error_t result;
	char *buffer;
	size_t received;

	if (!afc || !path || !local_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_write_from_file: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	buffer = sid_afc_io_buffer(afc);
	if (!buffer) {
		return sid_fail(SID_E_NO_MEMORY, "AFC write buffer allocation failed");
	}

	input = fopen(local_path, "rb");
	if (!input) {
		return sid_fail(SID_E_IO, "could not open %s: %s", local_path, strerror(errno));
	}
	setvbuf(input, NULL, _IONBF, 0);

	result = afc_open(afc->client, path, AFC_FOPEN_WRONLY, &handle);
	if (result != SID_E_SUCCESS) {
		fclose(input);
		return result;
	}

	while ((received = fread(buffer, 1, SID_AFC_CHUNK, input)) > 0) {
		uint32_t written = 0;

		error = afc_file_write(afc->client, handle, buffer, (uint32_t)received, &written);
		if (error != AFC_E_SUCCESS || written != received) {
			afc_file_close(afc->client, handle);
			fclose(input);
			if (error == AFC_E_SUCCESS) {
				return sid_fail(SID_E_IO, "short write to %s", path);
			}
			return afc_failure(error, "could not write", path);
		}
	}

	afc_file_close(afc->client, handle);
	fclose(input);
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_remove(sid_afc_t *afc, const char *path)
{
	afc_error_t error;

	if (!afc || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_remove: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	error = afc_remove_path(afc->client, path);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not remove", path);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_remove_recursive(sid_afc_t *afc, const char *path)
{
	sid_afc_file_info_t info;
	sid_error_t result;

	if (!afc || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_remove_recursive: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	result = sid_afc_stat(afc, path, &info);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	if (info.is_dir) {
		char **entries = NULL;
		size_t index;

		result = sid_afc_listdir(afc, path, &entries);
		if (result != SID_E_SUCCESS) {
			return result;
		}
		for (index = 0; entries[index]; index++) {
			char *child = NULL;
			size_t length = strlen(path) + strlen(entries[index]) + 2;

			child = (char *)malloc(length);
			if (!child) {
				sid_free_string_list(entries);
				return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
			}
			snprintf(child, length, "%s/%s", path, entries[index]);
			result = sid_afc_remove_recursive(afc, child);
			free(child);
			if (result != SID_E_SUCCESS) {
				sid_free_string_list(entries);
				return result;
			}
		}
		sid_free_string_list(entries);
	}

	return sid_afc_remove(afc, path);
}

sid_error_t sid_afc_mkdir(sid_afc_t *afc, const char *path)
{
	afc_error_t error;

	if (!afc || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_mkdir: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	error = afc_make_directory(afc->client, path);
	if (error != AFC_E_SUCCESS && error != AFC_E_OBJECT_EXISTS) {
		return afc_failure(error, "could not create directory", path);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_mkdir_p(sid_afc_t *afc, const char *path)
{
	char *copy;
	char *cursor;
	sid_error_t result = SID_E_SUCCESS;

	if (!afc || !path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_mkdir_p: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	copy = strdup(path);
	if (!copy) {
		return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
	}

	for (cursor = copy + 1; *cursor; cursor++) {
		if (*cursor != '/') {
			continue;
		}
		*cursor = '\0';
		result = sid_afc_mkdir(afc, copy);
		*cursor = '/';
		if (result != SID_E_SUCCESS) {
			free(copy);
			return result;
		}
	}
	result = sid_afc_mkdir(afc, copy);
	free(copy);
	return result;
}

sid_error_t sid_afc_rename(sid_afc_t *afc, const char *from, const char *to)
{
	afc_error_t error;

	if (!afc || !from || !to) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_rename: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	error = afc_rename_path(afc->client, from, to);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not rename", from);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_stat(sid_afc_t *afc, const char *path, sid_afc_file_info_t *info)
{
	plist_t native = NULL;
	plist_t node;
	afc_error_t error;
	uint64_t value = 0;
	char *type = NULL;

	if (!afc || !path || !info) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_stat: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	memset(info, 0, sizeof(*info));

	error = afc_get_file_info_plist(afc->client, path, &native);
	if (error != AFC_E_SUCCESS || !native) {
		return afc_failure(error, "could not stat", path);
	}

	node = plist_dict_get_item(native, "st_size");
	if (node) {
		plist_get_uint_val(node, &value);
		info->size = value;
	}

	node = plist_dict_get_item(native, "st_mtime");
	if (node) {
		plist_get_uint_val(node, &value);
		info->mtime = value;
	}

	node = plist_dict_get_item(native, "st_mode");
	if (node) {
		plist_get_uint_val(node, &value);
		info->mode = (uint32_t)value;
	}

	node = plist_dict_get_item(native, "st_ifmt");
	if (node) {
		plist_get_string_val(node, &type);
		if (type) {
			info->is_dir = (strcmp(type, "S_IFDIR") == 0);
			free(type);
		}
	}

	plist_free(native);
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_exists(sid_afc_t *afc, const char *path, int *exists)
{
	plist_t native = NULL;
	afc_error_t error;

	if (!afc || !path || !exists) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_exists: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*exists = 0;

	error = afc_get_file_info_plist(afc->client, path, &native);
	if (native) {
		plist_free(native);
	}
	if (error == AFC_E_SUCCESS) {
		*exists = 1;
		return SID_E_SUCCESS;
	}
	if (error == AFC_E_OBJECT_NOT_FOUND) {
		return SID_E_SUCCESS;
	}
	return afc_failure(error, "could not stat", path);
}

sid_error_t sid_afc_get_size(sid_afc_t *afc, const char *path, uint64_t *size)
{
	sid_afc_file_info_t info;
	sid_error_t result;

	if (!size) {
		return sid_fail(SID_E_INVALID_ARG, "size output is NULL");
	}
	if (!afc) {
		return sid_fail(SID_E_INVALID_ARG, "AFC connection is closed");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	result = sid_afc_stat(afc, path, &info);
	if (result != SID_E_SUCCESS) {
		return result;
	}
	*size = info.size;
	return SID_E_SUCCESS;
}

static void transfer_report(struct sid_transfer *transfer, uint64_t added)
{
	transfer->done += added;
	if (transfer->progress) {
		transfer->progress(transfer->done, transfer->total, transfer->user);
	}
}

static uint64_t local_tree_size(const char *path)
{
	struct stat status;
	uint64_t total = 0;

	if (stat(path, &status) != 0) {
		return 0;
	}
	if (!S_ISDIR(status.st_mode)) {
		return (uint64_t)status.st_size;
	}

	{
		DIR *directory = opendir(path);
		struct dirent *entry;

		if (!directory) {
			return 0;
		}
		while ((entry = readdir(directory)) != NULL) {
			char *child;
			size_t length;

			if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
				continue;
			}
			length = strlen(path) + strlen(entry->d_name) + 2;
			child = (char *)malloc(length);
			if (!child) {
				continue;
			}
			snprintf(child, length, "%s/%s", path, entry->d_name);
			total += local_tree_size(child);
			free(child);
		}
		closedir(directory);
	}
	return total;
}

static sid_error_t push_file(sid_afc_t *afc,
                             const char *local_path,
                             const char *remote_path,
                             struct sid_transfer *transfer)
{
	uint64_t handle = 0;
	FILE *input;
	afc_error_t error;
	sid_error_t result;
	char *buffer;
	size_t received;

	buffer = sid_afc_io_buffer(afc);
	if (!buffer) {
		return sid_fail(SID_E_NO_MEMORY, "AFC write buffer allocation failed");
	}

	input = fopen(local_path, "rb");
	if (!input) {
		return sid_fail(SID_E_IO, "could not open %s: %s", local_path, strerror(errno));
	}
	setvbuf(input, NULL, _IONBF, 0);

	result = afc_open(afc->client, remote_path, AFC_FOPEN_WRONLY, &handle);
	if (result != SID_E_SUCCESS) {
		fclose(input);
		return result;
	}

	while ((received = fread(buffer, 1, SID_AFC_CHUNK, input)) > 0) {
		uint32_t written = 0;

		error = afc_file_write(afc->client, handle, buffer, (uint32_t)received, &written);
		if (error != AFC_E_SUCCESS || written != received) {
			afc_file_close(afc->client, handle);
			fclose(input);
			if (error == AFC_E_SUCCESS) {
				return sid_fail(SID_E_IO, "short write to %s", remote_path);
			}
			return afc_failure(error, "could not write", remote_path);
		}
		transfer_report(transfer, written);
	}

	afc_file_close(afc->client, handle);
	fclose(input);
	return SID_E_SUCCESS;
}

static sid_error_t push_path(sid_afc_t *afc,
                             const char *local_path,
                             const char *remote_path,
                             struct sid_transfer *transfer)
{
	struct stat status;
	sid_error_t result;

	if (stat(local_path, &status) != 0) {
		return sid_fail(SID_E_IO, "could not stat %s: %s", local_path, strerror(errno));
	}

	if (!S_ISDIR(status.st_mode)) {
		return push_file(afc, local_path, remote_path, transfer);
	}

	result = sid_afc_mkdir(afc, remote_path);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	{
		DIR *directory = opendir(local_path);
		struct dirent *entry;

		if (!directory) {
			return sid_fail(SID_E_IO, "could not open %s: %s", local_path, strerror(errno));
		}
		while ((entry = readdir(directory)) != NULL) {
			char *local_child;
			char *remote_child;
			size_t local_length;
			size_t remote_length;

			if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
				continue;
			}
			local_length = strlen(local_path) + strlen(entry->d_name) + 2;
			remote_length = strlen(remote_path) + strlen(entry->d_name) + 2;
			local_child = (char *)malloc(local_length);
			remote_child = (char *)malloc(remote_length);
			if (!local_child || !remote_child) {
				free(local_child);
				free(remote_child);
				closedir(directory);
				return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
			}
			snprintf(local_child, local_length, "%s/%s", local_path, entry->d_name);
			snprintf(remote_child, remote_length, "%s/%s", remote_path, entry->d_name);
			result = push_path(afc, local_child, remote_child, transfer);
			free(local_child);
			free(remote_child);
			if (result != SID_E_SUCCESS) {
				closedir(directory);
				return result;
			}
		}
		closedir(directory);
	}
	return SID_E_SUCCESS;
}

static sid_error_t pull_file(sid_afc_t *afc,
                             const char *remote_path,
                             const char *local_path,
                             struct sid_transfer *transfer)
{
	uint64_t handle = 0;
	FILE *output;
	afc_error_t error;
	sid_error_t result;
	char *buffer;

	buffer = sid_afc_io_buffer(afc);
	if (!buffer) {
		return sid_fail(SID_E_NO_MEMORY, "AFC read buffer allocation failed");
	}

	output = fopen(local_path, "wb");
	if (!output) {
		return sid_fail(SID_E_IO, "could not create %s: %s", local_path, strerror(errno));
	}
	setvbuf(output, NULL, _IONBF, 0);

	result = afc_open(afc->client, remote_path, AFC_FOPEN_RDONLY, &handle);
	if (result != SID_E_SUCCESS) {
		fclose(output);
		return result;
	}

	for (;;) {
		uint32_t received = 0;

		error = afc_file_read(afc->client, handle, buffer, SID_AFC_CHUNK, &received);
		if (error != AFC_E_SUCCESS) {
			afc_file_close(afc->client, handle);
			fclose(output);
			return afc_failure(error, "could not read", remote_path);
		}
		if (received == 0) {
			break;
		}
		if (fwrite(buffer, 1, received, output) != received) {
			afc_file_close(afc->client, handle);
			fclose(output);
			return sid_fail(SID_E_IO, "could not write %s: %s", local_path, strerror(errno));
		}
		transfer_report(transfer, received);
	}

	afc_file_close(afc->client, handle);
	fclose(output);
	return SID_E_SUCCESS;
}

static sid_error_t pull_path(sid_afc_t *afc,
                             const char *remote_path,
                             const char *local_path,
                             struct sid_transfer *transfer)
{
	sid_afc_file_info_t info;
	sid_error_t result;

	result = sid_afc_stat(afc, remote_path, &info);
	if (result != SID_E_SUCCESS) {
		return result;
	}

	if (!info.is_dir) {
		return pull_file(afc, remote_path, local_path, transfer);
	}

	if (sid_mkdir(local_path) != 0 && errno != EEXIST) {
		return sid_fail(SID_E_IO, "could not create %s: %s", local_path, strerror(errno));
	}

	{
		char **entries = NULL;
		size_t index;

		result = sid_afc_listdir(afc, remote_path, &entries);
		if (result != SID_E_SUCCESS) {
			return result;
		}
		for (index = 0; entries[index]; index++) {
			char *remote_child = NULL;
			char *local_child = NULL;
			size_t remote_length = strlen(remote_path) + strlen(entries[index]) + 2;
			size_t local_length = strlen(local_path) + strlen(entries[index]) + 2;

			remote_child = (char *)malloc(remote_length);
			local_child = (char *)malloc(local_length);
			if (!remote_child || !local_child) {
				free(remote_child);
				free(local_child);
				sid_free_string_list(entries);
				return sid_fail(SID_E_NO_MEMORY, "path allocation failed");
			}
			snprintf(remote_child, remote_length, "%s/%s", remote_path, entries[index]);
			snprintf(local_child, local_length, "%s/%s", local_path, entries[index]);
			result = pull_path(afc, remote_child, local_child, transfer);
			free(remote_child);
			free(local_child);
			if (result != SID_E_SUCCESS) {
				sid_free_string_list(entries);
				return result;
			}
		}
		sid_free_string_list(entries);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_push(sid_afc_t *afc,
                         const char *local_path,
                         const char *remote_path,
                         sid_progress_cb_t progress,
                         void *user)
{
	struct sid_transfer transfer;
	sid_error_t result;

	if (!afc || !local_path || !remote_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_push: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	transfer.progress = progress;
	transfer.user = user;
	transfer.done = 0;
	transfer.total = local_tree_size(local_path);
	if (progress) {
		progress(0, transfer.total, user);
	}

	result = push_path(afc, local_path, remote_path, &transfer);
	if (result == SID_E_SUCCESS && progress && transfer.total == 0) {
		progress(0, 0, user);
	}
	return result;
}

sid_error_t sid_afc_get_device_info(sid_afc_t *afc, sid_afc_device_info_t *info)
{
	plist_t native = NULL;
	plist_t node;
	afc_error_t error;
	uint64_t value = 0;
	char *model = NULL;

	if (!afc || !info) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_get_device_info: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	memset(info, 0, sizeof(*info));

	error = afc_get_device_info_plist(afc->client, &native);
	if (error != AFC_E_SUCCESS || !native) {
		return afc_failure(error, "could not read device info", "");
	}

	node = plist_dict_get_item(native, "Model");
	if (node && plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &model);
		info->model = model;
	}
	node = plist_dict_get_item(native, "FSTotalBytes");
	if (node) {
		plist_get_uint_val(node, &value);
		info->total_bytes = value;
	}
	node = plist_dict_get_item(native, "FSFreeBytes");
	if (node) {
		plist_get_uint_val(node, &value);
		info->free_bytes = value;
	}
	node = plist_dict_get_item(native, "FSBlockSize");
	if (node) {
		plist_get_uint_val(node, &value);
		info->block_size = value;
	}

	plist_free(native);
	return SID_E_SUCCESS;
}

void sid_afc_device_info_free(sid_afc_device_info_t *info)
{
	if (!info) {
		return;
	}
	free(info->model);
	info->model = NULL;
}

sid_error_t sid_afc_get_link_target(sid_afc_t *afc, const char *path, char **target)
{
	plist_t native = NULL;
	plist_t node;
	afc_error_t error;
	char *value = NULL;

	if (!afc || !path || !target) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_get_link_target: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*target = NULL;

	error = afc_get_file_info_plist(afc->client, path, &native);
	if (error != AFC_E_SUCCESS || !native) {
		return afc_failure(error, "could not stat", path);
	}

	node = plist_dict_get_item(native, "st_link_target");
	if (node && plist_get_node_type(node) == PLIST_STRING) {
		plist_get_string_val(node, &value);
		*target = value;
	}
	plist_free(native);
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_stream_open(sid_afc_t *afc, const char *path, int mode, uint64_t *handle)
{
	afc_error_t error;
	afc_file_mode_t file_mode;

	if (!afc || !path || !handle) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_stream_open: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	file_mode = mode == 4 ? AFC_FOPEN_WRONLY : AFC_FOPEN_RDONLY;
	error = afc_file_open(afc->client, path, file_mode, handle);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not open", path);
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_stream_read(sid_afc_t *afc, uint64_t handle, void *buffer, uint32_t length, uint32_t *read_bytes)
{
	afc_error_t error;

	if (!afc || !buffer || !read_bytes) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_stream_read: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*read_bytes = 0;
	error = afc_file_read(afc->client, handle, (char *)buffer, length, read_bytes);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not read file", "");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_stream_write(sid_afc_t *afc, uint64_t handle, const void *buffer, uint32_t length, uint32_t *written_bytes)
{
	afc_error_t error;

	if (!afc || !buffer || !written_bytes) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_stream_write: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	*written_bytes = 0;
	error = afc_file_write(afc->client, handle, (const char *)buffer, length, written_bytes);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not write file", "");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_stream_close(sid_afc_t *afc, uint64_t handle)
{
	afc_error_t error;

	if (!afc) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_stream_close: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));
	error = afc_file_close(afc->client, handle);
	if (error != AFC_E_SUCCESS) {
		return afc_failure(error, "could not close file", "");
	}
	return SID_E_SUCCESS;
}

sid_error_t sid_afc_pull(sid_afc_t *afc,
                         const char *remote_path,
                         const char *local_path,
                         sid_progress_cb_t progress,
                         void *user)
{
	struct sid_transfer transfer;
	sid_error_t result;

	if (!afc || !remote_path || !local_path) {
		return sid_fail(SID_E_INVALID_ARG, "sid_afc_pull: invalid argument");
	}
	SID_GUARD_ACQUIRE(afc->guard, sid_fail(SID_E_INVALID_ARG, "AFC connection is closed"));

	transfer.progress = progress;
	transfer.user = user;
	transfer.done = 0;
	transfer.total = 0;
	if (progress) {
		progress(0, 0, user);
	}

	result = pull_path(afc, remote_path, local_path, &transfer);
	return result;
}
