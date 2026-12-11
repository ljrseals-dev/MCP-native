/*
 * Copyright (c) 2026 Lewis James Seals Jr.
 *
 * MCP-native SVG Processing
 *
 * Original project implementation and integration.
 * All rights reserved, subject to the repository's
 * applicable license terms.
 */
#pragma once

#include "engine/mcp/server.hpp"
#include "engine/mcp/svg.hpp"

#include <map>
#include <string>
#include <vector>

namespace engine::mcp {

class SvgSession {
public:
    [[nodiscard]] bool create(const std::string& id, std::string source, std::string* error);
    [[nodiscard]] const std::string* get(const std::string& id) const noexcept;
    [[nodiscard]] bool replace(const std::string& id, std::string source, std::string* error);
    [[nodiscard]] bool apply(const std::string& id, const std::vector<svg::Edit>& edits, std::string* error);
    [[nodiscard]] bool undo(const std::string& id);
    [[nodiscard]] bool redo(const std::string& id);
private:
    struct Entry {
        std::string source;
        std::vector<std::string> undo;
        std::vector<std::string> redo;
    };
    std::map<std::string, Entry> documents_;
};

void register_svg_tools(ToolRegistry& registry, SvgSession& session);

} // namespace engine::mcp
