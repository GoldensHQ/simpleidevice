/*
 * sid_http.cpp - curl-backed HTTP and WebSocket transport.
 */

#include "sid_http.h"

#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sys/select.h>

extern "C" {
#include <simpleidevice/common.h>
}

namespace sid {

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
	curl_easy_setopt(curl_, CURLOPT_TIMEOUT, timeout_);
	curl_easy_setopt(curl_, CURLOPT_CONNECTTIMEOUT, timeout_);
	curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, write_body);
	curl_easy_setopt(curl_, CURLOPT_WRITEDATA, out ? &out->body : nullptr);
	curl_easy_setopt(curl_, CURLOPT_HEADERFUNCTION, write_header);
	curl_easy_setopt(curl_, CURLOPT_HEADERDATA, out ? &out->headers : nullptr);
	curl_easy_setopt(curl_, CURLOPT_USERAGENT, "simpleidevice/1.4.0");
	curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl_, CURLOPT_SSL_VERIFYHOST, 2L);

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

	CURLcode code = curl_easy_perform(curl_);
	if (list) curl_slist_free_all(list);
	if (code != CURLE_OK) {
		std::string detail = error_buffer[0] ? error_buffer : curl_easy_strerror(code);
		if (error) *error = std::string("HTTP request to ") + url + " failed: " + detail;
		return false;
	}
	if (out) {
		curl_easy_getinfo(curl_, CURLINFO_RESPONSE_CODE, &out->status);
	}
	return true;
}

WebSocket::~WebSocket() {
	if (curl_) curl_easy_cleanup(curl_);
}

WebSocket* WebSocket::connect(const std::string& url, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600 /* 7.86.0 */
	CURL* curl = curl_easy_init();
	if (!curl) {
		if (error) *error = "curl init failed";
		return nullptr;
	}
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 2L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
	CURLcode code = curl_easy_perform(curl);
	if (code != CURLE_OK) {
		std::string message = curl_easy_strerror(code);
		curl_easy_cleanup(curl);
		if (error) *error = "WebSocket upgrade failed: " + message;
		return nullptr;
	}
	return new WebSocket(curl);
#else
	(void)url;
	if (error) *error = "libcurl >= 7.86 is required for anisette provisioning";
	return nullptr;
#endif
}

bool WebSocket::send_text(const std::string& text, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600
	size_t sent = 0;
	CURLcode code = curl_ws_send(curl_, text.data(), text.size(), &sent, 0, CURLWS_TEXT);
	return curl_error(code, "WebSocket send", error) && sent == text.size();
#else
	(void)text;
	return curl_error(CURLE_UNSUPPORTED_PROTOCOL, "WebSocket unavailable", error);
#endif
}

bool WebSocket::recv_text(std::string* text, bool* closed, std::string* error) {
#if LIBCURL_VERSION_NUM >= 0x075600
	text->clear();
	if (closed) *closed = false;
	while (true) {
		curl_socket_t socket;
		CURLcode code = curl_easy_getinfo(curl_, CURLINFO_ACTIVESOCKET, &socket);
		if (code != CURLE_OK || socket == CURL_SOCKET_BAD) {
			return curl_error(code, "WebSocket socket", error);
		}
		fd_set readfds;
		FD_ZERO(&readfds);
		FD_SET(socket, &readfds);
		struct timeval timeout;
		timeout.tv_sec = 10;
		timeout.tv_usec = 0;
		int ready = select(static_cast<int>(socket + 1), &readfds, nullptr, nullptr, &timeout);
		if (ready == 0) {
			if (error) *error = "WebSocket receive timed out";
			return false;
		}
		if (ready < 0) {
			if (error) *error = "WebSocket select failed";
			return false;
		}

		char buffer[8192];
		size_t received = 0;
		const struct curl_ws_frame* meta = nullptr;
		code = curl_ws_recv(curl_, buffer, sizeof(buffer), &received, &meta);
		if (code == CURLE_AGAIN) continue;
		if (code != CURLE_OK) return curl_error(code, "WebSocket receive", error);
		if (!meta) {
			if (error) *error = "WebSocket received a frame without metadata";
			return false;
		}
		if (meta->flags & CURLWS_PING) {
			curl_ws_send(curl_, buffer, received, nullptr, 0, CURLWS_PONG);
			continue;
		}
		if (meta->flags & CURLWS_CLOSE) {
			if (closed) *closed = true;
			return true;
		}
		if (meta->flags & CURLWS_TEXT) {
			text->append(buffer, received);
			if (meta->bytesleft == 0) return true;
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
