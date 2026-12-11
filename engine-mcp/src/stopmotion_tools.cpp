#include "engine/mcp/stopmotion_tools.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace engine::mcp {

namespace {

// ---------------------------------------------------------------------------
// Search space
// ---------------------------------------------------------------------------
using Gene = std::pair<std::string, std::vector<std::string>>;
using Space = std::vector<Gene>;  // fixed gene order
using Selection = std::map<std::string, std::string>;

constexpr std::size_t kMaxValuesPerGene = 64;
constexpr std::size_t kMaxValueLength = 120;

Space default_space() {
    return {
        {"material", {"handmade clay", "plasticine", "felt", "LEGO", "stone"}},
        {"motion_law",
         {"advance by exactly one small discrete step", "hold pose for two frames", "squash on contact",
          "overlap slightly on the follow-through"}},
        {"lighting",
         {"soft volumetric studio lighting", "harsh directional key light", "warm tungsten glow",
          "cool moonlight from a single window"}},
        {"camera", {"locked-off tripod", "slight low-angle", "macro lens with tilt-shift", "slow dolly-in"}},
        {"tactile_cue",
         {"visible fingerprints in the clay", "tiny surface scratches", "dust specks on the set",
          "slight color bleed between clay parts"}},
        {"frame_rate_feel", {"stop-motion on twos (12fps)", "stop-motion on ones (24fps)"}},
    };
}

// Starting priors for the default values. These are editorial guesses, not measurements:
// override them with the `weights` argument once a real evaluator has scored frames.
double default_prior(const std::string& gene, const std::string& value) {
    static const std::map<std::string, double> priors = {
        {"material\x1f" "handmade clay", 3}, {"material\x1f" "plasticine", 2}, {"material\x1f" "felt", 1},
        {"motion_law\x1f" "advance by exactly one small discrete step", 3},
        {"motion_law\x1f" "overlap slightly on the follow-through", 2},
        {"motion_law\x1f" "squash on contact", 2}, {"motion_law\x1f" "hold pose for two frames", 1},
        {"lighting\x1f" "soft volumetric studio lighting", 3}, {"lighting\x1f" "warm tungsten glow", 2},
        {"lighting\x1f" "harsh directional key light", 2},
        {"lighting\x1f" "cool moonlight from a single window", 1},
        {"camera\x1f" "locked-off tripod", 3}, {"camera\x1f" "macro lens with tilt-shift", 2},
        {"camera\x1f" "slight low-angle", 1},
        {"tactile_cue\x1f" "visible fingerprints in the clay", 3}, {"tactile_cue\x1f" "tiny surface scratches", 2},
        {"tactile_cue\x1f" "dust specks on the set", 2},
        {"tactile_cue\x1f" "slight color bleed between clay parts", 1},
        {"frame_rate_feel\x1f" "stop-motion on twos (12fps)", 2},
        {"frame_rate_feel\x1f" "stop-motion on ones (24fps)", 1},
    };
    const auto it = priors.find(gene + "\x1f" + value);
    return it == priors.end() ? 0.0 : it->second;
}

[[nodiscard]] bool is_known_gene(const std::string& name) {
    for (const Gene& g : default_space()) {
        if (g.first == name) return true;
    }
    return false;
}

// `node` may be null (use defaults). Genes not mentioned keep their default values.
[[nodiscard]] std::string parse_space(const Json* node, Space* out) {
    *out = default_space();
    if (node == nullptr || node->is_null()) return {};
    if (!node->is_object()) return "space must be an object mapping gene name to an array of strings";
    for (std::size_t i = 0; i < node->size(); ++i) {
        const std::string& key = node->keys()[i];
        const Json& values = node->items()[i];
        if (!is_known_gene(key)) {
            return "unknown gene '" + key +
                   "' (allowed: material, motion_law, lighting, camera, tactile_cue, frame_rate_feel)";
        }
        if (!values.is_array() || values.size() == 0 || values.size() > kMaxValuesPerGene) {
            return "gene '" + key + "' needs an array of 1 to 64 strings";
        }
        std::vector<std::string> parsed;
        for (const Json& v : values.items()) {
            if (!v.is_string() || v.as_string().empty() || v.as_string().size() > kMaxValueLength) {
                return "gene '" + key + "' values must be non-empty strings of at most 120 characters";
            }
            if (std::find(parsed.begin(), parsed.end(), v.as_string()) != parsed.end()) {
                return "gene '" + key + "' has a duplicate value '" + v.as_string() + "'";
            }
            parsed.push_back(v.as_string());
        }
        for (Gene& g : *out) {
            if (g.first == key) g.second = std::move(parsed);
        }
    }
    return {};
}

[[nodiscard]] std::uint64_t combination_count(const Space& space) {
    std::uint64_t n = 1;
    for (const Gene& g : space) {
        n *= static_cast<std::uint64_t>(g.second.size());
        if (n > 1000000000ULL) return n;  // far past the cap; stop before overflow can matter
    }
    return n;
}

[[nodiscard]] const Gene* find_gene(const Space& space, const std::string& name) {
    for (const Gene& g : space) {
        if (g.first == name) return &g;
    }
    return nullptr;
}

// Missing genes default to their first value. Present values must belong to the space.
[[nodiscard]] std::string parse_selection(const Json* node, const Space& space, Selection* out) {
    out->clear();
    for (const Gene& g : space) (*out)[g.first] = g.second.front();
    if (node == nullptr || node->is_null()) return {};
    if (!node->is_object()) return "selection must be an object mapping gene name to a string";
    for (std::size_t i = 0; i < node->size(); ++i) {
        const std::string& key = node->keys()[i];
        const Json& v = node->items()[i];
        const Gene* g = find_gene(space, key);
        if (g == nullptr) return "unknown gene '" + key + "'";
        if (!v.is_string()) return "selection value for '" + key + "' must be a string";
        if (std::find(g->second.begin(), g->second.end(), v.as_string()) == g->second.end()) {
            return "value '" + v.as_string() + "' is not in the space for gene '" + key + "'";
        }
        (*out)[key] = v.as_string();
    }
    return {};
}

Json selection_json(const Space& space, const Selection& sel) {
    Json j = Json::object();
    for (const Gene& g : space) j.set(g.first, sel.at(g.first));
    return j;
}

Json space_json(const Space& space) {
    Json j = Json::object();
    for (const Gene& g : space) {
        Json a = Json::array();
        for (const std::string& v : g.second) a.push(v);
        j.set(g.first, std::move(a));
    }
    return j;
}

// ---------------------------------------------------------------------------
// Prompt template
// ---------------------------------------------------------------------------
std::string build_prompt(const Selection& s, std::size_t frame_index, const std::string& action) {
    const std::string& material = s.at("material");
    std::string out;
    if (frame_index == 0) {
        out = "Create the opening frame of this " + material +
              " stop-motion animation. This frame establishes the scene and the character identity that every "
              "later frame must keep.";
    } else {
        out = "Create the next single frame of this " + material +
              " stop-motion animation. The first reference is the original scene and identity anchor; the "
              "second reference is the previous frame. Motion law: " + s.at("motion_law") + ".";
    }
    if (!action.empty()) out += " Action for this frame: " + action + ".";
    out += " Lighting: " + s.at("lighting") + ". Camera: " + s.at("camera") + ". Tactile detail: " +
           s.at("tactile_cue") + ". Timing feel: " + s.at("frame_rate_feel") + ".";
    out += " Make a real three-dimensional " + material +
           " animation frame with handmade tactile detail. A single image, no split panels, no text, no "
           "duplicates, no added objects, no motion blur.";
    return out;
}

// Same URL shape as cinema_generate_texture. The URL is constructed, never fetched.
std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        }
    }
    return out;
}

std::string texture_url(const std::string& prompt, std::uint32_t width, std::uint32_t height, std::uint64_t seed) {
    return "https://image.pollinations.ai/prompt/" + url_encode(prompt) + "?width=" + std::to_string(width) +
           "&height=" + std::to_string(height) + "&nologo=true&seed=" + std::to_string(seed);
}

// ---------------------------------------------------------------------------
// Scoring + exhaustive enumeration
// ---------------------------------------------------------------------------
using WeightMap = std::map<std::string, double>;  // gene + 0x1f + value -> weight

[[nodiscard]] std::string parse_weights(const Json* node, const Space& space, WeightMap* out) {
    out->clear();
    if (node == nullptr || node->is_null()) return {};
    if (!node->is_object()) return "weights must be an object: gene -> { value -> number }";
    for (std::size_t i = 0; i < node->size(); ++i) {
        const std::string& gene = node->keys()[i];
        const Gene* g = find_gene(space, gene);
        if (g == nullptr) return "weights: unknown gene '" + gene + "'";
        const Json& inner = node->items()[i];
        if (!inner.is_object()) return "weights for '" + gene + "' must be an object of value -> number";
        for (std::size_t k = 0; k < inner.size(); ++k) {
            const std::string& value = inner.keys()[k];
            if (std::find(g->second.begin(), g->second.end(), value) == g->second.end()) {
                return "weights: '" + value + "' is not a value of gene '" + gene + "'";
            }
            if (!inner.items()[k].is_number()) return "weights: '" + value + "' must map to a number";
            (*out)[gene + "\x1f" + value] = inner.items()[k].as_number();
        }
    }
    return {};
}

double weight_of(const WeightMap& custom, bool use_priors, const std::string& gene, const std::string& value) {
    const auto it = custom.find(gene + "\x1f" + value);
    if (it != custom.end()) return it->second;
    return use_priors ? default_prior(gene, value) : 0.0;
}

// Pins genes to a single value (the `fixed` argument).
[[nodiscard]] std::string apply_fixed(const Json* node, Space* space) {
    if (node == nullptr || node->is_null()) return {};
    if (!node->is_object()) return "fixed must be an object mapping gene name to a string";
    for (std::size_t i = 0; i < node->size(); ++i) {
        const std::string& key = node->keys()[i];
        const Json& v = node->items()[i];
        if (!v.is_string()) return "fixed value for '" + key + "' must be a string";
        bool found = false;
        for (Gene& g : *space) {
            if (g.first != key) continue;
            found = true;
            if (std::find(g.second.begin(), g.second.end(), v.as_string()) == g.second.end()) {
                return "fixed value '" + v.as_string() + "' is not in the space for gene '" + key + "'";
            }
            g.second = {v.as_string()};
        }
        if (!found) return "unknown gene '" + key + "'";
    }
    return {};
}

Selection selection_at(const Space& space, std::uint64_t index) {
    Selection sel;
    // Last gene varies fastest, like nested loops in gene order.
    for (std::size_t i = space.size(); i-- > 0;) {
        const std::uint64_t n = space[i].second.size();
        sel[space[i].first] = space[i].second[static_cast<std::size_t>(index % n)];
        index /= n;
    }
    return sel;
}

// ---------------------------------------------------------------------------
// Schema builders
// ---------------------------------------------------------------------------
Json prop(const char* type, const char* description) {
    Json p = Json::object();
    p.set("type", type);
    p.set("description", description);
    return p;
}
Json num_prop(const char* description, double lo, double hi, bool integer = false) {
    Json p = prop(integer ? "integer" : "number", description);
    p.set("minimum", lo);
    p.set("maximum", hi);
    return p;
}
Json schema(Json props) {
    Json s = Json::object();
    s.set("type", "object");
    s.set("properties", std::move(props));
    s.set("required", Json::array());
    s.set("additionalProperties", false);
    return s;
}
Json space_prop() {
    return prop("object",
                "Optional override: gene name -> array of string values. Genes: material, motion_law, lighting, "
                "camera, tactile_cue, frame_rate_feel. Unmentioned genes keep their defaults.");
}
Json selection_prop() {
    return prop("object", "gene name -> chosen value (must be in the space). Missing genes use their first value.");
}

ToolResult json_result(const Json& j) { return ToolResult::text(j.dump()); }

} // namespace

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------
void register_stopmotion_tools(ToolRegistry& registry) {
    const auto add = [&](const char* name, const char* description, Json input,
                         std::function<ToolResult(const Json&)> handler) {
        Tool t;
        t.toolset = "stopmotion";
        t.name = name;
        t.description = description;
        t.input_schema = std::move(input);
        t.access = Access::Read;
        t.handler = std::move(handler);
        (void)registry.add(std::move(t));
    };

    // -- stopmotion_space -----------------------------------------------------
    {
        Json p = Json::object();
        p.set("space", space_prop());
        add("stopmotion_space",
            "Show the stop-motion prompt grid: genes, values, the Cartesian-product size, and the same grid as a "
            "plain JSON object you can hand to an external exhaustive-search tool. Offline and deterministic.",
            schema(std::move(p)), [](const Json& a) {
                Space space;
                if (const std::string err = parse_space(a.find("space"), &space); !err.empty()) {
                    return ToolResult::error(err);
                }
                const std::uint64_t total = combination_count(space);
                Json out = Json::object();
                out.set("genes", space_json(space));
                out.set("combinations", static_cast<double>(total));
                out.set("within_local_search_cap", total <= kMaxStopmotionCombinations);
                out.set("local_search_cap", static_cast<double>(kMaxStopmotionCombinations));
                out.set("example_prompt", [&] {
                    Selection first;
                    for (const Gene& g : space) first[g.first] = g.second.front();
                    return build_prompt(first, 1, "");
                }());
                return json_result(out);
            });
    }

    // -- stopmotion_prompt ----------------------------------------------------
    {
        Json p = Json::object();
        p.set("space", space_prop());
        p.set("selection", selection_prop());
        Json action_schema = prop("string", "Optional action for this frame, appended to the prompt");
        action_schema.set("maxLength", 300);
        p.set("action", std::move(action_schema));
        p.set("frame_index", num_prop("Frame index; 0 builds the opening-frame wording", 0, 100000, true));
        add("stopmotion_prompt", "Build one stop-motion frame prompt from a gene selection.", schema(std::move(p)),
            [](const Json& a) {
                Space space;
                if (const std::string err = parse_space(a.find("space"), &space); !err.empty()) {
                    return ToolResult::error(err);
                }
                Selection sel;
                if (const std::string err = parse_selection(a.find("selection"), space, &sel); !err.empty()) {
                    return ToolResult::error(err);
                }
                std::string action;
                if (const Json* x = a.find("action"); x != nullptr) action = x->as_string();
                std::size_t index = 1;
                if (const Json* x = a.find("frame_index"); x != nullptr) index = static_cast<std::size_t>(x->as_number());
                Json out = Json::object();
                out.set("selection", selection_json(space, sel));
                out.set("prompt", build_prompt(sel, index, action));
                return json_result(out);
            });
    }

    // -- stopmotion_search ----------------------------------------------------
    {
        Json p = Json::object();
        p.set("space", space_prop());
        p.set("fixed", prop("object", "Pin genes to one value: gene name -> value. Shrinks the grid for a first pass."));
        p.set("weights",
              prop("object", "Per-value scores from your evaluator: gene -> { value -> number }. Overrides the priors."));
        p.set("use_default_priors", prop("boolean", "Add built-in starting priors where no weight is given (default true)"));
        p.set("top_k", num_prop("How many ranked combinations to return", 1, 50, true));
        add("stopmotion_search",
            "Exhaustively enumerate every combination of the grid (no sampling, capped at 200000) and rank by a "
            "weighted sum of per-value weights. Ties keep grid order. The objective is a transparent proxy, not a "
            "visual judge: supply weights from a real evaluator for meaningful rankings.",
            schema(std::move(p)), [](const Json& a) {
                Space space;
                if (const std::string err = parse_space(a.find("space"), &space); !err.empty()) {
                    return ToolResult::error(err);
                }
                if (const std::string err = apply_fixed(a.find("fixed"), &space); !err.empty()) {
                    return ToolResult::error(err);
                }
                WeightMap custom;
                if (const std::string err = parse_weights(a.find("weights"), space, &custom); !err.empty()) {
                    return ToolResult::error(err);
                }
                bool use_priors = true;
                if (const Json* x = a.find("use_default_priors"); x != nullptr) use_priors = x->as_bool(true);
                std::size_t top_k = 10;
                if (const Json* x = a.find("top_k"); x != nullptr) top_k = static_cast<std::size_t>(x->as_number());

                const std::uint64_t total = combination_count(space);
                if (total > kMaxStopmotionCombinations) {
                    return ToolResult::error("grid has " + std::to_string(total) + " combinations; the local cap is " +
                                             std::to_string(kMaxStopmotionCombinations) +
                                             ". Pin genes with `fixed` or shrink `space`.");
                }

                std::vector<std::pair<double, std::uint64_t>> scored;
                scored.reserve(static_cast<std::size_t>(total));
                for (std::uint64_t i = 0; i < total; ++i) {
                    const Selection sel = selection_at(space, i);
                    double score = 0.0;
                    for (const Gene& g : space) score += weight_of(custom, use_priors, g.first, sel.at(g.first));
                    scored.emplace_back(score, i);
                }
                const std::size_t keep = std::min<std::size_t>(top_k, scored.size());
                std::partial_sort(scored.begin(), scored.begin() + static_cast<std::ptrdiff_t>(keep), scored.end(),
                                  [](const auto& x, const auto& y) {
                                      return x.first != y.first ? x.first > y.first : x.second < y.second;
                                  });

                Json ranked = Json::array();
                for (std::size_t r = 0; r < keep; ++r) {
                    const Selection sel = selection_at(space, scored[r].second);
                    Json e = Json::object();
                    e.set("rank", static_cast<double>(r + 1));
                    e.set("score", scored[r].first);
                    e.set("selection", selection_json(space, sel));
                    e.set("prompt", build_prompt(sel, 1, ""));
                    ranked.push(std::move(e));
                }
                Json out = Json::object();
                out.set("objective", "weighted_value_sum (proxy; not a visual judge)");
                out.set("evaluated", static_cast<double>(total));
                out.set("exhaustive", true);
                out.set("ranked", std::move(ranked));
                return json_result(out);
            });
    }

    // -- stopmotion_frame_plan ------------------------------------------------
    {
        Json p = Json::object();
        p.set("space", space_prop());
        p.set("selection", selection_prop());
        p.set("frames", num_prop("Number of frames to plan", 1, 240, true));
        p.set("base_seed", num_prop("Seed of frame 0; frame i uses base_seed + i (default 839120)", 0, 4294967295.0, true));
        Json beats_schema = prop("array", "Optional per-frame actions, cycled if shorter than `frames`");
        Json beat_item = Json::object();
        beat_item.set("type", "string");
        beat_item.set("maxLength", 300);
        beats_schema.set("items", std::move(beat_item));
        beats_schema.set("maxItems", 240);
        p.set("beats", std::move(beats_schema));
        p.set("include_texture_urls",
              prop("boolean", "Add a keyless Pollinations image URL per frame (constructed, not fetched)"));
        p.set("texture_width", num_prop("Texture width in pixels", 256, 1024, true));
        p.set("texture_height", num_prop("Texture height in pixels", 256, 1024, true));
        add("stopmotion_frame_plan",
            "Emit a deterministic frame-by-frame JSON plan for an external image backend: per frame an index, seed, "
            "prompt, and the indices of the reference frames (0 = identity anchor, i-1 = previous frame).",
            schema(std::move(p)), [](const Json& a) {
                Space space;
                if (const std::string err = parse_space(a.find("space"), &space); !err.empty()) {
                    return ToolResult::error(err);
                }
                Selection sel;
                if (const std::string err = parse_selection(a.find("selection"), space, &sel); !err.empty()) {
                    return ToolResult::error(err);
                }
                std::size_t frames = 24;
                if (const Json* x = a.find("frames"); x != nullptr) frames = static_cast<std::size_t>(x->as_number());
                std::uint64_t base_seed = 839120;
                if (const Json* x = a.find("base_seed"); x != nullptr) base_seed = static_cast<std::uint64_t>(x->as_number());
                std::vector<std::string> beats;
                if (const Json* x = a.find("beats"); x != nullptr && x->is_array()) {
                    for (const Json& b : x->items()) {
                        if (!b.is_string()) return ToolResult::error("beats must be an array of strings");
                        beats.push_back(b.as_string());
                    }
                }
                bool with_urls = false;
                std::uint32_t tex_w = 512;
                std::uint32_t tex_h = 512;
                if (const Json* x = a.find("include_texture_urls"); x != nullptr) with_urls = x->as_bool();
                if (const Json* x = a.find("texture_width"); x != nullptr) tex_w = static_cast<std::uint32_t>(x->as_number());
                if (const Json* x = a.find("texture_height"); x != nullptr) tex_h = static_cast<std::uint32_t>(x->as_number());

                Json list = Json::array();
                for (std::size_t i = 0; i < frames; ++i) {
                    const std::string action = beats.empty() ? std::string() : beats[i % beats.size()];
                    const std::uint64_t seed = base_seed + i;
                    const std::string prompt = build_prompt(sel, i, action);
                    Json f = Json::object();
                    f.set("index", static_cast<double>(i));
                    f.set("seed", static_cast<double>(seed));
                    f.set("prompt", prompt);
                    Json refs = Json::array();
                    if (i >= 1) refs.push(0);
                    if (i >= 2) refs.push(static_cast<double>(i - 1));
                    f.set("references", std::move(refs));
                    if (with_urls) f.set("asset_url", texture_url(prompt, tex_w, tex_h, seed));
                    list.push(std::move(f));
                }
                Json out = Json::object();
                out.set("selection", selection_json(space, sel));
                out.set("frame_count", static_cast<double>(frames));
                out.set("frames", std::move(list));
                return json_result(out);
            });
    }
}

} // namespace engine::mcp
