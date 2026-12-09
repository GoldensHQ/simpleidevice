/*
 * sid_json.cpp - see sid_json.h.
 */

#include "sid_json.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>

namespace sid {

class JsonParser {
public:
	explicit JsonParser(const std::string& text) : text_(text) {}

	bool parse(Json* out, std::string* error) {
		skip_ws();
		if (!value(out)) {
			return fail(error, "invalid JSON at offset " + std::to_string(pos_));
		}
		skip_ws();
		if (pos_ != text_.size()) {
			return fail(error, "trailing JSON data at offset " + std::to_string(pos_));
		}
		return true;
	}

private:
	const std::string& text_;
	size_t pos_ = 0;
	std::string error_;

	bool fail(std::string* error, const std::string& message) {
		error_ = message;
		if (error) *error = message;
		return false;
	}

	void skip_ws() {
		while (pos_ < text_.size()) {
			char c = text_[pos_];
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') pos_++;
			else break;
		}
	}

	bool literal(const char* word) {
		size_t len = std::string(word).size();
		if (text_.compare(pos_, len, word) != 0) return false;
		pos_ += len;
		return true;
	}

	bool value(Json* out) {
		skip_ws();
		if (pos_ >= text_.size()) return false;
		char c = text_[pos_];
		switch (c) {
		case '{': return parse_object(out);
		case '[': return parse_array(out);
		case '"': {
			std::string s;
			if (!parse_string(&s)) return false;
			*out = Json::string(s);
			return true;
		}
		case 't':
			if (!literal("true")) return false;
			*out = Json::boolean(true);
			return true;
		case 'f':
			if (!literal("false")) return false;
			*out = Json::boolean(false);
			return true;
		case 'n':
			if (!literal("null")) return false;
			*out = Json::null();
			return true;
		default:
			return parse_number(out);
		}
	}

	bool parse_string(std::string* out) {
		if (pos_ >= text_.size() || text_[pos_] != '"') return false;
		pos_++;
		std::string result;
		while (pos_ < text_.size()) {
			unsigned char c = static_cast<unsigned char>(text_[pos_++]);
			if (c == '"') {
				*out = result;
				return true;
			}
			if (c < 0x20) return false;
			if (c != '\\') {
				result.push_back(static_cast<char>(c));
				continue;
			}
			if (pos_ >= text_.size()) return false;
			char esc = text_[pos_++];
			switch (esc) {
			case '"': result.push_back('"'); break;
			case '\\': result.push_back('\\'); break;
			case '/': result.push_back('/'); break;
			case 'b': result.push_back('\b'); break;
			case 'f': result.push_back('\f'); break;
			case 'n': result.push_back('\n'); break;
			case 'r': result.push_back('\r'); break;
			case 't': result.push_back('\t'); break;
			case 'u': {
				if (pos_ + 4 > text_.size()) return false;
				unsigned code = 0;
				for (int i = 0; i < 4; i++) {
					char h = text_[pos_++];
					code <<= 4;
					if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
					else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
					else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
					else return false;
				}
				/* Enough for Apple's payloads: BMP code points, UTF-8 encoded. */
				if (code < 0x80) {
					result.push_back(static_cast<char>(code));
				} else if (code < 0x800) {
					result.push_back(static_cast<char>(0xC0 | (code >> 6)));
					result.push_back(static_cast<char>(0x80 | (code & 0x3F)));
				} else {
					result.push_back(static_cast<char>(0xE0 | (code >> 12)));
					result.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
					result.push_back(static_cast<char>(0x80 | (code & 0x3F)));
				}
				break;
			}
			default: return false;
			}
		}
		return false;
	}

	bool parse_number(Json* out) {
		size_t start = pos_;
		if (pos_ < text_.size() && text_[pos_] == '-') pos_++;
		if (pos_ >= text_.size()) return false;
		if (text_[pos_] == '0') {
			pos_++;
		} else {
			if (!std::isdigit(static_cast<unsigned char>(text_[pos_]))) return false;
			while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) pos_++;
		}
		if (pos_ < text_.size() && text_[pos_] == '.') {
			pos_++;
			if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) return false;
			while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) pos_++;
		}
		if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
			pos_++;
			if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) pos_++;
			if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) return false;
			while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) pos_++;
		}
		*out = Json::number(text_.substr(start, pos_ - start));
		return true;
	}

	bool parse_array(Json* out) {
		pos_++; /* [ */
		Json result = Json::array();
		skip_ws();
		if (pos_ < text_.size() && text_[pos_] == ']') {
			pos_++;
			*out = result;
			return true;
		}
		while (pos_ < text_.size()) {
			Json item;
			if (!value(&item)) return false;
			result.push_back(item);
			skip_ws();
			if (pos_ >= text_.size()) return false;
			if (text_[pos_] == ',') { pos_++; skip_ws(); continue; }
			if (text_[pos_] == ']') { pos_++; *out = result; return true; }
			return false;
		}
		return false;
	}

	bool parse_object(Json* out) {
		pos_++; /* { */
		Json result = Json::object();
		skip_ws();
		if (pos_ < text_.size() && text_[pos_] == '}') {
			pos_++;
			*out = result;
			return true;
		}
		while (pos_ < text_.size()) {
			std::string key;
			if (!parse_string(&key)) return false;
			skip_ws();
			if (pos_ >= text_.size() || text_[pos_] != ':') return false;
			pos_++;
			Json item;
			if (!value(&item)) return false;
			result[key] = item;
			skip_ws();
			if (pos_ >= text_.size()) return false;
			if (text_[pos_] == ',') { pos_++; skip_ws(); continue; }
			if (text_[pos_] == '}') { pos_++; *out = result; return true; }
			return false;
		}
		return false;
	}
};

static void dump_escaped(const std::string& value, std::string* out) {
	out->push_back('"');
	for (unsigned char c : value) {
		switch (c) {
		case '"': *out += "\\\""; break;
		case '\\': *out += "\\\\"; break;
		case '\b': *out += "\\b"; break;
		case '\f': *out += "\\f"; break;
		case '\n': *out += "\\n"; break;
		case '\r': *out += "\\r"; break;
		case '\t': *out += "\\t"; break;
		default:
			if (c < 0x20) {
				static const char* hex = "0123456789abcdef";
				*out += "\\u00";
				out->push_back(hex[c >> 4]);
				out->push_back(hex[c & 0x0F]);
			} else {
				out->push_back(static_cast<char>(c));
			}
		}
	}
	out->push_back('"');
}

Json::Json() = default;
Json Json::null() { return Json(); }
Json Json::boolean(bool value) { Json j; j.type_ = Type::Bool; j.bool_ = value; return j; }
Json Json::number(const std::string& value) { Json j; j.type_ = Type::Number; j.text_ = value; return j; }
Json Json::string(const std::string& value) { Json j; j.type_ = Type::String; j.text_ = value; return j; }
Json Json::array() { Json j; j.type_ = Type::Array; return j; }
Json Json::object() { Json j; j.type_ = Type::Object; return j; }

bool Json::as_bool(bool fallback) const {
	return type_ == Type::Bool ? bool_ : fallback;
}

int Json::as_int(int fallback) const {
	if (type_ != Type::Number) return fallback;
	char* end = nullptr;
	long long value = std::strtoll(text_.c_str(), &end, 10);
	if (end == text_.c_str() || errno == ERANGE) return fallback;
	return static_cast<int>(value);
}

std::string Json::as_string(const std::string& fallback) const {
	return type_ == Type::String ? text_ : fallback;
}

Json& Json::operator[](const std::string& key) {
	type_ = Type::Object;
	return object_[key];
}

Json Json::get(const std::string& key) const {
	const Json* value = find(key);
	return value ? *value : Json::null();
}

const Json* Json::find(const std::string& key) const {
	if (type_ != Type::Object) return nullptr;
	auto it = object_.find(key);
	return it == object_.end() ? nullptr : &it->second;
}

void Json::push_back(Json value) {
	type_ = Type::Array;
	array_.push_back(std::move(value));
}

size_t Json::size() const {
	return type_ == Type::Array ? array_.size() : (type_ == Type::Object ? object_.size() : 0);
}

Json Json::at(size_t index) const {
	return type_ == Type::Array && index < array_.size() ? array_[index] : Json::null();
}

std::string Json::dump() const {
	std::string out;
	switch (type_) {
	case Type::Null: out = "null"; break;
	case Type::Bool: out = bool_ ? "true" : "false"; break;
	case Type::Number: out = text_; break;
	case Type::String: dump_escaped(text_, &out); break;
	case Type::Array: {
		out = "[";
		for (size_t i = 0; i < array_.size(); i++) {
			if (i) out += ",";
			out += array_[i].dump();
		}
		out += "]";
		break;
	}
	case Type::Object: {
		out = "{";
		bool first = true;
		for (const auto& entry : object_) {
			if (!first) out += ",";
			first = false;
			dump_escaped(entry.first, &out);
			out += ":";
			out += entry.second.dump();
		}
		out += "}";
		break;
	}
	}
	return out;
}

bool Json::parse(const std::string& text, Json* out, std::string* error) {
	JsonParser parser(text);
	return parser.parse(out, error);
}

} /* namespace sid */
