/*
 * sid_http.cpp - curl-backed HTTP and WebSocket transport.
 */

#include "sid_http.h"

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/select.h>
#endif

extern "C" {
#include <simpleidevice/common.h>
}

namespace sid {

static bool verbose_enabled() {
	const char* value = std::getenv("XBUILD_VERBOSE");
	if (!value || !*value) return true;
	return std::strcmp(value, "0") != 0 && std::strcmp(value, "false") != 0 &&
	       std::strcmp(value, "no") != 0 && std::strcmp(value, "off") != 0;
}

void verbose_log(const char* format, ...) {
	if (!verbose_enabled()) return;
	const auto now = std::chrono::system_clock::now();
	const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
	                    now.time_since_epoch()) % 1000;
	const std::time_t tt = std::chrono::system_clock::to_time_t(now);
	std::tm tm_now{};
#ifdef _WIN32
	localtime_s(&tm_now, &tt);
#else
	localtime_r(&tt, &tm_now);
#endif
	char ts[32];
	std::snprintf(ts, sizeof(ts), "%02d:%02d:%02d.%03d",
	              tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, static_cast<int>(ms.count()));
	char message[2048];
	va_list args;
	va_start(args, format);
	std::vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	std::fprintf(stderr, "[%s] %s\n", ts, message);
	std::fflush(stderr);
}

bool curl_error(CURLcode code, const char* what, std::string* error) {
	if (code == CURLE_OK) return true;
	std::string message = what ? what : "curl request";
	message += ": ";
	message += curl_easy_strerror(code);
	if (error) *error = message;
	return false;
}

std::string base64_encode(const std::string& input) {
	if (input.empty()) return "";
	int length = static_cast<int>(4 * ((input.size() + 2) / 3));
	std::string out(static_cast<size_t>(length), '\0');
	EVP_EncodeBlock(reinterpret_cast<unsigned char*>(&out[0]),
	                reinterpret_cast<const unsigned char*>(input.data()),
	                static_cast<int>(input.size()));
	return out;
}

std::string base64_decode(const std::string& input, bool* ok) {
	std::string cleaned;
	for (char c : input) {
		if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
		cleaned.push_back(c);
	}
	if (ok) *ok = true;
	if (cleaned.empty()) return "";
	size_t padding = 0;
	while (padding < cleaned.size() && cleaned[cleaned.size() - 1 - padding] == '=') padding++;
	std::string out(cleaned.size(), '\0');
	int decoded = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(&out[0]),
	                              reinterpret_cast<const unsigned char*>(cleaned.data()),
	                              static_cast<int>(cleaned.size()));
	if (decoded < 0) {
		if (ok) *ok = false;
		return "";
	}
	if (padding > decoded) {
		if (ok) *ok = false;
		return "";
	}
	out.resize(static_cast<size_t>(decoded - static_cast<int>(padding)));
	return out;
}

/*
 * Apple's PKI is not part of the Mozilla CA bundle that OpenSSL builds use by
 * default.  Add the Apple Root CA to the verification store so that HTTPS
 * requests to Apple services (GrandSlam, Developer Portal, anisette) succeed.
 */
static const char kAppleRootCA[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIEuzCCA6OgAwIBAgIBAjANBgkqhkiG9w0BAQUFADBiMQswCQYDVQQGEwJVUzET\n"
	"MBEGA1UEChMKQXBwbGUgSW5jLjEmMCQGA1UECxMdQXBwbGUgQ2VydGlmaWNhdGlv\n"
	"biBBdXRob3JpdHkxFjAUBgNVBAMTDUFwcGxlIFJvb3QgQ0EwHhcNMDYwNDI1MjE0\n"
	"MDM2WhcNMzUwMjA5MjE0MDM2WjBiMQswCQYDVQQGEwJVUzETMBEGA1UEChMKQXBw\n"
	"bGUgSW5jLjEmMCQGA1UECxMdQXBwbGUgQ2VydGlmaWNhdGlvbiBBdXRob3JpdHkx\n"
	"FjAUBgNVBAMTDUFwcGxlIFJvb3QgQ0EwggEiMA0GCSqGSIb3DQEBAQUAA4IBDwAw\n"
	"ggEKAoIBAQDkkakJH5HbHkdQ6wXtXnmELes2oldMVeyLGYne+Uts9QerIjAC6Bg+\n"
	"+FAJ039BqJj50cpmnCRrEdCju+QbKsMflZ56DKRHi1vUFjczy8QPTc4UadHJGXL1\n"
	"XQ7Vf1+b8iUDulWPTV0N8WQ1IxVLFVkds5T39pyez1C6wVhQZ48ItCD3y6wsIG9w\n"
	"tj8BMIy3Q88PnT3zK0koGsj+zrW5DtleHNbLPbU6rfQPDgCSC7EhFi501TwN22IW\n"
	"q6NxkkdTVcGvL0Gz+PvjcM3mo0xFfh9Ma1CWQYnEdGILEINBhzOKgbEwWOxaBDKM\n"
	"aLOPHd5lc/9nXmW8Sdh2nzMUZaF3lMktAgMBAAGjggF6MIIBdjAOBgNVHQ8BAf8E\n"
	"BAMCAQYwDwYDVR0TAQH/BAUwAwEB/zAdBgNVHQ4EFgQUK9BpR5R2Cf70a40uQKb3\n"
	"R01/CF4wHwYDVR0jBBgwFoAUK9BpR5R2Cf70a40uQKb3R01/CF4wggERBgNVHSAE\n"
	"ggEIMIIBBDCCAQAGCSqGSIb3Y2QFATCB8jAqBggrBgEFBQcCARYeaHR0cHM6Ly93\n"
	"d3cuYXBwbGUuY29tL2FwcGxlY2EvMIHDBggrBgEFBQcCAjCBthqBs1JlbGlhbmNl\n"
	"IG9uIHRoaXMgY2VydGlmaWNhdGUgYnkgYW55IHBhcnR5IGFzc3VtZXMgYWNjZXB0\n"
	"YW5jZSBvZiB0aGUgdGhlbiBhcHBsaWNhYmxlIHN0YW5kYXJkIHRlcm1zIGFuZCBj\n"
	"b25kaXRpb25zIG9mIHVzZSwgY2VydGlmaWNhdGUgcG9saWN5IGFuZCBjZXJ0aWZp\n"
	"Y2F0aW9uIHByYWN0aWNlIHN0YXRlbWVudHMuMA0GCSqGSIb3DQEBBQUAA4IBAQBc\n"
	"NplMLXi37Yyb3PN3m/J20ncwT8EfhYOFG5k9RzfyqZtAjizUsZAS2L70c5vu0mQP\n"
	"y3lPNNiiPvl4/2vIB+x9OYOLUyDTOMSxv5pPCmv/K/xZpwUJfBdAVhEedNO3iyM7\n"
	"R6PVbyTi69G3cN8PReEnyvFteO3ntRcXqNx+IjXKJdXZD9Zr1KIkIxH3oayPc4Fg\n"
	"xhtbCS+SsvhESPBgOJ4V9T0mZyCKM2r3DYLP3uujL/lTaltkwGMzd/c6ByxW69oP\n"
	"IQ7aunMZT7XZNn/Bh1XZp5m5MkL72NVxnn6hUrcbvZNCJBIqxw8dtk2cXmPIS4AX\n"
	"UKqK1drk/NAJBzewdXUh\n"
	"-----END CERTIFICATE-----\n";

/* gsd.apple.com chains to Apple Root CA - G3, which is not in every OpenSSL
 * CA bundle.  Trust it explicitly alongside the legacy Apple Root CA. */
static const char kAppleRootCA_G3[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIICQzCCAcmgAwIBAgIILcX8iNLFS5UwCgYIKoZIzj0EAwMwZzEbMBkGA1UEAwwS\n"
	"QXBwbGUgUm9vdCBDQSAtIEczMSYwJAYDVQQLDB1BcHBsZSBDZXJ0aWZpY2F0aW9u\n"
	"IEF1dGhvcml0eTETMBEGA1UECgwKQXBwbGUgSW5jLjELMAkGA1UEBhMCVVMwHhcN\n"
	"MTQwNDMwMTgxOTA2WhcNMzkwNDMwMTgxOTA2WjBnMRswGQYDVQQDDBJBcHBsZSBS\n"
	"b290IENBIC0gRzMxJjAkBgNVBAsMHUFwcGxlIENlcnRpZmljYXRpb24gQXV0aG9y\n"
	"aXR5MRMwEQYDVQQKDApBcHBsZSBJbmMuMQswCQYDVQQGEwJVUzB2MBAGByqGSM49\n"
	"AgEGBSuBBAAiA2IABJjpLz1AcqTtkyJygRMc3RCV8cWjTnHcFBbZDuWmBSp3ZHtf\n"
	"TjjTuxxEtX/1H7YyYl3J6YRbTzBPEVoA/VhYDKX1DyxNB0cTddqXl5dvMVztK517\n"
	"IDvYuVTZXpmkOlEKMaNCMEAwHQYDVR0OBBYEFLuw3qFYM4iapIqZ3r6966/ayySr\n"
	"MA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0PAQH/BAQDAgEGMAoGCCqGSM49BAMDA2gA\n"
	"MGUCMQCD6cHEFl4aXTQY2e3v9GwOAEZLuN+yRhHFD/3meoyhpmvOwgPUnPWTxnS4\n"
	"at+qIxUCMG1mihDK1A3UT82NQz60imOlM27jbdoXt2QfyFMm+YhidDkLF1vLUagM\n"
	"6BgD56KyKA==\n"
	"-----END CERTIFICATE-----\n";

static void add_apple_cert(SSL_CTX* ctx, const char* pem)
{
	X509_STORE* store = SSL_CTX_get_cert_store(ctx);
	BIO* bio = BIO_new_mem_buf(pem, -1);
	if (!bio) return;
	X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
	if (cert) {
		X509_STORE_add_cert(store, cert);
		X509_free(cert);
	}
	BIO_free(bio);
}

static CURLcode add_apple_root(CURL*, void* sslctx, void*) {
	SSL_CTX* ctx = static_cast<SSL_CTX*>(sslctx);
	add_apple_cert(ctx, kAppleRootCA);
	add_apple_cert(ctx, kAppleRootCA_G3);
	/* Apple's servers sometimes close the TLS connection without a close_notify;
	 * treat that as a clean shutdown instead of failing the whole request. */
	SSL_CTX_set_options(ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);
	return CURLE_OK;
}

static bool curl_uses_openssl() {
	curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
	return info && info->ssl_version &&
	       std::strstr(info->ssl_version, "OpenSSL") != nullptr;
}

static const char* ca_bundle_path() {
	const char* value = std::getenv("SIMPLEIDEVICE_CA_BUNDLE");
	if (!value || !*value) value = std::getenv("CURL_CA_BUNDLE");
	return value;
}

static void set_ca_bundle(CURL* curl) {
	const char* path = ca_bundle_path();
	if (path && *path) curl_easy_setopt(curl, CURLOPT_CAINFO, path);
}

static size_t write_body(char* data, size_t size, size_t count, void* user) {
	auto* body = static_cast<std::string*>(user);
	body->append(data, size * count);
	return size * count;
}

static size_t write_header(char* data, size_t size, size_t count, void* user) {
	auto* headers = static_cast<std::map<std::string, std::string>*>(user);
	std::string line(data, size * count);
	size_t colon = line.find(':');
	if (colon != std::string::npos) {
		std::string key = line.substr(0, colon);
		std::string value = line.substr(colon + 1);
		std::transform(key.begin(), key.end(), key.begin(),
		               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		value.erase(0, value.find_first_not_of(" \t"));
		while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) value.pop_back();
		(*headers)[key] = value;
	}
	return size * count;
}

HttpClient::HttpClient() : curl_(curl_easy_init()) {}

HttpClient::~HttpClient() {
	if (curl_) curl_easy_cleanup(curl_);
}

bool HttpClient::request(const std::string& method, const std::string& url,
                         const Headers& headers, const std::string& body,
                         HttpResponse* out, std::string* error) {
	if (!curl_) return curl_error(CURLE_FAILED_INIT, "curl init", error);

	curl_easy_reset(curl_);
	curl_easy_setopt(curl_, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
	/* Apple's GrandSlam rejects HTTP/2; force HTTP/1.1. */
	curl_easy_setopt(curl_, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
	curl_easy_setopt(curl_, CURLOPT_TIMEOUT, timeout_);
	curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, timeout_);
	curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, write_body);
	curl_easy_setopt(curl_, CURLOPT_WRITEDATA, out ? &out->body : nullptr);
	curl_easy_setopt(curl_, CURLOPT_HEADERFUNCTION, write_header);
	curl_easy_setopt(curl_, CURLOPT_HEADERDATA, out ? &out->headers : nullptr);
	curl_easy_setopt(curl_, CURLOPT_USERAGENT, "simpleidevice/1.5.1");
	/* Let curl negotiate gzip and decompress it transparently. */
	curl_easy_setopt(curl_, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYHOST, 2L);
	set_ca_bundle(curl_);
	if (curl_uses_openssl()) {
		curl_easy_setopt(curl_, CURLOPT_SSL_CTX_FUNCTION, add_apple_root);
	}

	if (method != "GET") {
		curl_easy_setopt(curl_, CURLOPT_CUSTOMREQUEST, method.c_str());
	}
	if (!body.empty()) {
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDS, body.data());
		curl_easy_setopt(curl_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
	}

	struct curl_slist* list = nullptr;
	for (const auto& header : headers) {
		std::string line = header.first + ": " + header.second;
		list = curl_slist_append(list, line.c_str());
	}
	if (list) curl_easy_setopt(curl_, CURLOPT_HTTPHEADER, list);

	char error_buffer[CURL_ERROR_SIZE] = {0};
	curl_easy_setopt(curl_, CURLOPT_ERRORBUFFER, error_buffer);

	const auto started = std::chrono::steady_clock::now();
	verbose_log("HTTP --> %s %s (timeout=%lds, body=%zuB)", method.c_str(), url.c_str(),
	            timeout_, body.size());
	CURLcode code = curl_easy_perform(curl_);
	if (list) curl_slist_free_all(list);
	const double elapsed = std::chrono::duration<double>(
	    std::chrono::steady_clock::now() - started).count();
	if (code != CURLE_OK) {
		std::string detail = error_buffer[0] ? error_buffer : curl_easy_strerror(code);
		verbose_log("HTTP <-- FAIL %s %s in %.2fs: %s", method.c_str(), url.c_str(),
		            elapsed, detail.c_str());
		if (error) *error = std::string("HTTP request to ") + url + " failed: " + detail;
		return false;
	}
	if (out) {
		curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &out->status);
	}
	verbose_log("HTTP <-- %ld %s in %.2fs (%zuB)", out ? out->status : 0L, url.c_str(),
	            elapsed, out ? out->body.size() : 0);
	return true;
}

WebSocket::~WebSocket() {
	if (curl_) curl_easy_cleanup(curl_);
}

WebSocket* WebSocket::connect(const std::string& url, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600 /* 7.86.0 */
	const auto started = std::chrono::steady_clock::now();
	verbose_log("WS --> connect %s (timeout=30s)", url.c_str());
	CURL* curl = curl_easy_init();
	if (!curl) {
		if (error) *error = "curl init failed";
		return nullptr;
	}
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 2L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
	set_ca_bundle(curl);
	if (curl_uses_openssl())
		curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, add_apple_root);
	CURLcode code = curl_easy_perform(curl);
	if (code != CURLE_OK) {
		std::string message = curl_easy_strerror(code);
		verbose_log("WS <-- connect FAIL %s: %s", url.c_str(), message.c_str());
		curl_easy_cleanup(curl);
		if (error) *error = "WebSocket upgrade failed: " + message;
		return nullptr;
	}
	verbose_log("WS <-- connected %s in %.2fs", url.c_str(), std::chrono::duration<double>(
	    std::chrono::steady_clock::now() - started).count());
	return new WebSocket(curl);
#else
	(void)url;
	if (error) *error = "libcurl >= 7.86 is required for anisette provisioning";
	return nullptr;
#endif
}

bool WebSocket::send_text(const std::string& text, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600
	verbose_log("WS --> send_text (%zu bytes)", text.size());
	size_t sent = 0;
	CURLcode code = curl_ws_send(curl_, text.data(), text.size(), &sent, 0, CURLWS_TEXT);
	const bool ok = curl_error(code, "WebSocket send", error) && sent == text.size();
	if (!ok) verbose_log("WS <-- send_text FAIL (sent=%zu, code=%d)", sent, static_cast<int>(code));
	return ok;
#else
	(void)text;
	return curl_error(CURLE_UNSUPPORTED_PROTOCOL, "WebSocket unavailable", error);
#endif
}

bool WebSocket::recv_text(std::string* text, bool* closed, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600
	text->clear();
	if (closed) *closed = false;
	const auto started = std::chrono::steady_clock::now();
	verbose_log("WS <-- waiting for message (select timeout=30s)...");
	while (true) {
		curl_socket_t socket;
		CURLcode code = curl_easy_getinfo(curl_, CURLINFO_ACTIVESOCKET, &socket);
		if (code != CURLE_OK || socket == CURL_SOCKET_BAD) {
			verbose_log("WS <-- get ACTIVESOCKET failed in %.2fs", std::chrono::duration<double>(
			    std::chrono::steady_clock::now() - started).count());
			return curl_error(code, "WebSocket socket", error);
		}
		fd_set readfds;
		FD_ZERO(&readfds);
		FD_SET(socket, &readfds);
		struct timeval timeout;
		timeout.tv_sec = 30;
		timeout.tv_usec = 0;
		int ready = select(static_cast<int>(socket + 1), &readfds, nullptr, nullptr, &timeout);
		if (ready == 0) {
			verbose_log("WS <-- select timed out after %.2fs", std::chrono::duration<double>(
			    std::chrono::steady_clock::now() - started).count());
			if (error) *error = "WebSocket receive timed out";
			return false;
		}
		if (ready < 0) {
			verbose_log("WS <-- select failed in %.2fs", std::chrono::duration<double>(
			    std::chrono::steady_clock::now() - started).count());
			if (error) *error = "WebSocket select failed";
			return false;
		}

		char buffer[8192];
		size_t received = 0;
		const struct curl_ws_frame* meta = nullptr;
		code = curl_ws_recv(curl_, buffer, sizeof(buffer), &received, &meta);
		if (code == CURLE_AGAIN) continue;
		if (code != CURLE_OK) {
			verbose_log("WS <-- curl_ws_recv error after %.2fs: %s", std::chrono::duration<double>(
			    std::chrono::steady_clock::now() - started).count(), curl_easy_strerror(code));
			return curl_error(code, "WebSocket receive", error);
		}
		if (!meta) {
			if (error) *error = "WebSocket received a frame without metadata";
			return false;
		}
		if (meta->flags & CURLWS_PING) {
			curl_ws_send(curl_, buffer, received, nullptr, 0, CURLWS_PONG);
			continue;
		}
		if (meta->flags & CURLWS_CLOSE) {
			verbose_log("WS <-- CLOSE frame after %.2fs", std::chrono::duration<double>(
			    std::chrono::steady_clock::now() - started).count());
			if (closed) *closed = true;
			return true;
		}
		if (meta->flags & CURLWS_TEXT) {
			text->append(buffer, received);
			if (meta->bytesleft == 0) {
				verbose_log("WS <-- got text frame (%zu bytes) in %.2fs", text->size(),
				            std::chrono::duration<double>(
				                std::chrono::steady_clock::now() - started).count());
				return true;
			}
			continue;
		}
		/* Ignore binary/control frames and keep waiting for a text message. */
	}
#else
	(void)text; (void)closed;
	return curl_error(CURLE_UNSUPPORTED_PROTOCOL, "WebSocket unavailable", error);
#endif
}

void WebSocket::close() {
#if LIBCURL_VERSION_NUM >= 0x075600
	if (!curl_) return;
	size_t sent = 0;
	curl_ws_send(curl_, nullptr, 0, &sent, 0, CURLWS_CLOSE);
	curl_easy_cleanup(curl_);
	curl_ = nullptr;
#endif
}

} /* namespace sid */
