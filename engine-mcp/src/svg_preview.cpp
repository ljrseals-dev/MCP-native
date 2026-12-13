/*
 * Copyright (c) 2026 Lewis James Seals Jr.
 * SVG preview integration using the svgpp2 v1.2 single-header framework.
 *
 * svgpp2 is distributed under the Boost Software License 1.0.
 */
#include "engine/mcp/svg_preview.hpp"
#include "engine/mcp/encode.hpp"
#include "engine/mcp/svg.hpp"
#include "svgpp2.h"

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

namespace engine::mcp {
namespace {
constexpr int kPreviewMaxDimension = 2048;
constexpr std::size_t kPreviewMaxPixels = 1024u * 1024u;

Json integer_property(int minimum, int maximum, const char* description) {
    Json p = Json::object();
    p.set("type", "integer");
    p.set("minimum", minimum);
    p.set("maximum", maximum);
    p.set("description", description);
    return p;
}
Json string_property(const char* description, std::size_t maximum) {
    Json p = Json::object();
    p.set("type", "string");
    p.set("maxLength", static_cast<double>(maximum));
    p.set("description", description);
    return p;
}
Json schema_for_preview() {
    Json props = Json::object();
    props.set("svg", string_property("Validated static SVG source", svg::kMaxSvgBytes));
    props.set("width", integer_property(1, kPreviewMaxDimension, "PNG preview width"));
    props.set("height", integer_property(1, kPreviewMaxDimension, "PNG preview height"));
    Json required = Json::array();
    required.push("svg"); required.push("width"); required.push("height");
    Json schema = Json::object();
    schema.set("type", "object");
    schema.set("properties", std::move(props));
    schema.set("required", std::move(required));
    schema.set("additionalProperties", false);
    return schema;
}
const std::string* string_arg(const Json& args, const char* key) {
    const Json* value = args.find(key);
    return value != nullptr && value->is_string() ? &value->as_string() : nullptr;
}
bool integer_arg(const Json& args, const char* key, int& out) {
    const Json* value = args.find(key);
    if (value == nullptr || !value->is_number()) return false;
    const double n = value->as_number();
    if (n < 1.0 || n > kPreviewMaxDimension ||
        n != static_cast<double>(static_cast<int>(n))) return false;
    out = static_cast<int>(n);
    return true;
}
bool preview_geometry_safe(const svgpp2::dom::Document& document) {
    if (!document.root()) return false;
    bool safe = true;
    document.root()->accept([&](svgpp2::dom::Element& element) {
        // Transform composition and its full SVG semantics are outside this
        // preview contract. Reject it rather than feed it to a partial renderer.
        if (element.has("transform") || element.has("gradientTransform")) {
            safe = false;
            return;
        }
        static constexpr const char* geometry[] = {
            "x", "y", "x1", "y1", "x2", "y2", "cx", "cy", "r", "rx", "ry",
            "width", "height", "viewBox", "points", "d", "stroke-width"
        };
        for (const char* key : geometry) {
            const auto value = element.get(key);
            if (!value) continue;
            const char* cursor = value->data();
            const char* const finish = cursor + value->size();
            while (cursor < finish) {
                const unsigned char ch = static_cast<unsigned char>(*cursor);
                if (!(std::isdigit(ch) || *cursor == '-' || *cursor == '+' || *cursor == '.')) {
                    ++cursor;
                    continue;
                }
                char* end = nullptr;
                const double number = std::strtod(cursor, &end);
                if (end == cursor) { ++cursor; continue; }
                if (!std::isfinite(number) || std::fabs(number) > 1000000.0) {
                    safe = false;
                    return;
                }
                cursor = end;
            }
            if (!safe) return;
        }
    });
    return safe;
}
ToolResult render_preview(const Json& args) {
    const auto* source = string_arg(args, "svg");
    int width = 0, height = 0;
    if (source == nullptr || !integer_arg(args, "width", width) ||
        !integer_arg(args, "height", height)) {
        return ToolResult::error("svg, width, and height are required; dimensions must be 1..2048");
    }
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    if (h > kPreviewMaxPixels / w) {
        return ToolResult::error("Preview exceeds the 1,048,576-pixel safety limit");
    }

    const svg::Report report = svg::validate(*source);
    if (!report.valid) return ToolResult::error("SVG rejected by MCP validation: " + report.error);

    try {
        // Document::load() intentionally hides parser diagnostics. Use the
        // lower-level API so a parser rejection remains distinguishable from
        // an empty document and cannot silently become a blank preview.
        const svgpp2::parser::XmlParseResult parsed = svgpp2::parser::parse_xml(*source);
        if (!parsed.ok()) {
            return ToolResult::error("svgpp2 XML parse failed: " +
                (parsed.error.empty() ? std::string("missing root element") : parsed.error));
        }
        const svgpp2::dom::Document document(parsed.root);
        if (!document.root() || document.root()->tag() != "svg") {
            return ToolResult::error("svgpp2 XML parser did not produce an SVG root");
        }
        if (!preview_geometry_safe(document)) {
            return ToolResult::error("SVG preview rejects transforms and non-finite or out-of-range geometry");
        }
        svgpp2::render::RasterLimits limits;
        limits.max_width = kPreviewMaxDimension;
        limits.max_height = kPreviewMaxDimension;
        limits.max_pixels = kPreviewMaxPixels;
        svgpp2::render::SoftwareBackend backend(width, height, limits);
        if (!backend.frame_ok()) return ToolResult::error("svgpp2 rejected preview dimensions");
        svgpp2::render::render_document(document, backend, width, height);
        if (!backend.frame_ok() || backend.pixels().size() != w * h * 4u) {
            return ToolResult::error("svgpp2 rasterization did not produce a complete RGBA frame");
        }
        const auto png = svgpp2::render::encode_png_rgba(backend.pixels().data(), width, height);
        if (png.empty()) return ToolResult::error("PNG encoding failed");
        ToolResult result = ToolResult::image(base64_encode(png.data(), png.size()), "image/png");
        Json metadata = Json::object();
        metadata.set("format", "png");
        metadata.set("width", width);
        metadata.set("height", height);
        metadata.set("bytes", static_cast<double>(png.size()));
        metadata.set("renderer", "svgpp2 v1.2");
        metadata.set("coverage", "supported svgpp2 subset; not full SVG conformance");
        result.add_text(metadata.dump());
        return result;
    } catch (...) {
        return ToolResult::error("SVG preview failed safely");
    }
}
} // namespace

void register_svg_preview_tool(ToolRegistry& registry) {
    Tool tool;
    tool.toolset = "svg";
    tool.name = "cinema_rasterize_svg";
    tool.description =
        "Rasterize validated static SVG source to a bounded PNG preview. "
        "Supports only the subset implemented by svgpp2 v1.2; external resources are rejected.";
    tool.access = Access::Execute;
    tool.input_schema = schema_for_preview();
    tool.handler = render_preview;
    (void)registry.add(std::move(tool));
}
} // namespace engine::mcp
