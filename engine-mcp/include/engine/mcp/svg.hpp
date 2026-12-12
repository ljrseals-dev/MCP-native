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

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace engine::mcp::svg {

inline constexpr std::size_t kMaxSvgBytes = 262144;
inline constexpr std::size_t kMaxXmlDepth = 32;
inline constexpr std::size_t kMaxXmlNodes = 5000;

struct Report {
    bool valid = false;
    std::string error;
    std::size_t nodes = 0;
    std::size_t bytes = 0;
    unsigned width = 0;
    unsigned height = 0;
};

struct Edit {
    std::string selector;  // #id or element name
    std::string attribute;
    std::string value;
};

// Conservative, dependency-free SVG source gate. It accepts a deliberately limited
// static SVG subset; it is not a general-purpose XML or SVG implementation.
[[nodiscard]] Report validate(std::string_view source) noexcept;
[[nodiscard]] bool sanitize(std::string_view source, std::string& clean,
                            std::string* error = nullptr);
[[nodiscard]] bool edit(std::string_view source, const std::vector<Edit>& edits,
                        std::string& result, std::string* error = nullptr);

} // namespace engine::mcp::svg
