#pragma once

// Stop-motion prompt-search toolset. Offline and deterministic: nothing is fetched or sent.
//
// A frame prompt is built from six discrete "genes" (material, motion_law, lighting, camera,
// tactile_cue, frame_rate_feel). The tools let an MCP client (a) inspect the grid, (b) build one
// prompt, (c) exhaustively enumerate the Cartesian product and rank it, and (d) emit a
// frame-by-frame JSON plan (index, seed, prompt, references) for an external image backend.
//
// The ranking objective is a transparent weighted sum, NOT a visual judge. Feed it weights from
// a real evaluator (for example a Brute Genius run or an LLM-as-a-judge over rendered frames).

#include "engine/mcp/server.hpp"

#include <cstddef>

namespace engine::mcp {

inline constexpr std::size_t kMaxStopmotionCombinations = 200000;
inline constexpr std::size_t kMaxStopmotionFrames = 240;
inline constexpr std::size_t kMaxStopmotionTopK = 50;

// Registers stopmotion_space, stopmotion_prompt, stopmotion_search and stopmotion_frame_plan.
// All are Access::Read (pure computation), so they also work with --read-only.
void register_stopmotion_tools(ToolRegistry& registry);

} // namespace engine::mcp
