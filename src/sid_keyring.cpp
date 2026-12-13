/*
 * sid_keyring.cpp - optional system keyring backend for secrets.
 *
 * Compiled unconditionally: when no backend is configured the public API is
 * still exported and reports SID_E_NOT_SUPPORTED / SID_E_NOT_FOUND.
 */

extern "C" {
#include "sid_internal.h"
}

#include <cstdlib>
#include <cstring>
#include <string>

#if defined(SID_KEYRING_LIBSECRET)
#include <libsecret/secret.h>

static const SecretSchema kSchema = {
	"org.simpleidevice.appleid",
	SECRET_SCHEMA_NONE,
	{
		{ "service", SECRET_SCHEMA_ATTRIBUTE_STRING },
		{ "account", SECRET_SCHEMA_ATTRIBUTE_STRING },
	}
};

#elif defined(SID_KEYRING_KEYCHAIN)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#elif defined(SID_KEYRING_WINCRED)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#endif

extern "C" const char *sid_keyring_backend(void)
{
#if defined(SID_KEYRING_LIBSECRET)
	return "libsecret";
#elif defined(SID_KEYRING_KEYCHAIN)
	return "keychain";
#elif defined(SID_KEYRING_WINCRED)
	return "wincred";
#else
	return NULL;
#endif
}

extern "C" int sid_keyring_available(void)
{
	return sid_keyring_backend() != NULL;
}

static bool valid_args(const char *service, const char *account)
{
	return service && *service && account && *account;
}

extern "C" sid_error_t sid_keyring_set(const char *service, const char *account,
                                       const char *secret)
{
	if (!valid_args(service, account) || !secret)
		return sid_fail(SID_E_INVALID_ARG, "sid_keyring_set: NULL argument");

#if defined(SID_KEYRING_LIBSECRET)
	GError *error = NULL;
	gboolean ok = secret_password_store_sync(&kSchema, SECRET_COLLECTION_DEFAULT,
	                                         "simpleidevice secret", secret, NULL, &error,
	                                         "service", service, "account", account, NULL);
	if (error) {
		sid_error_t result = sid_fail(SID_E_IO, "keyring store failed: %s", error->message);
		g_error_free(error);
		return result;
	}
	if (!ok) return sid_fail(SID_E_IO, "keyring store failed");
	return SID_E_SUCCESS;

#elif defined(SID_KEYRING_KEYCHAIN)
	CFStringRef service_cf = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8);
	CFStringRef account_cf = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
	CFDataRef data = CFDataCreate(NULL, reinterpret_cast<const UInt8 *>(secret),
	                              static_cast<CFIndex>(strlen(secret)));
	if (!service_cf || !account_cf || !data) {
		if (service_cf) CFRelease(service_cf);
		if (account_cf) CFRelease(account_cf);
		if (data) CFRelease(data);
		return sid_fail(SID_E_NO_MEMORY, "keyring: could not build Keychain item");
	}

	CFMutableDictionaryRef query = CFDictionaryCreateMutable(
		NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(query, kSecAttrService, service_cf);
	CFDictionarySetValue(query, kSecAttrAccount, account_cf);

	CFMutableDictionaryRef update = CFDictionaryCreateMutable(
		NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(update, kSecValueData, data);

	CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(
		NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(attrs, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(attrs, kSecAttrService, service_cf);
	CFDictionarySetValue(attrs, kSecAttrAccount, account_cf);
	CFDictionarySetValue(attrs, kSecValueData, data);

	OSStatus status = SecItemUpdate(query, update);
	if (status == errSecItemNotFound)
		status = SecItemAdd(attrs, NULL);

	CFRelease(attrs);
	CFRelease(update);
	CFRelease(query);
	CFRelease(data);
	CFRelease(account_cf);
	CFRelease(service_cf);
	if (status != errSecSuccess)
		return sid_fail(SID_E_IO, "Keychain store failed (OSStatus %d)",
		                static_cast<int>(status));
	return SID_E_SUCCESS;

#elif defined(SID_KEYRING_WINCRED)
	std::string target = std::string(service) + ":" + account;
	int wide_len = MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, NULL, 0);
	if (wide_len <= 0) return sid_fail(SID_E_IO, "keyring: invalid target name");
	std::wstring target_w(static_cast<size_t>(wide_len), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, &target_w[0], wide_len);

	CREDENTIALW cred = {};
	cred.Type = CRED_TYPE_GENERIC;
	cred.TargetName = &target_w[0];
	cred.CredentialBlobSize = static_cast<DWORD>(strlen(secret));
	cred.CredentialBlob = reinterpret_cast<BYTE *>(const_cast<char *>(secret));
	cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
	if (!CredWriteW(&cred, 0))
		return sid_fail(SID_E_IO, "Credential Manager store failed (%lu)",
		                GetLastError());
	return SID_E_SUCCESS;

#else
	(void)secret;
	return sid_fail(SID_E_NOT_SUPPORTED, "no system keyring backend in this build");
#endif
}

extern "C" sid_error_t sid_keyring_get(const char *service, const char *account,
                                       char **secret)
{
	if (!valid_args(service, account) || !secret)
		return sid_fail(SID_E_INVALID_ARG, "sid_keyring_get: NULL argument");
	*secret = NULL;

#if defined(SID_KEYRING_LIBSECRET)
	GError *error = NULL;
	gchar *value = secret_password_lookup_sync(&kSchema, NULL, &error,
	                                           "service", service, "account", account, NULL);
	if (error) {
		sid_error_t result = sid_fail(SID_E_IO, "keyring lookup failed: %s", error->message);
		g_error_free(error);
		return result;
	}
	if (!value) return sid_fail(SID_E_NOT_FOUND, "no keyring item for this account");
	*secret = strdup(value);
	g_free(value);
	return *secret ? SID_E_SUCCESS : sid_fail(SID_E_NO_MEMORY, "keyring: out of memory");

#elif defined(SID_KEYRING_KEYCHAIN)
	CFStringRef service_cf = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8);
	CFStringRef account_cf = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
	CFMutableDictionaryRef query = CFDictionaryCreateMutable(
		NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(query, kSecAttrService, service_cf);
	CFDictionarySetValue(query, kSecAttrAccount, account_cf);
	CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
	CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);

	CFTypeRef item = NULL;
	OSStatus status = SecItemCopyMatching(query, &item);
	CFRelease(query);
	CFRelease(account_cf);
	CFRelease(service_cf);
	if (status == errSecItemNotFound)
		return sid_fail(SID_E_NOT_FOUND, "no keyring item for this account");
	if (status != errSecSuccess || !item)
		return sid_fail(SID_E_IO, "Keychain lookup failed (OSStatus %d)",
		                static_cast<int>(status));

	CFDataRef data = reinterpret_cast<CFDataRef>(item);
	CFIndex length = CFDataGetLength(data);
	char *value = static_cast<char *>(malloc(static_cast<size_t>(length) + 1));
	if (value) {
		memcpy(value, CFDataGetBytePtr(data), static_cast<size_t>(length));
		value[length] = '\0';
	}
	CFRelease(data);
	*secret = value;
	return value ? SID_E_SUCCESS : sid_fail(SID_E_NO_MEMORY, "keyring: out of memory");

#elif defined(SID_KEYRING_WINCRED)
	std::string target = std::string(service) + ":" + account;
	int wide_len = MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, NULL, 0);
	if (wide_len <= 0) return sid_fail(SID_E_IO, "keyring: invalid target name");
	std::wstring target_w(static_cast<size_t>(wide_len), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, &target_w[0], wide_len);

	PCREDENTIALW cred = NULL;
	if (!CredReadW(&target_w[0], CRED_TYPE_GENERIC, 0, &cred)) {
		if (GetLastError() == ERROR_NOT_FOUND)
			return sid_fail(SID_E_NOT_FOUND, "no keyring item for this account");
		return sid_fail(SID_E_IO, "Credential Manager lookup failed (%lu)", GetLastError());
	}
	char *value = static_cast<char *>(malloc(cred->CredentialBlobSize + 1));
	if (value) {
		memcpy(value, cred->CredentialBlob, cred->CredentialBlobSize);
		value[cred->CredentialBlobSize] = '\0';
	}
	CredFree(cred);
	*secret = value;
	return value ? SID_E_SUCCESS : sid_fail(SID_E_NO_MEMORY, "keyring: out of memory");

#else
	return sid_fail(SID_E_NOT_SUPPORTED, "no system keyring backend in this build");
#endif
}

extern "C" sid_error_t sid_keyring_delete(const char *service, const char *account)
{
	if (!valid_args(service, account))
		return sid_fail(SID_E_INVALID_ARG, "sid_keyring_delete: NULL argument");

#if defined(SID_KEYRING_LIBSECRET)
	GError *error = NULL;
	gboolean ok = secret_password_clear_sync(&kSchema, NULL, &error,
	                                          "service", service, "account", account, NULL);
	if (error) {
		sid_error_t result = sid_fail(SID_E_IO, "keyring delete failed: %s", error->message);
		g_error_free(error);
		return result;
	}
	if (!ok) return sid_fail(SID_E_NOT_FOUND, "no keyring item for this account");
	return SID_E_SUCCESS;

#elif defined(SID_KEYRING_KEYCHAIN)
	CFStringRef service_cf = CFStringCreateWithCString(NULL, service, kCFStringEncodingUTF8);
	CFStringRef account_cf = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
	CFMutableDictionaryRef query = CFDictionaryCreateMutable(
		NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(query, kSecAttrService, service_cf);
	CFDictionarySetValue(query, kSecAttrAccount, account_cf);

	OSStatus status = SecItemDelete(query);
	CFRelease(query);
	CFRelease(account_cf);
	CFRelease(service_cf);
	if (status == errSecItemNotFound)
		return sid_fail(SID_E_NOT_FOUND, "no keyring item for this account");
	if (status != errSecSuccess)
		return sid_fail(SID_E_IO, "Keychain delete failed (OSStatus %d)",
		                static_cast<int>(status));
	return SID_E_SUCCESS;

#elif defined(SID_KEYRING_WINCRED)
	std::string target = std::string(service) + ":" + account;
	int wide_len = MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, NULL, 0);
	if (wide_len <= 0) return sid_fail(SID_E_IO, "keyring: invalid target name");
	std::wstring target_w(static_cast<size_t>(wide_len), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, &target_w[0], wide_len);

	if (!CredDeleteW(&target_w[0], CRED_TYPE_GENERIC, 0))
		return GetLastError() == ERROR_NOT_FOUND
		       ? sid_fail(SID_E_NOT_FOUND, "no keyring item for this account")
		       : sid_fail(SID_E_IO, "Credential Manager delete failed (%lu)", GetLastError());
	return SID_E_SUCCESS;

#else
	return sid_fail(SID_E_NOT_SUPPORTED, "no system keyring backend in this build");
#endif
}

extern "C" void sid_keyring_free_string(char *value)
{
	free(value);
}
