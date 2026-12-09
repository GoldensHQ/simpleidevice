/* Tests the minimal JSON parser used for anisette server lists. */

#include "sid_json.h"

#include <cstdio>
#include <string>

using sid::Json;

int main()
{
	const std::string text =
		"{\"servers\":["
		"{\"name\":\"SideStore\",\"address\":\"https://ani.sidestore.io\",\"kind\":0},"
		"{\"name\":\"Legacy\",\"address\":\"https://legacy.example\",\"kind\":1},"
		"{\"name\":\"OK\",\"address\":\"https://ok.example/\",\"kind\":2,\"extra\":true}"
		"],\"ok\":true}";
	Json value;
	std::string error;
	if (!Json::parse(text, &value, &error) || !value.is_object()) {
		std::fprintf(stderr, "parse failed: %s\n", error.c_str());
		return 1;
	}
	Json servers = value.get("servers");
	if (!servers.is_array() || servers.size() != 3 ||
	    servers.at(0).get("name").as_string() != "SideStore" ||
	    servers.at(0).get("kind").as_int(-1) != 0 ||
	    servers.at(2).get("extra").as_bool(false) != true) {
		std::fprintf(stderr, "unexpected server list\n");
		return 1;
	}
	if (Json::parse("{\"broken\":", &value, &error)) {
		std::fprintf(stderr, "malformed JSON was accepted\n");
		return 1;
	}
	if (Json::object().get("missing").as_string("fallback") != "fallback") {
		std::fprintf(stderr, "missing key did not fall back\n");
		return 1;
	}
	std::printf("test_json: OK\n");
	return 0;
}
