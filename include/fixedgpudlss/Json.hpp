#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Json — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

class Json {
public:
    enum class Type {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;

    Json();
    Json(std::nullptr_t);
    Json(bool value);
    Json(int value);
    Json(int64_t value);
    Json(uint64_t value);
    Json(double value);
    Json(const char* value);
    Json(std::string value);

    static Json array();
    static Json object();
    static Json parse(std::string_view text, std::string* error = nullptr);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const;
    double asDouble(double fallback = 0.0) const;
    int64_t asInt(int64_t fallback = 0) const;
    uint64_t asUInt(uint64_t fallback = 0) const;
    const std::string& asString() const;
    std::string asStringOr(const std::string& fallback = "") const;

    Array& arrayItems();
    const Array& arrayItems() const;
    Object& objectItems();
    const Object& objectItems() const;

    bool contains(const std::string& key) const;
    const Json& at(const std::string& key) const;
    Json& operator[](const std::string& key);
    const Json& operator[](const std::string& key) const;

    void push(Json value);
    size_t size() const;
    bool empty() const;
    void erase(const std::string& key);

    std::string dump(int indent = 2) const;

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

} // namespace fgd
