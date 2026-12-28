/*
 * Small libcurl wrapper shared by the anisette and GrandSlam clients.
 * Internal to libimobiledevice; not installed.
 */

#ifndef SID_HTTP_H
#define SID_HTTP_H

#include <curl/curl.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sid {

void verbose_log(const char* format, ...);

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpResponse {
	long status = 0;
	std::string body;
	std::map<std::string, std::string> headers;
};

class HttpClient {
public:
	HttpClient();
	~HttpClient();

	HttpClient(const HttpClient&) = delete;
	HttpClient& operator=(const HttpClient&) = delete;

	bool request(const std::string& method, const std::string& url,
	             const Headers& headers, const std::string& body,
	             HttpResponse* out, std::string* error);

	void set_timeout(long seconds) { timeout_ = seconds; }

private:
	CURL* curl_;
	long timeout_ = 20;
};

/* WebSocket client for anisette V3 provisioning.  Needs curl >= 7.86. */
class WebSocket {
public:
	~WebSocket();

	static WebSocket* connect(const std::string& url, std::string* error);

	bool send_text(const std::string& text, std::string* error);
	bool recv_text(std::string* text, bool* closed, std::string* error);
	void close();

private:
	explicit WebSocket(CURL* curl) : curl_(curl) {}
	CURL* curl_;
};

bool curl_error(CURLcode code, const char* what, std::string* error);
std::string base64_encode(const std::string& input);
std::string base64_decode(const std::string& input, bool* ok = nullptr);

} /* namespace sid */

#endif /* SID_HTTP_H */
