#pragma once

// Minimal, dependency-free JSON value with a strict parser.
// Objects keep insertion order so serialised output is deterministic.
// Limits: nesting depth is capped (default 32); duplicate keys keep the last value;
// raw string bytes are not UTF-8 validated.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::mcp {

class Json {
public:
    enum class Type : std::uint8_t { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(bool v) noexcept : type_(Type::Bool), bool_(v) {}
    Json(int v) noexcept : type_(Type::Number), num_(static_cast<double>(v)) {}
    Json(double v) noexcept : type_(Type::Number), num_(v) {}
    Json(const char* v) : type_(Type::String), str_(v) {}
    Json(std::string v) : type_(Type::String), str_(std::move(v)) {}

    [[nodiscard]] static Json array() { Json j; j.type_ = Type::Array; return j; }
    [[nodiscard]] static Json object() { Json j; j.type_ = Type::Object; return j; }

    [[nodiscard]] Type type() const noexcept { return type_; }
    [[nodiscard]] bool is_null() const noexcept { return type_ == Type::Null; }
    [[nodiscard]] bool is_bool() const noexcept { return type_ == Type::Bool; }
    [[nodiscard]] bool is_number() const noexcept { return type_ == Type::Number; }
    [[nodiscard]] bool is_string() const noexcept { return type_ == Type::String; }
    [[nodiscard]] bool is_array() const noexcept { return type_ == Type::Array; }
    [[nodiscard]] bool is_object() const noexcept { return type_ == Type::Object; }

    [[nodiscard]] bool as_bool(bool fallback = false) const noexcept {
        return type_ == Type::Bool ? bool_ : fallback;
    }
    [[nodiscard]] double as_number(double fallback = 0.0) const noexcept {
        return type_ == Type::Number ? num_ : fallback;
    }
    [[nodiscard]] const std::string& as_string() const noexcept;

    // Object access. find() returns nullptr when absent or when this is not an object.
    [[nodiscard]] const Json* find(std::string_view key) const noexcept;
    Json& set(std::string key, Json value);  // turns a null value into an object
    // Array access.
    Json& push(Json value);                  // turns a null value into an array
    [[nodiscard]] const std::vector<Json>& items() const noexcept { return vals_; }
    [[nodiscard]] const std::vector<std::string>& keys() const noexcept { return keys_; }
    [[nodiscard]] std::size_t size() const noexcept { return vals_.size(); }

    [[nodiscard]] std::string dump() const;
    [[nodiscard]] static std::optional<Json> parse(std::string_view text,
                                                   std::string* error = nullptr,
                                                   std::size_t max_depth = 32);

private:
    void dump_into(std::string& out) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    std::vector<std::string> keys_;  // objects only; parallel to vals_
    std::vector<Json> vals_;         // array items or object values
};

} // namespace engine::mcp
