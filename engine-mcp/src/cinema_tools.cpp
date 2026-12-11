#include "engine/mcp/cinema_tools.hpp"

#include "engine/mcp/encode.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <type_traits>

namespace engine::mcp {

using cinema::Frame;
using cinema::PlateSpec;

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------
void CinemaSession::commit(CinemaDocument next) {
    undo_.push_back(std::move(doc_));
    if (undo_.size() > kMaxUndoDepth) undo_.erase(undo_.begin());
    redo_.clear();
    doc_ = std::move(next);
}

bool CinemaSession::undo() {
    if (undo_.empty()) return false;
    redo_.push_back(std::move(doc_));
    doc_ = std::move(undo_.back());
    undo_.pop_back();
    return true;
}

bool CinemaSession::redo() {
    if (redo_.empty()) return false;
    undo_.push_back(std::move(doc_));
    doc_ = std::move(redo_.back());
    redo_.pop_back();
    return true;
}

namespace {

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
Json schema(Json props, std::initializer_list<const char*> required = {}) {
    Json s = Json::object();
    s.set("type", "object");
    s.set("properties", std::move(props));
    Json req = Json::array();
    for (const char* r : required) req.push(r);
    s.set("required", std::move(req));
    s.set("additionalProperties", false);
    return s;
}
Json name_prop() {
    Json p = prop("string", "Unique name within the scene");
    p.set("maxLength", 48);
    return p;
}
Json plate_schema() {
    Json p = Json::object();
    p.set("sky", prop("boolean", "Opaque gradient sky instead of a ridge silhouette"));
    p.set("moon", prop("boolean", "Crescent moon (sky plates)"));
    p.set("seed", num_prop("Noise seed", 0, 4294967295.0, true));
    p.set("height01", num_prop("Ridge height 0..1", 0, 1));
    p.set("hue_base", num_prop("Base hue (0..1 wraps)", -2, 2));
    p.set("hue_drift", num_prop("Hue change from top to bottom", -2, 2));
    p.set("saturation", num_prop("Saturation", 0, 1));
    p.set("value_top", num_prop("Brightness at the ridge crest / sky horizon", 0, 1));
    p.set("value_bottom", num_prop("Brightness at the bottom / sky top", 0, 1));
    p.set("noise_frequency", num_prop("Ridge wobble frequency", 0.1, 32));
    p.set("octaves", num_prop("Noise octaves", 1, 8, true));
    p.set("width", num_prop("Plate width in pixels", 16, 2048, true));
    p.set("height", num_prop("Plate height in pixels", 16, 2048, true));
    Json s = Json::object();
    s.set("type", "object");
    s.set("description", "Procedural plate settings; omitted fields keep their current values");
    s.set("properties", std::move(p));
    s.set("additionalProperties", false);
    return s;
}

// ---------------------------------------------------------------------------
// Argument readers (the server has already validated types and ranges)
// ---------------------------------------------------------------------------
void read_float(const Json& obj, const char* key, float& dst) {
    if (const Json* v = obj.find(key); v != nullptr && v->is_number()) dst = static_cast<float>(v->as_number());
}
void read_bool(const Json& obj, const char* key, bool& dst) {
    if (const Json* v = obj.find(key); v != nullptr && v->is_bool()) dst = v->as_bool();
}
void read_u32(const Json& obj, const char* key, std::uint32_t& dst) {
    if (const Json* v = obj.find(key); v != nullptr && v->is_number()) {
        dst = static_cast<std::uint32_t>(std::llround(v->as_number()));
    }
}
void read_plate(const Json* plate, PlateSpec& p) {
    if (plate == nullptr) return;
    read_bool(*plate, "sky", p.sky);
    read_bool(*plate, "moon", p.moon);
    read_u32(*plate, "seed", p.seed);
    read_float(*plate, "height01", p.height01);
    read_float(*plate, "hue_base", p.hue_base);
    read_float(*plate, "hue_drift", p.hue_drift);
    read_float(*plate, "saturation", p.saturation);
    read_float(*plate, "value_top", p.value_top);
    read_float(*plate, "value_bottom", p.value_bottom);
    read_float(*plate, "noise_frequency", p.noise_frequency);
    read_u32(*plate, "octaves", p.octaves);
    read_u32(*plate, "width", p.width);
    read_u32(*plate, "height", p.height);
}

Json plate_to_json(const PlateSpec& p) {
    Json j = Json::object();
    j.set("width", static_cast<double>(p.width));
    j.set("height", static_cast<double>(p.height));
    j.set("seed", static_cast<double>(p.seed));
    j.set("sky", p.sky);
    j.set("moon", p.moon);
    j.set("height01", static_cast<double>(p.height01));
    j.set("hue_base", static_cast<double>(p.hue_base));
    j.set("hue_drift", static_cast<double>(p.hue_drift));
    j.set("saturation", static_cast<double>(p.saturation));
    j.set("value_top", static_cast<double>(p.value_top));
    j.set("value_bottom", static_cast<double>(p.value_bottom));
    j.set("noise_frequency", static_cast<double>(p.noise_frequency));
    j.set("octaves", static_cast<double>(p.octaves));
    return j;
}

Json document_to_json(const CinemaDocument& d, const CinemaSession& s) {
    Json j = Json::object();
    j.set("width", static_cast<double>(d.width));
    j.set("height", static_cast<double>(d.height));
    Json layers = Json::array();
    for (const CinemaLayerSpec& l : d.layers) {
        Json e = Json::object();
        e.set("name", l.name);
        e.set("scroll_factor", static_cast<double>(l.scroll_factor));
        e.set("depth01", static_cast<double>(l.depth01));
        e.set("backplate", l.backplate);
        e.set("plate", plate_to_json(l.plate));
        layers.push(std::move(e));
    }
    j.set("layers", std::move(layers));
    Json lights = Json::array();
    for (const CinemaLightSpec& l : d.lights) {
        Json e = Json::object();
        e.set("name", l.name);
        e.set("x", static_cast<double>(l.light.position.x));
        e.set("y", static_cast<double>(l.light.position.y));
        e.set("z_m", static_cast<double>(l.light.position.z));
        Json c = Json::array();
        c.push(static_cast<double>(l.light.color.x));
        c.push(static_cast<double>(l.light.color.y));
        c.push(static_cast<double>(l.light.color.z));
        e.set("color", std::move(c));
        e.set("intensity", static_cast<double>(l.light.intensity));
        e.set("radius", static_cast<double>(l.light.radius));
        lights.push(std::move(e));
    }
    j.set("lights", std::move(lights));
    Json cam = Json::object();
    cam.set("x", static_cast<double>(d.camera.position_px.x));
    cam.set("y", static_cast<double>(d.camera.position_px.y));
    cam.set("zoom", static_cast<double>(d.camera.zoom));
    cam.set("height_m", static_cast<double>(d.camera.height_m));
    cam.set("focal_length_mm", static_cast<double>(d.camera.focal_length_mm));
    cam.set("sensor_height_mm", static_cast<double>(d.camera.sensor_height_mm));
    j.set("camera", std::move(cam));
    j.set("undo_depth", static_cast<double>(s.undo_depth()));
    j.set("redo_depth", static_cast<double>(s.redo_depth()));
    return j;
}

// ---------------------------------------------------------------------------
// Parameter table
// ---------------------------------------------------------------------------
using cinema::CinemaParams;

struct ParamDef {
    std::string name;
    double lo = 0.0, hi = 1.0;
    std::function<double(CinemaParams&)> get;
    std::function<void(CinemaParams&, double)> set;
};

template <typename Acc>
ParamDef field(std::string name, double lo, double hi, Acc acc) {
    ParamDef d;
    d.name = std::move(name);
    d.lo = lo;
    d.hi = hi;
    d.get = [acc](CinemaParams& p) { return static_cast<double>(acc(p)); };
    d.set = [acc](CinemaParams& p, double v) {
        using T = std::remove_reference_t<decltype(acc(p))>;
        if constexpr (std::is_same_v<T, bool>) acc(p) = v >= 0.5;
        else if constexpr (std::is_integral_v<T>) acc(p) = static_cast<T>(std::llround(v));
        else acc(p) = static_cast<T>(v);
    };
    return d;
}

const std::vector<ParamDef>& param_table() {
    static const std::vector<ParamDef> table = [] {
        std::vector<ParamDef> t;
        t.push_back(field("parallax.atmosphere_steps", 1, 64, [](CinemaParams& p) -> int& { return p.parallax.atmosphere_steps; }));
        t.push_back(field("parallax.color_levels", 2, 256, [](CinemaParams& p) -> int& { return p.parallax.color_levels; }));
        t.push_back(field("parallax.atmosphere_strength", 0, 1, [](CinemaParams& p) -> float& { return p.parallax.atmosphere_strength; }));
        t.push_back(field("lighting.ambient_r", 0, 4, [](CinemaParams& p) -> float& { return p.lighting.ambient.x; }));
        t.push_back(field("lighting.ambient_g", 0, 4, [](CinemaParams& p) -> float& { return p.lighting.ambient.y; }));
        t.push_back(field("lighting.ambient_b", 0, 4, [](CinemaParams& p) -> float& { return p.lighting.ambient.z; }));
        t.push_back(field("lighting.wrap", 0, 2, [](CinemaParams& p) -> float& { return p.lighting.wrap; }));
        t.push_back(field("lighting.pixels_per_meter", 1, 64, [](CinemaParams& p) -> float& { return p.lighting.pixels_per_meter; }));
        t.push_back(field("lighting.depth_range_m", 1, 500, [](CinemaParams& p) -> float& { return p.lighting.depth_range_m; }));
        t.push_back(field("fog.density", 0, 10, [](CinemaParams& p) -> float& { return p.fog.density; }));
        t.push_back(field("fog.anisotropy", 0, 0.95, [](CinemaParams& p) -> float& { return p.fog.anisotropy; }));
        t.push_back(field("fog.multiple_scatter", 0, 2, [](CinemaParams& p) -> float& { return p.fog.multiple_scatter; }));
        t.push_back(field("fog.attenuation_distance_m", 1, 500, [](CinemaParams& p) -> float& { return p.fog.attenuation_distance_m; }));
        t.push_back(field("fog.base_height_m", -50, 50, [](CinemaParams& p) -> float& { return p.fog.base_height_m; }));
        t.push_back(field("fog.height_falloff_m", 0.1, 200, [](CinemaParams& p) -> float& { return p.fog.height_falloff_m; }));
        t.push_back(field("fog.light_gain", 0, 50, [](CinemaParams& p) -> float& { return p.fog.light_gain; }));
        t.push_back(field("fog.steps", 1, 256, [](CinemaParams& p) -> std::uint32_t& { return p.fog.steps; }));
        t.push_back(field("bloom.threshold", 0, 0.99, [](CinemaParams& p) -> float& { return p.bloom.threshold; }));
        t.push_back(field("bloom.intensity", 0, 5, [](CinemaParams& p) -> float& { return p.bloom.intensity; }));
        t.push_back(field("bloom.anamorphic_ratio", 0, 0.99, [](CinemaParams& p) -> float& { return p.bloom.anamorphic_ratio; }));
        t.push_back(field("bloom.radius", 1, 64, [](CinemaParams& p) -> std::uint32_t& { return p.bloom.radius; }));
        t.push_back(field("dof.focus_distance_m", 0, 500, [](CinemaParams& p) -> float& { return p.dof.focus_distance_m; }));
        t.push_back(field("dof.focal_range_m", 0, 100, [](CinemaParams& p) -> float& { return p.dof.focal_range_m; }));
        t.push_back(field("dof.max_blur_px", 0, 32, [](CinemaParams& p) -> float& { return p.dof.max_blur_px; }));
        t.push_back(field("dof.taps", 1, 64, [](CinemaParams& p) -> std::uint32_t& { return p.dof.taps; }));
        t.push_back(field("system_g.bend", -2, 2, [](CinemaParams& p) -> float& { return p.system_g.bend; }));
        t.push_back(field("system_g.yaw", -1.2, 1.2, [](CinemaParams& p) -> float& { return p.system_g.yaw; }));
        t.push_back(field("system_g.pitch", -1.2, 1.2, [](CinemaParams& p) -> float& { return p.system_g.pitch; }));
        t.push_back(field("system_g.focal", 0.5, 10, [](CinemaParams& p) -> float& { return p.system_g.focal; }));
        t.push_back(field("system_g.shade_min", 0, 2, [](CinemaParams& p) -> float& { return p.system_g.shade_min; }));
        t.push_back(field("system_g.shade_max", 0, 3, [](CinemaParams& p) -> float& { return p.system_g.shade_max; }));
        t.push_back(field("system_g.block_size", 1, 64, [](CinemaParams& p) -> std::uint32_t& { return p.system_g.block_size; }));
        t.push_back(field("grain.intensity", 0, 1, [](CinemaParams& p) -> float& { return p.grain.intensity; }));
        t.push_back(field("frame_index", 0, 1e9, [](CinemaParams& p) -> std::uint32_t& { return p.frame_index; }));
        t.push_back(field("enable_fog", 0, 1, [](CinemaParams& p) -> bool& { return p.enable_fog; }));
        t.push_back(field("enable_bloom", 0, 1, [](CinemaParams& p) -> bool& { return p.enable_bloom; }));
        t.push_back(field("enable_dof", 0, 1, [](CinemaParams& p) -> bool& { return p.enable_dof; }));
        t.push_back(field("enable_system_g", 0, 1, [](CinemaParams& p) -> bool& { return p.enable_system_g; }));
        t.push_back(field("enable_grain", 0, 1, [](CinemaParams& p) -> bool& { return p.enable_grain; }));
        return t;
    }();
    return table;
}

const ParamDef* find_param(const std::string& name) {
    for (const ParamDef& d : param_table()) {
        if (d.name == name) return &d;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Rendering helper
// ---------------------------------------------------------------------------
std::vector<std::uint8_t> frame_to_rgb8(const Frame& f, std::uint32_t out_w, std::uint32_t& out_h) {
    out_w = std::clamp<std::uint32_t>(out_w, 1, f.width());
    out_h = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(f.height()) * out_w / f.width()));
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(out_w) * out_h * 3U);
    for (std::uint32_t y = 0; y < out_h; ++y) {
        const std::uint32_t y0 = static_cast<std::uint32_t>(static_cast<std::uint64_t>(y) * f.height() / out_h);
        const std::uint32_t y1 = std::max(y0 + 1, static_cast<std::uint32_t>(static_cast<std::uint64_t>(y + 1) * f.height() / out_h));
        for (std::uint32_t x = 0; x < out_w; ++x) {
            const std::uint32_t x0 = static_cast<std::uint32_t>(static_cast<std::uint64_t>(x) * f.width() / out_w);
            const std::uint32_t x1 = std::max(x0 + 1, static_cast<std::uint32_t>(static_cast<std::uint64_t>(x + 1) * f.width() / out_w));
            cinema::Vec3 acc{};
            for (std::uint32_t sy = y0; sy < std::min(y1, f.height()); ++sy) {
                for (std::uint32_t sx = x0; sx < std::min(x1, f.width()); ++sx) acc += f.at(sx, sy);
            }
            acc = acc / static_cast<float>((std::min(y1, f.height()) - y0) * (std::min(x1, f.width()) - x0));
            const auto b = [](float v) {
                return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0F, 1.0F) * 255.0F));
            };
            const std::size_t i = (static_cast<std::size_t>(y) * out_w + x) * 3U;
            rgb[i] = b(acc.x);
            rgb[i + 1] = b(acc.y);
            rgb[i + 2] = b(acc.z);
        }
    }
    return rgb;
}

std::string hex64(std::uint64_t v) {
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

ToolResult render_tool(CinemaSession& session, const Json& args) {
    const CinemaDocument& d = session.document();
    if (d.layers.empty()) return ToolResult::error("scene has no layers; add one with cinema_set_layer");
    std::string stage_name = "final";
    if (const Json* s = args.find("stage"); s != nullptr) stage_name = s->as_string();
    std::size_t stage = cinema::kStageCount;
    for (std::size_t i = 0; i < cinema::kStageCount; ++i) {
        if (cinema::kStageNames[i] == stage_name) stage = i;
    }
    if (stage == cinema::kStageCount) return ToolResult::error("unknown stage '" + stage_name + "'");
    std::uint32_t max_w = 256;
    read_u32(args, "max_width", max_w);
    bool save = false;
    read_bool(args, "save_ppm", save);
    if (save && session.output_dir().empty()) {
        return ToolResult::error("cannot save: server was started without an output directory (--out)");
    }

    std::vector<sprites::SpriteTexture> textures;
    textures.reserve(d.layers.size());
    for (const CinemaLayerSpec& l : d.layers) {
        textures.push_back(sprites::SpriteTexture::rgba(l.plate.width, l.plate.height, cinema::generate_plate(l.plate)));
        if (!textures.back().valid()) return ToolResult::error("layer '" + l.name + "' produced an invalid texture");
    }
    cinema::Scene scene;
    for (std::size_t i = 0; i < d.layers.size(); ++i) {
        cinema::Layer l;
        l.texture = &textures[i];
        l.scroll_factor = d.layers[i].scroll_factor;
        l.depth01 = d.layers[i].depth01;
        l.backplate = d.layers[i].backplate;
        scene.layers.push_back(l);
    }
    for (const CinemaLightSpec& l : d.lights) scene.lights.push_back(l.light);

    cinema::CinemaResult result;
    std::string error;
    if (!cinema::render(scene, d.camera, d.params, d.width, d.height, result, &error)) {
        return ToolResult::error("render failed: " + error);
    }
    if (save) {
        for (std::size_t i = 0; i < cinema::kStageCount; ++i) {
            char name[64];
            std::snprintf(name, sizeof(name), "cinema_%02zu_%s.ppm", i + 1, std::string(cinema::kStageNames[i]).c_str());
            if (!cinema::write_ppm(result.stages[i], session.output_dir() + "/" + name)) {
                return ToolResult::error(std::string("could not write ") + name);
            }
        }
    }

    std::uint32_t out_h = 0;
    const std::vector<std::uint8_t> rgb = frame_to_rgb8(result.stages[stage], max_w, out_h);
    const std::uint32_t out_w = std::clamp<std::uint32_t>(max_w, 1, d.width);
    const std::vector<std::uint8_t> png = png_encode_rgb(out_w, out_h, rgb.data());
    if (png.empty()) return ToolResult::error("image encoding failed");

    Json info = Json::object();
    info.set("stage", stage_name);
    info.set("render_size", [&] { Json a = Json::array(); a.push(static_cast<double>(d.width)); a.push(static_cast<double>(d.height)); return a; }());
    info.set("image_size", [&] { Json a = Json::array(); a.push(static_cast<double>(out_w)); a.push(static_cast<double>(out_h)); return a; }());
    Json hashes = Json::object();
    for (std::size_t i = 0; i < cinema::kStageCount; ++i) {
        hashes.set(std::string(cinema::kStageNames[i]), hex64(cinema::frame_hash(result.stages[i])));
    }
    info.set("stage_hashes", std::move(hashes));
    const cinema::CinemaTelemetry& t = result.telemetry;
    Json tel = Json::object();
    tel.set("layer_pixels", static_cast<double>(t.layer_pixels_sampled));
    tel.set("light_evaluations", static_cast<double>(t.light_evaluations));
    tel.set("fog_samples", static_cast<double>(t.fog_samples));
    tel.set("bloom_taps", static_cast<double>(t.bloom_taps));
    tel.set("dof_taps", static_cast<double>(t.dof_taps));
    tel.set("warp_blocks", static_cast<double>(t.warp_blocks));
    info.set("telemetry", std::move(tel));
    info.set("saved_ppm", save);

    ToolResult r = ToolResult::text(info.dump());
    r.add_image(base64_encode(png.data(), png.size()), "image/png");
    return r;
}

template <typename Fn>
ToolResult edited(CinemaSession& s, const char* ok_message, Fn&& fn) {
    const std::string error = s.edit(std::forward<Fn>(fn));
    if (!error.empty()) return ToolResult::error(error);
    return ToolResult::text(ok_message);
}

template <typename T>
auto find_named(std::vector<T>& v, const std::string& name) {
    return std::find_if(v.begin(), v.end(), [&](const T& e) { return e.name == name; });
}

// ---------------------------------------------------------------------------
// Scene file I/O (JSON, validated on load)
// ---------------------------------------------------------------------------
bool is_safe_scene_name(const std::string& name) {
    if (name.empty() || name.size() > kMaxSceneNameLength) return false;
    for (char c : name) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    // Disallow path components and hidden-style names.
    if (name == "." || name == ".." || name.front() == '.') return false;
    return true;
}

std::string scene_path(const CinemaSession& session, const std::string& name) {
    namespace fs = std::filesystem;
    return (fs::path(session.scenes_dir()) / (name + ".json")).string();
}

Json params_to_json(const CinemaParams& params) {
    CinemaParams copy = params;
    Json j = Json::object();
    for (const ParamDef& d : param_table()) j.set(d.name, d.get(copy));
    return j;
}

// Applies params object into `out`. Unknown keys are ignored; out-of-range values error.
std::string apply_params_json(const Json* obj, CinemaParams& out) {
    if (obj == nullptr) return {};
    if (!obj->is_object()) return "params must be an object";
    for (const ParamDef& d : param_table()) {
        const Json* v = obj->find(d.name);
        if (v == nullptr) continue;
        double value = 0.0;
        if (v->is_number()) value = v->as_number();
        else if (v->is_bool()) value = v->as_bool() ? 1.0 : 0.0;
        else return "params." + d.name + " must be a number or boolean";
        if (value < d.lo || value > d.hi) {
            return "params." + d.name + " out of range [" + Json(d.lo).dump() + ", " + Json(d.hi).dump() + "]";
        }
        d.set(out, value);
    }
    return {};
}

Json scene_to_json(const CinemaDocument& d) {
    Json j = Json::object();
    j.set("format", "engine-cinema-scene");
    j.set("version", static_cast<double>(kSceneFormatVersion));
    j.set("width", static_cast<double>(d.width));
    j.set("height", static_cast<double>(d.height));
    Json layers = Json::array();
    for (const CinemaLayerSpec& l : d.layers) {
        Json e = Json::object();
        e.set("name", l.name);
        e.set("scroll_factor", static_cast<double>(l.scroll_factor));
        e.set("depth01", static_cast<double>(l.depth01));
        e.set("backplate", l.backplate);
        e.set("plate", plate_to_json(l.plate));
        layers.push(std::move(e));
    }
    j.set("layers", std::move(layers));
    Json lights = Json::array();
    for (const CinemaLightSpec& l : d.lights) {
        Json e = Json::object();
        e.set("name", l.name);
        e.set("x", static_cast<double>(l.light.position.x));
        e.set("y", static_cast<double>(l.light.position.y));
        e.set("z_m", static_cast<double>(l.light.position.z));
        Json c = Json::array();
        c.push(static_cast<double>(l.light.color.x));
        c.push(static_cast<double>(l.light.color.y));
        c.push(static_cast<double>(l.light.color.z));
        e.set("color", std::move(c));
        e.set("intensity", static_cast<double>(l.light.intensity));
        e.set("radius", static_cast<double>(l.light.radius));
        lights.push(std::move(e));
    }
    j.set("lights", std::move(lights));
    Json cam = Json::object();
    cam.set("x", static_cast<double>(d.camera.position_px.x));
    cam.set("y", static_cast<double>(d.camera.position_px.y));
    cam.set("zoom", static_cast<double>(d.camera.zoom));
    cam.set("height_m", static_cast<double>(d.camera.height_m));
    cam.set("focal_length_mm", static_cast<double>(d.camera.focal_length_mm));
    cam.set("sensor_height_mm", static_cast<double>(d.camera.sensor_height_mm));
    j.set("camera", std::move(cam));
    j.set("params", params_to_json(d.params));
    return j;
}

// Parses and validates a scene JSON into `out`. Returns empty on success, else an error.
std::string document_from_json(const Json& root, CinemaDocument& out) {
    if (!root.is_object()) return "scene root must be an object";
    if (const Json* fmt = root.find("format"); fmt == nullptr || !fmt->is_string() ||
        fmt->as_string() != "engine-cinema-scene") {
        return "missing or invalid format (expected \"engine-cinema-scene\")";
    }
    if (const Json* ver = root.find("version"); ver == nullptr || !ver->is_number()) {
        return "missing version";
    } else {
        const int v = static_cast<int>(std::llround(ver->as_number()));
        if (v < 1 || v > kSceneFormatVersion) return "unsupported scene version " + Json(static_cast<double>(v)).dump();
    }

    CinemaDocument d;
    if (const Json* w = root.find("width"); w != nullptr && w->is_number()) {
        const auto n = static_cast<std::uint32_t>(std::llround(w->as_number()));
        if (n < 16 || n > 1280) return "width out of range [16, 1280]";
        d.width = n;
    }
    if (const Json* h = root.find("height"); h != nullptr && h->is_number()) {
        const auto n = static_cast<std::uint32_t>(std::llround(h->as_number()));
        if (n < 16 || n > 720) return "height out of range [16, 720]";
        d.height = n;
    }

    if (const Json* layers = root.find("layers"); layers != nullptr) {
        if (!layers->is_array()) return "layers must be an array";
        if (layers->size() > kMaxCinemaLayers) return "too many layers (max 16)";
        for (const Json& e : layers->items()) {
            if (!e.is_object()) return "each layer must be an object";
            const Json* name = e.find("name");
            if (name == nullptr || !name->is_string() || name->as_string().empty() ||
                name->as_string().size() > kMaxSceneNameLength) {
                return "layer name missing or invalid";
            }
            CinemaLayerSpec layer;
            layer.name = name->as_string();
            read_float(e, "scroll_factor", layer.scroll_factor);
            read_float(e, "depth01", layer.depth01);
            read_bool(e, "backplate", layer.backplate);
            if (layer.scroll_factor < 0.0F || layer.scroll_factor > 4.0F) return "layer scroll_factor out of range";
            if (layer.depth01 < 0.0F || layer.depth01 > 1.0F) return "layer depth01 out of range";
            read_plate(e.find("plate"), layer.plate);
            if (layer.plate.width < 16 || layer.plate.width > 2048 || layer.plate.height < 16 ||
                layer.plate.height > 2048) {
                return "layer plate size out of range [16, 2048]";
            }
            d.layers.push_back(std::move(layer));
        }
    }

    if (const Json* lights = root.find("lights"); lights != nullptr) {
        if (!lights->is_array()) return "lights must be an array";
        if (lights->size() > kMaxCinemaLights) return "too many lights (max 8)";
        for (const Json& e : lights->items()) {
            if (!e.is_object()) return "each light must be an object";
            const Json* name = e.find("name");
            if (name == nullptr || !name->is_string() || name->as_string().empty() ||
                name->as_string().size() > kMaxSceneNameLength) {
                return "light name missing or invalid";
            }
            CinemaLightSpec light;
            light.name = name->as_string();
            read_float(e, "x", light.light.position.x);
            read_float(e, "y", light.light.position.y);
            read_float(e, "z_m", light.light.position.z);
            read_float(e, "intensity", light.light.intensity);
            read_float(e, "radius", light.light.radius);
            if (const Json* c = e.find("color"); c != nullptr) {
                if (!c->is_array() || c->size() != 3) return "light color must be [r,g,b]";
                light.light.color.x = static_cast<float>(c->items()[0].as_number());
                light.light.color.y = static_cast<float>(c->items()[1].as_number());
                light.light.color.z = static_cast<float>(c->items()[2].as_number());
            }
            if (light.light.position.z < 0.1F || light.light.position.z > 500.0F) {
                return "light z_m out of range [0.1, 500]";
            }
            d.lights.push_back(std::move(light));
        }
    }

    if (const Json* cam = root.find("camera"); cam != nullptr) {
        if (!cam->is_object()) return "camera must be an object";
        read_float(*cam, "x", d.camera.position_px.x);
        read_float(*cam, "y", d.camera.position_px.y);
        read_float(*cam, "zoom", d.camera.zoom);
        read_float(*cam, "height_m", d.camera.height_m);
        read_float(*cam, "focal_length_mm", d.camera.focal_length_mm);
        read_float(*cam, "sensor_height_mm", d.camera.sensor_height_mm);
    }

    if (std::string err = apply_params_json(root.find("params"), d.params); !err.empty()) return err;

    out = std::move(d);
    return {};
}

std::string write_scene_file(const CinemaSession& session, const std::string& name, const CinemaDocument& doc) {
    namespace fs = std::filesystem;
    if (session.scenes_dir().empty()) return "scenes directory not configured (pass --scenes DIR)";
    if (!is_safe_scene_name(name)) {
        return "invalid scene name (use 1–48 chars: A–Z a–z 0–9 _ - .)";
    }
    std::error_code ec;
    fs::create_directories(session.scenes_dir(), ec);
    if (ec) return "failed to create scenes directory: " + ec.message();
    const fs::path path = fs::path(session.scenes_dir()) / (name + ".json");
    const std::string text = scene_to_json(doc).dump();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return "failed to open scene file for writing";
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) return "failed to write scene file";
    return {};
}

std::string read_scene_file(const CinemaSession& session, const std::string& name, CinemaDocument& out) {
    namespace fs = std::filesystem;
    if (session.scenes_dir().empty()) return "scenes directory not configured (pass --scenes DIR)";
    if (!is_safe_scene_name(name)) {
        return "invalid scene name (use 1–48 chars: A–Z a–z 0–9 _ - .)";
    }
    const fs::path path = fs::path(session.scenes_dir()) / (name + ".json");
    std::ifstream in(path, std::ios::binary);
    if (!in) return "scene not found: " + name;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string parse_err;
    const std::optional<Json> root = Json::parse(text, &parse_err);
    if (!root.has_value()) return "invalid JSON: " + parse_err;
    return document_from_json(*root, out);
}

std::vector<std::string> list_scene_files(const CinemaSession& session) {
    namespace fs = std::filesystem;
    std::vector<std::string> names;
    if (session.scenes_dir().empty()) return names;
    std::error_code ec;
    if (!fs::is_directory(session.scenes_dir(), ec)) return names;
    for (const fs::directory_entry& e : fs::directory_iterator(session.scenes_dir(), ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        const fs::path p = e.path();
        if (p.extension() != ".json") continue;
        const std::string stem = p.stem().string();
        if (is_safe_scene_name(stem)) names.push_back(stem);
    }
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------
void register_cinema_tools(ToolRegistry& registry, CinemaSession& session) {
    const auto add = [&](const char* name, const char* description, Json input, Access access,
                         std::function<ToolResult(const Json&)> handler) {
        Tool t;
        t.toolset = "cinema";
        t.name = name;
        t.description = description;
        t.input_schema = std::move(input);
        t.access = access;
        t.handler = std::move(handler);
        (void)registry.add(std::move(t));
    };

    add("cinema_get_scene", "Return the whole scene: resolution, layers, lights, camera, undo depth.",
        schema(Json::object()), Access::Read,
        [&session](const Json&) { return ToolResult::text(document_to_json(session.document(), session).dump()); });

    add("cinema_list_params", "List every tunable pipeline parameter with its current value and allowed range.",
        schema(Json::object()), Access::Read, [&session](const Json&) {
            CinemaParams copy = session.document().params;
            Json out = Json::array();
            for (const ParamDef& d : param_table()) {
                Json e = Json::object();
                e.set("name", d.name);
                e.set("value", d.get(copy));
                e.set("min", d.lo);
                e.set("max", d.hi);
                out.push(std::move(e));
            }
            return ToolResult::text(out.dump());
        });

    {
        Json p = Json::object();
        p.set("name", name_prop());
        p.set("scroll_factor", num_prop("Parallax scroll factor; 1.0 is the character plane", 0, 4));
        p.set("depth01", num_prop("0 = infinitely far, 1 = nearest", 0, 1));
        p.set("backplate", prop("boolean", "Opaque sky layer that feeds atmospheric colour"));
        p.set("index", num_prop("Insert position when creating (0 = furthest back)", 0, 15, true));
        p.set("plate", plate_schema());
        add("cinema_set_layer",
            "Create or update a parallax layer by name. Layers draw back to front in insertion order. "
            "Omitted fields keep their value (new layers get defaults).",
            schema(std::move(p), {"name"}), Access::Write, [&session](const Json& a) {
                return edited(session, "layer saved", [&](CinemaDocument& d) -> std::string {
                    const std::string name = a.find("name")->as_string();
                    if (name.empty()) return "name must not be empty";
                    auto it = find_named(d.layers, name);
                    if (it == d.layers.end()) {
                        if (d.layers.size() >= kMaxCinemaLayers) return "layer limit reached (16)";
                        CinemaLayerSpec fresh;
                        fresh.name = name;
                        fresh.plate.width = 1024;
                        fresh.plate.height = d.height;
                        std::size_t at = d.layers.size();
                        if (const Json* idx = a.find("index"); idx != nullptr) {
                            at = std::min<std::size_t>(static_cast<std::size_t>(idx->as_number()), d.layers.size());
                        }
                        it = d.layers.insert(d.layers.begin() + static_cast<std::ptrdiff_t>(at), fresh);
                    }
                    read_float(a, "scroll_factor", it->scroll_factor);
                    read_float(a, "depth01", it->depth01);
                    read_bool(a, "backplate", it->backplate);
                    read_plate(a.find("plate"), it->plate);
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("name", name_prop());
        add("cinema_remove_layer", "Remove a layer by name.", schema(std::move(p), {"name"}), Access::Write,
            [&session](const Json& a) {
                return edited(session, "layer removed", [&](CinemaDocument& d) -> std::string {
                    auto it = find_named(d.layers, a.find("name")->as_string());
                    if (it == d.layers.end()) return "no such layer";
                    d.layers.erase(it);
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("name", name_prop());
        p.set("x", num_prop("Screen x in output pixels", -4096, 8192));
        p.set("y", num_prop("Screen y in output pixels (top-left origin)", -4096, 8192));
        p.set("z_m", num_prop("Distance from camera in metres", 0.1, 500));
        Json color = prop("array", "Linear RGB, three numbers");
        color.set("items", num_prop("channel", 0, 10));
        color.set("minItems", 3);
        color.set("maxItems", 3);
        p.set("color", std::move(color));
        p.set("intensity", num_prop("Light intensity", 0, 50));
        p.set("radius", num_prop("Half-falloff radius in metres", 0.1, 200));
        add("cinema_set_light", "Create or update a point light by name (max 8). Omitted fields keep their value.",
            schema(std::move(p), {"name"}), Access::Write, [&session](const Json& a) {
                return edited(session, "light saved", [&](CinemaDocument& d) -> std::string {
                    const std::string name = a.find("name")->as_string();
                    if (name.empty()) return "name must not be empty";
                    auto it = find_named(d.lights, name);
                    if (it == d.lights.end()) {
                        if (d.lights.size() >= kMaxCinemaLights) return "light limit reached (8)";
                        CinemaLightSpec fresh;
                        fresh.name = name;
                        fresh.light.position = {static_cast<float>(d.width) * 0.5F, static_cast<float>(d.height) * 0.5F, 4.0F};
                        fresh.light.radius = 10.0F;
                        d.lights.push_back(fresh);
                        it = d.lights.end() - 1;
                    }
                    read_float(a, "x", it->light.position.x);
                    read_float(a, "y", it->light.position.y);
                    read_float(a, "z_m", it->light.position.z);
                    read_float(a, "intensity", it->light.intensity);
                    read_float(a, "radius", it->light.radius);
                    if (const Json* c = a.find("color"); c != nullptr && c->size() == 3) {
                        it->light.color = {static_cast<float>(c->items()[0].as_number()),
                                           static_cast<float>(c->items()[1].as_number()),
                                           static_cast<float>(c->items()[2].as_number())};
                    }
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("name", name_prop());
        add("cinema_remove_light", "Remove a light by name.", schema(std::move(p), {"name"}), Access::Write,
            [&session](const Json& a) {
                return edited(session, "light removed", [&](CinemaDocument& d) -> std::string {
                    auto it = find_named(d.lights, a.find("name")->as_string());
                    if (it == d.lights.end()) return "no such light";
                    d.lights.erase(it);
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("x", num_prop("Camera pan x in pixels", -100000, 100000));
        p.set("y", num_prop("Camera pan y in pixels", -100000, 100000));
        p.set("zoom", num_prop("Zoom; layers scale by 1 + (zoom - 1) * scroll_factor", 0.1, 8));
        p.set("height_m", num_prop("Camera height above street level (fog)", 0, 100));
        p.set("focal_length_mm", num_prop("Lens focal length; 85-200 gives long-lens compression", 10, 400));
        p.set("sensor_height_mm", num_prop("Sensor height", 1, 100));
        add("cinema_set_camera", "Update the camera. Omitted fields keep their value.", schema(std::move(p)),
            Access::Write, [&session](const Json& a) {
                return edited(session, "camera updated", [&](CinemaDocument& d) -> std::string {
                    read_float(a, "x", d.camera.position_px.x);
                    read_float(a, "y", d.camera.position_px.y);
                    read_float(a, "zoom", d.camera.zoom);
                    read_float(a, "height_m", d.camera.height_m);
                    read_float(a, "focal_length_mm", d.camera.focal_length_mm);
                    read_float(a, "sensor_height_mm", d.camera.sensor_height_mm);
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("width", num_prop("Output width", 16, 1280, true));
        p.set("height", num_prop("Output height", 16, 720, true));
        add("cinema_set_resolution", "Set the render resolution (max 1280x720; cost scales with pixel count).",
            schema(std::move(p)), Access::Write, [&session](const Json& a) {
                return edited(session, "resolution updated", [&](CinemaDocument& d) -> std::string {
                    read_u32(a, "width", d.width);
                    read_u32(a, "height", d.height);
                    return {};
                });
            });
    }
    {
        Json p = Json::object();
        p.set("name", prop("string", "Parameter name from cinema_list_params"));
        p.set("value", Json::object());
        add("cinema_set_param", "Set one pipeline parameter. Value is a number, or true/false for enable_* toggles. "
                                "Out-of-range values are rejected.",
            schema(std::move(p), {"name", "value"}), Access::Write, [&session](const Json& a) {
                const std::string name = a.find("name")->as_string();
                const ParamDef* def = find_param(name);
                if (def == nullptr) return ToolResult::error("unknown parameter '" + name + "'; use cinema_list_params");
                const Json& v = *a.find("value");
                double value = 0.0;
                if (v.is_number()) value = v.as_number();
                else if (v.is_bool()) value = v.as_bool() ? 1.0 : 0.0;
                else return ToolResult::error("value must be a number or boolean");
                if (value < def->lo || value > def->hi) {
                    return ToolResult::error("value out of range [" + Json(def->lo).dump() + ", " + Json(def->hi).dump() + "]");
                }
                return edited(session, "parameter updated", [&](CinemaDocument& d) -> std::string {
                    def->set(d.params, value);
                    return {};
                });
            });
    }
    add("cinema_undo", "Undo the last scene edit.", schema(Json::object()), Access::Write,
        [&session](const Json&) {
            return session.undo() ? ToolResult::text("undone") : ToolResult::error("nothing to undo");
        });
    add("cinema_redo", "Redo the last undone edit.", schema(Json::object()), Access::Write,
        [&session](const Json&) {
            return session.redo() ? ToolResult::text("redone") : ToolResult::error("nothing to redo");
        });
    add("cinema_reset", "Reset the scene and all parameters to defaults (undoable).", schema(Json::object()),
        Access::Write, [&session](const Json&) {
            return edited(session, "scene reset", [](CinemaDocument& d) -> std::string {
                d = CinemaDocument{};
                return {};
            });
        });
    {
        Json p = Json::object();
        Json name = prop("string", "Scene name (becomes <name>.json in the scenes directory)");
        name.set("maxLength", static_cast<double>(kMaxSceneNameLength));
        p.set("name", std::move(name));
        add("cinema_save_scene",
            "Save the current scene (layers, lights, camera, resolution, parameters) as JSON under the "
            "server's scenes directory. Overwrites an existing file with the same name. Requires --scenes DIR.",
            schema(std::move(p), {"name"}), Access::Write, [&session](const Json& a) {
                const std::string name = a.find("name")->as_string();
                if (std::string err = write_scene_file(session, name, session.document()); !err.empty()) {
                    return ToolResult::error(std::move(err));
                }
                return ToolResult::text("saved " + name);
            });
    }
    {
        Json p = Json::object();
        Json name = prop("string", "Scene name to load (without .json)");
        name.set("maxLength", static_cast<double>(kMaxSceneNameLength));
        p.set("name", std::move(name));
        add("cinema_load_scene",
            "Load a previously saved scene by name, replacing the in-memory scene. Validated the same way as "
            "edits; a bad file changes nothing. Undoable. Requires --scenes DIR.",
            schema(std::move(p), {"name"}), Access::Write, [&session](const Json& a) {
                const std::string name = a.find("name")->as_string();
                CinemaDocument loaded;
                if (std::string err = read_scene_file(session, name, loaded); !err.empty()) {
                    return ToolResult::error(std::move(err));
                }
                return edited(session, "loaded " + name, [&](CinemaDocument& d) -> std::string {
                    d = std::move(loaded);
                    return {};
                });
            });
    }
    add("cinema_list_scenes", "List saved scene names in the scenes directory (empty if none or --scenes not set).",
        schema(Json::object()), Access::Read, [&session](const Json&) {
            Json arr = Json::array();
            for (const std::string& n : list_scene_files(session)) arr.push(n);
            return ToolResult::text(arr.dump());
        });
    {
        Json p = Json::object();
        Json stage = prop("string", "Pipeline stage to return");
        Json names = Json::array();
        for (const std::string_view n : cinema::kStageNames) names.push(std::string(n));
        stage.set("enum", std::move(names));
        p.set("stage", std::move(stage));
        p.set("max_width", num_prop("Returned image width in pixels (default 256)", 16, 640, true));
        p.set("save_ppm", prop("boolean", "Also write all nine stage PPMs to the server's output directory"));
        add("cinema_render",
            "Render the scene through the nine-stage pipeline. Returns a PNG of the chosen stage plus per-stage "
            "hashes and work counters. Takes about a second at 640x360.",
            schema(std::move(p)), Access::Execute, [&session](const Json& a) { return render_tool(session, a); });
    }

    // ---------------------------------------------------------------------------
    // Free-API texture generation (Pollinations, keyless)
    // Returns a URL the agent can later attach to a layer once external textures
    // are supported, or use outside the engine. No network call is made here so
    // the tool works offline and stays dependency-free.
    // ---------------------------------------------------------------------------
    {
        Json p = Json::object();
        Json prompt = prop("string", "Text prompt describing the texture or background");
        prompt.set("minLength", 3);
        prompt.set("maxLength", 400);
        p.set("prompt", std::move(prompt));
        p.set("width", num_prop("Image width in pixels", 256, 1024, true));
        p.set("height", num_prop("Image height in pixels", 256, 1024, true));
        p.set("seed", num_prop("Optional deterministic seed", 0, 4294967295.0, true));
        add("cinema_generate_texture",
            "Generate a texture image URL from a text prompt using the free Pollinations.ai service "
            "(no API key required). Returns an asset_url that can be referenced by a future layer "
            "or used externally. The URL is constructed, not fetched.",
            schema(std::move(p), {"prompt"}), Access::Write,
            [](const Json& a) -> ToolResult {
                const std::string prompt = a.find("prompt")->as_string();
                std::uint32_t width = 512;
                std::uint32_t height = 512;
                if (const Json* w = a.find("width"); w != nullptr) width = static_cast<std::uint32_t>(w->as_number());
                if (const Json* h = a.find("height"); h != nullptr) height = static_cast<std::uint32_t>(h->as_number());

                // Minimal URL-encode for the path segment (space, #, ?, &, =, %, /)
                auto url_encode = [](const std::string& s) -> std::string {
                    static const char* hex = "0123456789ABCDEF";
                    std::string out;
                    out.reserve(s.size() * 3);
                    for (unsigned char c : s) {
                        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                            c == '-' || c == '_' || c == '.' || c == '~') {
                            out.push_back(static_cast<char>(c));
                        } else if (c == ' ') {
                            out.push_back('%');
                            out.push_back('2');
                            out.push_back('0');
                        } else {
                            out.push_back('%');
                            out.push_back(hex[c >> 4]);
                            out.push_back(hex[c & 15]);
                        }
                    }
                    return out;
                };

                std::string url = "https://image.pollinations.ai/prompt/" + url_encode(prompt) +
                                  "?width=" + std::to_string(width) +
                                  "&height=" + std::to_string(height) +
                                  "&nologo=true";
                if (const Json* seed = a.find("seed"); seed != nullptr) {
                    url += "&seed=" + std::to_string(static_cast<std::uint64_t>(seed->as_number()));
                }

                Json out = Json::object();
                out.set("asset_url", url);
                out.set("prompt", prompt);
                out.set("width", static_cast<double>(width));
                out.set("height", static_cast<double>(height));
                out.set("provider", "pollinations");
                return ToolResult::text(out.dump());
            });
    }
}

} // namespace engine::mcp
