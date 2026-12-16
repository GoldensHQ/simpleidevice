/*
 * error.c
 * Error formatting and upstream -> simpleidevice error mapping.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

#include "sid_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define SID_THREAD_LOCAL __declspec(thread)
#else
#define SID_THREAD_LOCAL _Thread_local
#endif

static SID_THREAD_LOCAL char sid_error_buffer[1024];

const char *sid_strerror(sid_error_t error)
{
	switch (error) {
	case SID_E_SUCCESS: return "success";
	case SID_E_INVALID_ARG: return "invalid argument";
	case SID_E_NO_MEMORY: return "out of memory";
	case SID_E_NOT_FOUND: return "not found";
	case SID_E_INVALID_CONF: return "invalid configuration";
	case SID_E_PAIRING_REQUIRED: return "device is not paired";
	case SID_E_PASSWORD_REQUIRED: return "password required";
	case SID_E_DEVICE_LOCKED: return "device is locked";
	case SID_E_PERMISSION_DENIED: return "permission denied";
	case SID_E_NOT_SUPPORTED: return "operation not supported";
	case SID_E_TIMEOUT: return "timed out";
	case SID_E_CONNECTION: return "connection failed";
	case SID_E_IO: return "I/O error";
	case SID_E_NO_SPACE: return "no space left";
	case SID_E_ALREADY_EXISTS: return "already exists";
	case SID_E_DIR_NOT_EMPTY: return "directory not empty";
	case SID_E_BACKUP_PASSWORD: return "backup password missing or wrong";
	case SID_E_CRYPTO: return "encryption error";
	case SID_E_CANCELLED: return "cancelled";
	case SID_E_PROTOCOL: return "unexpected device response";
	case SID_E_UNKNOWN: return "unknown error";
	case SID_E_AUTH_FAILED: return "Apple ID sign-in failed";
	default: return "unknown error";
	}
}

const char *sid_last_error(void)
{
	return sid_error_buffer[0] ? sid_error_buffer : NULL;
}

void sid_clear_error(void)
{
	sid_error_buffer[0] = '\0';
}

void sid_set_error(const char *format, ...)
{
	va_list args;

	va_start(args, format);
	vsnprintf(sid_error_buffer, sizeof(sid_error_buffer), format, args);
	va_end(args);
}

sid_error_t sid_fail(sid_error_t code, const char *format, ...)
{
	va_list args;
	size_t used;

	va_start(args, format);
	vsnprintf(sid_error_buffer, sizeof(sid_error_buffer), format, args);
	va_end(args);

	/* Nothing meaningful was passed: fall back to the generic text. */
	used = strlen(sid_error_buffer);
	if (used == 0) {
		snprintf(sid_error_buffer, sizeof(sid_error_buffer), "%s", sid_strerror(code));
	}
	return code;
}

const char *sid_version(void)
{
#ifdef STRIP_DEBUG_CODE
	return "simpleidevice " SIMPLEIDEVICE_VERSION "@" SIMPLEIDEVICE_GIT_COMMIT " PRODUCTION";
#else
	return "simpleidevice " SIMPLEIDEVICE_VERSION "@" SIMPLEIDEVICE_GIT_COMMIT " DEBUG";
#endif
}

void sid_free(void *pointer)
{
	free(pointer);
}

void sid_free_string_list(char **list)
{
	char **entry;

	if (!list) {
		return;
	}
	for (entry = list; *entry; entry++) {
		free(*entry);
	}
	free(list);
}

sid_error_t sid_map_idevice_error(idevice_error_t error)
{
	switch (error) {
	case IDEVICE_E_SUCCESS: return SID_E_SUCCESS;
	case IDEVICE_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case IDEVICE_E_NO_DEVICE: return SID_E_NOT_FOUND;
	case IDEVICE_E_NOT_ENOUGH_DATA: return SID_E_PROTOCOL;
	case IDEVICE_E_CONNREFUSED: return SID_E_CONNECTION;
	case IDEVICE_E_SSL_ERROR: return SID_E_CRYPTO;
	case IDEVICE_E_TIMEOUT: return SID_E_TIMEOUT;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_lockdown_error(lockdownd_error_t error)
{
	switch (error) {
	case LOCKDOWN_E_SUCCESS: return SID_E_SUCCESS;
	case LOCKDOWN_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case LOCKDOWN_E_INVALID_CONF: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case LOCKDOWN_E_PAIRING_FAILED: return SID_E_PAIRING_REQUIRED;
	case LOCKDOWN_E_SSL_ERROR: return SID_E_CRYPTO;
	case LOCKDOWN_E_DICT_ERROR: return SID_E_PROTOCOL;
	case LOCKDOWN_E_RECEIVE_TIMEOUT: return SID_E_TIMEOUT;
	case LOCKDOWN_E_MUX_ERROR: return SID_E_CONNECTION;
	case LOCKDOWN_E_NO_RUNNING_SESSION: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_INVALID_RESPONSE: return SID_E_PROTOCOL;
	case LOCKDOWN_E_MISSING_KEY: return SID_E_NOT_FOUND;
	case LOCKDOWN_E_MISSING_VALUE: return SID_E_NOT_FOUND;
	case LOCKDOWN_E_GET_PROHIBITED: return SID_E_PERMISSION_DENIED;
	case LOCKDOWN_E_SET_PROHIBITED: return SID_E_PERMISSION_DENIED;
	case LOCKDOWN_E_REMOVE_PROHIBITED: return SID_E_PERMISSION_DENIED;
	case LOCKDOWN_E_IMMUTABLE_VALUE: return SID_E_PERMISSION_DENIED;
	case LOCKDOWN_E_PASSWORD_PROTECTED: return SID_E_DEVICE_LOCKED;
	case LOCKDOWN_E_USER_DENIED_PAIRING: return SID_E_PAIRING_REQUIRED;
	case LOCKDOWN_E_PAIRING_DIALOG_RESPONSE_PENDING: return SID_E_PAIRING_REQUIRED;
	case LOCKDOWN_E_MISSING_HOST_ID: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_INVALID_HOST_ID: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_SESSION_ACTIVE: return SID_E_ALREADY_EXISTS;
	case LOCKDOWN_E_SESSION_INACTIVE: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_MISSING_SESSION_ID: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_INVALID_SESSION_ID: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_MISSING_SERVICE: return SID_E_NOT_FOUND;
	case LOCKDOWN_E_INVALID_SERVICE: return SID_E_NOT_SUPPORTED;
	case LOCKDOWN_E_SERVICE_LIMIT: return SID_E_NOT_SUPPORTED;
	case LOCKDOWN_E_MISSING_PAIR_RECORD: return SID_E_PAIRING_REQUIRED;
	case LOCKDOWN_E_SAVE_PAIR_RECORD_FAILED: return SID_E_IO;
	case LOCKDOWN_E_INVALID_PAIR_RECORD: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_INVALID_ACTIVATION_RECORD: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_MISSING_ACTIVATION_RECORD: return SID_E_INVALID_CONF;
	case LOCKDOWN_E_SERVICE_PROHIBITED: return SID_E_NOT_SUPPORTED;
	case LOCKDOWN_E_ESCROW_LOCKED: return SID_E_DEVICE_LOCKED;
	case LOCKDOWN_E_PAIRING_PROHIBITED_OVER_THIS_CONNECTION: return SID_E_NOT_SUPPORTED;
	case LOCKDOWN_E_FMIP_PROTECTED: return SID_E_DEVICE_LOCKED;
	case LOCKDOWN_E_MC_PROTECTED: return SID_E_DEVICE_LOCKED;
	case LOCKDOWN_E_MC_CHALLENGE_REQUIRED: return SID_E_DEVICE_LOCKED;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_afc_error(afc_error_t error)
{
	switch (error) {
	case AFC_E_SUCCESS: return SID_E_SUCCESS;
	case AFC_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case AFC_E_OBJECT_NOT_FOUND: return SID_E_NOT_FOUND;
	case AFC_E_OBJECT_IS_DIR: return SID_E_INVALID_ARG;
	case AFC_E_PERM_DENIED: return SID_E_PERMISSION_DENIED;
	case AFC_E_OBJECT_EXISTS: return SID_E_ALREADY_EXISTS;
	case AFC_E_DIR_NOT_EMPTY: return SID_E_DIR_NOT_EMPTY;
	case AFC_E_NO_SPACE_LEFT: return SID_E_NO_SPACE;
	case AFC_E_READ_ERROR: return SID_E_IO;
	case AFC_E_WRITE_ERROR: return SID_E_IO;
	case AFC_E_IO_ERROR: return SID_E_IO;
	case AFC_E_OP_TIMEOUT: return SID_E_TIMEOUT;
	case AFC_E_MUX_ERROR: return SID_E_CONNECTION;
	case AFC_E_SERVICE_NOT_CONNECTED: return SID_E_CONNECTION;
	case AFC_E_NO_MEM: return SID_E_NO_MEMORY;
	case AFC_E_END_OF_DATA: return SID_E_IO;
	case AFC_E_OP_NOT_SUPPORTED: return SID_E_NOT_SUPPORTED;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_instproxy_error(instproxy_error_t error)
{
	switch (error) {
	case INSTPROXY_E_SUCCESS: return SID_E_SUCCESS;
	case INSTPROXY_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case INSTPROXY_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case INSTPROXY_E_CONN_FAILED: return SID_E_CONNECTION;
	case INSTPROXY_E_OP_IN_PROGRESS: return SID_E_PROTOCOL;
	case INSTPROXY_E_OP_FAILED: return SID_E_UNKNOWN;
	case INSTPROXY_E_RECEIVE_TIMEOUT: return SID_E_TIMEOUT;
	case INSTPROXY_E_ALREADY_ARCHIVED: return SID_E_ALREADY_EXISTS;
	case INSTPROXY_E_APPLICATION_ALREADY_INSTALLED: return SID_E_ALREADY_EXISTS;
	case INSTPROXY_E_MISSING_BUNDLE_PATH: return SID_E_NOT_FOUND;
	case INSTPROXY_E_MISSING_CONTAINER: return SID_E_NOT_FOUND;
	case INSTPROXY_E_MISSING_APPLICATION_IDENTIFIER: return SID_E_NOT_FOUND;
	case INSTPROXY_E_LOOKUP_FAILED: return SID_E_NOT_FOUND;
	case INSTPROXY_E_INSTALL_PROHIBITED: return SID_E_PERMISSION_DENIED;
	case INSTPROXY_E_UNINSTALL_PROHIBITED: return SID_E_PERMISSION_DENIED;
	case INSTPROXY_E_NOT_ENTITLED: return SID_E_PERMISSION_DENIED;
	case INSTPROXY_E_UNKNOWN_COMMAND: return SID_E_NOT_SUPPORTED;
	case INSTPROXY_E_DEVICE_OS_VERSION_TOO_LOW: return SID_E_NOT_SUPPORTED;
	case INSTPROXY_E_DEVICE_FAMILY_NOT_SUPPORTED: return SID_E_NOT_SUPPORTED;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_house_arrest_error(house_arrest_error_t error)
{
	switch (error) {
	case HOUSE_ARREST_E_SUCCESS: return SID_E_SUCCESS;
	case HOUSE_ARREST_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case HOUSE_ARREST_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case HOUSE_ARREST_E_CONN_FAILED: return SID_E_CONNECTION;
	case HOUSE_ARREST_E_INVALID_MODE: return SID_E_INVALID_ARG;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_diagnostics_error(diagnostics_relay_error_t error)
{
	switch (error) {
	case DIAGNOSTICS_RELAY_E_SUCCESS: return SID_E_SUCCESS;
	case DIAGNOSTICS_RELAY_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case DIAGNOSTICS_RELAY_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case DIAGNOSTICS_RELAY_E_MUX_ERROR: return SID_E_CONNECTION;
	case DIAGNOSTICS_RELAY_E_UNKNOWN_REQUEST: return SID_E_NOT_SUPPORTED;
	case DIAGNOSTICS_RELAY_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_sbservices_error(sbservices_error_t error)
{
	switch (error) {
	case SBSERVICES_E_SUCCESS: return SID_E_SUCCESS;
	case SBSERVICES_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case SBSERVICES_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case SBSERVICES_E_CONN_FAILED: return SID_E_CONNECTION;
	case SBSERVICES_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_screenshotr_error(screenshotr_error_t error)
{
	switch (error) {
	case SCREENSHOTR_E_SUCCESS: return SID_E_SUCCESS;
	case SCREENSHOTR_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case SCREENSHOTR_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case SCREENSHOTR_E_MUX_ERROR: return SID_E_CONNECTION;
	case SCREENSHOTR_E_SSL_ERROR: return SID_E_CRYPTO;
	case SCREENSHOTR_E_RECEIVE_TIMEOUT: return SID_E_TIMEOUT;
	case SCREENSHOTR_E_BAD_VERSION: return SID_E_PROTOCOL;
	case SCREENSHOTR_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_syslog_error(syslog_relay_error_t error)
{
	switch (error) {
	case SYSLOG_RELAY_E_SUCCESS: return SID_E_SUCCESS;
	case SYSLOG_RELAY_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case SYSLOG_RELAY_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

const char *sid_instproxy_strerror(instproxy_error_t error)
{
	return sid_strerror(sid_map_instproxy_error(error));
}

const char *sid_house_arrest_strerror(house_arrest_error_t error)
{
	return sid_strerror(sid_map_house_arrest_error(error));
}

const char *sid_diagnostics_relay_strerror(diagnostics_relay_error_t error)
{
	return sid_strerror(sid_map_diagnostics_error(error));
}

const char *sid_sbservices_strerror(sbservices_error_t error)
{
	return sid_strerror(sid_map_sbservices_error(error));
}

const char *sid_screenshotr_strerror(screenshotr_error_t error)
{
	return sid_strerror(sid_map_screenshotr_error(error));
}

const char *sid_syslog_relay_strerror(syslog_relay_error_t error)
{
	return sid_strerror(sid_map_syslog_error(error));
}

const char *sid_np_strerror(np_error_t error)
{
	return sid_strerror(sid_map_np_error(error));
}

sid_error_t sid_map_np_error(np_error_t error)
{
	switch (error) {
	case NP_E_SUCCESS: return SID_E_SUCCESS;
	case NP_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case NP_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case NP_E_CONN_FAILED: return SID_E_CONNECTION;
	case NP_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_misagent_error(misagent_error_t error)
{
	switch (error) {
	case MISAGENT_E_SUCCESS: return SID_E_SUCCESS;
	case MISAGENT_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case MISAGENT_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case MISAGENT_E_CONN_FAILED: return SID_E_CONNECTION;
	case MISAGENT_E_REQUEST_FAILED: return SID_E_UNKNOWN;
	case MISAGENT_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_mounter_error(mobile_image_mounter_error_t error)
{
	switch (error) {
	case MOBILE_IMAGE_MOUNTER_E_SUCCESS: return SID_E_SUCCESS;
	case MOBILE_IMAGE_MOUNTER_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case MOBILE_IMAGE_MOUNTER_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case MOBILE_IMAGE_MOUNTER_E_CONN_FAILED: return SID_E_CONNECTION;
	case MOBILE_IMAGE_MOUNTER_E_COMMAND_FAILED: return SID_E_UNKNOWN;
	case MOBILE_IMAGE_MOUNTER_E_DEVICE_LOCKED: return SID_E_DEVICE_LOCKED;
	case MOBILE_IMAGE_MOUNTER_E_NOT_SUPPORTED: return SID_E_NOT_SUPPORTED;
	case MOBILE_IMAGE_MOUNTER_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_heartbeat_error(heartbeat_error_t error)
{
	switch (error) {
	case HEARTBEAT_E_SUCCESS: return SID_E_SUCCESS;
	case HEARTBEAT_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case HEARTBEAT_E_PLIST_ERROR: return SID_E_PROTOCOL;
	case HEARTBEAT_E_MUX_ERROR: return SID_E_CONNECTION;
	case HEARTBEAT_E_SSL_ERROR: return SID_E_CRYPTO;
	case HEARTBEAT_E_NOT_ENOUGH_DATA: return SID_E_PROTOCOL;
	case HEARTBEAT_E_TIMEOUT: return SID_E_TIMEOUT;
	case HEARTBEAT_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

sid_error_t sid_map_debugserver_error(debugserver_error_t error)
{
	switch (error) {
	case DEBUGSERVER_E_SUCCESS: return SID_E_SUCCESS;
	case DEBUGSERVER_E_INVALID_ARG: return SID_E_INVALID_ARG;
	case DEBUGSERVER_E_MUX_ERROR: return SID_E_CONNECTION;
	case DEBUGSERVER_E_SSL_ERROR: return SID_E_CRYPTO;
	case DEBUGSERVER_E_RESPONSE_ERROR: return SID_E_PROTOCOL;
	case DEBUGSERVER_E_TIMEOUT: return SID_E_TIMEOUT;
	case DEBUGSERVER_E_UNKNOWN_ERROR: return SID_E_UNKNOWN;
	default: return SID_E_UNKNOWN;
	}
}

const char *sid_misagent_strerror(misagent_error_t error)
{
	return sid_strerror(sid_map_misagent_error(error));
}

const char *sid_mounter_strerror(mobile_image_mounter_error_t error)
{
	return sid_strerror(sid_map_mounter_error(error));
}

const char *sid_heartbeat_strerror(heartbeat_error_t error)
{
	return sid_strerror(sid_map_heartbeat_error(error));
}

const char *sid_debugserver_strerror(debugserver_error_t error)
{
	return sid_strerror(sid_map_debugserver_error(error));
}
