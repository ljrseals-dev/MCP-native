#pragma once

// Model Context Protocol server core (JSON-RPC 2.0, newline-delimited messages).
//
// Transport-agnostic: feed one JSON message per call to Server::handle_message and write
// back the returned string. The bundled executable wires this to stdio. Model-agnostic:
// any MCP client works, including ones driving local/offline models.
//
// Safety model: each tool declares an Access level. The server can be started with writes
// and/or execution disabled, and every call's arguments are validated against the tool's
// JSON schema (type, required, enum, minimum, maximum) before the handler runs.

#include "engine/mcp/json.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::mcp {

enum class Access { Read, Write, Execute };

struct ToolResult {
    bool is_error = false;
    std::vector<Json> content;  // MCP content blocks

    [[nodiscard]] static ToolResult text(std::string value);
    [[nodiscard]] static ToolResult error(std::string value);
    [[nodiscard]] static ToolResult image(std::string base64_data, std::string mime_type);
    ToolResult& add_text(std::string value);
    ToolResult& add_image(std::string base64_data, std::string mime_type);
};

struct Tool {
    std::string toolset;
    std::string name;  // [A-Za-z0-9_.-], unique
    std::string description;
    Json input_schema;  // JSON Schema object
    Access access = Access::Execute;
    std::function<ToolResult(const Json& arguments)> handler;
};

class ToolRegistry {
public:
    // Returns false if the name is invalid or already registered or the handler is empty.
    [[nodiscard]] bool add(Tool tool);
    [[nodiscard]] const Tool* find(std::string_view name) const noexcept;
    [[nodiscard]] const std::vector<Tool>& tools() const noexcept { return tools_; }
private:
    std::vector<Tool> tools_;
};

struct ServerOptions {
    std::string name = "engine-mcp";
    std::string version = "0.1.0";
    std::string instructions;
    bool allow_write = true;
    bool allow_execute = true;
    // When true, tools/list returns only list_toolsets, describe_tools and call_tool so a
    // small-context model is not flooded with schemas. Direct calls still work.
    bool tool_search = false;
    std::size_t max_message_bytes = 4U * 1024U * 1024U;
};

// Validates `args` against the schema subset described above. Returns true if valid;
// otherwise fills `error` with a message naming the offending field.
[[nodiscard]] bool validate_arguments(const Json& schema, const Json& args, std::string* error);

class Server {
public:
    Server(ToolRegistry& registry, ServerOptions options);

    // Handles one JSON-RPC message. Returns the serialised response, or nullopt when no
    // response is due (notifications).
    [[nodiscard]] std::optional<std::string> handle_message(std::string_view message);

    [[nodiscard]] bool initialized() const noexcept { return initialized_; }

private:
    [[nodiscard]] Json handle_request(const Json& request, const Json& id, bool* respond);
    [[nodiscard]] ToolResult call_tool(std::string_view name, const Json& arguments);
    [[nodiscard]] Json tools_list() const;

    ToolRegistry& registry_;
    ServerOptions options_;
    bool initialized_ = false;
};

} // namespace engine::mcp
