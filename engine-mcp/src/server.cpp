#include "engine/mcp/server.hpp"

#include <array>
#include <cmath>

namespace engine::mcp {

namespace {

constexpr std::string_view kLatestProtocol = "2025-06-18";
constexpr std::array<std::string_view, 3> kProtocols{"2025-06-18", "2025-03-26", "2024-11-05"};

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;

[[nodiscard]] bool valid_tool_name(std::string_view n) noexcept {
    if (n.empty() || n.size() > 64) return false;
    for (const char c : n) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

[[nodiscard]] Json envelope(const Json& id) {
    Json j = Json::object();
    j.set("jsonrpc", "2.0");
    j.set("id", id);
    return j;
}

[[nodiscard]] std::string error_response(const Json& id, int code, std::string message) {
    Json j = envelope(id);
    Json e = Json::object();
    e.set("code", code);
    e.set("message", std::move(message));
    j.set("error", std::move(e));
    return j.dump();
}

[[nodiscard]] Json result_to_json(const ToolResult& r) {
    Json out = Json::object();
    Json content = Json::array();
    for (const Json& block : r.content) content.push(block);
    out.set("content", std::move(content));
    out.set("isError", r.is_error);
    return out;
}

[[nodiscard]] bool type_matches(std::string_view type, const Json& v) noexcept {
    if (type == "string") return v.is_string();
    if (type == "boolean") return v.is_bool();
    if (type == "array") return v.is_array();
    if (type == "object") return v.is_object();
    if (type == "number") return v.is_number();
    if (type == "integer") return v.is_number() && v.as_number() == std::floor(v.as_number());
    return true;  // unknown type keywords are not enforced
}

[[nodiscard]] bool validate_value(const Json& schema, const Json& v, const std::string& path,
                                  std::string* error) {
    const auto fail = [&](const std::string& msg) {
        if (error != nullptr) *error = path + ": " + msg;
        return false;
    };
    if (const Json* t = schema.find("type"); t != nullptr && t->is_string()) {
        if (!type_matches(t->as_string(), v)) return fail("expected " + t->as_string());
    }
    if (const Json* en = schema.find("enum"); en != nullptr && en->is_array()) {
        bool hit = false;
        for (const Json& option : en->items()) hit = hit || option.dump() == v.dump();
        if (!hit) return fail("must be one of " + en->dump());
    }
    if (v.is_number()) {
        if (const Json* lo = schema.find("minimum"); lo != nullptr && v.as_number() < lo->as_number()) {
            return fail("below minimum " + lo->dump());
        }
        if (const Json* hi = schema.find("maximum"); hi != nullptr && v.as_number() > hi->as_number()) {
            return fail("above maximum " + hi->dump());
        }
    }
    if (v.is_array()) {
        if (const Json* mn = schema.find("minItems"); mn != nullptr &&
            static_cast<double>(v.size()) < mn->as_number()) return fail("too few items");
        if (const Json* mx = schema.find("maxItems"); mx != nullptr &&
            static_cast<double>(v.size()) > mx->as_number()) return fail("too many items");
        if (const Json* item = schema.find("items"); item != nullptr && item->is_object()) {
            for (std::size_t i = 0; i < v.size(); ++i) {
                if (!validate_value(*item, v.items()[i], path + "[" + std::to_string(i) + "]", error)) {
                    return false;
                }
            }
        }
    }
    if (v.is_string()) {
        if (const Json* mx = schema.find("maxLength"); mx != nullptr &&
            static_cast<double>(v.as_string().size()) > mx->as_number()) return fail("string too long");
    }
    if (v.is_object()) {
        if (const Json* req = schema.find("required"); req != nullptr && req->is_array()) {
            for (const Json& name : req->items()) {
                if (v.find(name.as_string()) == nullptr) {
                    return fail("missing required field '" + name.as_string() + "'");
                }
            }
        }
        const Json* props = schema.find("properties");
        for (std::size_t i = 0; i < v.keys().size(); ++i) {
            const Json* ps = props != nullptr ? props->find(v.keys()[i]) : nullptr;
            if (ps == nullptr) {
                const Json* extra = schema.find("additionalProperties");
                if (extra != nullptr && extra->is_bool() && !extra->as_bool()) {
                    return fail("unknown field '" + v.keys()[i] + "'");
                }
                continue;
            }
            if (!validate_value(*ps, v.items()[i], path + "." + v.keys()[i], error)) return false;
        }
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
ToolResult ToolResult::text(std::string value) { ToolResult r; r.add_text(std::move(value)); return r; }
ToolResult ToolResult::error(std::string value) {
    ToolResult r = text(std::move(value));
    r.is_error = true;
    return r;
}
ToolResult ToolResult::image(std::string base64_data, std::string mime_type) {
    ToolResult r;
    r.add_image(std::move(base64_data), std::move(mime_type));
    return r;
}
ToolResult& ToolResult::add_text(std::string value) {
    Json b = Json::object();
    b.set("type", "text");
    b.set("text", std::move(value));
    content.push_back(std::move(b));
    return *this;
}
ToolResult& ToolResult::add_image(std::string base64_data, std::string mime_type) {
    Json b = Json::object();
    b.set("type", "image");
    b.set("data", std::move(base64_data));
    b.set("mimeType", std::move(mime_type));
    content.push_back(std::move(b));
    return *this;
}

bool ToolRegistry::add(Tool tool) {
    if (!valid_tool_name(tool.name) || !tool.handler || find(tool.name) != nullptr) return false;
    tools_.push_back(std::move(tool));
    return true;
}

const Tool* ToolRegistry::find(std::string_view name) const noexcept {
    for (const Tool& t : tools_) {
        if (t.name == name) return &t;
    }
    return nullptr;
}

bool validate_arguments(const Json& schema, const Json& args, std::string* error) {
    return validate_value(schema, args, "arguments", error);
}

Server::Server(ToolRegistry& registry, ServerOptions options)
    : registry_(registry), options_(std::move(options)) {}

Json Server::tools_list() const {
    Json tools = Json::array();
    const auto schema_obj = [](Json props, Json required) {
        Json s = Json::object();
        s.set("type", "object");
        s.set("properties", std::move(props));
        s.set("required", std::move(required));
        return s;
    };
    const auto add = [&](std::string name, std::string description, Json schema, bool read_only) {
        Json t = Json::object();
        t.set("name", std::move(name));
        t.set("description", std::move(description));
        t.set("inputSchema", std::move(schema));
        Json ann = Json::object();
        ann.set("readOnlyHint", read_only);
        t.set("annotations", std::move(ann));
        tools.push(std::move(t));
    };
    if (options_.tool_search) {
        Json str = Json::object(); str.set("type", "string");
        Json names = Json::object(); names.set("type", "array"); names.set("items", str);
        Json obj = Json::object(); obj.set("type", "object");
        add("list_toolsets", "List toolset names with their tool counts.",
            schema_obj(Json::object(), Json::array()), true);
        Json p1 = Json::object(); p1.set("names", names);
        add("describe_tools", "Return description, access level and input schema for the named tools.",
            schema_obj(std::move(p1), [] { Json r = Json::array(); r.push("names"); return r; }()), true);
        Json p2 = Json::object(); p2.set("name", str); p2.set("arguments", obj);
        add("call_tool", "Call any registered tool by name with an arguments object.",
            schema_obj(std::move(p2), [] { Json r = Json::array(); r.push("name"); return r; }()), false);
        return tools;
    }
    for (const Tool& t : registry_.tools()) {
        add(t.name, t.description, t.input_schema, t.access == Access::Read);
    }
    return tools;
}

ToolResult Server::call_tool(std::string_view name, const Json& arguments) {
    if (options_.tool_search) {
        if (name == "list_toolsets") {
            Json out = Json::array();
            std::vector<std::string> seen;
            for (const Tool& t : registry_.tools()) {
                bool known = false;
                for (const std::string& s : seen) known = known || s == t.toolset;
                if (known) continue;
                seen.push_back(t.toolset);
                double count = 0;
                for (const Tool& u : registry_.tools()) count += u.toolset == t.toolset ? 1.0 : 0.0;
                Json e = Json::object();
                e.set("toolset", t.toolset);
                e.set("tools", count);
                out.push(std::move(e));
            }
            return ToolResult::text(out.dump());
        }
        if (name == "describe_tools") {
            const Json* names = arguments.find("names");
            if (names == nullptr || !names->is_array()) return ToolResult::error("'names' must be an array");
            Json out = Json::array();
            for (const Json& n : names->items()) {
                const Tool* t = registry_.find(n.as_string());
                Json e = Json::object();
                e.set("name", n.as_string());
                if (t == nullptr) {
                    e.set("error", "unknown tool");
                } else {
                    e.set("toolset", t->toolset);
                    e.set("description", t->description);
                    e.set("access", t->access == Access::Read ? "read" : t->access == Access::Write ? "write" : "execute");
                    e.set("inputSchema", t->input_schema);
                }
                out.push(std::move(e));
            }
            return ToolResult::text(out.dump());
        }
        if (name == "call_tool") {
            const Json* target = arguments.find("name");
            if (target == nullptr || !target->is_string()) return ToolResult::error("'name' must be a string");
            const Json* inner = arguments.find("arguments");
            Json empty = Json::object();
            return call_tool(target->as_string(), inner != nullptr ? *inner : empty);
        }
    }

    const Tool* tool = registry_.find(name);
    if (tool == nullptr) return ToolResult::error("unknown tool '" + std::string(name) + "'");
    if (tool->access == Access::Write && !options_.allow_write) {
        return ToolResult::error("denied: server is read-only; '" + tool->name + "' modifies state");
    }
    if (tool->access == Access::Execute && !options_.allow_execute) {
        return ToolResult::error("denied: execution is disabled; '" + tool->name + "' runs work");
    }
    std::string why;
    if (!validate_arguments(tool->input_schema, arguments, &why)) {
        return ToolResult::error("invalid arguments for '" + tool->name + "': " + why);
    }
    return tool->handler(arguments);
}

Json Server::handle_request(const Json& request, const Json& id, bool* respond) {
    const Json* method_v = request.find("method");
    const std::string& method = method_v->as_string();
    const Json* params = request.find("params");
    const Json empty = Json::object();
    const Json& p = params != nullptr && params->is_object() ? *params : empty;
    Json result = Json::object();

    if (method == "initialize") {
        std::string chosen(kLatestProtocol);
        if (const Json* pv = p.find("protocolVersion"); pv != nullptr && pv->is_string()) {
            for (const std::string_view v : kProtocols) {
                if (pv->as_string() == v) chosen = std::string(v);
            }
        }
        result.set("protocolVersion", chosen);
        Json caps = Json::object();
        Json tools = Json::object();
        tools.set("listChanged", false);
        caps.set("tools", std::move(tools));
        result.set("capabilities", std::move(caps));
        Json info = Json::object();
        info.set("name", options_.name);
        info.set("version", options_.version);
        result.set("serverInfo", std::move(info));
        if (!options_.instructions.empty()) result.set("instructions", options_.instructions);
        initialized_ = true;
        return result;
    }
    if (method == "ping") return result;
    if (method == "tools/list") {
        result.set("tools", tools_list());
        return result;
    }
    if (method == "tools/call") {
        const Json* name = p.find("name");
        if (name == nullptr || !name->is_string()) {
            *respond = false;
            return Json(kInvalidParams);
        }
        const Json* args = p.find("arguments");
        if (args != nullptr && !args->is_object()) {
            *respond = false;
            return Json(kInvalidParams);
        }
        return result_to_json(call_tool(name->as_string(), args != nullptr ? *args : empty));
    }
    (void)id;
    *respond = false;
    return Json(kMethodNotFound);
}

std::optional<std::string> Server::handle_message(std::string_view message) {
    if (message.size() > options_.max_message_bytes) {
        return error_response(Json(), kInvalidRequest, "message too large");
    }
    std::string parse_error;
    const std::optional<Json> parsed = Json::parse(message, &parse_error);
    if (!parsed) return error_response(Json(), kParseError, "parse error: " + parse_error);
    const Json& req = *parsed;
    if (!req.is_object()) return error_response(Json(), kInvalidRequest, "expected a single JSON-RPC object");

    const Json* idp = req.find("id");
    const Json* method = req.find("method");
    const bool is_notification = idp == nullptr;
    const Json id = idp != nullptr ? *idp : Json();
    if (idp != nullptr && !(idp->is_number() || idp->is_string() || idp->is_null())) {
        return error_response(Json(), kInvalidRequest, "invalid id");
    }
    if (method == nullptr || !method->is_string()) {
        if (is_notification) return std::nullopt;  // stray response or malformed notification
        return error_response(id, kInvalidRequest, "missing method");
    }
    if (is_notification) return std::nullopt;     // e.g. notifications/initialized

    bool respond = true;
    Json result = handle_request(req, id, &respond);
    if (!respond) {
        const int code = static_cast<int>(result.as_number());
        return error_response(id, code,
                              code == kMethodNotFound ? "method not found: " + method->as_string()
                                                      : "invalid params");
    }
    Json out = envelope(id);
    out.set("result", std::move(result));
    return out.dump();
}

} // namespace engine::mcp
