// engine_mcp_server - stdio MCP server exposing the Modern Cinema toolset.
//
// Reads one JSON-RPC message per line from stdin, writes one response per line to stdout.
// Diagnostics go to stderr only, so stdout stays a clean protocol channel.
//
//   engine_mcp_server [--read-only] [--no-execute] [--tool-search] [--out DIR] [--scenes DIR]
#include "engine/mcp/cinema_tools.hpp"
#include "engine/mcp/stopmotion_tools.hpp"
#include "engine/mcp/svg_tools.hpp"
#include "engine/mcp/svg_preview.hpp"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    engine::mcp::ServerOptions options;
    options.instructions =
        "Modern Cinema scene editor. Call cinema_get_scene first, edit with cinema_set_* tools, "
        "cinema_save_scene / cinema_load_scene for persistence, then cinema_render to see the result. "
        "Edits can be reverted with cinema_undo. stopmotion_* tools build and rank stop-motion frame prompts "
        "offline (stopmotion_space, stopmotion_search, stopmotion_frame_plan). "
        "SVG authoring tools create, validate, edit, retrieve, and version SVG source.";
    std::string out_dir;
    std::string scenes_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--read-only") == 0) options.allow_write = false;
        else if (std::strcmp(argv[i], "--no-execute") == 0) options.allow_execute = false;
        else if (std::strcmp(argv[i], "--tool-search") == 0) options.tool_search = true;
        else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_dir = argv[++i];
        else if (std::strcmp(argv[i], "--scenes") == 0 && i + 1 < argc) scenes_dir = argv[++i];
        else {
            std::fprintf(stderr,
                         "usage: %s [--read-only] [--no-execute] [--tool-search] [--out DIR] [--scenes DIR]\n",
                         argv[0]);
            return 2;
        }
    }

    engine::mcp::CinemaSession session(out_dir, scenes_dir);
    engine::mcp::ToolRegistry registry;
    engine::mcp::register_cinema_tools(registry, session);
    engine::mcp::register_stopmotion_tools(registry);
    engine::mcp::SvgSession svg_session;
    engine::mcp::register_svg_tools(registry, svg_session);
    engine::mcp::register_svg_preview_tool(registry);
    engine::mcp::Server server(registry, options);
    std::fprintf(stderr, "engine-mcp: %zu tools, write=%s execute=%s scenes=%s\n", registry.tools().size(),
                 options.allow_write ? "on" : "off", options.allow_execute ? "on" : "off",
                 scenes_dir.empty() ? "(disabled)" : scenes_dir.c_str());

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        if (const auto response = server.handle_message(line)) {
            std::cout << *response << '\n' << std::flush;
        }
    }
    return 0;
}
