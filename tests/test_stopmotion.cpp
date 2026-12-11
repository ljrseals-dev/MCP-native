// Standalone test for the stopmotion toolset. Needs only engine-mcp (json + server), no cinema engine.
#include "engine/mcp/json.hpp"
#include "engine/mcp/server.hpp"
#include "engine/mcp/stopmotion_tools.hpp"

#include <cassert>
#include <iostream>
#include <string>

using namespace engine::mcp;

namespace {

Json parse_ok(const std::string& s) {
    std::string err;
    const std::optional<Json> j = Json::parse(s, &err);
    assert(j.has_value());
    return *j;
}
Json rpc(Server& server, const std::string& message) {
    const std::optional<std::string> r = server.handle_message(message);
    assert(r.has_value());
    return parse_ok(*r);
}
std::string call_msg(int id, const std::string& tool, const std::string& args) {
    return R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":"tools/call","params":{"name":")" + tool +
           R"(","arguments":)" + args + "}}";
}
const Json& result_of(const Json& r) {
    const Json* x = r.find("result");
    assert(x != nullptr);
    return *x;
}
bool is_error(const Json& r) { return result_of(r).find("isError")->as_bool(); }
Json payload(const Json& r) {
    return parse_ok(result_of(r).find("content")->items()[0].find("text")->as_string());
}

} // namespace

int main() {
    ToolRegistry reg;
    register_stopmotion_tools(reg);
    assert(reg.tools().size() == 4);
    for (const Tool& t : reg.tools()) assert(t.access == Access::Read && t.toolset == "stopmotion");

    ServerOptions opts;
    opts.allow_write = false;    // pure-compute tools must still work read-only
    opts.allow_execute = false;
    Server server(reg, opts);

    // --- space: 5*4*4*4*4*2 = 2560
    Json space = payload(rpc(server, call_msg(1, "stopmotion_space", "{}")));
    assert(space.find("combinations")->as_number() == 2560.0);
    assert(space.find("within_local_search_cap")->as_bool());
    assert(space.find("genes")->find("material")->size() == 5);

    // --- prompt: first-frame vs next-frame wording, defaults, validation
    Json p1 = payload(rpc(server, call_msg(2, "stopmotion_prompt", R"({"selection":{"material":"felt"},"action":"the fox lifts its paw"})")));
    const std::string prompt = p1.find("prompt")->as_string();
    assert(prompt.find("next single frame of this felt stop-motion") != std::string::npos);
    assert(prompt.find("the fox lifts its paw") != std::string::npos);
    assert(prompt.find("no motion blur") != std::string::npos);
    Json p0 = payload(rpc(server, call_msg(3, "stopmotion_prompt", R"({"frame_index":0})")));
    assert(p0.find("prompt")->as_string().find("opening frame") != std::string::npos);
    assert(is_error(rpc(server, call_msg(4, "stopmotion_prompt", R"({"selection":{"material":"glass"}})"))));
    assert(is_error(rpc(server, call_msg(5, "stopmotion_prompt", R"({"selection":{"mood":"sad"}})"))));
    assert(is_error(rpc(server, call_msg(6, "stopmotion_prompt", R"({"space":{"mood":["a"]}})"))));

    // --- search: exhaustive, deterministic, ranked
    Json s = payload(rpc(server, call_msg(7, "stopmotion_search", R"({"top_k":5})")));
    assert(s.find("evaluated")->as_number() == 2560.0 && s.find("exhaustive")->as_bool());
    const Json& ranked = *s.find("ranked");
    assert(ranked.size() == 5);
    assert(ranked.items()[0].find("rank")->as_number() == 1.0);
    for (std::size_t i = 1; i < ranked.size(); ++i) {
        assert(ranked.items()[i - 1].find("score")->as_number() >= ranked.items()[i].find("score")->as_number());
    }
    // Best by the priors is the max-prior value of each gene: 3+3+3+3+3+2 = 17.
    assert(ranked.items()[0].find("score")->as_number() == 17.0);
    assert(ranked.items()[0].find("selection")->find("material")->as_string() == "handmade clay");
    assert(s.dump() == payload(rpc(server, call_msg(8, "stopmotion_search", R"({"top_k":5})"))).dump());

    // Custom weights override priors; a high weight on LEGO wins.
    Json w = payload(rpc(server, call_msg(9, "stopmotion_search",
        R"({"top_k":1,"weights":{"material":{"LEGO":100}}})")));
    assert(w.find("ranked")->items()[0].find("selection")->find("material")->as_string() == "LEGO");

    // No priors + no weights: every score is 0, ties keep grid order (first value of each gene).
    Json z = payload(rpc(server, call_msg(10, "stopmotion_search", R"({"top_k":1,"use_default_priors":false})")));
    assert(z.find("ranked")->items()[0].find("score")->as_number() == 0.0);
    assert(z.find("ranked")->items()[0].find("selection")->find("camera")->as_string() == "locked-off tripod");

    // Pinning genes shrinks the grid: 1*4*1*4*4*2 = 128
    Json f = payload(rpc(server, call_msg(11, "stopmotion_search",
        R"({"fixed":{"material":"handmade clay","lighting":"warm tungsten glow"},"top_k":1})")));
    assert(f.find("evaluated")->as_number() == 128.0);
    assert(is_error(rpc(server, call_msg(12, "stopmotion_search", R"({"fixed":{"material":"glass"}})"))));
    assert(is_error(rpc(server, call_msg(13, "stopmotion_search", R"({"weights":{"material":{"glass":1}}})"))));
    assert(is_error(rpc(server, call_msg(14, "stopmotion_search", R"({"top_k":0})"))));  // schema minimum

    // Cap: 7 genes' worth is impossible, so build an oversized grid from 64-value genes.
    {
        std::string big = R"({"space":{)";
        const char* genes[] = {"material", "motion_law", "lighting", "camera"};
        for (int g = 0; g < 4; ++g) {
            big += std::string(g ? "," : "") + "\"" + genes[g] + "\":[";
            for (int v = 0; v < 64; ++v) big += std::string(v ? "," : "") + "\"v" + std::to_string(v) + "\"";
            big += "]";
        }
        big += "}}";  // 64^4 * 4 * 2 = way over the cap
        assert(is_error(rpc(server, call_msg(15, "stopmotion_search", big))));
        Json sp = payload(rpc(server, call_msg(16, "stopmotion_space", big)));
        assert(!sp.find("within_local_search_cap")->as_bool());
    }

    // --- frame plan
    Json plan = payload(rpc(server, call_msg(17, "stopmotion_frame_plan",
        R"({"frames":4,"base_seed":100,"beats":["step left","step right"]})")));
    const Json& frames = *plan.find("frames");
    assert(frames.size() == 4 && plan.find("frame_count")->as_number() == 4.0);
    assert(frames.items()[0].find("seed")->as_number() == 100.0 && frames.items()[3].find("seed")->as_number() == 103.0);
    assert(frames.items()[0].find("references")->size() == 0);
    assert(frames.items()[1].find("references")->size() == 1);
    assert(frames.items()[3].find("references")->size() == 2);
    assert(frames.items()[3].find("references")->items()[1].as_number() == 2.0);
    assert(frames.items()[2].find("prompt")->as_string().find("step left") != std::string::npos);   // beat 2 % 2 == 0
    assert(frames.items()[3].find("prompt")->as_string().find("step right") != std::string::npos);
    assert(frames.items()[0].find("prompt")->as_string().find("opening frame") != std::string::npos);
    assert(frames.items()[0].find("asset_url") == nullptr);  // off unless asked
    assert(is_error(rpc(server, call_msg(18, "stopmotion_frame_plan", R"({"frames":241})"))));  // schema maximum
    assert(is_error(rpc(server, call_msg(19, "stopmotion_frame_plan", R"({"extra":1})"))));      // additionalProperties
    // --- texture URLs (free-API variant only)
    Json tp = payload(rpc(server, call_msg(20, "stopmotion_frame_plan",
        R"({"frames":2,"base_seed":7,"include_texture_urls":true,"texture_width":256,"texture_height":512})")));
    const std::string url = tp.find("frames")->items()[1].find("asset_url")->as_string();
    assert(url.rfind("https://image.pollinations.ai/prompt/", 0) == 0);
    assert(url.find("?width=256&height=512&nologo=true&seed=8") != std::string::npos);
    assert(url.find(' ') == std::string::npos && url.find(',') == std::string::npos);  // fully encoded

    std::cout << "STOPMOTION_PASS\n";
    return 0;
}
