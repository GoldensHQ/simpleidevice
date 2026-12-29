/*
 * sid_developer.cpp
 * Apple Developer Portal (developerservices2.apple.com) support for free-account
 * sideloading: teams, device registration, development certificates.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 */

extern "C" {
#include "sid_internal.h"
}
#include "sid_http.h"

#include <simpleidevice/developer.h>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/rand.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>

using sid::Headers;
using sid::HttpClient;
using sid::HttpResponse;

#define DEV_CLIENT_ID "XABBG36SBA"
#define DEV_PROTOCOL "QH65B2"
#define DEV_BASE "https://developerservices2.apple.com/services/QH65B2/"

static std::string make_uuid()
{
	unsigned char bytes[16];
	if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
		for (size_t i = 0; i < sizeof(bytes); i++) bytes[i] = static_cast<unsigned char>(rand());
	}
	bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0f) | 0x40);
	bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3f) | 0x80);
	char buf[40];
	snprintf(buf, sizeof(buf),
	         "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
	         bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7],
	         bytes[8], bytes[9], bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
	std::string result = buf;
	for (char& c : result) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
	return result;
}

struct sid_developer {
	std::string adsid;
	std::string token;
	sid_anisette_t *anisette;
};

static std::string plist_string(plist_t node, const char *key)
{
	if (!node) return "";
	plist_t item = plist_dict_get_item(node, key);
	if (!item || plist_get_node_type(item) != PLIST_STRING) return "";
	char *value = nullptr;
	plist_get_string_val(item, &value);
	std::string result = value ? value : "";
	free(value);
	return result;
}

static std::string plist_data_str(plist_t node, const char *key)
{
	if (!node) return "";
	plist_t item = plist_dict_get_item(node, key);
	if (!item || plist_get_node_type(item) != PLIST_DATA) return "";
	char *value = nullptr;
	uint64_t length = 0;
	plist_get_data_val(item, &value, &length);
	std::string result = value ? std::string(value, static_cast<size_t>(length)) : "";
	free(value);
	return result;
}

static int64_t plist_integer(plist_t node, const char *key, int64_t fallback = 0)
{
	if (!node) return fallback;
	plist_t item = plist_dict_get_item(node, key);
	if (!item) return fallback;
	if (plist_get_node_type(item) == PLIST_INT) {
		int64_t value = 0;
		plist_get_int_val(item, &value);
		return value;
	}
	return fallback;
}

static plist_t plist_from_string(const std::string &xml, std::string *error)
{
	plist_t node = nullptr;
	if (plist_from_xml(xml.data(), static_cast<uint32_t>(xml.size()), &node) != PLIST_ERR_SUCCESS || !node) {
		if (error) *error = "invalid plist response from developer portal";
		return nullptr;
	}
	return node;
}

static std::string plist_to_string(plist_t node)
{
	if (!node) return "";
	char *xml = nullptr;
	uint32_t length = 0;
	if (plist_to_xml(node, &xml, &length) != PLIST_ERR_SUCCESS || !xml) return "";
	std::string result(xml, length);
	free(xml);
	return result;
}

static bool qh_request(sid_developer_t *dev, const char *action, plist_t body,
                       const char *team_id, plist_t *response_out, std::string *error,
                       int64_t *result_code_out = nullptr)
{
	if (!dev || !action || !body || !response_out) {
		if (error) *error = "invalid argument";
		return false;
	}
	*response_out = nullptr;
	sid::verbose_log("dev-portal: %s start (team=%s)", action, team_id && *team_id ? team_id : "-");

	plist_dict_set_item(body, "clientId", plist_new_string(DEV_CLIENT_ID));
	plist_dict_set_item(body, "protocolVersion", plist_new_string(DEV_PROTOCOL));
	plist_dict_set_item(body, "requestId", plist_new_string(make_uuid().c_str()));
	plist_t locales = plist_new_array();
	plist_array_append_item(locales, plist_new_string("en_US"));
	plist_dict_set_item(body, "userLocale", locales);
	if (team_id && *team_id)
		plist_dict_set_item(body, "teamId", plist_new_string(team_id));

	char *client_info = nullptr;
	char *user_agent = nullptr;
	sid_anisette_get_client_info(dev->anisette, &client_info, &user_agent);

	Headers headers;
	headers.emplace_back("Content-Type", "text/x-xml-plist");
	headers.emplace_back("Accept", "text/x-xml-plist");
	headers.emplace_back("Accept-Language", "en-us");
	headers.emplace_back("Connection", "close");
	/* Match the GrandSlam client identity and headers that obtained the Xcode
	 * token (isideload GrandSlam::base_headers + DeveloperSession::get_headers). */
	headers.emplace_back("X-Mme-Client-Info",
	                     client_info && *client_info ? client_info : SID_XCODE_TOKEN_CLIENT_INFO);
	headers.emplace_back("User-Agent",
	                     user_agent && *user_agent ? user_agent : "akd/1.0");
	headers.emplace_back("X-Apple-Client-App-Name", "Xcode");
	headers.emplace_back("X-Apple-I-Client-Bundle-Id", "com.apple.dt.Xcode");
	headers.emplace_back("X-Apple-App-Info", "com.apple.gs.xcode.auth");
	headers.emplace_back("X-Xcode-Version", "27.0 (27A5218g)");
	headers.emplace_back("X-Apple-I-SRL-NO", "C02000000000");
	headers.emplace_back("X-Apple-I-Identity-Id", dev->adsid);
	headers.emplace_back("X-Apple-GS-Token", dev->token);
	free(client_info);
	free(user_agent);

	plist_t anisette_headers = nullptr;
	sid_error_t ae = sid_anisette_get_headers(dev->anisette, &anisette_headers);
	if (ae != SID_E_SUCCESS) {
		sid::verbose_log("dev-portal: %s failed to get anisette headers", action);
		if (error) *error = "could not obtain anisette headers";
		return false;
	}
	const char *keys[] = {"X-Mme-Device-Id", "X-Apple-I-MD", "X-Apple-I-MD-M",
	                      "X-Apple-I-MD-RINFO", "X-Apple-I-MD-LU"};
	for (const char *key : keys) {
		plist_t item = plist_dict_get_item(anisette_headers, key);
		if (item && plist_get_node_type(item) == PLIST_STRING) {
			char *value = nullptr;
			plist_get_string_val(item, &value);
			if (value) headers.emplace_back(key, value);
			free(value);
		}
	}
	plist_free(anisette_headers);

	std::string url = std::string(DEV_BASE) + action + ".action?clientId=" DEV_CLIENT_ID;
	HttpClient http;
	http.set_timeout(30);
	HttpResponse response;
	const bool http_debug = getenv("SID_DEBUG_HTTP") != nullptr;
	if (http_debug) {
		fprintf(stderr, "developer request %s\n", action);
		for (const auto &header : headers)
			fprintf(stderr, "  %s: %s\n", header.first.c_str(), header.second.c_str());
	}
	if (!http.request("POST", url, headers, plist_to_string(body), &response, error)) {
		sid::verbose_log("dev-portal: %s HTTP request failed: %s", action,
		                 error && !error->empty() ? error->c_str() : "unknown");
		return false;
	}
	if (http_debug) fprintf(stderr, "  response %d: %s\n", response.status, response.body.c_str());
	if (response.status < 200 || response.status >= 300) {
		sid::verbose_log("dev-portal: %s HTTP %ld", action, response.status);
		if (error) *error = "developer portal returned HTTP " + std::to_string(response.status);
		return false;
	}
	plist_t root = plist_from_string(response.body, error);
	if (!root) return false;

	int64_t result_code = plist_integer(root, "resultCode", 0);
	sid::verbose_log("dev-portal: %s done resultCode=%lld", action, static_cast<long long>(result_code));
	if (result_code_out) *result_code_out = result_code;
	/* Some responses nest resultCode inside; check top-level only. */
	if (result_code != 0) {
		/* Prefer userString (the specific reason) over the generic resultString. */
		std::string msg = plist_string(root, "userString");
		if (msg.empty()) msg = plist_string(root, "resultString");
		if (error) *error = (msg.empty() ? "developer portal error " : msg + " ") +
		                    "(" + std::to_string(result_code) + ")";
		plist_free(root);
		return false;
	}
	*response_out = root;
	return true;
}

extern "C" sid_error_t sid_developer_new(sid_developer_t **out, const char *adsid,
                                         const char *xcode_token, sid_anisette_t *anisette)
{
	if (!out || !adsid || !*adsid || !xcode_token || !*xcode_token || !anisette)
		return sid_fail(SID_E_INVALID_ARG, "sid_developer_new: NULL argument");
	*out = nullptr;
	sid_developer_t *dev = new sid_developer();
	dev->adsid = adsid;
	dev->token = xcode_token;
	dev->anisette = anisette;
	*out = dev;
	return SID_E_SUCCESS;
}

extern "C" void sid_developer_free(sid_developer_t *developer)
{
	delete developer;
}

extern "C" sid_error_t sid_developer_list_teams(sid_developer_t *developer, plist_t *teams_out)
{
	if (!developer || !teams_out) return sid_fail(SID_E_INVALID_ARG, "sid_developer_list_teams: NULL argument");
	*teams_out = nullptr;
	plist_t body = plist_new_dict();
	plist_t response = nullptr;
	std::string error;
	if (!qh_request(developer, "listTeams", body, nullptr, &response, &error)) {
		plist_free(body);
		return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "listTeams failed" : error.c_str());
	}
	plist_free(body);

	plist_t teams = plist_dict_get_item(response, "teams");
	plist_t copy = teams ? plist_copy(teams) : plist_new_array();
	plist_free(response);
	*teams_out = copy;
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_developer_register_device(sid_developer_t *developer,
                                                    const char *team_id, const char *udid,
                                                    const char *name, const char *platform)
{
	if (!developer || !team_id || !*team_id || !udid || !*udid)
		return sid_fail(SID_E_INVALID_ARG, "sid_developer_register_device: NULL argument");
	std::string device_name = name && *name ? name : "iPhone";
	/* platform is ignored in the body (isideload puts it only in the URL path). */

	/* First check whether the device is already registered (isideload style). */
	{
		plist_t body = plist_new_dict();
		plist_t response = nullptr;
		std::string error;
		if (qh_request(developer, "ios/listDevices", body, team_id, &response, &error)) {
			plist_t devices = plist_dict_get_item(response, "devices");
			uint32_t count = devices ? plist_array_get_size(devices) : 0;
			for (uint32_t i = 0; i < count; i++) {
				plist_t d = plist_array_get_item(devices, i);
				if (plist_string(d, "deviceNumber") == udid) {
					plist_free(body);
					plist_free(response);
					return SID_E_SUCCESS;
				}
			}
		}
		plist_free(body);
		if (response) plist_free(response);
	}

	plist_t body = plist_new_dict();
	plist_dict_set_item(body, "deviceNumber", plist_new_string(udid));
	plist_dict_set_item(body, "name", plist_new_string(device_name.c_str()));

	plist_t response = nullptr;
	std::string error;
	int64_t result_code = 0;
	bool added = qh_request(developer, "ios/addDevice", body, team_id, &response, &error,
	                        &result_code);
	plist_free(body);
	if (!added) {
		/* Registering an already registered device is not an error. Apple's
		 * wording varies ("already exists" / "already registered"), so treat
		 * any resultCode 35 that indicates a duplicate as success. */
		std::string lower = error;
		for (char &c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		if (result_code == 35 && (lower.find("already") != std::string::npos))
			return SID_E_SUCCESS;
		return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "addDevice failed" : error.c_str());
	}
	if (response) plist_free(response);
	return SID_E_SUCCESS;
}

static bool generate_csr_and_key(std::string *csr_pem, std::string *key_pem, std::string *error)
{
	sid::verbose_log("dev-portal: generating RSA-2048 key + CSR...");
	RSA *rsa = RSA_new();
	BIGNUM *e = BN_new();
	BN_set_word(e, RSA_F4);
	if (!RSA_generate_key_ex(rsa, 2048, e, nullptr)) {
		if (error) *error = "RSA key generation failed";
		BN_free(e); RSA_free(rsa);
		return false;
	}
	sid::verbose_log("dev-portal: RSA key generated");
	EVP_PKEY *pkey = EVP_PKEY_new();
	EVP_PKEY_assign_RSA(pkey, rsa);

	X509_REQ *req = X509_REQ_new();
	X509_NAME *subj = const_cast<X509_NAME *>(X509_REQ_get_subject_name(req));
	X509_NAME_add_entry_by_txt(subj, "CN", MBSTRING_ASC,
	                           reinterpret_cast<const unsigned char *>("Apple Development"), -1, -1, 0);
	X509_REQ_set_pubkey(req, pkey);
	X509_REQ_sign(req, pkey, EVP_sha256());

	BIO *bio = BIO_new(BIO_s_mem());
	if (!PEM_write_bio_X509_REQ(bio, req)) {
		if (error) *error = "CSR PEM encoding failed";
		BIO_free(bio); X509_REQ_free(req); EVP_PKEY_free(pkey); BN_free(e);
		return false;
	}
	char *data = nullptr;
	long len = BIO_get_mem_data(bio, &data);
	if (len > 0 && data) csr_pem->assign(data, static_cast<size_t>(len));
	BIO_free(bio);

	BIO *bio2 = BIO_new(BIO_s_mem());
	if (!PEM_write_bio_PrivateKey(bio2, pkey, nullptr, nullptr, 0, nullptr, nullptr)) {
		if (error) *error = "private key PEM encoding failed";
		BIO_free(bio2); X509_REQ_free(req); EVP_PKEY_free(pkey); BN_free(e);
		return false;
	}
	char *data2 = nullptr;
	long len2 = BIO_get_mem_data(bio2, &data2);
	if (len2 > 0 && data2) key_pem->assign(data2, static_cast<size_t>(len2));
	BIO_free(bio2);

	X509_REQ_free(req);
	EVP_PKEY_free(pkey);
	BN_free(e);
	return !csr_pem->empty() && !key_pem->empty();
}

static std::string find_app_id(plist_t response, const char *identifier)
{
	plist_t ids = plist_dict_get_item(response, "appIds");
	uint32_t count = ids ? plist_array_get_size(ids) : 0;
	for (uint32_t i = 0; i < count; i++) {
		plist_t app = plist_array_get_item(ids, i);
		if (plist_string(app, "identifier") == identifier)
			return plist_string(app, "appIdId");
	}
	return std::string();
}

static std::string normalize_app_name(const char *name)
{
	std::string result;
	if (name) {
		for (const char *p = name; *p; p++) {
			unsigned char c = static_cast<unsigned char>(*p);
			if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
				result.push_back(static_cast<char>(c));
		}
	}
	if (result.empty()) result = "App";
	return result;
}

	extern "C" sid_error_t sid_developer_ensure_app_id(sid_developer_t *developer,
                                                 const char *team_id, const char *identifier,
                                                 const char *name, char **app_id_out)
{
	if (!developer || !team_id || !*team_id || !identifier || !*identifier || !app_id_out)
		return sid_fail(SID_E_INVALID_ARG, "sid_developer_ensure_app_id: NULL argument");
	*app_id_out = nullptr;

	std::string normalized_name = normalize_app_name(name && *name ? name : identifier);

	std::string app_id_id;
	/* First pass: list and find. */
	{
		plist_t body = plist_new_dict();
		plist_t response = nullptr;
		std::string error;
		if (qh_request(developer, "ios/listAppIds", body, team_id, &response, &error)) {
			app_id_id = find_app_id(response, identifier);
		}
		plist_free(body);
		if (response) plist_free(response);
	}

	if (app_id_id.empty()) {
		plist_t body = plist_new_dict();
		plist_dict_set_item(body, "identifier", plist_new_string(identifier));
		plist_dict_set_item(body, "name", plist_new_string(normalized_name.c_str()));
		plist_t response = nullptr;
		std::string error;
		int64_t result_code = 0;
		bool added = qh_request(developer, "ios/addAppId", body, team_id, &response, &error,
		                        &result_code);
		plist_free(body);
		if (!added) {
			/* Re-list in case the id already existed (9401 / 35). */
			plist_t b2 = plist_new_dict();
			plist_t r2 = nullptr;
			std::string e2;
			if (qh_request(developer, "ios/listAppIds", b2, team_id, &r2, &e2)) {
				app_id_id = find_app_id(r2, identifier);
			}
			plist_free(b2);
			if (r2) plist_free(r2);
			if (app_id_id.empty()) {
				return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "addAppId failed" : error.c_str());
			}
		} else {
			plist_t app = response ? plist_dict_get_item(response, "appId") : nullptr;
			if (app) app_id_id = plist_string(app, "appIdId");
			if (response) plist_free(response);
		}
	}

	if (app_id_id.empty()) {
		/* Ask again; some answers omit the created record. */
		plist_t body = plist_new_dict();
		plist_t response = nullptr;
		std::string error;
		if (qh_request(developer, "ios/listAppIds", body, team_id, &response, &error)) {
			app_id_id = find_app_id(response, identifier);
		}
		plist_free(body);
		if (response) plist_free(response);
	}
	if (app_id_id.empty())
		return sid_fail(SID_E_PROTOCOL, "portal created no App ID for %s", identifier);

	*app_id_out = strdup(app_id_id.c_str());
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_developer_download_profile(sid_developer_t *developer,
                                                    const char *team_id, const char *app_id_id,
                                                    char **profile_out, size_t *profile_len)
{
	if (!developer || !team_id || !*team_id || !app_id_id || !*app_id_id ||
	    !profile_out || !profile_len)
		return sid_fail(SID_E_INVALID_ARG, "sid_developer_download_profile: NULL argument");
	*profile_out = nullptr;
	*profile_len = 0;

	plist_t body = plist_new_dict();
	plist_dict_set_item(body, "appIdId", plist_new_string(app_id_id));
	plist_t response = nullptr;
	std::string error;
	if (!qh_request(developer, "ios/downloadTeamProvisioningProfile", body, team_id,
	                &response, &error)) {
		plist_free(body);
		return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "downloadTeamProvisioningProfile failed" : error.c_str());
	}
	plist_free(body);

	plist_t profile = plist_dict_get_item(response, "provisioningProfile");
	plist_t data = profile ? plist_dict_get_item(profile, "encodedProfile") : nullptr;
	if (!data || plist_get_node_type(data) != PLIST_DATA) {
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "portal returned no provisioning profile");
	}
	char *bytes = nullptr;
	uint64_t length = 0;
	plist_get_data_val(data, &bytes, &length);
	plist_free(response);
	if (!bytes || length == 0) {
		free(bytes);
		return sid_fail(SID_E_PROTOCOL, "portal returned an empty provisioning profile");
	}
	*profile_out = bytes;
	*profile_len = static_cast<size_t>(length);
	return SID_E_SUCCESS;
}

/* A free team allows one development certificate.  Remove the team's current
 * ones so a new CSR can be submitted. */
static bool revoke_development_certificates(sid_developer_t *developer,
                                            const char *team_id, std::string *error)
{
	plist_t body = plist_new_dict();
	plist_t response = nullptr;
	if (!qh_request(developer, "ios/listAllDevelopmentCerts", body, team_id, &response, error)) {
		plist_free(body);
		return false;
	}
	plist_free(body);

	plist_t certs = plist_dict_get_item(response, "certificates");
	if (!certs) certs = plist_dict_get_item(response, "certRequests");
	bool revoked = false;
	uint32_t count = certs ? plist_array_get_size(certs) : 0;
	for (uint32_t i = 0; i < count; i++) {
		plist_t cert = plist_array_get_item(certs, i);
		std::string serial = plist_string(cert, "serialNumber");
		if (serial.empty()) serial = plist_string(cert, "serialNum");
		if (serial.empty()) continue;

		plist_t rbody = plist_new_dict();
		plist_dict_set_item(rbody, "serialNumber", plist_new_string(serial.c_str()));
		plist_t rresponse = nullptr;
		std::string rerror;
		if (qh_request(developer, "ios/revokeDevelopmentCert", rbody, team_id,
		               &rresponse, &rerror)) {
			revoked = true;
		}
		plist_free(rbody);
		if (rresponse) plist_free(rresponse);
	}
	plist_free(response);
	return revoked;
}

extern "C" sid_error_t sid_developer_list_certificates(
                                                sid_developer_t *developer,
                                                const char *team_id,
                                                plist_t *certificates_out)
{
	if (!developer || !team_id || !*team_id || !certificates_out)
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_developer_list_certificates: NULL argument");
	*certificates_out = nullptr;

	plist_t body = plist_new_dict();
	plist_t response = nullptr;
	std::string error;
	if (!qh_request(developer, "ios/listAllDevelopmentCerts", body, team_id,
	                &response, &error)) {
		plist_free(body);
		return sid_fail(SID_E_AUTH_FAILED, "%s",
		                error.empty() ? "listAllDevelopmentCerts failed" : error.c_str());
	}
	plist_free(body);

	plist_t certs = plist_dict_get_item(response, "certificates");
	if (!certs) certs = plist_dict_get_item(response, "certRequests");
	plist_t copy = certs ? plist_copy(certs) : plist_new_array();
	plist_free(response);
	*certificates_out = copy;
	return SID_E_SUCCESS;
}

static bool services_delete_certificate(sid_developer_t *dev, const char *team_id,
                                        const char *certificate_id, std::string *error)
{
	if (!dev || !team_id || !*team_id || !certificate_id || !*certificate_id) {
		if (error) *error = "invalid argument";
		return false;
	}

	char *client_info = nullptr;
	char *user_agent = nullptr;
	sid_anisette_get_client_info(dev->anisette, &client_info, &user_agent);

	Headers headers;
	headers.emplace_back("Content-Type", "application/vnd.api+json");
	headers.emplace_back("Accept", "application/vnd.api+json");
	headers.emplace_back("X-HTTP-Method-Override", "DELETE");
	headers.emplace_back("Accept-Language", "en-us");
	headers.emplace_back("Connection", "close");
	headers.emplace_back("X-Mme-Client-Info",
	                     client_info && *client_info ? client_info : SID_XCODE_TOKEN_CLIENT_INFO);
	headers.emplace_back("User-Agent",
	                     user_agent && *user_agent ? user_agent : "akd/1.0");
	headers.emplace_back("X-Apple-Client-App-Name", "Xcode");
	headers.emplace_back("X-Apple-I-Client-Bundle-Id", "com.apple.dt.Xcode");
	headers.emplace_back("X-Apple-App-Info", "com.apple.gs.xcode.auth");
	headers.emplace_back("X-Xcode-Version", "27.0 (27A5218g)");
	headers.emplace_back("X-Apple-I-SRL-NO", "C02000000000");
	headers.emplace_back("X-Apple-I-Identity-Id", dev->adsid);
	headers.emplace_back("X-Apple-GS-Token", dev->token);
	free(client_info);
	free(user_agent);

	plist_t anisette_headers = nullptr;
	sid_error_t ae = sid_anisette_get_headers(dev->anisette, &anisette_headers);
	if (ae != SID_E_SUCCESS) {
		if (error) *error = "could not obtain anisette headers";
		return false;
	}
	const char *keys[] = {"X-Mme-Device-Id", "X-Apple-I-MD", "X-Apple-I-MD-M",
	                      "X-Apple-I-MD-RINFO", "X-Apple-I-MD-LU"};
	for (const char *key : keys) {
		plist_t item = plist_dict_get_item(anisette_headers, key);
		if (item && plist_get_node_type(item) == PLIST_STRING) {
			char *value = nullptr;
			plist_get_string_val(item, &value);
			if (value) headers.emplace_back(key, value);
			free(value);
		}
	}
	plist_free(anisette_headers);

	std::string url = "https://developerservices2.apple.com/services/v1/certificates/" +
	                  std::string(certificate_id);
	std::string body = std::string("{\"urlEncodedQueryParams\":\"teamId=") + team_id + "\"}";
	HttpClient http;
	http.set_timeout(30);
	HttpResponse response;
	if (!http.request("POST", url, headers, body, &response, error)) {
		sid::verbose_log("dev-portal: delete certificate HTTP request failed: %s",
		                 error && !error->empty() ? error->c_str() : "unknown");
		return false;
	}
	if (response.status < 200 || response.status >= 300) {
		if (error) *error = "developer services returned HTTP " +
		                    std::to_string(response.status) +
		                    (response.body.empty() ? "" : ": " + response.body);
		return false;
	}
	return true;
}

extern "C" sid_error_t sid_developer_revoke_certificate(
                                                sid_developer_t *developer,
                                                const char *team_id,
                                                const char *serial_number)
{
	if (!developer || !team_id || !*team_id || !serial_number || !*serial_number)
		return sid_fail(SID_E_INVALID_ARG,
		                "sid_developer_revoke_certificate: NULL argument");

	plist_t body = plist_new_dict();
	plist_dict_set_item(body, "serialNumber", plist_new_string(serial_number));
	plist_t response = nullptr;
	std::string error;
	int64_t result_code = 0;
	bool revoked = qh_request(developer, "ios/revokeDevelopmentCert", body,
	                          team_id, &response, &error, &result_code);
	plist_free(body);
	if (response) plist_free(response);
	if (!revoked && result_code == 7252) {
		/* Cross-platform "Apple Development" certificates (the kind Xcode
		 * creates) are not accepted by the ios/ endpoint.  Delete them by
		 * certificateId through the JSON:API instead. */
		plist_t certs = nullptr;
		if (sid_developer_list_certificates(developer, team_id, &certs) == SID_E_SUCCESS) {
			std::string wanted(serial_number);
			for (char &c : wanted) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
			uint32_t count = certs ? plist_array_get_size(certs) : 0;
			for (uint32_t i = 0; i < count; i++) {
				plist_t cert = plist_array_get_item(certs, i);
				std::string serial = plist_string(cert, "serialNumber");
				if (serial.empty()) serial = plist_string(cert, "serialNum");
				std::string lower = serial;
				for (char &c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
				if (lower != wanted) continue;
				std::string certificate_id = plist_string(cert, "certificateId");
				if (certificate_id.empty()) break;
				std::string delete_error;
				if (services_delete_certificate(developer, team_id,
				                                certificate_id.c_str(), &delete_error)) {
					if (certs) plist_free(certs);
					return SID_E_SUCCESS;
				}
				if (!delete_error.empty()) error = delete_error;
				break;
			}
			if (certs) plist_free(certs);
		}
	}
	if (!revoked)
		return sid_fail(SID_E_AUTH_FAILED, "%s",
		                error.empty() ? "revokeDevelopmentCert failed" : error.c_str());
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_developer_create_certificate(sid_developer_t *developer,
                                                       const char *team_id,
                                                       const char *machine_name,
                                                       char **cert_pem_out,
                                                       char **key_pem_out)
{
	if (!developer || !team_id || !*team_id || !cert_pem_out || !key_pem_out)
		return sid_fail(SID_E_INVALID_ARG, "sid_developer_create_certificate: NULL argument");
	*cert_pem_out = nullptr;
	*key_pem_out = nullptr;

	std::string csr_pem, key_pem, error;
	if (!generate_csr_and_key(&csr_pem, &key_pem, &error))
		return sid_fail(SID_E_CRYPTO, "%s", error.c_str());

	std::string name = machine_name && *machine_name ? machine_name : "simpleidevice";

	plist_t body = plist_new_dict();
	plist_dict_set_item(body, "csrContent", plist_new_string(csr_pem.c_str()));
	plist_dict_set_item(body, "machineId", plist_new_string(make_uuid().c_str()));
	plist_dict_set_item(body, "machineName", plist_new_string(name.c_str()));

	plist_t response = nullptr;
	int64_t result_code = 0;
	bool submitted = qh_request(developer, "ios/submitDevelopmentCSR", body, team_id,
	                            &response, &error, &result_code);
	/* 7460: the team already has its one development certificate. */
	if (!submitted && result_code == 7460) {
		std::string revoke_error;
		if (!revoke_development_certificates(developer, team_id, &revoke_error)) {
			plist_free(body);
			return sid_fail(SID_E_AUTH_FAILED, "%s",
			                revoke_error.empty() ? "could not revoke the old certificate"
			                                     : revoke_error.c_str());
		}
		result_code = 0;
		submitted = qh_request(developer, "ios/submitDevelopmentCSR", body, team_id,
		                       &response, &error, &result_code);
	}
	plist_free(body);
	if (!submitted)
		return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "submitDevelopmentCSR failed" : error.c_str());

	plist_t cert_request = plist_dict_get_item(response, "certRequest");
	plist_t cert_data_node = nullptr;
	if (cert_request) cert_data_node = plist_dict_get_item(cert_request, "certificate");
	if (!cert_data_node) cert_data_node = plist_dict_get_item(response, "certificate");

	/* Apple often sends only the request record; the certificate itself then
	 * comes from the team's development certificate list. */
	plist_t cert_list = nullptr;
	if (!cert_data_node || plist_get_node_type(cert_data_node) != PLIST_DATA) {
		std::string serial;
		if (cert_request) {
			serial = plist_string(cert_request, "serialNumber");
			if (serial.empty()) serial = plist_string(cert_request, "serialNum");
		}
		plist_t lb = plist_new_dict();
		std::string lerror;
		bool listed = qh_request(developer, "ios/listAllDevelopmentCerts", lb, team_id,
		                         &cert_list, &lerror);
		plist_free(lb);
		if (!listed) {
			plist_free(response);
			return sid_fail(SID_E_AUTH_FAILED, "%s",
			                lerror.empty() ? "could not list development certificates" : lerror.c_str());
		}
		plist_t certs = plist_dict_get_item(cert_list, "certificates");
		if (!certs) certs = plist_dict_get_item(cert_list, "certRequests");
		uint32_t n = certs ? plist_array_get_size(certs) : 0;
		for (uint32_t i = 0; i < n && !cert_data_node; i++) {
			plist_t item = plist_array_get_item(certs, i);
			plist_t content = plist_dict_get_item(item, "certContent");
			if (!content || plist_get_node_type(content) != PLIST_DATA) continue;
			if (!serial.empty()) {
				std::string item_serial = plist_string(item, "serialNumber");
				if (item_serial.empty()) item_serial = plist_string(item, "serialNum");
				if (item_serial != serial) continue;
			}
			cert_data_node = content;
		}
	}
	if (!cert_data_node || plist_get_node_type(cert_data_node) != PLIST_DATA) {
		if (cert_list) plist_free(cert_list);
		plist_free(response);
		return sid_fail(SID_E_PROTOCOL, "portal returned no certificate");
	}
	char *cert_bytes = nullptr;
	uint64_t cert_len = 0;
	plist_get_data_val(cert_data_node, &cert_bytes, &cert_len);
	std::string cert_der = cert_bytes ? std::string(cert_bytes, static_cast<size_t>(cert_len)) : "";
	free(cert_bytes);

	/* Convert DER to PEM. */
	const unsigned char *p = reinterpret_cast<const unsigned char *>(cert_der.data());
	X509 *x509 = d2i_X509(nullptr, &p, static_cast<long>(cert_der.size()));
	std::string cert_pem;
	if (x509) {
		BIO *bio = BIO_new(BIO_s_mem());
		if (PEM_write_bio_X509(bio, x509)) {
			char *data = nullptr;
			long len = BIO_get_mem_data(bio, &data);
			if (len > 0 && data) cert_pem.assign(data, static_cast<size_t>(len));
		}
		BIO_free(bio);
		X509_free(x509);
	}
	if (cert_list) plist_free(cert_list);
	plist_free(response);

	if (cert_pem.empty())
		return sid_fail(SID_E_PROTOCOL, "could not decode certificate");

	*cert_pem_out = strdup(cert_pem.c_str());
	*key_pem_out = strdup(key_pem.c_str());
	return SID_E_SUCCESS;
}

extern "C" void sid_developer_free_string(char *value) { free(value); }