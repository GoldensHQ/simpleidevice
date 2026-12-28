/*
 * sid_apple_id.cpp
 * Apple ID sign-in and remote anisette for free-account sideloading.
 *
 * Copyright (c) 2026 simpleidevice contributors.
 * LGPL-2.1-or-later.
 *
 * Protocol overview (mirrors the flow used by SideStore/iloader):
 *   1. fetch the anisette server list from SideStore/anisette-servers;
 *   2. ask a V3 server for client info and machine headers, provisioning a
 *      local ADI identity over its WebSocket endpoint when necessary;
 *   3. sign in to gsa.apple.com with SRP-6a (2048-bit group, SHA-256);
 *   4. answer any two-factor challenge through the caller's callback;
 *   5. hand the resulting session to the caller (SPD + app tokens), which is
 *      what the certificate/provisioning side of a sideloader needs.
 *
 * Credentials are never stored.  Only the anisette provisioning identity is
 * cached, keyed by server address, at ~/.simpleidevice/anisette_state.json.
 */

extern "C" {
#include "sid_internal.h"
}
#include "sid_http.h"
#include "simpleidevice/developer.h"
#include "sid_json.h"
#include "sid_srp.h"

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#include <sys/stat.h>
#else
#include <direct.h>
#include <windows.h>
#endif

using sid::Headers;
using sid::HttpClient;
using sid::HttpResponse;
using sid::Json;
using sid::WebSocket;
using sid::verbose_log;

#define SID_GSA_PATH_BAG "/grandslam/GsService2/lookup"
#define SID_GSA_PATH_SMS_VERIFY "/auth/verify/phone"
#define SID_GSA_PATH_SMS_CODE "/auth/verify/phone/securitycode"
#define SID_GSA_PATH_TRUSTED_NUMBERS "/auth"

/* Do not walk the entire public server list when several servers are down. */
#define SID_MAX_SERVER_ATTEMPTS 5

/* Apple rejects sign-in (-20970 / HTTP 503) unless the client identifies itself
 * as Xcode with a known-good macOS/Xcode build.  Values follow SideSign PR #14
 * and the sidestore-login-fix workaround. */
#define SID_XCODE_USER_AGENT \
	"AuthKit/1 (Macintosh; OS X 10.15.7; 19H15) (com.apple.dt.Xcode/12.0)"
#define SID_XCODE_VERSION "12.0"
#define SID_FALLBACK_SERIAL "C02000000000"
/* Cache tag for saved ADI identities; bump it when the headers change. */
#define SID_STATE_CONFIG "xcode-mac-26.2.2"

/* GrandSlam is served by gsa.apple.com and gsd.apple.com.  Try both so a
 * single unavailable host does not make sign-in impossible; SID_GSA_HOST
 * pins one host explicitly. */
static std::vector<std::string> grand_slam_hosts()
{
	std::vector<std::string> hosts;
	const char* override = getenv("SID_GSA_HOST");
	if (override && *override) hosts.emplace_back(override);
	else {
		hosts.emplace_back("gsa.apple.com");
		hosts.emplace_back("gsd.apple.com");
	}
	return hosts;
}

/* V3 server implementations disagree on the case of the "result" values:
 * omnisette-server uses giveIdentifier while anisette-v3-server uses
 * GiveIdentifier.  Compare them case-insensitively. */
static std::string lower_copy(const std::string& value)
{
	std::string out = value;
	std::transform(out.begin(), out.end(), out.begin(),
	               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return out;
}

/* ------------------------------------------------------------------------ */
/* Small plist / crypto helpers                                              */
/* ------------------------------------------------------------------------ */

static std::string plist_string(plist_t node, const char* key)
{
	if (!node) return "";
	plist_t item = plist_dict_get_item(node, key);
	if (!item || plist_get_node_type(item) != PLIST_STRING) return "";
	char* value = nullptr;
	plist_get_string_val(item, &value);
	std::string result = value ? value : "";
	free(value);
	return result;
}

static std::string plist_data(plist_t node, const char* key)
{
	if (!node) return "";
	plist_t item = plist_dict_get_item(node, key);
	if (!item || plist_get_node_type(item) != PLIST_DATA) return "";
	char* value = nullptr;
	uint64_t length = 0;
	plist_get_data_val(item, &value, &length);
	std::string result = value ? std::string(value, static_cast<size_t>(length)) : "";
	free(value);
	return result;
}

static int64_t plist_integer(plist_t node, const char* key, int64_t fallback = 0)
{
	if (!node) return fallback;
	plist_t item = plist_dict_get_item(node, key);
	if (!item) return fallback;
	if (plist_get_node_type(item) == PLIST_INT) {
		int64_t value = 0;
		plist_get_int_val(item, &value);
		return value;
	}
	if (plist_get_node_type(item) == PLIST_UID) {
		uint64_t value = 0;
		plist_get_uint_val(item, &value);
		return static_cast<int64_t>(value);
	}
	return fallback;
}

static plist_t plist_dict_item(plist_t node, const char* key)
{
	return node ? plist_dict_get_item(node, key) : nullptr;
}

static std::string plist_to_string(plist_t node)
{
	if (!node) return "";
	char* xml = nullptr;
	uint32_t length = 0;
	if (plist_to_xml(node, &xml, &length) != PLIST_ERR_SUCCESS || !xml) return "";
	std::string result(xml, length);
	free(xml);
	return result;
}

static plist_t plist_from_string(const std::string& xml, std::string* error)
{
	plist_t node = nullptr;
	if (plist_from_xml(xml.data(), static_cast<uint32_t>(xml.size()), &node) != PLIST_ERR_SUCCESS || !node) {
		if (error) *error = "invalid plist response from gsa.apple.com";
		return nullptr;
	}
	return node;
}

static std::string hmac_sha256(const std::string& key, const std::string& data)
{
	unsigned char digest[EVP_MAX_MD_SIZE];
	unsigned int length = 0;
	HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
	     reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest, &length);
	return std::string(reinterpret_cast<char*>(digest), length);
}

static bool pbkdf2_sha256(const std::string& password, const std::string& salt,
                          int iterations, std::string* out)
{
	out->assign(32, '\0');
	return PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
	                        reinterpret_cast<const unsigned char*>(salt.data()),
	                        static_cast<int>(salt.size()), iterations, EVP_sha256(),
	                        32, reinterpret_cast<unsigned char*>(&(*out)[0])) == 1;
}

static std::string hex_encode(const std::string& input)
{
	static const char* digits = "0123456789abcdef";
	std::string out;
	out.reserve(input.size() * 2);
	for (unsigned char c : input) {
		out.push_back(digits[c >> 4]);
		out.push_back(digits[c & 0x0f]);
	}
	return out;
}

/* AES-256-CBC decrypt (SPD) and AES-256-GCM decrypt (app tokens). */
static bool aes_cbc_decrypt(const std::string& key, const std::string& iv,
                            const std::string& ciphertext, std::string* plain)
{
	if (key.size() != 32 || iv.size() != 16) return false;
	EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
	if (!ctx) return false;
	bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr,
	                             reinterpret_cast<const unsigned char*>(key.data()),
	                             reinterpret_cast<const unsigned char*>(iv.data())) == 1;
	std::string out(ciphertext.size() + 16, '\0');
	int length = 0;
	int total = 0;
	if (ok) ok = EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(&out[0]), &length,
	                               reinterpret_cast<const unsigned char*>(ciphertext.data()),
	                               static_cast<int>(ciphertext.size())) == 1;
	if (ok) total = length;
	if (ok) ok = EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(&out[0]) + total,
	                                 &length) == 1;
	if (ok) total += length;
	EVP_CIPHER_CTX_free(ctx);
	if (!ok) return false;
	out.resize(static_cast<size_t>(total));
	*plain = out;
	return true;
}

static bool aes_gcm_decrypt(const std::string& key, const std::string& iv,
                            const std::string& aad, const std::string& ciphertext,
                            std::string* plain)
{
	if (key.size() != 32 || iv.size() < 1 || ciphertext.size() < 16) return false;
	EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
	if (!ctx) return false;
	bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1;
	if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN,
	                                 static_cast<int>(iv.size()), nullptr) == 1;
	if (ok) ok = EVP_DecryptInit_ex(ctx, nullptr, nullptr,
	                                reinterpret_cast<const unsigned char*>(key.data()),
	                                reinterpret_cast<const unsigned char*>(iv.data())) == 1;
	int length = 0;
	if (ok) ok = EVP_DecryptUpdate(ctx, nullptr, &length,
	                               reinterpret_cast<const unsigned char*>(aad.data()),
	                               static_cast<int>(aad.size())) == 1;
	std::string out(ciphertext.size(), '\0');
	size_t body = ciphertext.size() - 16;
	if (ok) ok = EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(&out[0]), &length,
	                               reinterpret_cast<const unsigned char*>(ciphertext.data()),
	                               static_cast<int>(body)) == 1;
	if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16,
	                                 const_cast<char*>(ciphertext.data() + body)) == 1;
	if (ok) ok = EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(&out[0]) + length,
	                                 &length) == 1;
	if (ok) out.resize(body + static_cast<size_t>(length > 0 ? length : 0));
	EVP_CIPHER_CTX_free(ctx);
	if (!ok) return false;
	*plain = out;
	return true;
}

/* ------------------------------------------------------------------------ */
/* SRP-6a client (RFC 5054, SHA-256, Apple's username-less x)                */
/* ------------------------------------------------------------------------ */

/* ------------------------------------------------------------------------ */
/* GrandSlam plist client                                                    */
/* ------------------------------------------------------------------------ */

class SidGrandSlam {
public:
	SidGrandSlam(const std::string& client_info, const std::string& user_agent)
		: client_info_(client_info), user_agent_(user_agent), root_(nullptr),
		  host_(grand_slam_hosts().front())
	{
		http_.set_timeout(60);
	}
	~SidGrandSlam() { if (root_) plist_free(root_); }

	bool fetch_url_bag(std::string* error)
	{
		std::string last_error;
		HttpClient bag_http;
		bag_http.set_timeout(15);
		for (const std::string& host : grand_slam_hosts()) {
			HttpResponse response;
			std::string host_error;
			std::string url = "https://" + host + SID_GSA_PATH_BAG;
			verbose_log("url-bag: fetching %s (timeout=15s)", url.c_str());
			if (!bag_http.request("GET", url, base_headers(false), "", &response, &host_error)) {
				verbose_log("url-bag: %s failed: %s", host.c_str(), host_error.c_str());
				last_error = host + ": " + host_error;
				continue;
			}
			if (response.status < 200 || response.status >= 300) {
				verbose_log("url-bag: %s returned HTTP %ld", host.c_str(), response.status);
				last_error = host + ": URL bag returned HTTP " + std::to_string(response.status);
				continue;
			}
			verbose_log("url-bag: ok from %s", host.c_str());
			root_ = plist_from_string(response.body, error);
			if (!root_) return false;
			plist_t urls = plist_dict_item(root_, "urls");
			if (!urls || plist_get_node_type(urls) != PLIST_DICT) {
				plist_free(root_);
				root_ = nullptr;
				if (error) *error = "GrandSlam URL bag is missing 'urls'";
				return false;
			}
			host_ = host;
			return true;
		}
		if (error) *error = "could not fetch GrandSlam URL bag: " + last_error;
		return false;
	}

	std::string url(const char* key) const
	{
		plist_t urls = plist_dict_item(root_, "urls");
		return plist_string(urls, key);
	}

	Headers base_headers(bool sms) const
	{
		Headers headers;
		if (sms) {
			headers.emplace_back("Content-Type", "application/json");
			headers.emplace_back("Accept", "application/json");
		} else {
			headers.emplace_back("Content-Type", "text/xml");
			headers.emplace_back("Accept", "text/xml");
		}
		headers.emplace_back("X-Mme-Client-Info", client_info_);
		headers.emplace_back("User-Agent",
		                      user_agent_.empty() ? SID_XCODE_USER_AGENT : user_agent_);
		headers.emplace_back("X-Xcode-Version", xcode_version_);
		headers.emplace_back("X-Apple-App-Info", "com.apple.gs.xcode.auth");
		headers.emplace_back("X-Apple-Client-App-Name", "Xcode");
		headers.emplace_back("X-Apple-I-Client-Bundle-Id", "com.apple.dt.Xcode");
		headers.emplace_back("X-Apple-I-SRL-NO", serial_.empty() ? SID_FALLBACK_SERIAL : serial_);
		headers.emplace_back("Connection", "close");
		return headers;
	}

	/* POSTs a plist and returns the Response dictionary (caller frees). */
	bool plist_request(const std::string& endpoint, plist_t body,
	                   const Headers& extra, int retries,
	                   plist_t* response, std::string* error)
	{
		*response = nullptr;
		for (int attempt = 0; attempt <= retries; attempt++) {
			HttpResponse http_response;
			Headers headers = base_headers(false);
			for (const auto& pair : extra) headers.push_back(pair);
			const bool http_debug = getenv("SID_DEBUG_HTTP") != nullptr;
			if (http_debug) {
				fprintf(stderr, "GrandSlam request %s\n", endpoint.c_str());
				for (const auto& header : headers)
					fprintf(stderr, "  %s: %s\n", header.first.c_str(), header.second.c_str());
			}
			verbose_log("gs POST %s (attempt %d/%d)", endpoint.c_str(), attempt + 1, retries + 1);
			if (!http_.request("POST", endpoint, headers, plist_to_string(body),
			                  &http_response, error)) {
				/* Apple sometimes drops the connection (empty reply); retry. */
				if (attempt < retries) {
					unsigned int seconds = 1u << (attempt < 3 ? attempt : 3);
					verbose_log("gs POST failed (%s); sleeping %us before retry",
					            error && !error->empty() ? error->c_str() : "network error", seconds);
#ifdef _WIN32
					Sleep(seconds * 1000);
#else
					sleep(seconds);
#endif
					continue;
				}
				verbose_log("gs POST failed permanently: %s",
				            error && !error->empty() ? error->c_str() : "network error");
				return false;
			}
			if (http_response.body.empty() && attempt < retries) {
				unsigned int seconds = 1u << (attempt < 3 ? attempt : 3);
				verbose_log("gs empty reply; sleeping %us before retry", seconds);
#ifdef _WIN32
				Sleep(seconds * 1000);
#else
				sleep(seconds);
#endif
				continue;
			}
			if ((http_response.status == 429 || http_response.status == 503) && attempt < retries) {
				/* GrandSlam throttles repeated sign-in attempts; back off. */
				unsigned int seconds = 1u << (attempt < 3 ? attempt : 3);
				verbose_log("gs HTTP %ld throttled; sleeping %us before retry",
				            http_response.status, seconds);
#ifdef _WIN32
				Sleep(seconds * 1000);
#else
				sleep(seconds);
#endif
				continue;
			}
			if (http_debug) fprintf(stderr, "  response %d: %s\n", http_response.status, http_response.body.c_str());
			if (http_response.status < 200 || http_response.status >= 300) {
				verbose_log("gs HTTP error %ld for %s", http_response.status, endpoint.c_str());
				if (error) *error = "GrandSlam returned HTTP " + std::to_string(http_response.status);
				return false;
			}
			plist_t root = plist_from_string(http_response.body, error);
			if (!root) {
				verbose_log("gs plist parse failed: %s",
				            error && !error->empty() ? error->c_str() : "unknown");
				return false;
			}
			plist_t result = plist_dict_item(root, "Response");
			if (!result || plist_get_node_type(result) != PLIST_DICT) {
				plist_free(root);
				verbose_log("gs response missing 'Response' dict");
				if (error) *error = "GrandSlam response is missing 'Response'";
				return false;
			}
			if (!check_error(result, error)) {
				verbose_log("gs error status: %s",
				            error && !error->empty() ? error->c_str() : "unknown");
				plist_free(root);
				return false;
			}
			verbose_log("gs POST ok %s", endpoint.c_str());
			*response = plist_copy(result);
			plist_free(root);
			return true;
		}
		if (error) *error = "GrandSlam kept returning HTTP 429";
		return false;
	}

	static bool check_error(plist_t response, std::string* error)
	{
		plist_t status = plist_dict_item(response, "Status");
		plist_t source = status ? status : response;
		int64_t code = plist_integer(source, "ec");
		if (code == 0) return true;
		std::string message = plist_string(source, "em");
		if (message.empty()) message = "GrandSlam error " + std::to_string(code);
		if (error) *error = message + " (" + std::to_string(code) + ")";
		return false;
	}

	const std::string& client_info() const { return client_info_; }
	const std::string& user_agent() const { return user_agent_; }
	std::string endpoint(const char* path) const { return "https://" + host_ + path; }
	void set_request_timeout(long seconds) { http_.set_timeout(seconds); }
	void set_serial_number(const std::string& serial) { serial_ = serial; }
	/* Change the claimed device for the following requests. */
	void set_claim(const std::string& client_info, const std::string& user_agent)
	{
		if (!client_info.empty()) client_info_ = client_info;
		if (!user_agent.empty()) user_agent_ = user_agent;
	}
	void set_xcode_version(const std::string& version) { xcode_version_ = version; }

private:
	std::string client_info_;
	std::string user_agent_;
	std::string xcode_version_ = SID_XCODE_VERSION;
	std::string serial_;
	HttpClient http_;
	plist_t root_;
	std::string host_;
};

/* ------------------------------------------------------------------------ */
/* Anisette V3 provider                                                      */
/* ------------------------------------------------------------------------ */

struct SidAnisetteState {
	std::string identifier;
	std::string adi_pb;
	std::string device_id;
	std::string md_lu;

	static SidAnisetteState create()
	{
		SidAnisetteState state;
		state.identifier = sid::random_bytes(16);
		state.md_lu = sid::sha256(state.identifier);
		std::string id = hex_encode(state.identifier);
		state.device_id = id.substr(0, 8) + "-" + id.substr(8, 4) + "-"
		                + id.substr(12, 4) + "-" + id.substr(16, 4) + "-"
		                + id.substr(20, 12);
		return state;
	}
};

struct sid_anisette {
	std::vector<sid_anisette_server_t> servers;
	size_t active = 0;
	std::string state_path;
	Json state_file = Json::object();
	std::map<std::string, SidAnisetteState> states;
	std::string client_info;
	std::string user_agent;
	std::string serial_number;
	plist_t headers = nullptr;
	time_t headers_at = 0;
	HttpClient http;

	sid_anisette() {
		http.set_timeout(60);
		const char* home = getenv("HOME");
		const char* xdg = getenv("XDG_CONFIG_HOME");
		if (xdg && *xdg) state_path = std::string(xdg) + "/simpleidevice/anisette_state.json";
		else if (home && *home) state_path = std::string(home) + "/.simpleidevice/anisette_state.json";
		else state_path = "anisette_state.json";

		/* Allow forcing an Anisette server (or a comma-separated list of
		   servers) through the environment, so callers do not have to use
		   sid_anisette_set_urls() explicitly. */
		const char* forced = getenv("SID_ANISETTE_SERVER");
		if (!forced || !*forced) forced = getenv("SID_ANISETTE_SERVER_URL");
		if (!forced || !*forced) forced = getenv("ALTSERVER_ANISETTE_SERVER");
		if (!forced || !*forced) forced = getenv("ANISSETTE_SERVER");
		if (forced && *forced) {
			std::string value(forced);
			size_t start = 0;
			while (start < value.size()) {
				size_t comma = value.find(',', start);
				if (comma == std::string::npos) comma = value.size();
				std::string address = value.substr(start, comma - start);
				/* trim whitespace */
				while (!address.empty() && (address.front() == ' ' || address.front() == '\t')) address.erase(address.begin());
				while (!address.empty() && (address.back() == ' ' || address.back() == '\t')) address.pop_back();
				while (!address.empty() && address.back() == '/') address.pop_back();
				if (!address.empty() &&
				    (address.compare(0, 8, "https://") == 0 || address.compare(0, 7, "http://") == 0)) {
					sid_anisette_server_t server;
					server.name = strdup(address.c_str());
					server.address = strdup(address.c_str());
					server.kind = 0;
					servers.push_back(server);
				}
				start = comma + 1;
			}
		}
	}
	~sid_anisette() { if (headers) plist_free(headers); }
};

static std::string state_directory(const std::string& path)
{
	size_t slash = path.rfind('/');
#ifdef _WIN32
	size_t backslash = path.rfind('\\');
	if (backslash != std::string::npos && (slash == std::string::npos || backslash > slash))
		slash = backslash;
#endif
	return slash == std::string::npos ? "." : path.substr(0, slash);
}

static void load_state_file(sid_anisette_t* anisette)
{
	FILE* file = fopen(anisette->state_path.c_str(), "rb");
	if (!file) return;
	std::string text;
	char buffer[4096];
	size_t read;
	while ((read = fread(buffer, 1, sizeof(buffer), file)) > 0) text.append(buffer, read);
	fclose(file);
	Json parsed;
	if (!Json::parse(text, &parsed) || !parsed.is_object()) return;
	anisette->state_file = parsed;
}

static void save_state_file(sid_anisette_t* anisette)
{
	std::string directory = state_directory(anisette->state_path);
#ifndef _WIN32
	mkdir(directory.c_str(), 0700);
#else
	_mkdir(directory.c_str());
#endif
	FILE* file = fopen(anisette->state_path.c_str(), "wb");
	if (!file) return;
	std::string text = anisette->state_file.dump();
	fwrite(text.data(), 1, text.size(), file);
	fclose(file);
}

static SidAnisetteState anisette_state_for(sid_anisette_t* anisette, const std::string& url)
{
	auto it = anisette->states.find(url);
	if (it != anisette->states.end()) return it->second;

	Json stored = anisette->state_file.get(url);
	/* States saved under an older header configuration are invalid: Apple
	 * rejects an ADI identity provisioned for a different client. */
	if (stored.is_object() && stored.get("config").as_string() == SID_STATE_CONFIG) {
		SidAnisetteState state;
		bool valid = sid::base64_decode(stored.get("identifier").as_string()).size() == 16;
		if (valid) {
			state.identifier = sid::base64_decode(stored.get("identifier").as_string());
			state.md_lu = sid::sha256(state.identifier);
			std::string id = hex_encode(state.identifier);
			state.device_id = id.substr(0, 8) + "-" + id.substr(8, 4) + "-"
			                + id.substr(12, 4) + "-" + id.substr(16, 4) + "-"
			                + id.substr(20, 12);
			if (stored.get("adi_pb").is_string()) state.adi_pb = sid::base64_decode(stored.get("adi_pb").as_string());
			anisette->states[url] = state;
			return state;
		}
	}

	SidAnisetteState state = SidAnisetteState::create();
	anisette->states[url] = state;
	Json entry = Json::object();
	entry["config"] = Json::string(SID_STATE_CONFIG);
	entry["identifier"] = Json::string(sid::base64_encode(state.identifier));
	entry["adi_pb"] = Json::string("");
	anisette->state_file[url] = entry;
	save_state_file(anisette);
	return state;
}

static void store_adi_pb(sid_anisette_t* anisette, const std::string& url, const std::string& adi_pb)
{
	SidAnisetteState state = anisette_state_for(anisette, url);
	state.adi_pb = adi_pb;
	anisette->states[url] = state;
	Json entry = Json::object();
	entry["config"] = Json::string(SID_STATE_CONFIG);
	entry["identifier"] = Json::string(sid::base64_encode(state.identifier));
	entry["adi_pb"] = Json::string(sid::base64_encode(adi_pb));
	anisette->state_file[url] = entry;
	save_state_file(anisette);
}

/* Drop the current ADI identity (and its headers) so the next request
 * provisions a fresh one.  Used to retry after Apple rejects an identity
 * with -29004. */
static void anisette_reset_identity(sid_anisette_t* anisette, size_t index)
{
	if (index < anisette->servers.size()) {
		std::string url = anisette->servers[index].address;
		anisette->states.erase(url);
		Json entry = Json::object();
		entry["config"] = Json::string(SID_STATE_CONFIG);
		anisette->state_file[url] = entry;
		save_state_file(anisette);
	}
	if (anisette->headers) { plist_free(anisette->headers); anisette->headers = nullptr; }
	anisette->headers_at = 0;
	anisette->serial_number.clear();
}

static bool anisette_client_info(sid_anisette_t* anisette, size_t index,
                                 std::string* info, std::string* agent, std::string* error)
{
	if (index >= anisette->servers.size()) {
		if (error) *error = "no anisette servers available";
		return false;
	}
	std::string url = std::string(anisette->servers[index].address) + "/v3/client_info";
	verbose_log("anisette[%zu]: client_info %s", index, url.c_str());
	HttpResponse response;
	if (!anisette->http.request("GET", url, {}, "", &response, error)) return false;
	if (response.status < 200 || response.status >= 300) {
		if (error) *error = "anisette client_info returned HTTP " + std::to_string(response.status);
		return false;
	}
	Json value;
	std::string parse_error;
	if (!Json::parse(response.body, &value, &parse_error) || !value.is_object()) {
		if (error) *error = "invalid anisette client_info: " + parse_error;
		return false;
	}
	*info = value.get("client_info").as_string();
	*agent = value.get("user_agent").as_string();
	// Apple's GSA edge rejects client info that names its OS "macOS;" (HTTP 503).
	// Normalize it to the "Mac OS X;" spelling that Apple's own frameworks use.
	size_t pos = info->find("<macOS;");
	if (pos != std::string::npos) info->replace(pos, 7, "<Mac OS X;");
	if (info->empty() || agent->empty()) {
		if (error) *error = "anisette client_info is incomplete";
		return false;
	}
	return true;
}

/* Provisioning identity via the server's V3 WebSocket endpoint. */
static bool anisette_provision(sid_anisette_t* anisette, size_t index,
                               SidAnisetteState* state, SidGrandSlam* gs,
                               std::string* error)
{
	std::string address = anisette->servers[index].address;
	std::string ws_url = address + "/v3/provisioning_session";
	std::string https = "https://";
	if (ws_url.compare(0, https.size(), https) == 0)
		ws_url = "wss://" + ws_url.substr(https.size());
	else {
		std::string http = "http://";
		if (ws_url.compare(0, http.size(), http) == 0)
			ws_url = "ws://" + ws_url.substr(http.size());
	}

	verbose_log("anisette[%zu]: V3 provisioning start %s", index, address.c_str());
	WebSocket* socket = WebSocket::connect(ws_url, error);
	if (!socket) {
		verbose_log("anisette[%zu]: WS connect failed: %s", index,
		            error && !error->empty() ? error->c_str() : "unknown");
		return false;
	}
	Headers provisioning_headers;
	provisioning_headers.emplace_back("X-Apple-I-MD-LU", hex_encode(state->md_lu));
	provisioning_headers.emplace_back("X-Mme-Device-Id", state->device_id);

	/* The server only waits ~3 seconds for our Apple calls.  Fail fast here so
	 * the caller can fall back to the V1 endpoint instead of blocking. */
	gs->set_request_timeout(3);
	bool ok = false;
	for (int step = 0; step < 12; step++) {
		std::string message;
		bool closed = false;
		verbose_log("anisette[%zu]: provision step %d/12 waiting WS message", index, step + 1);
		if (!socket->recv_text(&message, &closed, error)) break;
		if (closed) { if (error) *error = "anisette provisioning socket closed early"; break; }
		Json request;
		std::string parse_error;
		if (!Json::parse(message, &request, &parse_error)) {
			if (error) *error = "invalid provisioning message: " + parse_error;
			break;
		}
		std::string result_raw = request.get("result").as_string();
		std::string result = lower_copy(result_raw);
		verbose_log("anisette[%zu]: provision message result=%s", index, result_raw.c_str());

		if (result == "giveidentifier") {
			Json answer = Json::object();
			answer["identifier"] = Json::string(sid::base64_encode(state->identifier));
			if (!socket->send_text(answer.dump(), error)) break;
		} else if (result == "givestartprovisioningdata") {
			plist_t body = plist_new_dict();
			plist_dict_set_item(body, "Header", plist_new_dict());
			plist_dict_set_item(body, "Request", plist_new_dict());
			plist_t response = nullptr;
			bool request_ok = gs->plist_request(gs->url("midStartProvisioning"), body,
			                                   provisioning_headers, 0, &response, error);
			plist_free(body);
			if (!request_ok) break;
			std::string spim = plist_string(response, "spim");
			plist_free(response);
			if (spim.empty()) { if (error) *error = "start provisioning returned no spim"; break; }
			Json answer = Json::object();
			answer["spim"] = Json::string(spim);
			if (!socket->send_text(answer.dump(), error)) break;
		} else if (result == "giveendprovisioningdata") {
			std::string cpim = request.get("cpim").as_string();
			plist_t body = plist_new_dict();
			plist_dict_set_item(body, "Header", plist_new_dict());
			plist_t request_dict = plist_new_dict();
			plist_dict_set_item(request_dict, "cpim", plist_new_string(cpim.c_str()));
			plist_dict_set_item(body, "Request", request_dict);
			plist_t response = nullptr;
			bool request_ok = gs->plist_request(gs->url("midFinishProvisioning"), body,
			                                   provisioning_headers, 0, &response, error);
			plist_free(body);
			if (!request_ok) break;
			std::string ptm = plist_string(response, "ptm");
			std::string tk = plist_string(response, "tk");
			plist_free(response);
			if (ptm.empty() || tk.empty()) {
				if (error) *error = "end provisioning returned no ptm/tk";
				break;
			}
			Json answer = Json::object();
			answer["ptm"] = Json::string(ptm);
			answer["tk"] = Json::string(tk);
			if (!socket->send_text(answer.dump(), error)) break;
		} else if (result == "provisioningsuccess") {
			bool valid = false;
			std::string adi_pb = sid::base64_decode(request.get("adi_pb").as_string(), &valid);
			if (!valid || adi_pb.empty()) {
				if (error) *error = "provisioning returned an invalid adi_pb";
				break;
			}
			store_adi_pb(anisette, address, adi_pb);
			state->adi_pb = adi_pb;
			ok = true;
			break;
		} else if (result == "wait" || result == "currentlystartingprovisioning" ||
		           result == "currentlyendingprovisioning") {
			continue; /* server is busy with the previous step; try again */
		} else if (result == "timeout" || result == "invalididentifier" ||
		           result == "textonly" || result == "closingperrequest" ||
		           result.find("error") != std::string::npos) {
			if (error) *error = "anisette provisioning failed: " + result_raw + ": "
			                 + request.get("message").as_string();
			break;
		} else {
			if (error) *error = "unexpected provisioning message: " + result_raw;
			break;
		}
	}
	socket->close();
	delete socket;
	gs->set_request_timeout(60);
	if (!ok)
		verbose_log("anisette[%zu]: V3 provisioning failed: %s", index,
		            error && !error->empty() ? error->c_str() : "unknown");
	return ok;
}

static bool anisette_fetch_headers(sid_anisette_t* anisette, size_t index,
                                   SidAnisetteState* state, std::string* sim,
                                   plist_t* headers, std::string* error)
{
	std::string url = std::string(anisette->servers[index].address) + "/v3/get_headers";
	verbose_log("anisette[%zu]: V3 get_headers %s (sim=%s)", index, url.c_str(),
	            sim && !sim->empty() ? "yes" : "no");
	Json body = Json::object();
	body["identifier"] = Json::string(sid::base64_encode(state->identifier));
	body["adi_pb"] = Json::string(sid::base64_encode(state->adi_pb));
	if (sim && !sim->empty()) {
		body["sim"] = Json::string(*sim);
		body["device_id"] = Json::string(state->device_id);
		body["md_lu"] = Json::string(hex_encode(state->md_lu));
	}
	HttpResponse response;
	Headers headers_in;
	headers_in.emplace_back("Content-Type", "application/json");
	if (!anisette->http.request("POST", url, headers_in, body.dump(), &response, error))
		return false;
	if (response.status < 200 || response.status >= 300) {
		if (error) *error = "anisette get_headers returned HTTP " + std::to_string(response.status);
		return false;
	}
	Json reply;
	std::string parse_error;
	if (!Json::parse(response.body, &reply, &parse_error)) {
		if (error) *error = "invalid anisette get_headers response: " + parse_error;
		return false;
	}
	std::string result = lower_copy(reply.get("result").as_string());
	if (result.find("error") != std::string::npos) {
		std::string message = reply.get("message").as_string();
		if (error) *error = "anisette get_headers: " + (message.empty() ? result : message);
		return false;
	}
	std::string machine = reply.get("X-Apple-I-MD-M").as_string();
	std::string password = reply.get("X-Apple-I-MD").as_string();
	std::string routing = reply.get("X-Apple-I-MD-RINFO").as_string();
	if (machine.empty() || password.empty()) {
		if (error) *error = "anisette get_headers returned no machine headers";
		return false;
	}

	plist_t dict = plist_new_dict();
	plist_dict_set_item(dict, "X-Mme-Device-Id", plist_new_string(state->device_id.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD", plist_new_string(password.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD-M", plist_new_string(machine.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD-RINFO", plist_new_string(routing.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD-LU", plist_new_string(hex_encode(state->md_lu).c_str()));
	/* Keep the remaining machine headers the server may return (serial number,
	 * client time, time zone, locale). Apple rejects sign-in without them. */
	static const char* extra_keys[] = {
		"X-Apple-I-Client-Time", "X-Apple-I-TimeZone", "X-Apple-Locale",
		"X-Apple-I-SRL-NO"
	};
	for (const char* key : extra_keys) {
		std::string value = reply.get(key).as_string();
		if (value.empty()) continue;
		plist_dict_set_item(dict, key, plist_new_string(value.c_str()));
		if (!strcmp(key, "X-Apple-I-SRL-NO") && value != "0")
			anisette->serial_number = value;
	}
	*headers = dict;
	return true;
}

/* Both anisette V3 servers also expose a V1 endpoint that returns ready-made
 * machine headers.  Unlike V3 provisioning it needs no call to Apple from the
 * client, so it is used as a fallback when that call misses the server's short
 * WebSocket timeout. */
static bool anisette_fetch_headers_v1(sid_anisette_t* anisette, size_t index,
                                      plist_t* headers, std::string* error)
{
	std::string url = std::string(anisette->servers[index].address) + "/";
	verbose_log("anisette[%zu]: V1 fallback GET %s", index, url.c_str());
	HttpResponse response;
	if (!anisette->http.request("GET", url, {}, "", &response, error)) return false;
	if (response.status < 200 || response.status >= 300) {
		if (error) *error = "anisette V1 returned HTTP " + std::to_string(response.status);
		return false;
	}
	Json reply;
	std::string parse_error;
	if (!Json::parse(response.body, &reply, &parse_error) || !reply.is_object()) {
		if (error) *error = "invalid anisette V1 response: " + parse_error;
		return false;
	}
	std::string device_id = reply.get("X-Mme-Device-Id").as_string();
	std::string password = reply.get("X-Apple-I-MD").as_string();
	std::string machine = reply.get("X-Apple-I-MD-M").as_string();
	std::string routing = reply.get("X-Apple-I-MD-RINFO").as_string();
	std::string lu = reply.get("X-Apple-I-MD-LU").as_string();
	if (device_id.empty() || password.empty() || machine.empty()) {
		if (error) *error = "anisette V1 returned no machine headers";
		return false;
	}
	plist_t dict = plist_new_dict();
	plist_dict_set_item(dict, "X-Mme-Device-Id", plist_new_string(device_id.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD", plist_new_string(password.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD-M", plist_new_string(machine.c_str()));
	plist_dict_set_item(dict, "X-Apple-I-MD-RINFO", plist_new_string(routing.c_str()));
	if (!lu.empty()) plist_dict_set_item(dict, "X-Apple-I-MD-LU", plist_new_string(lu.c_str()));
	static const char* extra_keys[] = {
		"X-Apple-I-Client-Time", "X-Apple-I-TimeZone", "X-Apple-Locale",
		"X-Apple-I-SRL-NO"
	};
	for (const char* key : extra_keys) {
		std::string value = reply.get(key).as_string();
		if (value.empty()) continue;
		plist_dict_set_item(dict, key, plist_new_string(value.c_str()));
		if (!strcmp(key, "X-Apple-I-SRL-NO") && value != "0")
			anisette->serial_number = value;
	}
	*headers = dict;
	return true;
}

static bool anisette_prepare(sid_anisette_t* anisette, size_t index,
                             SidAnisetteState* state, SidGrandSlam** gs_out,
                             std::string* error)
{
	if (!anisette_client_info(anisette, index, &anisette->client_info,
	                          &anisette->user_agent, error))
		return false;
	SidGrandSlam* gs = new SidGrandSlam(anisette->client_info, anisette->user_agent);
	/* The ADI identity is provisioned with these claims. Every later request
	 * must use the same machine, or Apple answers -22410. */
	gs->set_claim(SID_XCODE_TOKEN_CLIENT_INFO, SID_XCODE_TOKEN_USER_AGENT);
	gs->set_xcode_version("27.0 (27A5218g)");
	if (!gs->fetch_url_bag(error)) { delete gs; return false; }
	*gs_out = gs;
	return true;
}

/* ------------------------------------------------------------------------ */
/* Apple ID account                                                          */
/* ------------------------------------------------------------------------ */

enum class LoginState { NeedsLogin, NeedsDevice, NeedsDeviceVerify, NeedsSms, NeedsSmsVerify, LoggedIn, Aborted };

static const char* login_state_name(LoginState state)
{
	switch (state) {
	case LoginState::NeedsLogin: return "NeedsLogin";
	case LoginState::NeedsDevice: return "NeedsDevice";
	case LoginState::NeedsDeviceVerify: return "NeedsDeviceVerify";
	case LoginState::NeedsSms: return "NeedsSms";
	case LoginState::NeedsSmsVerify: return "NeedsSmsVerify";
	case LoginState::LoggedIn: return "LoggedIn";
	case LoginState::Aborted: return "Aborted";
	}
	return "?";
}

struct sid_apple_id {
	std::string apple_id;
	sid_anisette_t* anisette;
	sid_two_factor_callback_t callback = nullptr;
	void* callback_user = nullptr;
	SidGrandSlam* gs = nullptr;
	plist_t spd = nullptr;
	LoginState state = LoginState::NeedsLogin;
	std::string last_error;
	std::string selected_number;
	int attempts = 0;

	~sid_apple_id() {
		if (spd) plist_free(spd);
		delete gs;
	}
};

/* Builds the identity/routing headers used by the 2FA endpoints. */
static Headers two_factor_headers(sid_apple_id_t* account, bool sms, std::string* error)
{
	plist_t headers = nullptr;
	sid_error_t result = sid_anisette_get_headers(account->anisette, &headers);
	if (result != SID_E_SUCCESS) {
		if (error) *error = "could not obtain anisette headers for 2FA";
		return Headers();
	}
	std::string adsid = plist_string(account->spd, "adsid");
	std::string token = plist_string(account->spd, "GsIdmsToken");
	std::string identity = sid::base64_encode(adsid + ":" + token);

	Headers out;
	static const char* machine_keys[] = {
		"X-Mme-Device-Id", "X-Apple-I-MD", "X-Apple-I-MD-M", "X-Apple-I-MD-RINFO",
		"X-Apple-I-MD-LU", "X-Apple-I-Client-Time", "X-Apple-I-TimeZone",
		"X-Apple-I-SRL-NO", "X-Apple-Locale"
	};
	for (const char* key : machine_keys) {
		std::string value = plist_string(headers, key);
		if (value.empty() && !strcmp(key, "X-Apple-I-Client-Time")) {
			time_t now = time(nullptr);
			struct tm* utc = gmtime(&now);
			char buffer[32] = {0};
			if (utc) strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", utc);
			value = buffer;
		}
		if (!value.empty()) out.emplace_back(key, value);
	}
	plist_free(headers);
	out.emplace_back("X-Apple-Identity-Token", identity);
	for (const auto& pair : account->gs->base_headers(sms)) out.push_back(pair);
	return out;
}

static bool ask_two_factor(sid_apple_id_t* account, sid_two_factor_kind_t kind,
                           plist_t details, std::string* answer)
{
	char buffer[256] = {0};
	sid_two_factor_request_t request;
	request.kind = kind;
	request.details = details;
	sid_error_t result = SID_E_CANCELLED;
	if (account->callback) result = account->callback(&request, buffer, sizeof(buffer) - 1,
	                                                  account->callback_user);
	*answer = result == SID_E_SUCCESS ? buffer : "";
	return result == SID_E_SUCCESS;
}

static bool parse_sms_error(const std::string& body, std::string* code,
                            std::string* title, std::string* message)
{
	Json value;
	if (!Json::parse(body, &value) || !value.is_object()) return false;
	*code = value.get("code").as_string();
	*title = value.get("title").as_string();
	*message = value.get("message").as_string();
	return !code->empty();
}

/* ------------------------------------------------------------------------ */
/* Public API - anisette server list                                         */
/* ------------------------------------------------------------------------ */

extern "C" sid_error_t sid_anisette_fetch_servers(sid_anisette_server_t** servers,
                                                  size_t* count)
{
	if (!servers || !count) return sid_fail(SID_E_INVALID_ARG, "sid_anisette_fetch_servers: NULL argument");
	*servers = nullptr;
	*count = 0;

	std::vector<std::string> sources;
	const char* override = getenv("SID_ANISETTE_SERVERS_URL");
	if (override && *override) sources.emplace_back(override);
	sources.emplace_back("https://raw.githubusercontent.com/SideStore/anisette-servers/main/servers.json");
	sources.emplace_back("https://sidestore.github.io/anisette-servers/servers.json");

	HttpClient http;
	std::string last_error;
	Json list;
	for (const auto& source : sources) {
		HttpResponse response;
		std::string error;
		if (!http.request("GET", source, {}, "", &response, &error)) { last_error = error; continue; }
		if (response.status < 200 || response.status >= 300) {
			last_error = source + ": HTTP " + std::to_string(response.status);
			continue;
		}
		std::string parse_error;
		if (!Json::parse(response.body, &list, &parse_error)) {
			last_error = source + ": " + parse_error;
			continue;
		}
		last_error.clear();
		break;
	}
	if (!last_error.empty() || !list.is_object())
		return sid_fail(SID_E_CONNECTION, "could not fetch anisette server list: %s",
		                last_error.empty() ? "invalid JSON" : last_error.c_str());

	Json entries = list.get("servers");
	if (!entries.is_array())
		return sid_fail(SID_E_PROTOCOL, "anisette server list has no 'servers' array");

	std::vector<sid_anisette_server_t> result;
	std::set<std::string> seen;
	for (size_t i = 0; i < entries.size(); i++) {
		Json item = entries.at(i);
		std::string name = item.get("name").as_string();
		std::string address = item.get("address").as_string();
		int kind = item.get("kind").as_int();
		if (name.empty() || address.empty()) continue;
		if (address.compare(0, 8, "https://") != 0 && address.compare(0, 7, "http://") != 0) continue;
		if (kind == 1) continue; /* Windows ADI is a different protocol */
		while (!address.empty() && address.back() == '/') address.pop_back();
		if (!seen.insert(address).second) continue;
		sid_anisette_server_t server;
		server.name = strdup(name.c_str());
		server.address = strdup(address.c_str());
		server.kind = kind;
		result.push_back(server);
	}
	if (result.empty())
		return sid_fail(SID_E_NOT_FOUND, "anisette server list contained no V3 servers");

	*servers = static_cast<sid_anisette_server_t*>(
		calloc(result.size(), sizeof(sid_anisette_server_t)));
	if (!*servers) {
		for (auto& server : result) { free(server.name); free(server.address); }
		return sid_fail(SID_E_NO_MEMORY, "could not allocate anisette server list");
	}
	for (size_t i = 0; i < result.size(); i++) (*servers)[i] = result[i];
	*count = result.size();
	return SID_E_SUCCESS;
}

extern "C" void sid_anisette_servers_free(sid_anisette_server_t* servers, size_t count)
{
	if (!servers) return;
	for (size_t i = 0; i < count; i++) {
		free(servers[i].name);
		free(servers[i].address);
	}
	free(servers);
}

/* ------------------------------------------------------------------------ */
/* Public API - anisette provider                                            */
/* ------------------------------------------------------------------------ */

extern "C" sid_error_t sid_anisette_new(sid_anisette_t** out)
{
	if (!out) return sid_fail(SID_E_INVALID_ARG, "sid_anisette_new: NULL argument");
	*out = nullptr;
	sid_anisette_t* anisette = new sid_anisette();
	load_state_file(anisette);
	*out = anisette;
	return SID_E_SUCCESS;
}

extern "C" void sid_anisette_free(sid_anisette_t* anisette) { delete anisette; }

extern "C" sid_error_t sid_anisette_set_urls(sid_anisette_t* anisette,
                                             const char* const* urls, size_t count)
{
	if (!anisette || !urls || !count)
		return sid_fail(SID_E_INVALID_ARG, "sid_anisette_set_urls: NULL argument");
	for (auto& server : anisette->servers) { free(server.name); free(server.address); }
	anisette->servers.clear();
	for (size_t i = 0; i < count; i++) {
		if (!urls[i] || !*urls[i]) continue;
		std::string address = urls[i];
		while (!address.empty() && address.back() == '/') address.pop_back();
		sid_anisette_server_t server;
		server.name = strdup(address.c_str());
		server.address = strdup(address.c_str());
		server.kind = 0;
		anisette->servers.push_back(server);
	}
	anisette->active = 0;
	if (anisette->headers) { plist_free(anisette->headers); anisette->headers = nullptr; }
	if (anisette->servers.empty())
		return sid_fail(SID_E_INVALID_ARG, "sid_anisette_set_urls: no usable URLs");
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_anisette_load_servers(sid_anisette_t* anisette)
{
	if (!anisette) return sid_fail(SID_E_INVALID_ARG, "sid_anisette_load_servers: NULL argument");
	/* Respect an environment-forced server list: do not overwrite it. */
	const char* forced = getenv("SID_ANISETTE_SERVER");
	if (!forced || !*forced) forced = getenv("SID_ANISETTE_SERVER_URL");
	if (!forced || !*forced) forced = getenv("ALTSERVER_ANISETTE_SERVER");
	if (!forced || !*forced) forced = getenv("ANISSETTE_SERVER");
	if (forced && *forced && !anisette->servers.empty()) return SID_E_SUCCESS;
	sid_anisette_server_t* servers = nullptr;
	size_t count = 0;
	sid_error_t result = sid_anisette_fetch_servers(&servers, &count);
	if (result != SID_E_SUCCESS) return result;
	for (auto& server : anisette->servers) { free(server.name); free(server.address); }
	anisette->servers.assign(servers, servers + count);
	free(servers);
	anisette->active = 0;
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_anisette_set_state_path(sid_anisette_t* anisette, const char* path)
{
	if (!anisette || !path || !*path)
		return sid_fail(SID_E_INVALID_ARG, "sid_anisette_set_state_path: NULL argument");
	anisette->state_path = path;
	load_state_file(anisette);
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_anisette_get_client_info(sid_anisette_t* anisette,
                                                    char** client_info, char** user_agent)
{
	if (!anisette || !client_info || !user_agent)
		return sid_fail(SID_E_INVALID_ARG, "sid_anisette_get_client_info: NULL argument");
	*client_info = nullptr;
	*user_agent = nullptr;
	if (anisette->servers.empty()) {
		sid_error_t result = sid_anisette_load_servers(anisette);
		if (result != SID_E_SUCCESS) return result;
	}
	std::string error;
	const size_t try_count = std::min(anisette->servers.size(), static_cast<size_t>(SID_MAX_SERVER_ATTEMPTS));
	verbose_log("anisette: get_client_info over %zu/%zu configured servers",
	            try_count, anisette->servers.size());
	for (size_t i = 0; i < try_count; i++) {
		if (anisette_client_info(anisette, i, &anisette->client_info,
		                         &anisette->user_agent, &error)) {
			anisette->active = i;
			verbose_log("anisette: active server is [%zu] %s", i,
			            anisette->servers[i].address ? anisette->servers[i].address : "");
			*client_info = strdup(anisette->client_info.c_str());
			*user_agent = strdup(anisette->user_agent.c_str());
			return SID_E_SUCCESS;
		}
		verbose_log("anisette[%zu]: client_info failed: %s", i, error.c_str());
	}
	return sid_fail(SID_E_CONNECTION, "could not get anisette client info: %s", error.c_str());
}

extern "C" sid_error_t sid_anisette_get_headers(sid_anisette_t* anisette, plist_t* headers)
{
	if (!anisette || !headers) return sid_fail(SID_E_INVALID_ARG, "sid_anisette_get_headers: NULL argument");
	*headers = nullptr;
	if (anisette->servers.empty()) {
		sid_error_t result = sid_anisette_load_servers(anisette);
		if (result != SID_E_SUCCESS) return result;
	}

	time_t now = time(nullptr);
	if (anisette->headers && now - anisette->headers_at < 60) {
		verbose_log("anisette: using cached machine headers (%lds old)", static_cast<long>(now - anisette->headers_at));
		*headers = plist_copy(anisette->headers);
		return SID_E_SUCCESS;
	}

	std::string last_error;
	const size_t header_servers = std::min(anisette->servers.size(), static_cast<size_t>(SID_MAX_SERVER_ATTEMPTS));
	verbose_log("anisette: fetching machine headers from up to %zu servers (%zu configured)",
	            header_servers, anisette->servers.size());
	for (size_t i = 0; i < header_servers; i++) {
		last_error.clear();
		std::string info;
		std::string agent;
		std::string error;
		plist_t result = nullptr;
		verbose_log("anisette[%zu]: server %s", i,
		            anisette->servers[i].address ? anisette->servers[i].address : "");

		if (anisette_client_info(anisette, i, &info, &agent, &error)) {
			SidAnisetteState state = anisette_state_for(anisette, anisette->servers[i].address);
			verbose_log("anisette[%zu]: identity %s (adi_pb %s)", i,
			            state.device_id.c_str(), state.adi_pb.empty() ? "empty -> needs provisioning" : "cached");
			SidGrandSlam* gs = new SidGrandSlam(info, agent);
			if (!gs->fetch_url_bag(&error)) {
				verbose_log("anisette[%zu]: url bag fetch failed: %s", i, error.c_str());
				last_error = error;
			} else {
				bool needs_provisioning = state.adi_pb.empty();
				if (!needs_provisioning &&
				    !anisette_fetch_headers(anisette, i, &state, nullptr, &result, &error)) {
					/* -45061 means the ADI identity is not provisioned here. */
					needs_provisioning = error.find("-45061") != std::string::npos;
					verbose_log("anisette[%zu]: V3 get_headers failed (%s), needs_provisioning=%d",
					            i, error.c_str(), needs_provisioning ? 1 : 0);
					if (!needs_provisioning) last_error = error;
				}
				if (needs_provisioning && last_error.empty()) {
					if (!anisette_provision(anisette, i, &state, gs, &error)) {
						if (getenv("SID_DEBUG_HTTP"))
							fprintf(stderr, "anisette provisioning failed: %s\n", error.c_str());
						last_error = error;
					} else {
						result = nullptr;
						if (!anisette_fetch_headers(anisette, i, &state, nullptr, &result, &error))
							last_error = error;
					}
				}
			}
			delete gs;
		} else {
			verbose_log("anisette[%zu]: client_info failed: %s", i, error.c_str());
			last_error = error;
		}

		/* V3 asks the client to talk to Apple and can miss the server's short
		 * timeout.  V1 returns the headers directly, so use it as a fallback. */
		if (!result) {
			std::string v1_error;
			if (anisette_fetch_headers_v1(anisette, i, &result, &v1_error)) {
				verbose_log("anisette[%zu]: V1 fallback succeeded", i);
				info.clear();
				agent.clear();
			} else {
				verbose_log("anisette[%zu]: V1 fallback failed: %s", i, v1_error.c_str());
				if (!last_error.empty()) last_error += "; ";
				last_error += "V1 fallback: " + v1_error;
			}
		}
		if (!result) continue;

		if (anisette->headers) plist_free(anisette->headers);
		anisette->headers = plist_copy(result);
		anisette->headers_at = now;
		anisette->active = i;
		if (!info.empty()) anisette->client_info = info;
		if (!agent.empty()) anisette->user_agent = agent;
		*headers = plist_copy(result);
		plist_free(result);
		return SID_E_SUCCESS;
	}
	return sid_fail(SID_E_CONNECTION, "all anisette servers failed: %s", last_error.c_str());
}

static void build_cpd_from_headers(plist_t headers, plist_t* cpd)
{
	plist_t dict = plist_new_dict();
	plist_dict_set_item(dict, "bootstrap", plist_new_string("true"));
	plist_dict_set_item(dict, "icscrec", plist_new_string("true"));
	plist_dict_set_item(dict, "loc", plist_new_string("en_US"));
	plist_dict_set_item(dict, "pbe", plist_new_string("false"));
	plist_dict_set_item(dict, "prkgen", plist_new_string("true"));
	plist_dict_set_item(dict, "svct", plist_new_string("iCloud"));
	/* Identify the client as Xcode, like SideSign PR #14. */
	plist_dict_set_item(dict, "capp", plist_new_string("Xcode"));
	/* GrandSlam expects the device/time data from the anisette headers too. */
	static const char* keys[] = {
		"X-Mme-Device-Id", "X-Apple-I-MD", "X-Apple-I-MD-M",
		"X-Apple-I-MD-LU", "X-Apple-I-MD-RINFO", "X-Apple-I-Client-Time",
		"X-Apple-I-SRL-NO", "X-Apple-I-TimeZone", "X-Apple-Locale"
	};
	for (const char* key : keys) {
		plist_t item = plist_dict_item(headers, key);
		if (item) plist_dict_set_item(dict, key, plist_copy(item));
	}
	/* Apple rejects sign-in when the serial number is empty or "0". */
	std::string serial = plist_string(headers, "X-Apple-I-SRL-NO");
	if (serial.empty() || serial == "0")
		plist_dict_set_item(dict, "X-Apple-I-SRL-NO", plist_new_string(SID_FALLBACK_SERIAL));
	if (plist_string(headers, "X-Apple-I-Client-Time").empty()) {
		time_t now = time(nullptr);
		struct tm* utc = gmtime(&now);
		char buffer[32] = {0};
		if (utc) strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", utc);
		plist_dict_set_item(dict, "X-Apple-I-Client-Time", plist_new_string(buffer[0] ? buffer : "2020-01-01T00:00:00Z"));
	}
	if (plist_string(headers, "X-Apple-I-TimeZone").empty())
		plist_dict_set_item(dict, "X-Apple-I-TimeZone", plist_new_string("UTC"));
	if (plist_string(headers, "X-Apple-Locale").empty())
		plist_dict_set_item(dict, "X-Apple-Locale", plist_new_string("en_US"));
	std::string device = plist_string(headers, "X-Mme-Device-Id");
	if (!device.empty())
		plist_dict_set_item(dict, "AppleIDClientIdentifier", plist_new_string(device.c_str()));
	*cpd = dict;
}

extern "C" sid_error_t sid_anisette_get_cpd(sid_anisette_t* anisette, plist_t* cpd)
{
	if (!anisette || !cpd) return sid_fail(SID_E_INVALID_ARG, "sid_anisette_get_cpd: NULL argument");
	*cpd = nullptr;
	plist_t headers = nullptr;
	sid_error_t result = sid_anisette_get_headers(anisette, &headers);
	if (result != SID_E_SUCCESS) return result;
	build_cpd_from_headers(headers, cpd);
	plist_free(headers);
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_anisette_resync(sid_anisette_t* anisette, const char* sim,
                                            plist_t* cpd)
{
	if (!anisette || !sim || !*sim || !cpd)
		return sid_fail(SID_E_INVALID_ARG, "sid_anisette_resync: NULL argument");
	*cpd = nullptr;
	if (anisette->servers.empty()) {
		sid_error_t result = sid_anisette_load_servers(anisette);
		if (result != SID_E_SUCCESS) return result;
	}
	size_t index = anisette->active < anisette->servers.size() ? anisette->active : 0;
	std::string info;
	std::string agent;
	std::string error;
	if (!anisette_client_info(anisette, index, &info, &agent, &error))
		return sid_fail(SID_E_CONNECTION, "%s", error.c_str());
	SidAnisetteState state = anisette_state_for(anisette, anisette->servers[index].address);
	SidGrandSlam gs(info, agent);
	if (!gs.fetch_url_bag(&error))
		return sid_fail(SID_E_CONNECTION, "%s", error.c_str());

	std::string sim_value(sim);
	plist_t headers = nullptr;
	if (!anisette_fetch_headers(anisette, index, &state, &sim_value, &headers, &error))
		return sid_fail(SID_E_CONNECTION, "%s", error.c_str());

	if (anisette->headers) plist_free(anisette->headers);
	anisette->headers = plist_copy(headers);
	anisette->headers_at = time(nullptr);
	build_cpd_from_headers(headers, cpd);
	plist_free(headers);
	return SID_E_SUCCESS;
}

extern "C" void sid_anisette_free_string(char* value) { free(value); }

/* ------------------------------------------------------------------------ */
/* Public API - Apple ID                                                     */
/* ------------------------------------------------------------------------ */

extern "C" sid_error_t sid_apple_id_new(sid_apple_id_t** out, const char* apple_id,
                                        sid_anisette_t* anisette,
                                        sid_two_factor_callback_t two_factor,
                                        void* user_data)
{
	if (!out || !apple_id || !*apple_id || !anisette)
		return sid_fail(SID_E_INVALID_ARG, "sid_apple_id_new: NULL argument");
	*out = nullptr;
	sid_apple_id_t* account = new sid_apple_id();
	account->apple_id = apple_id;
	account->anisette = anisette;
	account->callback = two_factor;
	account->callback_user = user_data;
	*out = account;
	return SID_E_SUCCESS;
}

extern "C" void sid_apple_id_free(sid_apple_id_t* account) { delete account; }

static bool apple_id_login_round(sid_apple_id_t* account, const std::string& password,
                                 std::string* error)
{
	verbose_log("gsa: login round -> obtaining anisette cpd");
	plist_t cpd = nullptr;
	sid_error_t cpd_result = sid_anisette_get_cpd(account->anisette, &cpd);
	if (cpd_result != SID_E_SUCCESS) {
		*error = "could not obtain anisette data for sign-in";
		const char* detail = sid_last_error();
		if (detail && *detail) { *error += ": "; *error += detail; }
		verbose_log("gsa: get_cpd failed: %s", error->c_str());
		return false;
	}
	verbose_log("gsa: anisette cpd ready");

	std::string service = account->gs->url("gsService");
	if (service.empty()) { plist_free(cpd); *error = "GrandSlam has no gsService URL"; return false; }
	verbose_log("gsa: gsService = %s", service.c_str());
	account->gs->set_serial_number(account->anisette->serial_number);

	sid::Srp srp;
	std::string a;
	std::string A = srp.public_ephemeral(&a);
	if (A.empty()) { plist_free(cpd); *error = "SRP client failed"; return false; }

	plist_t init = plist_new_dict();
	plist_dict_set_item(init, "Header", plist_new_dict());
	plist_dict_set_item(plist_dict_item(init, "Header"), "Version", plist_new_string("1.0.1"));
	plist_dict_set_item(init, "Request", plist_new_dict());
	plist_t request = plist_dict_item(init, "Request");
	plist_dict_set_item(request, "A2k", plist_new_data(A.data(), A.size()));
	plist_dict_set_item(request, "cpd", plist_copy(cpd));
	plist_dict_set_item(request, "o", plist_new_string("init"));
	plist_t protocols = plist_new_array();
	plist_array_append_item(protocols, plist_new_string("s2k"));
	plist_array_append_item(protocols, plist_new_string("s2k_fo"));
	plist_dict_set_item(request, "ps", protocols);
	plist_dict_set_item(request, "u", plist_new_string(account->apple_id.c_str()));

	plist_t response = nullptr;
	verbose_log("gsa: sending SRP init");
	bool ok = account->gs->plist_request(service, init, {}, 3, &response, error);
	plist_free(init);
	if (!ok) {
		verbose_log("gsa: SRP init failed: %s", error->c_str());
		plist_free(cpd);
		*error = "GrandSlam init: " + *error;
		return false;
	}
	verbose_log("gsa: SRP init response received");

	/* Anisette resync (hsc 434): ask the server for corrected machine data. */
	plist_t status = plist_dict_item(response, "Status");
	if (status && plist_integer(status, "hsc") == 434) {
		std::string sim = plist_string(status, "sim");
		plist_free(response);
		if (sim.empty()) {
			plist_free(cpd);
			*error = "anisette resync requested without a SIM";
			return false;
		}
		plist_t fresh = nullptr;
		if (sid_anisette_resync(account->anisette, sim.c_str(), &fresh) != SID_E_SUCCESS) {
			plist_free(cpd);
			*error = "anisette resync failed";
			return false;
		}
		plist_free(cpd);
		cpd = fresh;
		init = plist_new_dict();
		plist_dict_set_item(init, "Header", plist_new_dict());
		plist_dict_set_item(plist_dict_item(init, "Header"), "Version", plist_new_string("1.0.1"));
		plist_dict_set_item(init, "Request", plist_new_dict());
		request = plist_dict_item(init, "Request");
		plist_dict_set_item(request, "A2k", plist_new_data(A.data(), A.size()));
		plist_dict_set_item(request, "cpd", plist_copy(cpd));
		plist_dict_set_item(request, "o", plist_new_string("init"));
		protocols = plist_new_array();
		plist_array_append_item(protocols, plist_new_string("s2k"));
		plist_array_append_item(protocols, plist_new_string("s2k_fo"));
		plist_dict_set_item(request, "ps", protocols);
		plist_dict_set_item(request, "u", plist_new_string(account->apple_id.c_str()));
		ok = account->gs->plist_request(service, init, {}, 3, &response, error);
		plist_free(init);
		if (!ok) { plist_free(cpd); *error = "GrandSlam init (resync): " + *error; return false; }
	}

	std::string salt = plist_data(response, "s");
	std::string B = plist_data(response, "B");
	int iterations = static_cast<int>(plist_integer(response, "i", 0));
	std::string c = plist_string(response, "c");
	std::string protocol = plist_string(response, "sp");
	plist_free(response);
	plist_free(cpd);

	if (salt.empty() || B.empty() || iterations <= 0 || c.empty()) {
		*error = "GrandSlam login challenge was incomplete";
		return false;
	}
	if (protocol != "s2k" && protocol != "s2k_fo") {
		*error = "unsupported SRP protocol: " + protocol;
		return false;
	}

	verbose_log("gsa: challenge sp=%s iterations=%d; computing PBKDF2 + SRP proof",
	            protocol.c_str(), iterations);
	std::string hashed = sid::sha256(password);
	std::string password_input = protocol == "s2k_fo" ? hex_encode(hashed) : hashed;
	std::string password_buf;
	if (!pbkdf2_sha256(password_input, salt, iterations, &password_buf)) {
		*error = "PBKDF2 derivation failed";
		return false;
	}
	verbose_log("gsa: PBKDF2 done");

	std::string proof;
	std::string expected_m2;
	std::string key;
	if (!srp.process(a, account->apple_id, password_buf, salt, B,
	                 &proof, &expected_m2, &key)) {
		*error = "could not compute SRP proof";
		return false;
	}

	plist_t proof_cpd = nullptr;
	if (sid_anisette_get_cpd(account->anisette, &proof_cpd) != SID_E_SUCCESS) {
		*error = "could not obtain anisette data for proof";
		const char* detail = sid_last_error();
		if (detail && *detail) { *error += ": "; *error += detail; }
		return false;
	}
	account->gs->set_serial_number(account->anisette->serial_number);
	plist_t complete = plist_new_dict();
	plist_dict_set_item(complete, "Header", plist_new_dict());
	plist_t header = plist_dict_item(complete, "Header");
	plist_dict_set_item(header, "Version", plist_new_string("1.0.1"));
	plist_dict_set_item(complete, "Request", plist_new_dict());
	request = plist_dict_item(complete, "Request");
	plist_dict_set_item(request, "M1", plist_new_data(proof.data(), proof.size()));
	plist_dict_set_item(request, "c", plist_new_string(c.c_str()));
	plist_dict_set_item(request, "cpd", proof_cpd);
	plist_dict_set_item(request, "o", plist_new_string("complete"));
	plist_dict_set_item(request, "u", plist_new_string(account->apple_id.c_str()));

	Headers close_headers;
	close_headers.emplace_back("Connection", "close");
	plist_t final_response = nullptr;
	verbose_log("gsa: sending SRP complete (M1)");
	ok = account->gs->plist_request(service, complete, close_headers, 3, &final_response, error);
	plist_free(complete);
	if (!ok) {
		verbose_log("gsa: SRP complete failed: %s", error->c_str());
		*error = "GrandSlam complete: " + *error;
		return false;
	}

	std::string server_m2 = plist_data(final_response, "M2");
	if (server_m2 != expected_m2) {
		plist_free(final_response);
		*error = "GrandSlam server proof mismatch";
		return false;
	}

	std::string encrypted_spd = plist_data(final_response, "spd");
	std::string extra_key = hmac_sha256(key, "extra data key:");
	std::string extra_iv = hmac_sha256(key, "extra data iv:").substr(0, 16);
	std::string plain_spd;
	if (encrypted_spd.empty() || !aes_cbc_decrypt(extra_key, extra_iv, encrypted_spd, &plain_spd)) {
		plist_free(final_response);
		*error = "could not decrypt GrandSlam sign-in data";
		return false;
	}
	plist_t spd = plist_from_string(plain_spd, error);
	if (!spd) { plist_free(final_response); return false; }
	if (account->spd) plist_free(account->spd);
	account->spd = spd;

	status = plist_dict_item(final_response, "Status");
	std::string auth = plist_string(status, "au");
	int64_t hsc = plist_integer(status, "hsc", -1);
	plist_free(final_response);

	if (auth == "trustedDeviceSecondaryAuth") account->state = LoginState::NeedsDevice;
	else if (auth == "secondaryAuth") account->state = LoginState::NeedsSms;
	else if (auth == "repair") account->state = LoginState::LoggedIn; /* no 2FA configured */
	else if (!auth.empty()) {
		*error = "unsupported two-factor method: " + auth;
		return false;
	} else if (hsc == 409) account->state = LoginState::NeedsDeviceVerify;
	else account->state = LoginState::LoggedIn;
	verbose_log("gsa: login round done auth=%s hsc=%lld -> next state=%s",
	            auth.empty() ? "(none)" : auth.c_str(), static_cast<long long>(hsc),
	            login_state_name(account->state));
	return true;
}

static bool apple_id_send_device_code(sid_apple_id_t* account, std::string* error)
{
	std::string url = account->gs->url("trustedDeviceSecondaryAuth");
	if (url.empty()) { *error = "GrandSlam has no trustedDeviceSecondaryAuth URL"; return false; }
	Headers headers = two_factor_headers(account, false, error);
	if (headers.empty()) return false;
	HttpResponse response;
	if (!HttpClient().request("GET", url, headers, "", &response, error)) return false;
	if (response.status < 200 || response.status >= 300) {
		*error = "requesting the two-factor code failed (HTTP " + std::to_string(response.status) + ")";
		return false;
	}
	return true;
}

static bool apple_id_verify_device_code(sid_apple_id_t* account, const std::string& code,
                                        bool* retry, std::string* error)
{
	*retry = false;
	std::string url = account->gs->url("validateCode");
	if (url.empty()) { *error = "GrandSlam has no validateCode URL"; return false; }
	Headers headers = two_factor_headers(account, false, error);
	if (headers.empty()) return false;
	headers.emplace_back("security-code", code);
	HttpResponse response;
	if (!HttpClient().request("GET", url, headers, "", &response, error)) return false;
	if (response.status < 200 || response.status >= 300) {
		Json value;
		if (Json::parse(response.body, &value)) {
			std::string message = value.get("em").as_string();
			if (message.empty()) message = response.body;
			*error = message;
		} else {
			*error = "two-factor code rejected (HTTP " + std::to_string(response.status) + ")";
		}
		*retry = response.body.find("-21669") != std::string::npos;
		return false;
	}
	return true;
}

static bool apple_id_trusted_numbers(sid_apple_id_t* account, Json* numbers, std::string* error)
{
	Headers headers = two_factor_headers(account, true, error);
	if (headers.empty()) return false;
	HttpResponse response;
	if (!HttpClient().request("GET", account->gs->endpoint(SID_GSA_PATH_TRUSTED_NUMBERS),
	                          headers, "", &response, error))
		return false;
	Json value;
	std::string parse_error;
	if (!Json::parse(response.body, &value, &parse_error)) {
		*error = "could not parse trusted numbers: " + parse_error;
		return false;
	}
	*numbers = value.get("trustedPhoneNumbers");
	return numbers->is_array();
}

static bool apple_id_send_sms(sid_apple_id_t* account, const std::string& id, std::string* error)
{
	Json body = Json::object();
	Json phone = Json::object();
	phone["id"] = Json::number(id);
	body["phoneNumber"] = phone;
	body["mode"] = Json::string("sms");
	Headers headers = two_factor_headers(account, true, error);
	if (headers.empty()) return false;
	HttpResponse response;
	if (!HttpClient().request("PUT", account->gs->endpoint(SID_GSA_PATH_SMS_VERIFY),
	                          headers, body.dump(), &response, error))
		return false;
	if (response.status >= 200 && response.status < 300) return true;
	std::string code, title, message;
	if (parse_sms_error(response.body, &code, &title, &message)) {
		if (code == "-22979" || code == "-22981") return true; /* previous code still valid */
		*error = title + ": " + message + " (" + code + ")";
	} else {
		*error = "requesting an SMS code failed (HTTP " + std::to_string(response.status) + ")";
	}
	return false;
}

static bool apple_id_verify_sms(sid_apple_id_t* account, const std::string& id,
                                const std::string& code, bool* retry, std::string* error)
{
	*retry = false;
	Json body = Json::object();
	Json security_code = Json::object();
	security_code["code"] = Json::string(code);
	body["securityCode"] = security_code;
	Json phone = Json::object();
	phone["id"] = Json::number(id);
	body["phoneNumber"] = phone;
	body["mode"] = Json::string("sms");
	Headers headers = two_factor_headers(account, true, error);
	if (headers.empty()) return false;
	HttpResponse response;
	if (!HttpClient().request("POST", account->gs->endpoint(SID_GSA_PATH_SMS_CODE),
	                          headers, body.dump(), &response, error))
		return false;
	if (response.status >= 200 && response.status < 300) return true;
	std::string error_code, title, message;
	if (parse_sms_error(response.body, &error_code, &title, &message)) {
		*retry = error_code == "-21669";
		*error = title + ": " + message + " (" + error_code + ")";
	} else {
		*error = "SMS code rejected (HTTP " + std::to_string(response.status) + ")";
	}
	return false;
}

static bool apple_id_two_factor_round(sid_apple_id_t* account, const std::string& password,
                                      std::string* error)
{
	plist_t details = plist_new_dict();
	plist_dict_set_item(details, "message",
	                    plist_new_string(account->last_error.c_str()));
	plist_dict_set_item(details, "code_already_sent",
	                    plist_new_bool(account->state == LoginState::NeedsDeviceVerify ||
	                                   account->state == LoginState::NeedsSmsVerify));

	bool sms = account->state == LoginState::NeedsSms ||
	           account->state == LoginState::NeedsSmsVerify;
	if (sms) {
		Json numbers;
		if (!apple_id_trusted_numbers(account, &numbers, error)) { plist_free(details); return false; }
		plist_t array = plist_new_array();
		for (size_t i = 0; i < numbers.size(); i++) {
			Json item = numbers.at(i);
			plist_t entry = plist_new_dict();
			int id = item.get("id").as_int();
			std::string number = item.get("numberWithDialCode").as_string();
			if (number.empty()) number = item.get("number").as_string();
			plist_dict_set_item(entry, "id", plist_new_uint(static_cast<uint64_t>(id)));
			plist_dict_set_item(entry, "number", plist_new_string(number.c_str()));
			plist_array_append_item(array, entry);
		}
		plist_dict_set_item(details, "trusted_numbers", array);
	}

	std::string answer;
	verbose_log("2fa: invoking two-factor callback (interactive prompt on stdin/stdout)");
	if (!ask_two_factor(account, sms ? SID_2FA_SMS : SID_2FA_DEVICE, details, &answer)) {
		plist_free(details);
		account->state = LoginState::Aborted;
		*error = "two-factor prompt was cancelled";
		return false;
	}
	verbose_log("2fa: callback returned answer (len=%zu)", answer.size());
	plist_free(details);

	if (answer == "q" || answer == "Q") {
		account->state = LoginState::Aborted;
		*error = "two-factor prompt was cancelled";
		return false;
	}

	if (sms) {
		if (account->state == LoginState::NeedsSms) {
			if (answer.size() > 1 && (answer[0] == 'p' || answer[0] == 'P')) {
				account->selected_number = answer.substr(1);
			} else {
				Json numbers;
				if (!apple_id_trusted_numbers(account, &numbers, error)) return false;
				if (numbers.size() == 0) { *error = "no trusted phone numbers available"; return false; }
				account->selected_number = numbers.at(0).get("id").as_string();
			}
			if (!apple_id_send_sms(account, account->selected_number, error)) return false;
			account->state = LoginState::NeedsSmsVerify;
			return true;
		}
		bool retry = false;
		if (!apple_id_verify_sms(account, account->selected_number, answer, &retry, error)) {
			account->last_error = *error;
			if (retry) return true;
			return false;
		}
	} else {
		if (account->state == LoginState::NeedsDevice || answer == "d" || answer == "D" ||
		    answer == "r" || answer == "R") {
			if (!apple_id_send_device_code(account, error)) return false;
			account->state = LoginState::NeedsDeviceVerify;
			return true;
		}
		bool retry = false;
		if (!apple_id_verify_device_code(account, answer, &retry, error)) {
			account->last_error = *error;
			if (retry) return true;
			return false;
		}
	}

	/* 2FA succeeded: Apple requires a fresh GrandSlam exchange. */
	account->state = LoginState::NeedsLogin;
	(void)password;
	return true;
}

extern "C" sid_error_t sid_apple_id_login(sid_apple_id_t* account, const char* password)
{
	if (!account || !password || !*password)
		return sid_fail(SID_E_INVALID_ARG, "sid_apple_id_login: NULL argument");

	verbose_log("sid_apple_id_login: enter (gs initialized=%d)", account->gs ? 1 : 0);
	std::string error;
	if (!account->gs) {
		char* info = nullptr;
		char* agent = nullptr;
		if (sid_anisette_get_client_info(account->anisette, &info, &agent) != SID_E_SUCCESS)
			return sid_fail(SID_E_CONNECTION, "could not get anisette client info");
		account->gs = new SidGrandSlam(info ? info : "", agent ? agent : "");
		free(info);
		free(agent);
		if (!account->gs->fetch_url_bag(&error))
			return sid_fail(SID_E_CONNECTION, "%s", error.c_str());
	}

	int identity_retries = 0;
	for (int attempt = 0; attempt < 21; attempt++) {
		verbose_log("sid_apple_id_login: loop iteration %d/20 state=%s",
		            attempt + 1, login_state_name(account->state));
		if (account->state == LoginState::LoggedIn) return SID_E_SUCCESS;
		if (account->state == LoginState::Aborted)
			return sid_fail(SID_E_CANCELLED, "%s", error.c_str());

		bool ok = false;
		if (account->state == LoginState::NeedsLogin)
			ok = apple_id_login_round(account, password, &error);
		else
			ok = apple_id_two_factor_round(account, password, &error);
		if (!ok && account->state != LoginState::Aborted) {
			/* -29004: Apple rejected this ADI identity.  Rotate the identity
			 * and try again, up to 6 times in total. */
			if (error.find("-29004") != std::string::npos && identity_retries < 5) {
				identity_retries++;
				verbose_log("gsa: -29004 rejected ADI identity, rotating identity (retry %d/5)", identity_retries);
				anisette_reset_identity(account->anisette, account->anisette->active);
				error.clear();
				continue;
			}
			verbose_log("sid_apple_id_login: failing with: %s", error.c_str());
			return sid_fail(SID_E_AUTH_FAILED, "%s", error.empty() ? "Apple ID login failed" : error.c_str());
		}
	}
	return sid_fail(SID_E_TIMEOUT, "Apple ID sign-in did not converge");
}

extern "C" sid_error_t sid_apple_id_get_app_token(sid_apple_id_t* account,
                                                  const char* app, char** token)
{
	if (!account || !app || !*app || !token)
		return sid_fail(SID_E_INVALID_ARG, "sid_apple_id_get_app_token: NULL argument");
	*token = nullptr;
	if (!account->spd || !account->gs)
		return sid_fail(SID_E_AUTH_FAILED, "sid_apple_id_get_app_token: sign in first");

	std::string service = account->gs->url("gsService");
	std::string dsid = plist_string(account->spd, "adsid");
	std::string auth_token = plist_string(account->spd, "GsIdmsToken");
	std::string session_key = plist_data(account->spd, "sk");
	std::string c = plist_data(account->spd, "c");
	std::string full_app = std::string(app).find("com.apple.gs.") == 0
	                     ? app : std::string("com.apple.gs.") + app;

	std::string checksum_input = "apptokens" + dsid + full_app;
	std::string checksum = hmac_sha256(session_key, checksum_input);

	plist_t cpd = nullptr;
	sid_error_t cpd_result = sid_anisette_get_cpd(account->anisette, &cpd);
	if (cpd_result != SID_E_SUCCESS) {
		const char* detail = sid_last_error();
		return sid_fail(cpd_result, "could not obtain anisette data for app token: %s",
		                detail && *detail ? detail : "unknown error");
	}
	account->gs->set_serial_number(account->anisette->serial_number);

	plist_t body = plist_new_dict();
	plist_dict_set_item(body, "Header", plist_new_dict());
	plist_t header = plist_dict_item(body, "Header");
	plist_dict_set_item(header, "Version", plist_new_string("1.0.1"));
	plist_dict_set_item(body, "Request", plist_new_dict());
	plist_t request = plist_dict_item(body, "Request");
	plist_t apps = plist_new_array();
	plist_array_append_item(apps, plist_new_string(full_app.c_str()));
	plist_dict_set_item(request, "app", apps);
	plist_dict_set_item(request, "c", plist_new_data(c.data(), c.size()));
	plist_dict_set_item(request, "checksum", plist_new_data(checksum.data(), checksum.size()));
	plist_dict_set_item(request, "cpd", cpd);
	plist_dict_set_item(request, "o", plist_new_string("apptokens"));
	plist_dict_set_item(request, "u", plist_new_string(dsid.c_str()));
	plist_dict_set_item(request, "t", plist_new_string(auth_token.c_str()));

	std::string error;
	plist_t response = nullptr;
	verbose_log("gsa: requesting app token for %s", full_app.c_str());
	bool ok = account->gs->plist_request(service, body, {}, 3, &response, &error);
	plist_free(body);
	if (!ok) {
		verbose_log("gsa: app token request failed: %s", error.c_str());
		return sid_fail(SID_E_AUTH_FAILED, "%s", error.c_str());
	}

	std::string encrypted = plist_data(response, "et");
	plist_free(response);
	if (encrypted.size() < 35 || encrypted.compare(0, 3, "XYZ") != 0)
		return sid_fail(SID_E_PROTOCOL, "invalid encrypted app token");

	std::string iv = encrypted.substr(3, 16);
	std::string plaintext;
	if (!aes_gcm_decrypt(session_key, iv, "XYZ", encrypted.substr(19), &plaintext))
		return sid_fail(SID_E_CRYPTO, "could not decrypt app token");
	plist_t token_plist = plist_from_string(plaintext, &error);
	if (!token_plist) return sid_fail(SID_E_PROTOCOL, "%s", error.c_str());
	plist_t tokens = plist_dict_item(token_plist, "t");
	std::string value = plist_string(tokens, full_app.c_str());
	std::string final_value = value.empty() ? plist_string(tokens, app) : value;
	/* Apple wraps the token as {duration, expiry, token} per app. */
	if (final_value.empty() && tokens) {
		plist_t node = plist_dict_item(tokens, full_app.c_str());
		if (!node) node = plist_dict_item(tokens, app);
		if (node && plist_get_node_type(node) == PLIST_DICT)
			final_value = plist_string(node, "token");
	}
	plist_free(token_plist);
	if (final_value.empty())
		return sid_fail(SID_E_NOT_FOUND, "no app token for %s", app);
	*token = strdup(final_value.c_str());
	return SID_E_SUCCESS;
}

extern "C" sid_error_t sid_apple_id_get_spd(sid_apple_id_t* account, plist_t* spd)
{
	if (!account || !spd) return sid_fail(SID_E_INVALID_ARG, "sid_apple_id_get_spd: NULL argument");
	*spd = nullptr;
	if (!account->spd) return sid_fail(SID_E_AUTH_FAILED, "sid_apple_id_get_spd: sign in first");
	*spd = plist_copy(account->spd);
	return SID_E_SUCCESS;
}

extern "C" void sid_apple_id_free_string(char* value) { free(value); }

extern "C" sid_error_t sid_developer_new_from_apple_id(sid_developer_t** out,
                                                       sid_apple_id_t* account)
{
	if (!out || !account) return sid_fail(SID_E_INVALID_ARG, "sid_developer_new_from_apple_id: NULL argument");
	*out = nullptr;
	if (!account->spd || !account->gs || !account->anisette)
		return sid_fail(SID_E_AUTH_FAILED, "sid_developer_new_from_apple_id: sign in first");

	verbose_log("developer: fetching xcode app token for developer session");
	char* token = nullptr;
	sid_error_t result = sid_apple_id_get_app_token(account, "com.apple.gs.xcode.auth", &token);
	if (result != SID_E_SUCCESS) {
		verbose_log("developer: failed to get app token (err=%d)", static_cast<int>(result));
		return result;
	}
	verbose_log("developer: app token ok");

	std::string adsid = plist_string(account->spd, "adsid");
	sid_developer_t* dev = nullptr;
	result = sid_developer_new(&dev, adsid.c_str(), token ? token : "", account->anisette);
	sid_apple_id_free_string(token);
	if (result != SID_E_SUCCESS) return result;
	*out = dev;
	return SID_E_SUCCESS;
}
