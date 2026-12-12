/* svgpp2 single-header amalgamation */
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// ---- dom/fwd.hpp ----

namespace svgpp2::dom {
    class Element;
    class Document;
    class Attribute;
    struct PathCommand;
    using ElementPtr = std::shared_ptr<Element>;
}

// ---- dom/attribute.hpp ----

namespace svgpp2::dom {

class Attribute {
public:
    Attribute() = default;
    Attribute(std::string name, std::string value)
        : name_(std::move(name)), value_(std::move(value)) {}

    const std::string& name()  const noexcept { return name_;  }
    const std::string& value() const noexcept { return value_; }

    Attribute& value(std::string v) { value_ = std::move(v); return *this; }

private:
    std::string name_;
    std::string value_;
};

} // namespace svgpp2::dom

// ---- dom/path.hpp ----

namespace svgpp2::dom {

struct PathCommand {
    enum Kind {
        Move, Line, HLine, VLine,
        Cubic, SCubic, Quad, SQuad,
        Arc, Close
    };
    Kind kind = Move;
    bool relative = false;
    std::vector<double> params;

    static const char* kind_name(Kind k) noexcept;
};

inline const char* PathCommand::kind_name(Kind k) noexcept {
    switch (k) {
        case Move:   return "M";  case Line:  return "L";
        case HLine:  return "H";  case VLine: return "V";
        case Cubic:  return "C";  case SCubic:return "S";
        case Quad:   return "Q";  case SQuad: return "T";
        case Arc:    return "A";  case Close: return "Z";
    }
    return "?";
}

} // namespace svgpp2::dom

// ---- dom/element.hpp ----

namespace svgpp2::dom {

class Element : public std::enable_shared_from_this<Element> {
public:
    explicit Element(std::string tag) : tag_(std::move(tag)) {}

    const std::string& tag() const noexcept { return tag_; }

    // ---- Attributes ----
    Element& set(std::string name, std::string value);
    std::optional<std::string_view> get(std::string_view name) const;
    bool has(std::string_view name) const noexcept;
    bool remove_attr(std::string_view name) noexcept;
    const std::vector<Attribute>& attributes() const noexcept { return attrs_; }

    // ---- Children ----
    Element& append(ElementPtr child);
    Element& insert(std::size_t index, ElementPtr child);
    bool remove(const ElementPtr& child) noexcept;
    const std::vector<ElementPtr>& children() const noexcept { return children_; }
    std::size_t child_count() const noexcept { return children_.size(); }
    ElementPtr child(std::size_t index) const;
    ElementPtr parent() const noexcept { return parent_.lock(); }

    // ---- Text ----
    Element& set_text(std::string t) { text_ = std::move(t); return *this; }
    const std::string& text() const noexcept { return text_; }

    // ---- Search ----
    ElementPtr find_first(std::string_view tag) const;
    std::vector<ElementPtr> find_all(std::string_view tag) const;

    // ---- Traversal ----
    void accept(const std::function<void(Element&)>& visitor);

private:
    std::string tag_;
    std::vector<Attribute> attrs_;
    std::vector<ElementPtr> children_;
    std::weak_ptr<Element> parent_;
    std::string text_;
};

} // namespace svgpp2::dom

// ---- dom/element_inl.hpp ----

namespace svgpp2::dom {

inline Element& Element::set(std::string name, std::string value) {
    for (auto& a : attrs_)
        if (a.name() == name) { a.value(std::move(value)); return *this; }
    attrs_.emplace_back(std::move(name), std::move(value));
    return *this;
}

inline std::optional<std::string_view> Element::get(std::string_view name) const {
    for (const auto& a : attrs_) if (a.name() == name) return a.value();
    return std::nullopt;
}

inline bool Element::has(std::string_view name) const noexcept {
    for (const auto& a : attrs_) if (a.name() == name) return true;
    return false;
}

inline bool Element::remove_attr(std::string_view name) noexcept {
    auto it = std::find_if(attrs_.begin(), attrs_.end(),
        [&](const Attribute& a) { return a.name() == name; });
    if (it == attrs_.end()) return false;
    attrs_.erase(it);
    return true;
}

inline Element& Element::append(ElementPtr child) {
    if (!child) return *this;
    child->parent_ = shared_from_this();
    children_.push_back(std::move(child));
    return *this;
}

inline Element& Element::insert(std::size_t index, ElementPtr child) {
    if (!child) return *this;
    if (index > children_.size()) index = children_.size();
    child->parent_ = shared_from_this();
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), std::move(child));
    return *this;
}

inline bool Element::remove(const ElementPtr& child) noexcept {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) return false;
    children_.erase(it);
    return true;
}

inline ElementPtr Element::child(std::size_t index) const {
    return index < children_.size() ? children_[index] : nullptr;
}

inline ElementPtr Element::find_first(std::string_view tag) const {
    for (const auto& c : children_) if (c->tag() == tag) return c;
    for (const auto& c : children_)
        if (auto r = c->find_first(tag)) return r;
    return nullptr;
}

inline std::vector<ElementPtr> Element::find_all(std::string_view tag) const {
    std::vector<ElementPtr> out;
    for (const auto& c : children_) {
        if (c->tag() == tag) out.push_back(c);
        auto sub = c->find_all(tag);
        out.insert(out.end(), sub.begin(), sub.end());
    }
    return out;
}

inline void Element::accept(const std::function<void(Element&)>& v) {
    v(*this);
    for (const auto& c : children_) c->accept(v);
}

} // namespace svgpp2::dom

// ---- dom/document.hpp ----

namespace svgpp2::dom {

class Document {
public:
    Document() : root_(make("svg")) {}
    explicit Document(ElementPtr root) : root_(std::move(root)) {}

    static ElementPtr make(std::string tag) {
        return std::make_shared<Element>(std::move(tag));
    }

    ElementPtr root() const noexcept { return root_; }
    void set_root(ElementPtr r) { root_ = std::move(r); }

    // Defined in <svgpp2/svgpp2.hpp>
    std::string to_string(bool pretty = false) const;
    static Document load(std::string_view text);

    // CSS query API (Track A) — defined in <svgpp2/svgpp2.hpp>
    ElementPtr query_selector(std::string_view selector) const;
    std::vector<ElementPtr> query_selector_all(std::string_view selector) const;

private:
    ElementPtr root_;
};

} // namespace svgpp2::dom

// ---- dom/serialize.hpp ----

namespace svgpp2::dom {

inline std::string escape_xml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '<': out += "&lt;";  break;
            case '>': out += "&gt;";  break;
            case '&': out += "&amp;"; break;
            case '"': out += "&quot;";break;
            default:  out.push_back(c);
        }
    }
    return out;
}

inline std::string serialize(const Element& el, int indent = -1) {
    const bool pretty = indent >= 0;
    const std::string pad = pretty ? std::string(static_cast<std::size_t>(indent), ' ') : std::string{};

    std::string out;
    out.reserve(128);
    out += pad;
    out += '<';
    out += el.tag();
    for (const auto& a : el.attributes()) {
        out += ' ';
        out += a.name();
        out += "=\"";
        out += escape_xml(a.value());
        out += '"';
    }

    const bool has_children = el.child_count() > 0;
    const bool has_text     = !el.text().empty();

    if (!has_children && !has_text) {
        out += "/>";
        if (pretty) out += '\n';
        return out;
    }

    out += '>';
    if (has_text) out += escape_xml(el.text());

    if (has_children) {
        if (pretty) out += '\n';
        for (const auto& c : el.children())
            out += serialize(*c, pretty ? indent + 2 : -1);
        if (pretty) out += pad;
    }

    out += "</";
    out += el.tag();
    out += '>';
    if (pretty) out += '\n';
    return out;
}

} // namespace svgpp2::dom

// ---- parser/xml.hpp ----

namespace svgpp2::parser {

struct XmlParseResult {
    svgpp2::dom::ElementPtr root;
    std::string error;
    bool ok() const noexcept { return error.empty() && root; }
};

namespace detail {

struct Cursor {
    std::string_view s;
    std::size_t i = 0;
    bool eof() const noexcept { return i >= s.size(); }
    char peek() const noexcept { return eof() ? '\0' : s[i]; }
    char advance() { return eof() ? '\0' : s[i++]; }
    bool starts_with(std::string_view p) const noexcept {
        return s.substr(i, p.size()) == p;
    }
    void skip_ws() {
        while (!eof() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    void skip_until(std::string_view end) {
        auto p = s.find(end, i);
        i = (p == std::string_view::npos) ? s.size() : p + end.size();
    }
};

inline std::string read_name(Cursor& c) {
    std::string out;
    while (!c.eof()) {
        char ch = c.peek();
        if (std::isalnum(static_cast<unsigned char>(ch)) ||
            ch == '-' || ch == '_' || ch == ':' || ch == '.')
            out.push_back(c.advance());
        else break;
    }
    return out;
}

inline std::string read_quoted(Cursor& c) {
    char q = c.advance();
    std::string out;
    while (!c.eof() && c.peek() != q) out.push_back(c.advance());
    if (!c.eof()) c.advance();
    return out;
}

inline std::string unescape_xml(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ) {
        if (s[i] == '&') {
            auto end = s.find(';', i);
            if (end != std::string_view::npos) {
                auto ent = s.substr(i + 1, end - i - 1);
                if      (ent == "amp")  out.push_back('&');
                else if (ent == "lt")   out.push_back('<');
                else if (ent == "gt")   out.push_back('>');
                else if (ent == "quot") out.push_back('"');
                else if (ent == "apos") out.push_back('\'');
                else                    out.append(s.substr(i, end - i + 1));
                i = end + 1;
                continue;
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}

inline void skip_misc(Cursor& c) {
    c.skip_ws();
    while (!c.eof() && c.peek() == '<') {
        if      (c.starts_with("<!--")) c.skip_until("-->");
        else if (c.starts_with("<?"))   c.skip_until("?>");
        else if (c.starts_with("<!"))   c.skip_until(">");
        else break;
        c.skip_ws();
    }
}

inline svgpp2::dom::ElementPtr parse_element(Cursor& c, std::string& err) {
    skip_misc(c);
    if (c.peek() != '<') { err = "expected '<'"; return nullptr; }
    c.advance();
    if (c.peek() == '/') { err = "unexpected closing tag"; return nullptr; }

    std::string name = read_name(c);
    if (name.empty()) { err = "empty tag name"; return nullptr; }

    auto el = std::make_shared<svgpp2::dom::Element>(name);

    while (true) {
        c.skip_ws();
        if (c.eof()) { err = "unexpected EOF in tag"; return nullptr; }
        if (c.peek() == '/' || c.peek() == '>') break;
        std::string aname = read_name(c);
        if (aname.empty()) { err = "expected attribute name"; return nullptr; }
        c.skip_ws();
        if (c.peek() != '=') { err = "expected '='"; return nullptr; }
        c.advance();
        c.skip_ws();
        std::string aval = read_quoted(c);
        el->set(std::move(aname), unescape_xml(aval));
    }

    if (c.peek() == '/') {
        c.advance();
        if (c.peek() != '>') { err = "expected '>' after '/'"; return nullptr; }
        c.advance();
        return el;
    }
    if (c.peek() != '>') { err = "expected '>'"; return nullptr; }
    c.advance();

    while (true) {
        skip_misc(c);
        if (c.eof()) { err = "missing </" + name + ">"; return nullptr; }
        if (c.starts_with("</")) {
            c.advance(); c.advance();
            std::string close_name = read_name(c);
            c.skip_ws();
            if (c.peek() != '>') { err = "expected '>' in closing tag"; return nullptr; }
            c.advance();
            if (close_name != name) { err = "mismatched tag: /" + close_name; return nullptr; }
            return el;
        }
        if (c.peek() == '<') {
            auto child = parse_element(c, err);
            if (!child) return nullptr;
            el->append(std::move(child));
        } else {
            std::string text;
            while (!c.eof() && c.peek() != '<') text.push_back(c.advance());
            if (!text.empty()) el->set_text(el->text() + unescape_xml(text));
        }
    }
}

} // namespace detail

inline XmlParseResult parse_xml(std::string_view xml) {
    XmlParseResult r;
    detail::Cursor c{xml};
    try {
        r.root = detail::parse_element(c, r.error);
    } catch (const std::exception& e) {
        r.error = e.what();
        r.root.reset();
    }
    return r;
}

} // namespace svgpp2::parser

// ---- parser/path.hpp ----

namespace svgpp2::parser {

namespace detail {

struct PathCursor {
    std::string_view s;
    std::size_t i = 0;
    void skip_sep() {
        while (i < s.size() &&
               (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ','))
            ++i;
    }
    bool eof() const { return i >= s.size(); }
};

inline double parse_number(PathCursor& c, bool& ok) {
    c.skip_sep();
    if (c.eof()) { ok = false; return 0.0; }
    std::size_t start = c.i;
    if (c.s[c.i] == '+' || c.s[c.i] == '-') ++c.i;
    bool digits = false;
    while (c.i < c.s.size() && std::isdigit(static_cast<unsigned char>(c.s[c.i])))
        { ++c.i; digits = true; }
    if (c.i < c.s.size() && c.s[c.i] == '.') {
        ++c.i;
        while (c.i < c.s.size() && std::isdigit(static_cast<unsigned char>(c.s[c.i])))
            { ++c.i; digits = true; }
    }
    if (digits && c.i < c.s.size() && (c.s[c.i] == 'e' || c.s[c.i] == 'E')) {
        ++c.i;
        if (c.i < c.s.size() && (c.s[c.i] == '+' || c.s[c.i] == '-')) ++c.i;
        while (c.i < c.s.size() && std::isdigit(static_cast<unsigned char>(c.s[c.i])))
            ++c.i;
    }
    if (!digits) { ok = false; return 0.0; }
    std::string num(c.s.substr(start, c.i - start));
    ok = true;
    return std::strtod(num.c_str(), nullptr);
}

} // namespace detail

inline std::vector<dom::PathCommand> parse_path(std::string_view d) {
    std::vector<dom::PathCommand> out;
    detail::PathCursor c{d};
    char cmd = 0;
    bool first_command = true;
    // After the first pair of a moveto, subsequent pairs (without a new letter)
    // become implicit lineto. This flag tracks that state for the current cmd.
    bool moveto_pair_emitted = false;

    while (true) {
        c.skip_sep();
        if (c.eof()) break;

        char ch = c.s[c.i];
        if (std::isalpha(static_cast<unsigned char>(ch))) {
            cmd = ch;
            ++c.i;
            moveto_pair_emitted = false; // new letter resets
        } else if (cmd == 0) {
            break;
        }

        const char uc = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;

        // SVG spec: a leading relative 'm' is treated as absolute 'M'.
        if (first_command && uc == 'M' && rel) rel = false;
        first_command = false;

        if (uc == 'Z') {
            dom::PathCommand pc;
            pc.kind = dom::PathCommand::Close;
            out.push_back(std::move(pc));
            moveto_pair_emitted = false;
            continue;
        }

        auto read = [&](int n) {
            std::vector<double> v;
            bool ok = true;
            for (int k = 0; k < n && ok; ++k) v.push_back(detail::parse_number(c, ok));
            return ok ? std::optional<std::vector<double>>(std::move(v)) : std::nullopt;
        };

        dom::PathCommand::Kind kind;
        int need = 0;
        switch (uc) {
            case 'M': kind = dom::PathCommand::Move;  need = 2; break;
            case 'L': kind = dom::PathCommand::Line;  need = 2; break;
            case 'H': kind = dom::PathCommand::HLine; need = 1; break;
            case 'V': kind = dom::PathCommand::VLine; need = 1; break;
            case 'C': kind = dom::PathCommand::Cubic; need = 6; break;
            case 'S': kind = dom::PathCommand::SCubic;need = 4; break;
            case 'Q': kind = dom::PathCommand::Quad;  need = 4; break;
            case 'T': kind = dom::PathCommand::SQuad; need = 2; break;
            case 'A': kind = dom::PathCommand::Arc;   need = 7; break;
            default: return out;
        }

        // After the first pair of a moveto, further pairs become lineto.
        if (uc == 'M' && moveto_pair_emitted) {
            kind = dom::PathCommand::Line;
        }

        auto v = read(need);
        if (!v) return out;

        out.push_back({kind, rel, std::move(*v)});

        if (uc == 'M') {
            moveto_pair_emitted = true;
        }
    }
    return out;
}

} // namespace svgpp2::parser

// ---- css/selector.hpp ----
// svgpp2 CSS selector engine (Track A)
// Supports: tag, #id, .class, [attr], [attr=value], descendant ( ), child (>)
// Zero dependencies, header-only, C++17.


namespace svgpp2::css {

enum class SimpleKind {
    Tag,          // "rect"
    Id,           // "#foo"
    Class,        // ".bar"
    AttrPresent,  // "[href]"
    AttrEquals,   // "[fill=red]" or [fill="red"]
    Universal     // "*"
};

struct SimpleSelector {
    SimpleKind kind = SimpleKind::Universal;
    std::string value;      // tag / id / class / attr name
    std::string attr_value; // only for AttrEquals
};

enum class Combinator {
    Descendant, // space
    Child,      // >
    None        // first compound
};

struct Compound {
    Combinator combinator = Combinator::None; // combinator that precedes this compound
    std::vector<SimpleSelector> simples;
};

struct Selector {
    std::vector<Compound> compounds; // left-to-right
};

// ---------- parser ----------

namespace detail {

inline void skip_ws(std::string_view s, std::size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

inline std::string read_ident(std::string_view s, std::size_t& i) {
    std::string out;
    while (i < s.size()) {
        char c = s[i];
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ':') {
            out.push_back(c);
            ++i;
        } else break;
    }
    return out;
}

inline std::string read_quoted(std::string_view s, std::size_t& i) {
    if (i >= s.size()) return {};
    char q = s[i++];
    std::string out;
    while (i < s.size() && s[i] != q) out.push_back(s[i++]);
    if (i < s.size()) ++i;
    return out;
}

// Parse one simple selector; does NOT skip leading whitespace.
inline bool parse_simple(std::string_view s, std::size_t& i, SimpleSelector& out) {
    if (i >= s.size()) return false;

    if (s[i] == '*') {
        ++i;
        out.kind = SimpleKind::Universal;
        return true;
    }
    if (s[i] == '#') {
        ++i;
        out.kind = SimpleKind::Id;
        out.value = read_ident(s, i);
        return !out.value.empty();
    }
    if (s[i] == '.') {
        ++i;
        out.kind = SimpleKind::Class;
        out.value = read_ident(s, i);
        return !out.value.empty();
    }
    if (s[i] == '[') {
        ++i;
        skip_ws(s, i);
        out.value = read_ident(s, i);
        if (out.value.empty()) return false;
        skip_ws(s, i);
        if (i < s.size() && s[i] == '=') {
            ++i;
            skip_ws(s, i);
            if (i < s.size() && (s[i] == '"' || s[i] == '\''))
                out.attr_value = read_quoted(s, i);
            else
                out.attr_value = read_ident(s, i);
            out.kind = SimpleKind::AttrEquals;
        } else {
            out.kind = SimpleKind::AttrPresent;
        }
        skip_ws(s, i);
        if (i >= s.size() || s[i] != ']') return false;
        ++i;
        return true;
    }
    // tag name
    out.value = read_ident(s, i);
    if (out.value.empty()) return false;
    out.kind = SimpleKind::Tag;
    return true;
}

} // namespace detail

inline std::optional<Selector> parse_selector(std::string_view text) {
    Selector sel;
    std::size_t i = 0;
    Combinator next_comb = Combinator::None;

    while (i < text.size()) {
        // Skip whitespace; if we skipped any, the next compound is joined by Descendant
        // (unless a '>' appears).
        std::size_t before_ws = i;
        detail::skip_ws(text, i);
        bool had_ws = (i > before_ws);

        if (i >= text.size()) break;

        if (text[i] == '>') {
            next_comb = Combinator::Child;
            ++i;
            detail::skip_ws(text, i);
            if (i >= text.size()) break;
            had_ws = true; // treat as explicit combinator
        } else if (had_ws && !sel.compounds.empty()) {
            next_comb = Combinator::Descendant;
        }

        // Start a new compound
        Compound compound;
        compound.combinator = next_comb;
        next_comb = Combinator::None;

        // Consume one or more simple selectors that form a compound.
        // Compound simples are adjacent (no whitespace between them).
        // Example: rect#box.shape  → three simples in one compound.
        while (i < text.size()) {
            // Peek: if whitespace or '>' then this compound is finished.
            if (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == '>')
                break;

            SimpleSelector simple;
            std::size_t save = i;
            if (!detail::parse_simple(text, i, simple)) {
                i = save;
                break;
            }
            compound.simples.push_back(std::move(simple));
        }

        if (compound.simples.empty()) break;
        sel.compounds.push_back(std::move(compound));
    }

    if (sel.compounds.empty()) return std::nullopt;
    return sel;
}

// ---------- matching ----------

namespace detail {

inline bool has_class(const dom::Element& el, std::string_view cls) {
    auto opt = el.get("class");
    if (!opt) return false;
    std::string_view classes = *opt;
    std::size_t i = 0;
    while (i < classes.size()) {
        while (i < classes.size() && std::isspace(static_cast<unsigned char>(classes[i]))) ++i;
        std::size_t start = i;
        while (i < classes.size() && !std::isspace(static_cast<unsigned char>(classes[i]))) ++i;
        if (classes.substr(start, i - start) == cls) return true;
    }
    return false;
}

inline bool match_simple(const dom::Element& el, const SimpleSelector& s) {
    switch (s.kind) {
        case SimpleKind::Universal: return true;
        case SimpleKind::Tag:       return el.tag() == s.value;
        case SimpleKind::Id: {
            auto id = el.get("id");
            return id && *id == s.value;
        }
        case SimpleKind::Class: return has_class(el, s.value);
        case SimpleKind::AttrPresent: return el.has(s.value);
        case SimpleKind::AttrEquals: {
            auto v = el.get(s.value);
            return v && *v == s.attr_value;
        }
    }
    return false;
}

inline bool match_compound(const dom::Element& el, const Compound& c) {
    for (const auto& s : c.simples)
        if (!match_simple(el, s)) return false;
    return true;
}

// Full matching via ancestor chain (handles descendant and child correctly)
inline bool matches_full(const dom::Element& el, const Selector& sel) {
    if (sel.compounds.empty()) return false;

    // Build ancestor chain: [el, parent, grandparent, ...]
    std::vector<const dom::Element*> chain;
    const dom::Element* cur = &el;
    while (cur) {
        chain.push_back(cur);
        auto p = cur->parent();
        cur = p ? p.get() : nullptr;
    }

    // Match compounds from right to left against the chain
    std::size_t chain_idx = 0; // start at the element itself
    for (std::size_t k = sel.compounds.size(); k-- > 0; ) {
        const Compound& compound = sel.compounds[k];

        if (k == sel.compounds.size() - 1) {
            // rightmost compound must match the original element
            if (!match_compound(*chain[0], compound)) return false;
            chain_idx = 0;
            continue;
        }

        // Combinator that sits between this compound and the one to its right
        // is stored on the *right-hand* compound.
        Combinator comb = sel.compounds[k + 1].combinator;
        if (comb == Combinator::None) comb = Combinator::Descendant;

        if (comb == Combinator::Child) {
            // must be the immediate parent
            if (chain_idx + 1 >= chain.size()) return false;
            ++chain_idx;
            if (!match_compound(*chain[chain_idx], compound)) return false;
        } else {
            // Descendant: any ancestor further up
            bool found = false;
            for (std::size_t a = chain_idx + 1; a < chain.size(); ++a) {
                if (match_compound(*chain[a], compound)) {
                    chain_idx = a;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }
    return true;
}

} // namespace detail

inline bool matches(const dom::Element& el, const Selector& sel) {
    return detail::matches_full(el, sel);
}

inline bool matches(const dom::Element& el, std::string_view selector_text) {
    auto sel = parse_selector(selector_text);
    if (!sel) return false;
    return matches(el, *sel);
}

// Collect every element under `root` (including root) that matches.
inline std::vector<dom::ElementPtr> query_selector_all(const dom::ElementPtr& root,
                                                       std::string_view selector_text) {
    std::vector<dom::ElementPtr> result;
    if (!root) return result;
    auto sel = parse_selector(selector_text);
    if (!sel) return result;

    root->accept([&](dom::Element& el) {
        if (matches(el, *sel)) {
            result.push_back(el.shared_from_this());
        }
    });
    return result;
}

inline dom::ElementPtr query_selector(const dom::ElementPtr& root,
                                      std::string_view selector_text) {
    auto all = query_selector_all(root, selector_text);
    return all.empty() ? nullptr : all.front();
}

} // namespace svgpp2::css

// ---- geom/types.hpp ----
// Minimal geometry primitives – zero deps, header-only.


namespace svgpp2::geom {

struct Point {
    double x = 0, y = 0;
};

struct Rect {
    double x = 0, y = 0, w = 0, h = 0;

    bool empty() const noexcept { return w <= 0 || h <= 0; }
    bool contains(Point p) const noexcept {
        return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
    }
    Rect united(Rect o) const {
        if (empty()) return o;
        if (o.empty()) return *this;
        double x1 = std::min(x, o.x);
        double y1 = std::min(y, o.y);
        double x2 = std::max(x + w, o.x + o.w);
        double y2 = std::max(y + h, o.y + o.h);
        return {x1, y1, x2 - x1, y2 - y1};
    }
};

struct Matrix {
    // column-major 3x2 affine: [a c e; b d f; 0 0 1]
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    static Matrix identity() { return {}; }
    static Matrix translate(double tx, double ty) { return {1, 0, 0, 1, tx, ty}; }
    static Matrix scale(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }

    Matrix operator*(const Matrix& o) const {
        return {
            a * o.a + c * o.b,
            b * o.a + d * o.b,
            a * o.c + c * o.d,
            b * o.c + d * o.d,
            a * o.e + c * o.f + e,
            b * o.e + d * o.f + f
        };
    }
    Point map(Point p) const {
        return {a * p.x + c * p.y + e, b * p.x + d * p.y + f};
    }
};

} // namespace svgpp2::geom

// ---- geom/bbox.hpp ----
// Axis-aligned bounding boxes for basic SVG shapes + path data.
// Sufficient for hit-testing and dirty-rect tracking without a full renderer.


namespace svgpp2::geom {

namespace detail {
inline double to_d(std::string_view s, double fallback = 0) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    double v = std::strtod(s.data(), &end);
    return (end == s.data()) ? fallback : v;
}
inline double attr_d(const dom::Element& el, std::string_view name, double fb = 0) {
    auto v = el.get(name);
    return v ? to_d(*v, fb) : fb;
}
} // namespace detail

// Local (untransformed) bbox of a single element based on its geometry attributes.
inline Rect local_bbox(const dom::Element& el) {
    const auto& tag = el.tag();

    if (tag == "rect") {
        double x = detail::attr_d(el, "x");
        double y = detail::attr_d(el, "y");
        double w = detail::attr_d(el, "width");
        double h = detail::attr_d(el, "height");
        return {x, y, w, h};
    }
    if (tag == "circle") {
        double cx = detail::attr_d(el, "cx");
        double cy = detail::attr_d(el, "cy");
        double r  = detail::attr_d(el, "r");
        return {cx - r, cy - r, 2 * r, 2 * r};
    }
    if (tag == "ellipse") {
        double cx = detail::attr_d(el, "cx");
        double cy = detail::attr_d(el, "cy");
        double rx = detail::attr_d(el, "rx");
        double ry = detail::attr_d(el, "ry");
        return {cx - rx, cy - ry, 2 * rx, 2 * ry};
    }
    if (tag == "line") {
        double x1 = detail::attr_d(el, "x1");
        double y1 = detail::attr_d(el, "y1");
        double x2 = detail::attr_d(el, "x2");
        double y2 = detail::attr_d(el, "y2");
        double x = std::min(x1, x2), y = std::min(y1, y2);
        return {x, y, std::abs(x2 - x1), std::abs(y2 - y1)};
    }
    if (tag == "path") {
        auto d = el.get("d");
        if (!d) return {};
        auto cmds = parser::parse_path(*d);
        if (cmds.empty()) return {};
        double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
        double cx = 0, cy = 0;
        for (const auto& c : cmds) {
            auto upd = [&](double x, double y) {
                minx = std::min(minx, x); miny = std::min(miny, y);
                maxx = std::max(maxx, x); maxy = std::max(maxy, y);
                cx = x; cy = y;
            };
            using K = dom::PathCommand::Kind;
            const auto& p = c.params;
            switch (c.kind) {
                case K::Move: case K::Line:
                    if (p.size() >= 2) {
                        double x = c.relative ? cx + p[0] : p[0];
                        double y = c.relative ? cy + p[1] : p[1];
                        upd(x, y);
                    }
                    break;
                case K::HLine:
                    if (!p.empty()) {
                        double x = c.relative ? cx + p[0] : p[0];
                        upd(x, cy);
                    }
                    break;
                case K::VLine:
                    if (!p.empty()) {
                        double y = c.relative ? cy + p[0] : p[0];
                        upd(cx, y);
                    }
                    break;
                case K::Cubic:
                    if (p.size() >= 6) {
                        // include control points for a conservative bbox
                        for (int i = 0; i < 6; i += 2) {
                            double x = c.relative ? cx + p[i] : p[i];
                            double y = c.relative ? cy + p[i+1] : p[i+1];
                            upd(x, y);
                        }
                    }
                    break;
                case K::Quad:
                    if (p.size() >= 4) {
                        for (int i = 0; i < 4; i += 2) {
                            double x = c.relative ? cx + p[i] : p[i];
                            double y = c.relative ? cy + p[i+1] : p[i+1];
                            upd(x, y);
                        }
                    }
                    break;
                case K::Close: break;
                default: break;
            }
        }
        if (minx > maxx) return {};
        return {minx, miny, maxx - minx, maxy - miny};
    }
    // <g>, <svg>, <text>, etc. – union of children computed by caller
    return {};
}

// Union of local_bbox of el and all descendants (no transforms applied).
inline Rect subtree_bbox(const dom::Element& el) {
    Rect r = local_bbox(el);
    for (const auto& c : el.children())
        r = r.united(subtree_bbox(*c));
    return r;
}

} // namespace svgpp2::geom

// ---- geom/hit_test.hpp ----
// Hit-testing: find the top-most element under a point.
// Implements a practical subset of SVG pointer-events semantics
// without requiring a full rendering backend.


namespace svgpp2::geom {

struct HitTestOptions {
    bool fill   = true;   // test filled area
    bool stroke = true;   // test stroked outline (approx via expanded bbox)
    double stroke_slop = 2.0; // extra pixels around stroke for picking
};

namespace detail {

inline bool point_in_circle(Point p, double cx, double cy, double r) {
    double dx = p.x - cx, dy = p.y - cy;
    return dx * dx + dy * dy <= r * r;
}

inline bool point_in_ellipse(Point p, double cx, double cy, double rx, double ry) {
    if (rx <= 0 || ry <= 0) return false;
    double dx = (p.x - cx) / rx, dy = (p.y - cy) / ry;
    return dx * dx + dy * dy <= 1.0;
}

inline bool point_in_rect(Point p, double x, double y, double w, double h) {
    return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h;
}

// Very cheap path hit: point inside the path's axis-aligned bbox
// (conservative; a real winding-number test would be a follow-on).
inline bool point_near_path(Point p, const dom::Element& el, double slop) {
    Rect bb = local_bbox(el);
    if (bb.empty()) return false;
    bb.x -= slop; bb.y -= slop; bb.w += 2 * slop; bb.h += 2 * slop;
    return bb.contains(p);
}

inline bool element_hits(const dom::Element& el, Point p, const HitTestOptions& opt) {
    // honour pointer-events="none"
    if (auto pe = el.get("pointer-events")) {
        if (*pe == "none") return false;
    }

    const auto& tag = el.tag();

    if (tag == "rect") {
        double x = attr_d(el, "x"), y = attr_d(el, "y");
        double w = attr_d(el, "width"), h = attr_d(el, "height");
        if (opt.fill && point_in_rect(p, x, y, w, h)) return true;
        if (opt.stroke) {
            // expanded rect
            double s = opt.stroke_slop;
            if (point_in_rect(p, x - s, y - s, w + 2*s, h + 2*s) &&
                !point_in_rect(p, x + s, y + s, std::max(0.0, w - 2*s), std::max(0.0, h - 2*s)))
                return true;
        }
        return false;
    }
    if (tag == "circle") {
        double cx = attr_d(el, "cx"), cy = attr_d(el, "cy"), r = attr_d(el, "r");
        if (opt.fill && point_in_circle(p, cx, cy, r)) return true;
        if (opt.stroke && point_in_circle(p, cx, cy, r + opt.stroke_slop) &&
            !point_in_circle(p, cx, cy, std::max(0.0, r - opt.stroke_slop)))
            return true;
        return false;
    }
    if (tag == "ellipse") {
        double cx = attr_d(el, "cx"), cy = attr_d(el, "cy");
        double rx = attr_d(el, "rx"), ry = attr_d(el, "ry");
        if (opt.fill && point_in_ellipse(p, cx, cy, rx, ry)) return true;
        if (opt.stroke && point_in_ellipse(p, cx, cy, rx + opt.stroke_slop, ry + opt.stroke_slop) &&
            !point_in_ellipse(p, cx, cy, std::max(0.0, rx - opt.stroke_slop),
                                         std::max(0.0, ry - opt.stroke_slop)))
            return true;
        return false;
    }
    if (tag == "path") {
        return point_near_path(p, el, opt.stroke ? opt.stroke_slop : 0);
    }
    // groups / svg / text: no intrinsic geometry
    return false;
}

// Depth-first, reverse-child order so later siblings (top of paint order) win.
inline dom::ElementPtr hit_test_rec(const dom::ElementPtr& el, Point p,
                                    const HitTestOptions& opt) {
    if (!el) return nullptr;

    // children first (top-most last in paint order → walk reverse)
    const auto& kids = el->children();
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (auto hit = hit_test_rec(*it, p, opt)) return hit;
    }
    if (element_hits(*el, p, opt)) return el;
    return nullptr;
}

} // namespace detail

inline dom::ElementPtr hit_test(const dom::ElementPtr& root, Point p,
                                HitTestOptions opt = {}) {
    return detail::hit_test_rec(root, p, opt);
}

inline dom::ElementPtr hit_test(const dom::Document& doc, Point p,
                                HitTestOptions opt = {}) {
    return hit_test(doc.root(), p, opt);
}

} // namespace svgpp2::geom

// ---- geom/dirty.hpp ----
// Dirty-rectangle tracking: accumulate axis-aligned damage regions
// when the DOM is mutated.  Call mark_dirty() after any change that
// affects rendering; then consume dirty_rects() once per frame.


namespace svgpp2::geom {

class DirtyTracker {
public:
    void mark_dirty(const dom::Element& el) {
        Rect r = subtree_bbox(el);
        if (!r.empty())
            dirty_ = dirty_.united(r);
        has_dirty_ = true;
    }

    void mark_dirty(Rect r) {
        if (!r.empty()) {
            dirty_ = dirty_.united(r);
            has_dirty_ = true;
        }
    }

    void mark_full() {
        dirty_ = {0, 0, 1e9, 1e9}; // caller should clip to viewport
        has_dirty_ = true;
    }

    bool has_dirty() const noexcept { return has_dirty_; }

    Rect dirty_rect() const noexcept { return dirty_; }

    // Consume and clear.
    Rect take_dirty() {
        Rect r = dirty_;
        dirty_ = {};
        has_dirty_ = false;
        return r;
    }

    void clear() {
        dirty_ = {};
        has_dirty_ = false;
    }

private:
    Rect dirty_;
    bool has_dirty_ = false;
};

} // namespace svgpp2::geom

// ---- render/backend.hpp ----
// Track C – abstract rendering backend interface.
// Header-only, zero dependencies.  Concrete backends (plutosvg, nanosvg,
// AGG, Skia, custom GPU, …) live outside this repository and implement
// the virtual interface.



namespace svgpp2::render {

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};

struct Paint {
    enum class Kind { None, Solid };
    Kind kind = Kind::None;
    Color solid;
};

struct PathStyle {
    Paint fill;
    Paint stroke;
    float stroke_width = 1.f;
};

class Backend {
public:
    virtual ~Backend() = default;

    virtual void begin_frame(int width, int height) = 0;
    virtual void end_frame() = 0;
    virtual void clear(Color c) { (void)c; }

    virtual void draw_path(const std::vector<dom::PathCommand>& cmds,
                           const PathStyle& style,
                           const geom::Matrix& transform) = 0;

    virtual void draw_rect(geom::Rect r, const PathStyle& style,
                           const geom::Matrix& transform) {
        std::vector<dom::PathCommand> cmds = {
            {dom::PathCommand::Move, false, {r.x, r.y}},
            {dom::PathCommand::Line, false, {r.x + r.w, r.y}},
            {dom::PathCommand::Line, false, {r.x + r.w, r.y + r.h}},
            {dom::PathCommand::Line, false, {r.x, r.y + r.h}},
            {dom::PathCommand::Close, false, {}}
        };
        draw_path(cmds, style, transform);
    }

    virtual void draw_circle(geom::Point /*center*/, double /*radius*/,
                             const PathStyle& /*style*/,
                             const geom::Matrix& /*transform*/) {}
};

class NullBackend : public Backend {
public:
    void begin_frame(int, int) override {}
    void end_frame() override {}
    void draw_path(const std::vector<dom::PathCommand>&,
                   const PathStyle&, const geom::Matrix&) override {
        ++path_count;
    }
    int path_count = 0;
};

inline void render_document(const dom::Document& doc, Backend& backend,
                            int width, int height) {
    backend.begin_frame(width, height);
    backend.clear({1, 1, 1, 1});

    if (!doc.root()) {
        backend.end_frame();
        return;
    }

    geom::Matrix identity;

    std::function<void(const dom::Element&, geom::Matrix)> walk;
    walk = [&](const dom::Element& el, geom::Matrix ctm) {
        PathStyle style;
        if (auto f = el.get("fill")) {
            if (*f == "none") {
                style.fill.kind = Paint::Kind::None;
            } else {
                style.fill.kind = Paint::Kind::Solid;
                if (*f == "red")        style.fill.solid = {1, 0, 0, 1};
                else if (*f == "green") style.fill.solid = {0, 1, 0, 1};
                else if (*f == "blue")  style.fill.solid = {0, 0, 1, 1};
                else if (*f == "black") style.fill.solid = {0, 0, 0, 1};
                else                    style.fill.solid = {0.5f, 0.5f, 0.5f, 1};
            }
        } else {
            style.fill.kind = Paint::Kind::Solid;
            style.fill.solid = {0, 0, 0, 1};
        }

        const auto& tag = el.tag();
        if (tag == "rect") {
            geom::Rect r{
                geom::detail::attr_d(el, "x"),
                geom::detail::attr_d(el, "y"),
                geom::detail::attr_d(el, "width"),
                geom::detail::attr_d(el, "height")
            };
            backend.draw_rect(r, style, ctm);
        } else if (tag == "circle") {
            geom::Point c{
                geom::detail::attr_d(el, "cx"),
                geom::detail::attr_d(el, "cy")
            };
            backend.draw_circle(c, geom::detail::attr_d(el, "r"), style, ctm);
        } else if (tag == "path") {
            if (auto d = el.get("d")) {
                auto cmds = parser::parse_path(*d);
                backend.draw_path(cmds, style, ctm);
            }
        }

        for (const auto& child : el.children())
            walk(*child, ctm);
    };

    walk(*doc.root(), identity);
    backend.end_frame();
}

} // namespace svgpp2::render

// ---- render/software.hpp ----
// Simple software rasterizer backend – fills an RGBA buffer.
// Covers rect / circle / basic path fills for sprite & icon use.
// Zero external deps.  Pair with png.hpp for file output.
//
// Hardened for MCP / untrusted input:
//   - explicit max dimension and pixel-count caps
//   - overflow-safe size arithmetic
//   - rejected frames leave the previous buffer unchanged


namespace svgpp2::render {

struct RasterLimits {
    int max_width  = 8192;
    int max_height = 8192;
    // max_pixels prevents width*height overflow and runaway memory
    std::size_t max_pixels = 8192ull * 8192ull; // 64M pixels ≈ 256 MiB RGBA
};

class SoftwareBackend : public Backend {
public:
    explicit SoftwareBackend(int w = 0, int h = 0,
                             RasterLimits limits = {})
        : limits_(limits)
    {
        resize(w, h);
    }

    const RasterLimits& limits() const noexcept { return limits_; }
    void set_limits(RasterLimits lim) { limits_ = lim; }

    // Returns false if dimensions are rejected (overflow / over limit).
    bool resize(int w, int h) {
        if (w < 0 || h < 0) return false;
        if (w > limits_.max_width || h > limits_.max_height) return false;

        // Overflow-safe pixel count: w * h
        if (w > 0 && static_cast<std::size_t>(h) >
                limits_.max_pixels / static_cast<std::size_t>(w)) {
            return false;
        }
        const std::size_t pixels = static_cast<std::size_t>(w) *
                                   static_cast<std::size_t>(h);

        // Overflow-safe byte count: pixels * 4
        if (pixels > (std::numeric_limits<std::size_t>::max)() / 4) {
            return false;
        }
        const std::size_t bytes = pixels * 4;

        try {
            pixels_.assign(bytes, 0);
        } catch (...) {
            return false;
        }
        width_ = w;
        height_ = h;
        return true;
    }

    int width()  const noexcept { return width_; }
    int height() const noexcept { return height_; }
    const std::vector<std::uint8_t>& pixels() const noexcept { return pixels_; }
    std::vector<std::uint8_t>&       pixels()       noexcept { return pixels_; }

    // True if the last begin_frame was accepted.
    bool frame_ok() const noexcept { return frame_ok_; }

    void begin_frame(int w, int h) override {
        frame_ok_ = false;
        if (w == width_ && h == height_ && !pixels_.empty()) {
            std::fill(pixels_.begin(), pixels_.end(), 0);
            frame_ok_ = true;
            return;
        }
        frame_ok_ = resize(w, h);
    }

    void end_frame() override {}

    void clear(Color c) override {
        if (!frame_ok_ || pixels_.empty()) return;
        auto r = to_u8(c.r), g = to_u8(c.g), b = to_u8(c.b), a = to_u8(c.a);
        const std::size_t n = static_cast<std::size_t>(width_) *
                              static_cast<std::size_t>(height_);
        // Guard: buffer must hold n*4 bytes
        if (pixels_.size() < n * 4) return;
        for (std::size_t i = 0; i < n; ++i) {
            pixels_[i*4+0] = r; pixels_[i*4+1] = g;
            pixels_[i*4+2] = b; pixels_[i*4+3] = a;
        }
    }

    void draw_path(const std::vector<dom::PathCommand>& cmds,
                   const PathStyle& style,
                   const geom::Matrix& xf) override {
        if (!frame_ok_ || style.fill.kind == Paint::Kind::None) return;
        std::vector<geom::Point> poly;
        poly.reserve(cmds.size() * 4);
        double cx = 0, cy = 0;
        for (const auto& c : cmds) {
            using K = dom::PathCommand::Kind;
            const auto& p = c.params;
            auto map = [&](double x, double y) { return xf.map({x, y}); };
            switch (c.kind) {
                case K::Move:
                case K::Line:
                    if (p.size() >= 2) {
                        cx = c.relative ? cx + p[0] : p[0];
                        cy = c.relative ? cy + p[1] : p[1];
                        poly.push_back(map(cx, cy));
                    }
                    break;
                case K::HLine:
                    if (!p.empty()) {
                        cx = c.relative ? cx + p[0] : p[0];
                        poly.push_back(map(cx, cy));
                    }
                    break;
                case K::VLine:
                    if (!p.empty()) {
                        cy = c.relative ? cy + p[0] : p[0];
                        poly.push_back(map(cx, cy));
                    }
                    break;
                case K::Cubic:
                    if (p.size() >= 6) {
                        double x0 = cx, y0 = cy;
                        double x1 = c.relative ? cx + p[0] : p[0];
                        double y1 = c.relative ? cy + p[1] : p[1];
                        double x2 = c.relative ? cx + p[2] : p[2];
                        double y2 = c.relative ? cy + p[3] : p[3];
                        double x3 = c.relative ? cx + p[4] : p[4];
                        double y3 = c.relative ? cy + p[5] : p[5];
                        for (int s = 1; s <= 8; ++s) {
                            double t = s / 8.0, u = 1 - t;
                            double x = u*u*u*x0 + 3*u*u*t*x1 + 3*u*t*t*x2 + t*t*t*x3;
                            double y = u*u*u*y0 + 3*u*u*t*y1 + 3*u*t*t*y2 + t*t*t*y3;
                            poly.push_back(map(x, y));
                        }
                        cx = x3; cy = y3;
                    }
                    break;
                case K::Close:
                    if (!poly.empty()) poly.push_back(poly.front());
                    break;
                default: break;
            }
        }
        if (poly.size() >= 3)
            fill_polygon(poly, style.fill.solid);
    }

    void draw_rect(geom::Rect r, const PathStyle& style,
                   const geom::Matrix& xf) override {
        if (!frame_ok_ || style.fill.kind == Paint::Kind::None) return;
        if (xf.a == 1 && xf.b == 0 && xf.c == 0 && xf.d == 1) {
            int x0 = clamp_x(static_cast<int>(std::floor(r.x + xf.e)));
            int y0 = clamp_y(static_cast<int>(std::floor(r.y + xf.f)));
            int x1 = clamp_x(static_cast<int>(std::ceil(r.x + r.w + xf.e)));
            int y1 = clamp_y(static_cast<int>(std::ceil(r.y + r.h + xf.f)));
            if (x1 <= x0 || y1 <= y0) return;
            auto col = style.fill.solid;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                    put(x, y, col);
            return;
        }
        Backend::draw_rect(r, style, xf);
    }

    void draw_circle(geom::Point center, double radius,
                     const PathStyle& style,
                     const geom::Matrix& xf) override {
        if (!frame_ok_ || style.fill.kind == Paint::Kind::None || radius <= 0) return;
        auto c = xf.map(center);
        double sx = std::sqrt(xf.a * xf.a + xf.b * xf.b);
        double rad = radius * sx;
        if (!(rad > 0) || !std::isfinite(rad)) return;
        int x0 = clamp_x(static_cast<int>(std::floor(c.x - rad)));
        int y0 = clamp_y(static_cast<int>(std::floor(c.y - rad)));
        int x1 = clamp_x(static_cast<int>(std::ceil(c.x + rad)));
        int y1 = clamp_y(static_cast<int>(std::ceil(c.y + rad)));
        double r2 = rad * rad;
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                double dx = x + 0.5 - c.x, dy = y + 0.5 - c.y;
                if (dx*dx + dy*dy <= r2)
                    put(x, y, style.fill.solid);
            }
        }
    }

private:
    static std::uint8_t to_u8(float v) {
        v = std::max(0.f, std::min(1.f, v));
        return static_cast<std::uint8_t>(v * 255.f + 0.5f);
    }
    int clamp_x(int x) const { return std::max(0, std::min(width_, x)); }
    int clamp_y(int y) const { return std::max(0, std::min(height_, y)); }

    void put(int x, int y, Color c) {
        if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
        const std::size_t i = static_cast<std::size_t>(y) *
                              static_cast<std::size_t>(width_) * 4u +
                              static_cast<std::size_t>(x) * 4u;
        if (i + 3 >= pixels_.size()) return; // belt-and-suspenders
        float sa = c.a;
        float da = pixels_[i+3] / 255.f;
        float out_a = sa + da * (1 - sa);
        if (out_a <= 0) return;
        auto blend = [&](float s, std::uint8_t d) {
            return static_cast<std::uint8_t>(
                ((s * sa + (d/255.f) * da * (1-sa)) / out_a) * 255.f + 0.5f);
        };
        pixels_[i+0] = blend(c.r, pixels_[i+0]);
        pixels_[i+1] = blend(c.g, pixels_[i+1]);
        pixels_[i+2] = blend(c.b, pixels_[i+2]);
        pixels_[i+3] = to_u8(out_a);
    }

    void fill_polygon(const std::vector<geom::Point>& poly, Color col) {
        if (poly.size() < 3) return;
        double miny = poly[0].y, maxy = poly[0].y;
        for (auto& p : poly) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
            miny = std::min(miny, p.y); maxy = std::max(maxy, p.y);
        }
        int y0 = clamp_y(static_cast<int>(std::floor(miny)));
        int y1 = clamp_y(static_cast<int>(std::ceil(maxy)));
        for (int y = y0; y < y1; ++y) {
            double scan = y + 0.5;
            std::vector<double> xs;
            xs.reserve(poly.size());
            for (std::size_t i = 0, n = poly.size(); i < n; ++i) {
                auto a = poly[i], b = poly[(i+1)%n];
                if ((a.y <= scan && b.y > scan) || (b.y <= scan && a.y > scan)) {
                    double t = (scan - a.y) / (b.y - a.y);
                    xs.push_back(a.x + t * (b.x - a.x));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
                int x0 = clamp_x(static_cast<int>(std::floor(xs[i])));
                int x1 = clamp_x(static_cast<int>(std::ceil(xs[i+1])));
                for (int x = x0; x < x1; ++x) put(x, y, col);
            }
        }
    }

    RasterLimits limits_;
    int width_ = 0, height_ = 0;
    bool frame_ok_ = false;
    std::vector<std::uint8_t> pixels_;
};

} // namespace svgpp2::render

// ---- render/png.hpp ----
// Minimal PNG writer – pure C++17, zero external deps.
// Uses uncompressed deflate stored blocks (valid PNG, larger files).
// BSL-1.0 compatible; no libpng required.
//
// Hardened:
//   - CRC table is function-local static with C++11 magic-static init (thread-safe)
//   - dimension / pointer validation before encoding
//   - output size capped to avoid pathological allocations


namespace svgpp2::render {

namespace png_detail {

inline void put32(std::vector<std::uint8_t>& o, std::uint32_t v) {
    o.push_back(static_cast<std::uint8_t>((v >> 24) & 0xff));
    o.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
    o.push_back(static_cast<std::uint8_t>((v >>  8) & 0xff));
    o.push_back(static_cast<std::uint8_t>( v        & 0xff));
}

// Thread-safe: C++11 guarantees concurrent initialization of function-local
// statics is performed exactly once.
inline std::uint32_t crc32(const std::uint8_t* data, std::size_t len) {
    // Function-local static array: initialized exactly once, thread-safe (C++11).
    static const auto table = []() {
        std::uint32_t t[256];
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return std::vector<std::uint32_t>(t, t + 256);
    }();

    std::uint32_t c = 0xffffffffu;
    for (std::size_t i = 0; i < len; ++i)
        c = table[(c ^ data[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

inline void chunk(std::vector<std::uint8_t>& o, const char type[4],
                  const std::vector<std::uint8_t>& data) {
    put32(o, static_cast<std::uint32_t>(data.size()));
    std::size_t type_pos = o.size();
    o.insert(o.end(), type, type + 4);
    o.insert(o.end(), data.begin(), data.end());
    std::uint32_t crc = crc32(o.data() + type_pos, 4 + data.size());
    put32(o, crc);
}

inline std::uint32_t adler32(const std::uint8_t* data, std::size_t len) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

} // namespace png_detail

// Encode RGBA8 buffer to PNG bytes (uncompressed deflate).
// Returns empty vector on invalid input or allocation failure.
inline std::vector<std::uint8_t>
encode_png_rgba(const std::uint8_t* rgba, int width, int height) {
    using namespace png_detail;
    std::vector<std::uint8_t> out;
    if (!rgba || width <= 0 || height <= 0) return out;
    // Hard cap consistent with SoftwareBackend defaults
    if (width > 8192 || height > 8192) return out;
    if (static_cast<std::size_t>(height) >
        (std::numeric_limits<std::size_t>::max)() / static_cast<std::size_t>(width))
        return out;
    const std::size_t pixels = static_cast<std::size_t>(width) *
                               static_cast<std::size_t>(height);
    if (pixels > 8192ull * 8192ull) return out;
    if (pixels > (std::numeric_limits<std::size_t>::max)() / 4) return out;

    try {
        static const std::uint8_t sig[] = {137,80,78,71,13,10,26,10};
        out.insert(out.end(), sig, sig + 8);

        std::vector<std::uint8_t> ihdr;
        put32(ihdr, static_cast<std::uint32_t>(width));
        put32(ihdr, static_cast<std::uint32_t>(height));
        ihdr.push_back(8);
        ihdr.push_back(6);
        ihdr.push_back(0);
        ihdr.push_back(0);
        ihdr.push_back(0);
        chunk(out, "IHDR", ihdr);

        std::vector<std::uint8_t> raw;
        raw.reserve(pixels * 4 + static_cast<std::size_t>(height));
        for (int y = 0; y < height; ++y) {
            raw.push_back(0);
            const std::uint8_t* row = rgba + static_cast<std::size_t>(y) * width * 4;
            raw.insert(raw.end(), row, row + width * 4);
        }

        std::vector<std::uint8_t> zbuf;
        zbuf.push_back(0x78);
        zbuf.push_back(0x01);

        std::size_t pos = 0;
        while (pos < raw.size()) {
            std::size_t chunk_len = std::min<std::size_t>(65535, raw.size() - pos);
            bool last = (pos + chunk_len >= raw.size());
            zbuf.push_back(last ? 0x01 : 0x00);
            zbuf.push_back(static_cast<std::uint8_t>(chunk_len & 0xff));
            zbuf.push_back(static_cast<std::uint8_t>((chunk_len >> 8) & 0xff));
            std::uint16_t nlen = static_cast<std::uint16_t>(~chunk_len);
            zbuf.push_back(static_cast<std::uint8_t>(nlen & 0xff));
            zbuf.push_back(static_cast<std::uint8_t>((nlen >> 8) & 0xff));
            zbuf.insert(zbuf.end(),
                        raw.begin() + static_cast<std::ptrdiff_t>(pos),
                        raw.begin() + static_cast<std::ptrdiff_t>(pos + chunk_len));
            pos += chunk_len;
        }
        put32(zbuf, adler32(raw.data(), raw.size()));
        chunk(out, "IDAT", zbuf);
        chunk(out, "IEND", {});
    } catch (...) {
        out.clear();
    }
    return out;
}

inline bool write_png_file(const std::string& path,
                           const std::uint8_t* rgba, int width, int height) {
    auto data = encode_png_rgba(rgba, width, height);
    if (data.empty()) return false;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    std::fclose(f);
    return ok;
}

} // namespace svgpp2::render

// ---- animate/timeline.hpp ----
// svgpp2 animation – minimal SMIL-inspired timeline for sprite / micro-UI use.
// Zero deps, header-only, C++17.
//
// Supports linear interpolation of numeric attributes over time with
// begin / dur / repeatCount.  Designed for icon sprites, loading indicators,
// and simple UI motion – not a full SMIL engine.


namespace svgpp2::animate {

// ---- time helpers ----

using Time = double; // seconds

inline double parse_time(std::string_view s, double fallback = 0) {
    if (s.empty()) return fallback;
    // accepts "1s", "500ms", "2", "1.5s"
    double scale = 1.0;
    std::string buf(s);
    if (buf.size() >= 2 && buf.back() == 's') {
        if (buf.size() >= 3 && buf[buf.size()-2] == 'm') {
            scale = 0.001;
            buf.resize(buf.size() - 2);
        } else {
            buf.resize(buf.size() - 1);
        }
    }
    char* end = nullptr;
    double v = std::strtod(buf.c_str(), &end);
    if (end == buf.c_str()) return fallback;
    return v * scale;
}

// ---- keyframe / track ----

struct Keyframe {
    double t = 0;          // 0..1 normalized within one cycle
    double value = 0;
};

struct Track {
    dom::ElementPtr target;
    std::string attribute;           // e.g. "x", "opacity", "cx"
    std::vector<Keyframe> keys;      // sorted by t
    Time begin = 0;
    Time dur = 1;
    int  repeat = 1;                 // -1 = indefinite
    bool additive = false;           // if true, add to base value

    // Evaluate at absolute time `now` (seconds). Returns nullopt if inactive.
    std::optional<double> sample(Time now) const {
        if (keys.empty() || dur <= 0) return std::nullopt;
        if (now < begin) return std::nullopt;

        Time local = now - begin;
        int cycle = static_cast<int>(local / dur);
        if (repeat >= 0 && cycle >= repeat) {
            // freeze at last key after final repeat
            return keys.back().value;
        }
        double u = std::fmod(local, dur) / dur; // 0..1

        // find surrounding keys
        if (u <= keys.front().t) return keys.front().value;
        if (u >= keys.back().t)  return keys.back().value;

        for (std::size_t i = 1; i < keys.size(); ++i) {
            if (u <= keys[i].t) {
                double t0 = keys[i-1].t, t1 = keys[i].t;
                double v0 = keys[i-1].value, v1 = keys[i].value;
                double f = (t1 > t0) ? (u - t0) / (t1 - t0) : 0;
                return v0 + f * (v1 - v0);
            }
        }
        return keys.back().value;
    }
};

// ---- timeline ----

class Timeline {
public:
    Track& add(Track t) {
        tracks_.push_back(std::move(t));
        return tracks_.back();
    }

    // Convenience: animate a single attribute from `from` to `to`.
    Track& animate(dom::ElementPtr el, std::string attr,
                   double from, double to,
                   Time begin, Time dur, int repeat = 1) {
        Track t;
        t.target = std::move(el);
        t.attribute = std::move(attr);
        t.keys = {{0.0, from}, {1.0, to}};
        t.begin = begin;
        t.dur = dur;
        t.repeat = repeat;
        return add(std::move(t));
    }

    // Multi-value keyframes (values are evenly spaced in time).
    Track& animate_values(dom::ElementPtr el, std::string attr,
                          std::vector<double> values,
                          Time begin, Time dur, int repeat = 1) {
        Track t;
        t.target = std::move(el);
        t.attribute = std::move(attr);
        if (!values.empty()) {
            if (values.size() == 1) {
                t.keys.push_back({0.0, values[0]});
            } else {
                for (std::size_t i = 0; i < values.size(); ++i) {
                    double u = static_cast<double>(i) / (values.size() - 1);
                    t.keys.push_back({u, values[i]});
                }
            }
        }
        t.begin = begin;
        t.dur = dur;
        t.repeat = repeat;
        return add(std::move(t));
    }

    // Advance all tracks to `now` and write results into the DOM.
    // Returns true if any attribute was written (useful for dirty tracking).
    bool tick(Time now) {
        bool changed = false;
        for (auto& tr : tracks_) {
            if (!tr.target) continue;
            auto v = tr.sample(now);
            if (!v) continue;
            // format with reasonable precision
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.6g", *v);
            tr.target->set(tr.attribute, buf);
            changed = true;
        }
        return changed;
    }

    // Total duration until every finite track has finished (or 0 if any indefinite).
    Time duration() const {
        Time max_end = 0;
        for (const auto& tr : tracks_) {
            if (tr.repeat < 0) return 0; // indefinite
            Time end = tr.begin + tr.dur * std::max(1, tr.repeat);
            max_end = std::max(max_end, end);
        }
        return max_end;
    }

    const std::vector<Track>& tracks() const noexcept { return tracks_; }
    void clear() { tracks_.clear(); }

private:
    std::vector<Track> tracks_;
};

// ---- SMIL-lite loader ----
// Reads a subset of <animate> elements already present in the DOM and
// builds a Timeline.  Supported attributes:
//   attributeName, from, to, values, begin, dur, repeatCount
// (values = semicolon-separated numbers)

inline Timeline load_smil(const dom::ElementPtr& root) {
    Timeline tl;
    if (!root) return tl;

    root->accept([&](dom::Element& el) {
        if (el.tag() != "animate") return;

        auto target = el.parent();
        if (!target) return;

        auto name = el.get("attributeName");
        if (!name) return;

        Time begin = parse_time(el.get("begin").value_or("0"), 0);
        Time dur   = parse_time(el.get("dur").value_or("1s"), 1);
        int  rep   = 1;
        if (auto rc = el.get("repeatCount")) {
            if (*rc == "indefinite") rep = -1;
            else {
                char* end = nullptr;
                long n = std::strtol(rc->data(), &end, 10);
                if (end != rc->data()) rep = static_cast<int>(n);
            }
        }

        Track track;
        track.target = target;
        track.attribute = std::string(*name);
        track.begin = begin;
        track.dur = dur;
        track.repeat = rep;

        if (auto vals = el.get("values")) {
            // split on ';'
            std::string_view sv = *vals;
            std::vector<double> nums;
            std::size_t i = 0;
            while (i < sv.size()) {
                while (i < sv.size() && (sv[i] == ';' || std::isspace(static_cast<unsigned char>(sv[i])))) ++i;
                std::size_t start = i;
                while (i < sv.size() && sv[i] != ';') ++i;
                if (i > start) {
                    std::string piece(sv.substr(start, i - start));
                    char* end = nullptr;
                    double v = std::strtod(piece.c_str(), &end);
                    if (end != piece.c_str()) nums.push_back(v);
                }
            }
            if (!nums.empty()) {
                if (nums.size() == 1) {
                    track.keys.push_back({0.0, nums[0]});
                } else {
                    for (std::size_t k = 0; k < nums.size(); ++k) {
                        double u = static_cast<double>(k) / (nums.size() - 1);
                        track.keys.push_back({u, nums[k]});
                    }
                }
            }
        } else {
            double from = 0, to = 0;
            if (auto f = el.get("from")) {
                char* end = nullptr;
                from = std::strtod(f->data(), &end);
            }
            if (auto t = el.get("to")) {
                char* end = nullptr;
                to = std::strtod(t->data(), &end);
            }
            track.keys = {{0.0, from}, {1.0, to}};
        }

        if (!track.keys.empty())
            tl.add(std::move(track));
    });

    return tl;
}

} // namespace svgpp2::animate


namespace svgpp2::dom {
inline std::string Document::to_string(bool pretty) const {
    return root_ ? serialize(*root_, pretty ? 0 : -1) : std::string{};
}
inline Document Document::load(std::string_view text) {
    auto r = svgpp2::parser::parse_xml(text);
    if (!r.ok()) return Document{ElementPtr{}};
    return Document{std::move(r.root)};
}
inline ElementPtr Document::query_selector(std::string_view selector) const {
    return css::query_selector(root_, selector);
}
inline std::vector<ElementPtr> Document::query_selector_all(std::string_view selector) const {
    return css::query_selector_all(root_, selector);
}
} // namespace svgpp2::dom
