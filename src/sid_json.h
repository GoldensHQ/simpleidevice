/*
 * Minimal JSON value/parser for the Apple ID and anisette protocols.
 *
 * Internal to libimobiledevice; not installed.  Only the subset the two
 * services actually use is implemented: objects, arrays, strings, numbers,
 * booleans and null.  Numbers are kept as their original text so large Apple
 * identifiers never lose precision.
 */

#ifndef SID_JSON_H
#define SID_JSON_H

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sid {

class Json {
public:
	enum class Type { Null, Bool, Number, String, Array, Object };

	Json();
	static Json null();
	static Json boolean(bool value);
	static Json number(const std::string& value);
	static Json string(const std::string& value);
	static Json array();
	static Json object();

	Type type() const { return type_; }
	bool is_null() const { return type_ == Type::Null; }
	bool is_string() const { return type_ == Type::String; }
	bool is_array() const { return type_ == Type::Array; }
	bool is_object() const { return type_ == Type::Object; }

	bool as_bool(bool fallback = false) const;
	int as_int(int fallback = 0) const;
	std::string as_string(const std::string& fallback = "") const;

	Json& operator[](const std::string& key);
	Json get(const std::string& key) const;
	const Json* find(const std::string& key) const;

	void push_back(Json value);
	size_t size() const;
	Json at(size_t index) const;

	/* Serialisation round-trips through the parser. */
	std::string dump() const;
	static bool parse(const std::string& text, Json* out, std::string* error = nullptr);

private:
	Type type_ = Type::Null;
	bool bool_ = false;
	std::string text_;
	std::vector<Json> array_;
	std::map<std::string, Json> object_;

	friend class JsonParser;
};

} /* namespace sid */

#endif /* SID_JSON_H */
