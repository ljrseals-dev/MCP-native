#pragma once

// Modern Cinema toolset: lets an MCP client (cloud or offline model) build and tune a
// 2.5D lit-pixel scene and render it. All edits are transactional: a failed edit changes
// nothing, a successful edit can be undone. Scenes can be saved to and loaded from JSON
// files in a designated scenes directory.

#include "engine/cinema/cinema.hpp"
#include "engine/mcp/server.hpp"

#include <string>
#include <vector>

namespace engine::mcp {

struct CinemaLayerSpec {
    std::string name;
    cinema::PlateSpec plate;
    float scroll_factor = 1.0F;
    float depth01 = 1.0F;
    bool backplate = false;
};

struct CinemaLightSpec {
    std::string name;
    cinema::PointLight light;
};

struct CinemaDocument {
    std::uint32_t width = 640;
    std::uint32_t height = 360;
    std::vector<CinemaLayerSpec> layers;  // back to front
    std::vector<CinemaLightSpec> lights;
    cinema::Camera camera;
    cinema::CinemaParams params = cinema::CinemaParams::modern_cinema();
};

inline constexpr std::size_t kMaxCinemaLayers = 16;
inline constexpr std::size_t kMaxCinemaLights = 8;
inline constexpr std::size_t kMaxUndoDepth = 64;
inline constexpr std::size_t kMaxSceneNameLength = 48;
// Scene file format version written by cinema_save_scene.
inline constexpr int kSceneFormatVersion = 1;

class CinemaSession {
public:
    // `output_dir` is where cinema_render may save stage PPMs; empty disables saving.
    // `scenes_dir` is where cinema_save_scene / cinema_load_scene read and write JSON;
    // empty disables persistence tools (they return a clear error).
    explicit CinemaSession(std::string output_dir = {}, std::string scenes_dir = {})
        : output_dir_(std::move(output_dir)), scenes_dir_(std::move(scenes_dir)) {}

    [[nodiscard]] const CinemaDocument& document() const noexcept { return doc_; }
    [[nodiscard]] const std::string& output_dir() const noexcept { return output_dir_; }
    [[nodiscard]] const std::string& scenes_dir() const noexcept { return scenes_dir_; }
    [[nodiscard]] std::size_t undo_depth() const noexcept { return undo_.size(); }
    [[nodiscard]] std::size_t redo_depth() const noexcept { return redo_.size(); }

    // Applies `edit` to a copy; commits (with an undo checkpoint) only if it returns an
    // empty string. A non-empty return is the error message and nothing changes.
    template <typename Fn>
    [[nodiscard]] std::string edit(Fn&& fn) {
        CinemaDocument next = doc_;
        std::string error = fn(next);
        if (error.empty()) commit(std::move(next));
        return error;
    }
    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();

private:
    void commit(CinemaDocument next);
    CinemaDocument doc_;
    std::vector<CinemaDocument> undo_;
    std::vector<CinemaDocument> redo_;
    std::string output_dir_;
    std::string scenes_dir_;
};

// Registers the cinema_* tools. `session` must outlive the registry's use.
void register_cinema_tools(ToolRegistry& registry, CinemaSession& session);

} // namespace engine::mcp
