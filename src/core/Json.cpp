#include "fixedgpudlss/Json.hpp"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "fixedgpudlss/StringUtil.hpp"

// Unit: Json. See include/fixedgpudlss/Json.hpp for the contract.
namespace fgd {

namespace {

const Json& nullJson() {
    static const Json kNull;
    return kNull;
}

void appendIndent(std::ostringstream& out, int indent, int depth) {
    if (indent < 0) return;
    out << '\n';
    out << std::string(static_cast<size_t>(indent * depth), ' ');
}

void dumpValue(const Json& v, std::ostringstream& out, int indent, int depth) {
    switch (v.type()) {
        case Json::Type::Null:
            out << "null";
            break;
        case Json::Type::Bool:
            out << (v.asBool() ? "true" : "false");
            break;
        case Json::Type::Number: {
            const double d = v.asDouble();
            if (!std::isfinite(d)) {
                out << "null";
            } else if (d == std::floor(d) && std::fabs(d) < 1e15) {
                out << static_cast<int64_t>(d);
            } else {
                std::ostringstream num;
                num << std::setprecision(15) << d;
                out << num.str();
            }
            break;
        }
        case Json::Type::String: {
            out << '"';
            for (unsigned char c : v.asStringOr()) {
                switch (c) {
                    case '"': out << "\\\""; break;
                    case '\\': out << "\\\\"; break;
                    case '\b': out << "\\b"; break;
                    case '\f': out << "\\f"; break;
                    case '\n': out << "\\n"; break;
                    case '\r': out << "\\r"; break;
                    case '\t': out << "\\t"; break;
                    default:
                        if (c < 0x20) {
                            std::ostringstream hex;
                            hex << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                            out << hex.str();
                        } else {
                            out << static_cast<char>(c);
                        }
                        break;
                }
            }
            out << '"';
            break;
        }
        case Json::Type::Array: {
            const auto& items = v.arrayItems();
            if (items.empty()) {
                out << "[]";
                break;
            }
            out << '[';
            for (size_t i = 0; i < items.size(); ++i) {
                if (i) out << ',';
                appendIndent(out, indent, depth + 1);
                dumpValue(items[i], out, indent, depth + 1);
            }
            appendIndent(out, indent, depth);
            out << ']';
            break;
        }
        case Json::Type::Object: {
            const auto& items = v.objectItems();
            if (items.empty()) {
                out << "{}";
                break;
            }
            out << '{';
            size_t i = 0;
            for (const auto& [key, value] : items) {
                if (i++) out << ',';
                appendIndent(out, indent, depth + 1);
                dumpValue(Json(key), out, -1, 0);
                out << (indent >= 0 ? ": " : ":");
                dumpValue(value, out, indent, depth + 1);
            }
            appendIndent(out, indent, depth);
            out << '}';
            break;
        }
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Json parseDocument(std::string* error) {
        skipWhitespace();
        Json value = parseValue(0);
        if (failed_) {
            if (error) *error = error_;
            return Json();
        }
        skipWhitespace();
        if (pos_ != text_.size()) {
            fail("unexpected trailing characters");
            if (error) *error = error_;
            return Json();
        }
        return value;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
    bool failed_ = false;
    std::string error_;

    void fail(const std::string& message) {
        if (!failed_) {
            failed_ = true;
            error_ = message + " at byte " + std::to_string(pos_);
        }
    }

    void skipWhitespace() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7f) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7ff) {
            out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else if (cp <= 0xffff) {
            out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        } else if (cp <= 0x10ffff) {
            out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
    }

    bool parseHex4(uint32_t& out) {
        if (pos_ + 4 > text_.size()) return false;
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = value;
        return true;
    }

    std::string parseString() {
        std::string out;
        if (!consume('"')) {
            fail("expected string");
            return out;
        }
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return out;
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    fail("unterminated escape");
                    return out;
                }
                const char esc = text_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) {
                            fail("bad unicode escape");
                            return out;
                        }
                        if (cp >= 0xd800 && cp <= 0xdbff) {
                            if (pos_ + 2 <= text_.size() && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t lo = 0;
                                if (!parseHex4(lo) || lo < 0xdc00 || lo > 0xdfff) {
                                    fail("bad surrogate pair");
                                    return out;
                                }
                                cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default:
                        fail("unknown escape");
                        return out;
                }
            } else if (c < 0x20) {
                fail("control character in string");
                return out;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        fail("unterminated string");
        return out;
    }

    Json parseNumber() {
        const size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        if (peek() == '.') {
            ++pos_;
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        const std::string token(text_.substr(start, pos_ - start));
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || *end != '\0' || !std::isfinite(value)) {
            fail("invalid number");
            return Json();
        }
        return Json(value);
    }

    Json parseValue(int depth) {
        if (depth > 256) {
            fail("nesting too deep");
            return Json();
        }
        skipWhitespace();
        if (pos_ >= text_.size()) {
            fail("unexpected end of input");
            return Json();
        }
        const char c = peek();
        if (c == '"') return Json(parseString());
        if (c == '{') {
            ++pos_;
            Json obj = Json::object();
            skipWhitespace();
            if (consume('}')) return obj;
            while (!failed_) {
                skipWhitespace();
                if (peek() != '"') {
                    fail("expected object key");
                    return obj;
                }
                const std::string key = parseString();
                skipWhitespace();
                if (!consume(':')) {
                    fail("expected ':'");
                    return obj;
                }
                Json value = parseValue(depth + 1);
                if (failed_) return obj;
                obj[key] = std::move(value);
                skipWhitespace();
                if (consume(',')) continue;
                if (consume('}')) return obj;
                fail("expected ',' or '}'");
                return obj;
            }
            return obj;
        }
        if (c == '[') {
            ++pos_;
            Json arr = Json::array();
            skipWhitespace();
            if (consume(']')) return arr;
            while (!failed_) {
                Json value = parseValue(depth + 1);
                if (failed_) return arr;
                arr.push(std::move(value));
                skipWhitespace();
                if (consume(',')) continue;
                if (consume(']')) return arr;
                fail("expected ',' or ']'");
                return arr;
            }
            return arr;
        }
        if (text_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return Json(true);
        }
        if (text_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return Json(false);
        }
        if (text_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return Json(nullptr);
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber();
        fail("unexpected character");
        return Json();
    }
};

} // namespace

Json::Json() : type_(Type::Null) {}
Json::Json(std::nullptr_t) : type_(Type::Null) {}
Json::Json(bool value) : type_(Type::Bool), bool_(value) {}
Json::Json(int value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Json::Json(int64_t value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Json::Json(uint64_t value) : type_(Type::Number), number_(static_cast<double>(value)) {}
Json::Json(double value) : type_(Type::Number), number_(value) {}
Json::Json(const char* value) : type_(Type::String), string_(value ? value : "") {}
Json::Json(std::string value) : type_(Type::String), string_(std::move(value)) {}

Json Json::array() {
    Json j;
    j.type_ = Type::Array;
    return j;
}

Json Json::object() {
    Json j;
    j.type_ = Type::Object;
    return j;
}

Json Json::parse(std::string_view text, std::string* error) {
    Parser parser(text);
    return parser.parseDocument(error);
}

bool Json::asBool(bool fallback) const {
    return type_ == Type::Bool ? bool_ : fallback;
}

double Json::asDouble(double fallback) const {
    return type_ == Type::Number ? number_ : fallback;
}

int64_t Json::asInt(int64_t fallback) const {
    return type_ == Type::Number ? static_cast<int64_t>(number_) : fallback;
}

uint64_t Json::asUInt(uint64_t fallback) const {
    if (type_ != Type::Number || number_ < 0) return fallback;
    return static_cast<uint64_t>(number_);
}

const std::string& Json::asString() const {
    static const std::string kEmpty;
    return type_ == Type::String ? string_ : kEmpty;
}

std::string Json::asStringOr(const std::string& fallback) const {
    return type_ == Type::String ? string_ : fallback;
}

Json::Array& Json::arrayItems() {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        array_.clear();
    }
    return array_;
}

const Json::Array& Json::arrayItems() const {
    static const Array kEmpty;
    return type_ == Type::Array ? array_ : kEmpty;
}

Json::Object& Json::objectItems() {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        object_.clear();
    }
    return object_;
}

const Json::Object& Json::objectItems() const {
    static const Object kEmpty;
    return type_ == Type::Object ? object_ : kEmpty;
}

bool Json::contains(const std::string& key) const {
    return type_ == Type::Object && object_.find(key) != object_.end();
}

const Json& Json::at(const std::string& key) const {
    if (type_ != Type::Object) return nullJson();
    const auto it = object_.find(key);
    return it == object_.end() ? nullJson() : it->second;
}

Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        object_.clear();
    }
    return object_[key];
}

const Json& Json::operator[](const std::string& key) const {
    return at(key);
}

void Json::push(Json value) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        array_.clear();
    }
    array_.push_back(std::move(value));
}

size_t Json::size() const {
    if (type_ == Type::Array) return array_.size();
    if (type_ == Type::Object) return object_.size();
    if (type_ == Type::String) return string_.size();
    return 0;
}

bool Json::empty() const {
    return size() == 0;
}

void Json::erase(const std::string& key) {
    if (type_ == Type::Object) object_.erase(key);
}

std::string Json::dump(int indent) const {
    std::ostringstream out;
    dumpValue(*this, out, indent, 0);
    return out.str();
}

} // namespace fgd
