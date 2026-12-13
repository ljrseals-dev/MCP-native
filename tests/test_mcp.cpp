#include "engine/mcp/cinema_tools.hpp"
#include "engine/mcp/encode.hpp"
#include "engine/mcp/json.hpp"
#include "engine/mcp/server.hpp"
#include "engine/mcp/svg_tools.hpp"
#include "engine/mcp/svg_preview.hpp"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace engine::mcp;

namespace {

Json parse_ok(const std::string& s) {
    std::string err;
    const std::optional<Json> j = Json::parse(s, &err);
    assert(j.has_value());
    return *j;
}

// Sends one request and returns the parsed response.
Json rpc(Server& server, const std::string& message) {
    const std::optional<std::string> r = server.handle_message(message);
    assert(r.has_value());
    return parse_ok(*r);
}

std::string call_msg(int id, const std::string& tool, const std::string& args) {
    return R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"tools/call","params":{"name":")" +
           tool + R"(","arguments":)" + args + "}}";
}

const Json& result_of(const Json& response) {
    const Json* r = response.find("result");
    assert(r != nullptr);
    return *r;
}

bool is_error(const Json& response) { return result_of(response).find("isError")->as_bool(); }
std::string first_text(const Json& response) {
    return result_of(response).find("content")->items()[0].find("text")->as_string();
}

} // namespace

int main() {
    // --- JSON -----------------------------------------------------------------
    assert(parse_ok("null").is_null() && parse_ok("true").as_bool() && !parse_ok("false").as_bool());
    assert(parse_ok("-12.5e1").as_number() == -125.0);
    assert(parse_ok(R"("a\n\u00e9\ud83d\ude00")").as_string() == "a\n\xC3\xA9\xF0\x9F\x98\x80");
    const Json obj = parse_ok(R"({"b":1,"a":[1,2,{"c":null}],"b":2})");
    assert(obj.find("b")->as_number() == 2.0 && obj.keys().size() == 2);  // last duplicate wins
    assert(obj.dump() == R"({"b":2,"a":[1,2,{"c":null}]})");               // insertion order kept
    assert(parse_ok(obj.dump()).dump() == obj.dump());
    Json built = Json::object();
    built.set("s", "q\"\\\x01");
    built.set("n", 0.5);
    assert(built.dump() == R"({"s":"q\"\\\u0001","n":0.5})");
    for (const char* bad : {"", "{", "[1,]", "{\"a\":}", "01", "1.", "-", "\"\\x\"", "\"\\ud800\"",
                            "[1] x", "{'a':1}", "\"line\nbreak\"", "nul", "1e999"}) {
        std::string err;
        assert(!Json::parse(bad, &err).has_value() && !err.empty());
    }
    std::string deep(100, '[');
    deep += std::string(100, ']');
    assert(!Json::parse(deep).has_value());
    assert(Json::parse(deep, nullptr, 200).has_value());

    // --- Encoders -------------------------------------------------------------
    const auto b64 = [](const std::string& s) {
        return base64_encode(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    };
    assert(b64("") == "" && b64("f") == "Zg==" && b64("fo") == "Zm8=" && b64("foo") == "Zm9v");
    assert(b64("foobar") == "Zm9vYmFy");
    const std::string check = "123456789";
    assert(crc32(reinterpret_cast<const std::uint8_t*>(check.data()), check.size()) == 0xCBF43926U);
    assert(adler32(reinterpret_cast<const std::uint8_t*>("Wikipedia"), 9) == 0x11E60398U);
    const std::vector<std::uint8_t> px(3U * 2U * 3U, 200);
    const std::vector<std::uint8_t> png = png_encode_rgb(3, 2, px.data());
    assert(png.size() > 40 && png[0] == 0x89 && png[1] == 'P');
    assert(png[png.size() - 4] == 0xAE && png[png.size() - 3] == 0x42 && png[png.size() - 2] == 0x60 && png[png.size() - 1] == 0x82);  // IEND CRC AE426082
    assert(png_encode_rgb(0, 2, px.data()).empty() && png_encode_rgb(3, 2, nullptr).empty());

    // --- Registry and validation ---------------------------------------------
    ToolRegistry reg;
    Tool echo;
    echo.toolset = "test";
    echo.name = "echo";
    echo.description = "echo";
    echo.access = Access::Read;
    echo.input_schema = parse_ok(
        R"({"type":"object","properties":{"n":{"type":"integer","minimum":1,"maximum":5},
            "mode":{"type":"string","enum":["a","b"]},"v":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2}},
            "required":["n"],"additionalProperties":false})");
    echo.handler = [](const Json& a) { return ToolResult::text("n=" + a.find("n")->dump()); };
    assert(reg.add(echo));
    assert(!reg.add(echo));                                   // duplicate
    Tool bad = echo; bad.name = "bad name";
    assert(!reg.add(bad));                                    // invalid characters
    Tool nohandler = echo; nohandler.name = "x"; nohandler.handler = nullptr;
    assert(!reg.add(nohandler));

    std::string why;
    assert(validate_arguments(echo.input_schema, parse_ok(R"({"n":3,"mode":"a","v":[1,2]})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({})"), &why) && why.find("n") != std::string::npos);
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":6})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":1.5})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":"3"})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":2,"mode":"c"})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":2,"v":[1]})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":2,"v":[1,"x"]})"), &why));
    assert(!validate_arguments(echo.input_schema, parse_ok(R"({"n":2,"extra":1})"), &why));

    // --- Protocol -------------------------------------------------------------
    Server server(reg, ServerOptions{});
    Json init = rpc(server, R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}})");
    assert(result_of(init).find("protocolVersion")->as_string() == "2025-03-26");
    assert(result_of(init).find("serverInfo")->find("name")->as_string() == "engine-mcp");
    init = rpc(server, R"({"jsonrpc":"2.0","id":"x","method":"initialize","params":{"protocolVersion":"1999-01-01"}})");
    assert(result_of(init).find("protocolVersion")->as_string() == "2025-06-18");
    assert(init.find("id")->as_string() == "x");
    assert(server.initialized());
    assert(!server.handle_message(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").has_value());
    assert(result_of(rpc(server, R"({"jsonrpc":"2.0","id":2,"method":"ping"})")).keys().empty());
    const Json list = rpc(server, R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})");
    assert(result_of(list).find("tools")->size() == 1);
    assert(result_of(list).find("tools")->items()[0].find("annotations")->find("readOnlyHint")->as_bool());

    const auto code_of = [&](const std::string& m) {
        return static_cast<int>(rpc(server, m).find("error")->find("code")->as_number());
    };
    assert(code_of("{not json") == -32700);
    assert(code_of(R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])") == -32600);  // batches rejected
    assert(code_of(R"({"jsonrpc":"2.0","id":1})") == -32600);
    assert(code_of(R"({"jsonrpc":"2.0","id":{"a":1},"method":"ping"})") == -32600);
    assert(code_of(R"({"jsonrpc":"2.0","id":1,"method":"resources/list"})") == -32601);
    assert(code_of(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{}})") == -32602);
    assert(code_of(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"echo","arguments":[1]}})") == -32602);
    ServerOptions tiny; tiny.max_message_bytes = 16;
    Server small(reg, tiny);
    assert(small.handle_message(R"({"jsonrpc":"2.0","id":1,"method":"ping"})")->find("too large") != std::string::npos);

    Json ok = rpc(server, call_msg(4, "echo", R"({"n":2})"));
    assert(!is_error(ok) && first_text(ok) == "n=2");
    assert(is_error(rpc(server, call_msg(5, "echo", R"({"n":99})"))));
    assert(is_error(rpc(server, call_msg(6, "missing", "{}"))));

    // --- Access policy and tool search ---------------------------------------
    int writes = 0;
    Tool w = echo; w.name = "write_it"; w.access = Access::Write;
    w.input_schema = parse_ok(R"({"type":"object","properties":{},"required":[]})");
    w.handler = [&writes](const Json&) { ++writes; return ToolResult::text("done"); };
    Tool x = w; x.name = "run_it"; x.access = Access::Execute;
    assert(reg.add(w) && reg.add(x));
    ServerOptions ro; ro.allow_write = false;
    Server read_only(reg, ro);
    assert(is_error(rpc(read_only, call_msg(1, "write_it", "{}"))) && writes == 0);
    assert(!is_error(rpc(read_only, call_msg(2, "run_it", "{}"))) && writes == 1);  // run_it shares the counter
    ServerOptions ne; ne.allow_execute = false;
    Server no_exec(reg, ne);
    assert(is_error(rpc(no_exec, call_msg(1, "run_it", "{}"))) && writes == 1);
    assert(!is_error(rpc(no_exec, call_msg(2, "write_it", "{}"))) && writes == 2);

    ServerOptions ts; ts.tool_search = true;
    Server search(reg, ts);
    assert(result_of(rpc(search, R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})")).find("tools")->size() == 3);
    assert(first_text(rpc(search, call_msg(2, "list_toolsets", "{}"))).find("\"tools\":3") != std::string::npos);
    assert(first_text(rpc(search, call_msg(3, "describe_tools", R"({"names":["echo","nope"]})"))).find("unknown tool") != std::string::npos);
    assert(first_text(rpc(search, call_msg(4, "call_tool", R"({"name":"echo","arguments":{"n":4}})"))) == "n=4");
    ServerOptions ts_ro = ts; ts_ro.allow_write = false;
    Server search_ro(reg, ts_ro);
    assert(is_error(rpc(search_ro, call_msg(5, "call_tool", R"({"name":"write_it"})"))));  // policy holds through call_tool

    // --- Cinema toolset -------------------------------------------------------
    CinemaSession session;
    ToolRegistry creg;
    register_cinema_tools(creg, session);
    assert(creg.tools().size() == 16);  // 13 core + save/load/list
    Server cs(creg, ServerOptions{});

    assert(is_error(rpc(cs, call_msg(1, "cinema_render", "{}"))));                     // no layers yet
    assert(!is_error(rpc(cs, call_msg(2, "cinema_set_layer",
        R"({"name":"sky","backplate":true,"scroll_factor":0.03,"depth01":0,"plate":{"sky":true,"moon":true,"width":96,"height":54}})"))));
    assert(!is_error(rpc(cs, call_msg(3, "cinema_set_layer",
        R"({"name":"ridge","scroll_factor":0.38,"depth01":0.6,"plate":{"width":96,"height":54,"seed":9}})"))));
    assert(!is_error(rpc(cs, call_msg(4, "cinema_set_resolution", R"({"width":96,"height":54})"))));
    assert(!is_error(rpc(cs, call_msg(5, "cinema_set_light", R"({"name":"lamp","x":48,"y":30,"z_m":3,"color":[1,0.8,0.5]})"))));
    assert(session.document().layers.size() == 2 && session.document().lights.size() == 1);
    assert(session.document().layers[1].plate.seed == 9);

    // Updating an existing layer keeps unspecified fields.
    assert(!is_error(rpc(cs, call_msg(6, "cinema_set_layer", R"({"name":"ridge","depth01":0.7})"))));
    assert(session.document().layers[1].plate.seed == 9 && session.document().layers[1].depth01 == 0.7F);
    assert(is_error(rpc(cs, call_msg(7, "cinema_set_layer", R"({"name":"","depth01":0.7})"))));
    assert(is_error(rpc(cs, call_msg(8, "cinema_set_layer", R"({"name":"a","depth01":3})"))));  // schema range
    assert(is_error(rpc(cs, call_msg(9, "cinema_set_light", R"({"name":"l","color":[1,2]})"))));

    // Index insertion, removal, limits.
    assert(!is_error(rpc(cs, call_msg(10, "cinema_set_layer", R"({"name":"far","index":0,"plate":{"width":96,"height":54}})"))));
    assert(session.document().layers[0].name == "far");
    assert(!is_error(rpc(cs, call_msg(11, "cinema_remove_layer", R"({"name":"far"})"))));
    assert(is_error(rpc(cs, call_msg(12, "cinema_remove_layer", R"({"name":"far"})"))));
    for (int i = 0; i < 14; ++i) {
        assert(!is_error(rpc(cs, call_msg(20 + i, "cinema_set_layer",
            R"({"name":"l)" + std::to_string(i) + R"(","plate":{"width":16,"height":16}})"))));
    }
    assert(session.document().layers.size() == 16);
    assert(is_error(rpc(cs, call_msg(40, "cinema_set_layer", R"({"name":"overflow"})"))));  // state unchanged
    assert(session.document().layers.size() == 16);

    // Parameters: range checking, toggles, listing.
    assert(is_error(rpc(cs, call_msg(41, "cinema_set_param", R"({"name":"fog.anisotropy","value":5})"))));
    assert(is_error(rpc(cs, call_msg(42, "cinema_set_param", R"({"name":"nope","value":1})"))));
    assert(is_error(rpc(cs, call_msg(43, "cinema_set_param", R"({"name":"fog.steps","value":"x"})"))));
    assert(!is_error(rpc(cs, call_msg(44, "cinema_set_param", R"({"name":"fog.anisotropy","value":0.6})"))));
    assert(session.document().params.fog.anisotropy == 0.6F);
    assert(!is_error(rpc(cs, call_msg(45, "cinema_set_param", R"({"name":"enable_grain","value":false})"))));
    assert(!session.document().params.enable_grain);
    assert(!is_error(rpc(cs, call_msg(46, "cinema_set_param", R"({"name":"fog.steps","value":16})"))));
    assert(session.document().params.fog.steps == 16U);
    assert(first_text(rpc(cs, call_msg(47, "cinema_list_params", "{}"))).find("system_g.block_size") != std::string::npos);

    // Undo / redo are exact.
    const std::size_t depth = session.undo_depth();
    assert(!is_error(rpc(cs, call_msg(50, "cinema_set_camera", R"({"x":40,"zoom":1.5})"))));
    assert(session.document().camera.position_px.x == 40.0F);
    assert(!is_error(rpc(cs, call_msg(51, "cinema_undo", "{}"))));
    assert(session.document().camera.position_px.x == 0.0F && session.undo_depth() == depth);
    assert(!is_error(rpc(cs, call_msg(52, "cinema_redo", "{}"))));
    assert(session.document().camera.zoom == 1.5F);
    assert(is_error(rpc(cs, call_msg(53, "cinema_redo", "{}"))));
    assert(!is_error(rpc(cs, call_msg(54, "cinema_reset", "{}"))));
    assert(session.document().layers.empty());
    assert(!is_error(rpc(cs, call_msg(55, "cinema_undo", "{}"))) && session.document().layers.size() == 16);

    // Rendering: image content, deterministic hashes, stage selection, save policy.
    CinemaSession rs;
    ToolRegistry rreg;
    register_cinema_tools(rreg, rs);
    Server rserver(rreg, ServerOptions{});
    (void)rpc(rserver, call_msg(1, "cinema_set_resolution", R"({"width":96,"height":54})"));
    (void)rpc(rserver, call_msg(2, "cinema_set_layer", R"({"name":"sky","backplate":true,"depth01":0,"scroll_factor":0.03,"plate":{"sky":true,"width":96,"height":54}})"));
    (void)rpc(rserver, call_msg(3, "cinema_set_layer", R"({"name":"ridge","depth01":0.6,"scroll_factor":0.38,"plate":{"width":96,"height":54}})"));
    (void)rpc(rserver, call_msg(4, "cinema_set_light", R"({"name":"lamp","x":48,"y":30,"z_m":3})"));
    const Json r1 = rpc(rserver, call_msg(5, "cinema_render", R"({"max_width":48})"));
    const Json r2 = rpc(rserver, call_msg(6, "cinema_render", R"({"max_width":48})"));
    assert(!is_error(r1));
    const Json& content = *result_of(r1).find("content");
    assert(content.size() == 2 && content.items()[1].find("type")->as_string() == "image");
    assert(content.items()[1].find("mimeType")->as_string() == "image/png");
    assert(content.items()[1].find("data")->as_string().substr(0, 8) == "iVBORw0K");  // PNG signature in base64
    assert(first_text(r1) == first_text(r2));                                           // deterministic
    const Json info = parse_ok(first_text(r1));
    assert(info.find("stage_hashes")->size() == 9 && info.find("image_size")->items()[0].as_number() == 48.0);
    assert(!is_error(rpc(rserver, call_msg(7, "cinema_render", R"({"stage":"fog","max_width":32})"))));
    assert(is_error(rpc(rserver, call_msg(8, "cinema_render", R"({"stage":"bogus"})"))));
    assert(is_error(rpc(rserver, call_msg(9, "cinema_render", R"({"save_ppm":true})"))));  // no output dir configured

    // --- Scene save / load ----------------------------------------------------
    // Without --scenes, persistence tools error clearly and change nothing.
    assert(is_error(rpc(cs, call_msg(60, "cinema_save_scene", R"({"name":"demo"})"))));
    assert(first_text(rpc(cs, call_msg(61, "cinema_list_scenes", "{}")) ) == "[]");

    namespace fs = std::filesystem;
    const fs::path scenes = fs::temp_directory_path() / "engine_mcp_test_scenes";
    fs::remove_all(scenes);
    fs::create_directories(scenes);

    CinemaSession persist_session(/*output_dir=*/{}, scenes.string());
    ToolRegistry preg;
    register_cinema_tools(preg, persist_session);
    Server ps(preg, ServerOptions{});

    assert(!is_error(rpc(ps, call_msg(1, "cinema_set_resolution", R"({"width":96,"height":54})"))));
    assert(!is_error(rpc(ps, call_msg(2, "cinema_set_layer",
        R"({"name":"sky","backplate":true,"scroll_factor":0.03,"depth01":0,"plate":{"sky":true,"moon":true,"width":96,"height":54}})"))));
    assert(!is_error(rpc(ps, call_msg(3, "cinema_set_layer",
        R"({"name":"ridge","scroll_factor":0.38,"depth01":0.6,"plate":{"width":96,"height":54,"seed":42}})"))));
    assert(!is_error(rpc(ps, call_msg(4, "cinema_set_light", R"({"name":"lamp","x":48,"y":30,"z_m":3,"color":[1,0.8,0.5]})"))));
    assert(!is_error(rpc(ps, call_msg(5, "cinema_set_param", R"({"name":"fog.anisotropy","value":0.55})"))));
    assert(!is_error(rpc(ps, call_msg(6, "cinema_set_camera", R"({"x":12,"zoom":1.25})"))));

    assert(is_error(rpc(ps, call_msg(7, "cinema_save_scene", R"({"name":"../escape"})"))));  // path injection
    assert(is_error(rpc(ps, call_msg(8, "cinema_save_scene", R"({"name":""})"))));
    assert(!is_error(rpc(ps, call_msg(9, "cinema_save_scene", R"({"name":"demo"})"))));
    assert(fs::is_regular_file(scenes / "demo.json"));

    const std::string listed = first_text(rpc(ps, call_msg(10, "cinema_list_scenes", "{}")));
    assert(listed.find("demo") != std::string::npos);

    // Mutate, then load restores the saved state (and is undoable).
    assert(!is_error(rpc(ps, call_msg(11, "cinema_reset", "{}"))));
    assert(persist_session.document().layers.empty());
    assert(!is_error(rpc(ps, call_msg(12, "cinema_load_scene", R"({"name":"demo"})"))));
    assert(persist_session.document().layers.size() == 2);
    assert(persist_session.document().layers[1].plate.seed == 42);
    assert(persist_session.document().lights.size() == 1);
    assert(persist_session.document().camera.zoom == 1.25F);
    assert(persist_session.document().params.fog.anisotropy == 0.55F);
    assert(persist_session.document().width == 96 && persist_session.document().height == 54);

    assert(!is_error(rpc(ps, call_msg(13, "cinema_undo", "{}"))));  // load is undoable
    assert(persist_session.document().layers.empty());
    assert(!is_error(rpc(ps, call_msg(14, "cinema_redo", "{}"))));
    assert(persist_session.document().layers.size() == 2);

    // Corrupt file is rejected; in-memory scene unchanged.
    {
        std::ofstream bad(scenes / "bad.json");
        bad << R"({"format":"engine-cinema-scene","version":1,"layers":[{"name":"x","depth01":9.0}]})";
    }
    assert(is_error(rpc(ps, call_msg(15, "cinema_load_scene", R"({"name":"bad"})"))));
    assert(persist_session.document().layers.size() == 2);  // unchanged

    // Missing scene.
    assert(is_error(rpc(ps, call_msg(16, "cinema_load_scene", R"({"name":"nope"})"))));

    fs::remove_all(scenes);

    // --- SVG authoring tools -------------------------------------------------
    SvgSession svg_session;
    ToolRegistry svg_registry;
    register_svg_tools(svg_registry, svg_session);
    Server svg_server(svg_registry, ServerOptions{});
    assert(!is_error(rpc(svg_server, call_msg(1, "cinema_create_svg",
        R"({"document_id":"test","svg":"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\" width=\"16\" height=\"16\"><rect id=\"tile\" width=\"16\" height=\"16\" fill=\"#000000\"/></svg>"})"))));
    assert(!is_error(rpc(svg_server, call_msg(2, "cinema_validate_svg",
        R"({"svg":"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\"><circle cx=\"8\" cy=\"8\" r=\"4\"/></svg>"})"))));
    assert(!is_error(rpc(svg_server, call_msg(3, "cinema_edit_svg",
        R"({"document_id":"test","operations":[{"selector":"#tile","attribute":"fill","value":"#ff0000"}]})"))));
    const std::string edited_svg = first_text(rpc(svg_server, call_msg(4, "cinema_get_svg_source",
        R"({"document_id":"test"})")));
    assert(edited_svg.find("#ff0000") != std::string::npos);
    assert(!is_error(rpc(svg_server, call_msg(5, "cinema_svg_undo", R"({"document_id":"test"})"))));
    const std::string undone_svg = first_text(rpc(svg_server, call_msg(6, "cinema_get_svg_source",
        R"({"document_id":"test"})")));
    assert(undone_svg.find("#000000") != std::string::npos);
    assert(is_error(rpc(svg_server, call_msg(7, "cinema_create_svg",
        R"({"document_id":"hostile","svg":"<svg xmlns=\"http://www.w3.org/2000/svg\"><script/></svg>"})"))));

    // --- svgpp2 raster preview ------------------------------------------------
    ToolRegistry preview_registry;
    register_svg_preview_tool(preview_registry);
    Server preview_server(preview_registry, ServerOptions{});
    const Json preview = rpc(preview_server, call_msg(1, "cinema_rasterize_svg",
        R"({"svg":"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\"><rect width=\"16\" height=\"16\" fill=\"#336699\"/></svg>","width":16,"height":16})"));
    assert(!is_error(preview));
    assert(result_of(preview).find("content")->size() == 2);
    assert(result_of(preview).find("content")->items()[1].find("mimeType")->as_string() == "image/png");
    assert(result_of(preview).find("content")->items()[1].find("text")->as_string().find("\"renderer\":\"svgpp2 v1.2\"") != std::string::npos);

    const Json rejected_transform = rpc(preview_server, call_msg(2, "cinema_rasterize_svg",
        R"({"svg":"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 16 16\"><g transform=\"translate(1 1)\"><rect width=\"4\" height=\"4\"/></g></svg>","width":16,"height":16})"));
    assert(is_error(rejected_transform)); // unsupported transforms fail closed

    std::cout << "MCP_PASS\n";
    return 0;
}
