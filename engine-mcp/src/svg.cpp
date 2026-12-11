/*
 * Copyright (c) 2026 Lewis James Seals Jr.
 *
 * MCP-native SVG Processing
 *
 * Original project implementation and integration.
 * All rights reserved, subject to the repository's
 * applicable license terms.
 */
#include "engine/mcp/svg.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <string>
#include <utility>

namespace engine::mcp::svg {
namespace {

bool name_char(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_' || c == '-' || c == ':' || c == '.';
}
bool allowed_element(std::string_view n) noexcept {
    static constexpr std::string_view names[] = {
        "svg", "g", "path", "rect", "circle", "ellipse", "line", "polyline",
        "polygon", "defs", "linearGradient", "radialGradient", "stop", "title", "desc"
    };
    return std::find(std::begin(names), std::end(names), n) != std::end(names);
}
bool allowed_attribute(std::string_view n) noexcept {
    static constexpr std::string_view names[] = {
        "xmlns", "id", "class", "viewBox", "width", "height", "version",
        "preserveAspectRatio", "x", "y", "x1", "y1", "x2", "y2", "cx", "cy",
        "r", "rx", "ry", "d", "points", "fill", "fill-opacity", "stroke",
        "stroke-width", "stroke-opacity", "stroke-linecap", "stroke-linejoin",
        "opacity", "transform", "offset", "stop-color", "stop-opacity",
        "gradientUnits", "gradientTransform", "href"
    };
    return std::find(std::begin(names), std::end(names), n) != std::end(names);
}
bool safe_value(std::string_view key, std::string_view value) noexcept {
    if (value.find("javascript:") != std::string_view::npos ||
        value.find("data:") != std::string_view::npos ||
        value.find("http:") != std::string_view::npos ||
        value.find("https:") != std::string_view::npos ||
        (value.find("url(") != std::string_view::npos && value.find("url(#") == std::string_view::npos)) return false;
    if (key == "href" && (value.empty() || value.front() != '#')) return false;
    if (value.find("url(") != std::string_view::npos && key != "fill" && key != "stroke") return false;
    if (key == "fill" || key == "stroke") {
        const auto p = value.find("url(");
        if (p != std::string_view::npos &&
            (p + 5 >= value.size() || value[p + 4] != '#' || value.back() != ')')) return false;
    }
    for (char c : value) {
        if (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' && c != '\r') return false;
        if (c == '<' || c == '>' || c == '&' || c == '\\') return false;
    }
    return true;
}
void set_error(std::string* out, const char* message) {
    if (out != nullptr) *out = message;
}

// Walks XML start/end tags and quoted attributes. DTDs, entities, comments, processing
// instructions, declarations, style, event attributes and unknown SVG elements fail closed.
Report inspect(std::string_view s) {
    Report r;
    r.bytes = s.size();
    if (s.empty() || s.size() > kMaxSvgBytes) { r.error = "SVG is empty or exceeds byte limit"; return r; }
    if (s.find("<!DOCTYPE") != std::string_view::npos ||
        s.find("<!ENTITY") != std::string_view::npos ||
        s.find("<![CDATA[") != std::string_view::npos ||
        s.find("<!--") != std::string_view::npos ||
        s.find("<?") != std::string_view::npos) { r.error = "XML declarations, entities, CDATA and comments are not allowed"; return r; }

    std::vector<std::string> stack;
    std::size_t pos = 0;
    bool root_seen = false;
    bool root_closed = false;
    while (pos < s.size()) {
        const std::size_t open = s.find('<', pos);
        if (open == std::string_view::npos) {
            if (!stack.empty()) {
                const auto text = s.substr(pos);
                if (text.find('&') != std::string_view::npos) { r.error = "XML entities are not allowed"; return r; }
            } else if (s.substr(pos).find_first_not_of(" \t\r\n") != std::string_view::npos) {
                r.error = "Text outside root element"; return r;
            }
            break;
        }
        if (open > pos && s.substr(pos, open - pos).find('&') != std::string_view::npos) {
            r.error = "XML entities are not allowed"; return r;
        }
        pos = open + 1;
        if (pos < s.size() && s[pos] == '/') {
            ++pos;
            const std::size_t begin = pos;
            while (pos < s.size() && name_char(s[pos])) ++pos;
            if (begin == pos) { r.error = "Malformed closing tag"; return r; }
            const std::string name(s.substr(begin, pos - begin));
            while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
            if (pos >= s.size() || s[pos++] != '>' || stack.empty() || stack.back() != name) {
                r.error = "Mismatched closing tag"; return r;
            }
            stack.pop_back();
            if (stack.empty()) root_closed = true;
            continue;
        }
        if (pos < s.size() && (s[pos] == '!' || s[pos] == '?')) {
            r.error = "XML declarations are not allowed"; return r;
        }
        const std::size_t name_begin = pos;
        while (pos < s.size() && name_char(s[pos])) ++pos;
        if (name_begin == pos) { r.error = "Malformed element name"; return r; }
        const std::string name(s.substr(name_begin, pos - name_begin));
        if (!allowed_element(name)) { r.error = "Unsupported SVG element"; return r; }
        if (!root_seen) {
            if (name != "svg") { r.error = "Root element must be svg"; return r; }
            root_seen = true;
        } else if (root_closed) { r.error = "Multiple root elements"; return r; }
        if (++r.nodes > kMaxXmlNodes || stack.size() >= kMaxXmlDepth) {
            r.error = "SVG structure exceeds safety limits"; return r;
        }

        bool self_close = false;
        bool has_xmlns = false;
        std::vector<std::string> seen_attributes;
        while (pos < s.size()) {
            while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
            if (pos >= s.size()) { r.error = "Unterminated start tag"; return r; }
            if (s[pos] == '>') { ++pos; break; }
            if (s[pos] == '/' && pos + 1 < s.size() && s[pos + 1] == '>') {
                pos += 2; self_close = true; break;
            }
            const std::size_t key_begin = pos;
            while (pos < s.size() && name_char(s[pos])) ++pos;
            if (key_begin == pos) { r.error = "Malformed attribute name"; return r; }
            const std::string_view key = s.substr(key_begin, pos - key_begin);
            if (std::find(seen_attributes.begin(), seen_attributes.end(), key) != seen_attributes.end()) { r.error = "Duplicate attribute"; return r; }
            seen_attributes.emplace_back(key);
            if (!allowed_attribute(key) || key == "style" ||
                (key.size() > 2 && key.substr(0, 2) == "on")) {
                r.error = "Unsupported or active SVG attribute"; return r;
            }
            while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
            if (pos >= s.size() || s[pos++] != '=') { r.error = "Attribute missing value"; return r; }
            while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
            if (pos >= s.size() || (s[pos] != '"' && s[pos] != '\'')) { r.error = "Attribute value must be quoted"; return r; }
            const char quote = s[pos++];
            const std::size_t value_begin = pos;
            while (pos < s.size() && s[pos] != quote) ++pos;
            if (pos >= s.size()) { r.error = "Unterminated attribute value"; return r; }
            const std::string_view value = s.substr(value_begin, pos - value_begin);
            ++pos;
            if (!safe_value(key, value)) { r.error = "Unsafe attribute value"; return r; }
            if (key == "xmlns") {
                has_xmlns = value == "http://www.w3.org/2000/svg";
                if (!has_xmlns) { r.error = "Invalid SVG namespace"; return r; }
            }
            if (name == "svg" && key == "width") {
                try { r.width = static_cast<unsigned>(std::stoul(std::string(value))); } catch (...) { r.error = "Invalid root width"; return r; }
            }
            if (name == "svg" && key == "height") {
                try { r.height = static_cast<unsigned>(std::stoul(std::string(value))); } catch (...) { r.error = "Invalid root height"; return r; }
            }
        }
        if (name == "svg" && !has_xmlns) { r.error = "SVG namespace is required"; return r; }
        if (!self_close) stack.push_back(name);
        else if (stack.empty()) root_closed = true;
    }
    if (!root_seen || !root_closed || !stack.empty()) { r.error = "Incomplete SVG document"; return r; }
    r.valid = true;
    return r;
}

} // namespace

Report validate(std::string_view source) noexcept {
    try { return inspect(source); }
    catch (...) { Report r; r.bytes = source.size(); r.error = "SVG validation failed safely"; return r; }
}

bool sanitize(std::string_view source, std::string& clean, std::string* error) {
    const Report r = validate(source);
    if (!r.valid) { set_error(error, r.error.c_str()); return false; }
    clean.assign(source.data(), source.size());
    return true;
}

bool edit(std::string_view source, const std::vector<Edit>& edits,
          std::string& result, std::string* error) {
    std::string current;
    if (!sanitize(source, current, error)) return false;
    if (edits.empty() || edits.size() > 32) { set_error(error, "Edit count must be between 1 and 32"); return false; }

    for (const Edit& op : edits) {
        if (op.selector.empty() || op.attribute.empty() || !allowed_attribute(op.attribute) ||
            op.attribute == "xmlns" || op.attribute == "style" ||
            (op.attribute.size() > 2 && op.attribute.substr(0, 2) == "on") ||
            !safe_value(op.attribute, op.value)) {
            set_error(error, "Invalid selector, attribute, or value"); return false;
        }
        if (op.selector.front() != '#' && !allowed_element(op.selector)) {
            set_error(error, "Selector must be an element name or #id"); return false;
        }
        // Locate a matching start tag. ID selectors require an exact id attribute.
        std::size_t scan = 0, match_begin = std::string::npos, match_end = std::string::npos;
        while ((scan = current.find('<', scan)) != std::string::npos) {
            if (scan + 1 >= current.size() || current[scan + 1] == '/' || current[scan + 1] == '!' || current[scan + 1] == '?') { ++scan; continue; }
            std::size_t name_end = scan + 1;
            while (name_end < current.size() && name_char(current[name_end])) ++name_end;
            const std::string_view tag(current.data() + scan + 1, name_end - scan - 1);
            const std::size_t tag_end = current.find('>', name_end);
            if (tag_end == std::string::npos) break;
            bool selected = op.selector.front() == '#' ? false : tag == op.selector;
            if (op.selector.front() == '#') {
                const std::string needle = "id=\"" + op.selector.substr(1) + "\"";
                const std::string needle2 = "id='" + op.selector.substr(1) + "'";
                const std::string_view chunk(current.data() + name_end, tag_end - name_end);
                selected = chunk.find(needle) != std::string_view::npos || chunk.find(needle2) != std::string_view::npos;
            }
            if (selected) { match_begin = name_end; match_end = tag_end; break; }
            scan = tag_end + 1;
        }
        if (match_begin == std::string::npos) { set_error(error, "Selector did not match an element"); return false; }

        const std::string attr_prefix = op.attribute + "=";
        const std::string replacement = op.attribute + "=\"" + op.value + "\"";
        std::size_t attr = current.find(attr_prefix, match_begin);
        if (attr != std::string::npos && attr < match_end) {
            std::size_t value_start = current.find_first_of("\"'", attr + attr_prefix.size());
            if (value_start == std::string::npos || value_start >= match_end) { set_error(error, "Malformed existing attribute"); return false; }
            const char q = current[value_start];
            const std::size_t value_end = current.find(q, value_start + 1);
            if (value_end == std::string::npos || value_end > match_end) { set_error(error, "Malformed existing attribute"); return false; }
            current.replace(attr, value_end - attr + 1, replacement);
        } else {
            current.insert(match_end, " " + replacement);
        }
        const Report check = validate(current);
        if (!check.valid) { set_error(error, check.error.c_str()); return false; }
    }
    result = std::move(current);
    return true;
}

} // namespace engine::mcp::svg
