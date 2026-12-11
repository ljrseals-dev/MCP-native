#include "engine/mcp/json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace engine::mcp {

namespace {

const std::string kEmpty;

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80U) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800U) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp < 0x10000U) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

void escape_into(std::string& out, const std::string& s) {
    out.push_back('"');
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20U) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(ch);
                }
        }
    }
    out.push_back('"');
}

class Parser {
public:
    Parser(std::string_view text, std::size_t max_depth) : s_(text), max_depth_(max_depth) {}

    std::optional<Json> run(std::string* error) {
        skip_ws();
        std::optional<Json> v = value(0);
        if (v) {
            skip_ws();
            if (pos_ != s_.size()) { fail("trailing characters after value"); v.reset(); }
        }
        if (!v && error != nullptr) *error = err_ + " at offset " + std::to_string(pos_);
        return v;
    }

private:
    void fail(const char* msg) { if (err_.empty()) err_ = msg; }
    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' ||
                                    s_[pos_] == '\r')) {
            ++pos_;
        }
    }
    [[nodiscard]] bool eat(char c) {
        if (pos_ < s_.size() && s_[pos_] == c) { ++pos_; return true; }
        return false;
    }
    [[nodiscard]] bool literal(std::string_view word) {
        if (s_.substr(pos_, word.size()) == word) { pos_ += word.size(); return true; }
        return false;
    }

    std::optional<Json> value(std::size_t depth) {
        if (depth > max_depth_) { fail("nesting too deep"); return std::nullopt; }
        if (pos_ >= s_.size()) { fail("unexpected end of input"); return std::nullopt; }
        const char c = s_[pos_];
        if (c == '{') return object(depth);
        if (c == '[') return array(depth);
        if (c == '"') {
            std::optional<std::string> s = string();
            if (!s) return std::nullopt;
            return Json(std::move(*s));
        }
        if (c == 't') { if (literal("true")) return Json(true); }
        else if (c == 'f') { if (literal("false")) return Json(false); }
        else if (c == 'n') { if (literal("null")) return Json(); }
        else if (c == '-' || (c >= '0' && c <= '9')) return number();
        fail("invalid value");
        return std::nullopt;
    }

    std::optional<Json> number() {
        const std::size_t start = pos_;
        (void)eat('-');
        if (pos_ >= s_.size()) { fail("invalid number"); return std::nullopt; }
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else { fail("invalid number"); return std::nullopt; }
        if (eat('.')) {
            const std::size_t d = pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
            if (pos_ == d) { fail("invalid number"); return std::nullopt; }
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            const std::size_t d = pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
            if (pos_ == d) { fail("invalid number"); return std::nullopt; }
        }
        const std::string text(s_.substr(start, pos_ - start));
        const double v = std::strtod(text.c_str(), nullptr);
        if (!std::isfinite(v)) { fail("number out of range"); return std::nullopt; }
        return Json(v);
    }

    std::optional<std::uint32_t> hex4() {
        if (pos_ + 4 > s_.size()) { fail("bad \\u escape"); return std::nullopt; }
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_++];
            v <<= 4U;
            if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
            else { fail("bad \\u escape"); return std::nullopt; }
        }
        return v;
    }

    std::optional<std::string> string() {
        ++pos_;  // opening quote
        std::string out;
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20U) { fail("control character in string"); return std::nullopt; }
            if (c != '\\') { out.push_back(c); continue; }
            if (pos_ >= s_.size()) break;
            const char e = s_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::optional<std::uint32_t> hi = hex4();
                    if (!hi) return std::nullopt;
                    std::uint32_t cp = *hi;
                    if (cp >= 0xD800U && cp <= 0xDBFFU) {
                        if (!(pos_ + 1 < s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u')) {
                            fail("unpaired surrogate"); return std::nullopt;
                        }
                        pos_ += 2;
                        std::optional<std::uint32_t> lo = hex4();
                        if (!lo) return std::nullopt;
                        if (*lo < 0xDC00U || *lo > 0xDFFFU) { fail("unpaired surrogate"); return std::nullopt; }
                        cp = 0x10000U + ((cp - 0xD800U) << 10U) + (*lo - 0xDC00U);
                    } else if (cp >= 0xDC00U && cp <= 0xDFFFU) {
                        fail("unpaired surrogate"); return std::nullopt;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("bad escape"); return std::nullopt;
            }
        }
        fail("unterminated string");
        return std::nullopt;
    }

    std::optional<Json> array(std::size_t depth) {
        ++pos_;
        Json arr = Json::array();
        skip_ws();
        if (eat(']')) return arr;
        for (;;) {
            skip_ws();
            std::optional<Json> v = value(depth + 1);
            if (!v) return std::nullopt;
            arr.push(std::move(*v));
            skip_ws();
            if (eat(',')) continue;
            if (eat(']')) return arr;
            fail("expected ',' or ']'");
            return std::nullopt;
        }
    }

    std::optional<Json> object(std::size_t depth) {
        ++pos_;
        Json obj = Json::object();
        skip_ws();
        if (eat('}')) return obj;
        for (;;) {
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != '"') { fail("expected string key"); return std::nullopt; }
            std::optional<std::string> key = string();
            if (!key) return std::nullopt;
            skip_ws();
            if (!eat(':')) { fail("expected ':'"); return std::nullopt; }
            skip_ws();
            std::optional<Json> v = value(depth + 1);
            if (!v) return std::nullopt;
            obj.set(std::move(*key), std::move(*v));
            skip_ws();
            if (eat(',')) continue;
            if (eat('}')) return obj;
            fail("expected ',' or '}'");
            return std::nullopt;
        }
    }

    std::string_view s_;
    std::size_t max_depth_;
    std::size_t pos_ = 0;
    std::string err_;
};

} // namespace

const std::string& Json::as_string() const noexcept { return type_ == Type::String ? str_ : kEmpty; }

const Json* Json::find(std::string_view key) const noexcept {
    if (type_ != Type::Object) return nullptr;
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] == key) return &vals_[i];
    }
    return nullptr;
}

Json& Json::set(std::string key, Json value) {
    if (type_ == Type::Null) type_ = Type::Object;
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] == key) { vals_[i] = std::move(value); return vals_[i]; }
    }
    keys_.push_back(std::move(key));
    vals_.push_back(std::move(value));
    return vals_.back();
}

Json& Json::push(Json value) {
    if (type_ == Type::Null) type_ = Type::Array;
    vals_.push_back(std::move(value));
    return vals_.back();
}

void Json::dump_into(std::string& out) const {
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(num_)) { out += "null"; break; }
            char buf[40];
            if (num_ == std::floor(num_) && std::abs(num_) < 1e15) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(num_));
            } else {
                std::snprintf(buf, sizeof(buf), "%.9g", num_);
            }
            out += buf;
            break;
        }
        case Type::String: escape_into(out, str_); break;
        case Type::Array: {
            out.push_back('[');
            for (std::size_t i = 0; i < vals_.size(); ++i) {
                if (i != 0) out.push_back(',');
                vals_[i].dump_into(out);
            }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            for (std::size_t i = 0; i < vals_.size(); ++i) {
                if (i != 0) out.push_back(',');
                escape_into(out, keys_[i]);
                out.push_back(':');
                vals_[i].dump_into(out);
            }
            out.push_back('}');
            break;
        }
    }
}

std::string Json::dump() const {
    std::string out;
    dump_into(out);
    return out;
}

std::optional<Json> Json::parse(std::string_view text, std::string* error, std::size_t max_depth) {
    return Parser(text, max_depth).run(error);
}

} // namespace engine::mcp
