# MCP-native

**Native C++ Model Context Protocol tools for cinematic scene authoring, procedural texture workflows, and deterministic stop-motion planning.**

MCP-native exposes parts of the Modern Cinema engine to AI assistants and other MCP clients. It is designed to let an agent inspect a scene, make bounded edits, render visual feedback, and prepare repeatable stop-motion frame plans without tying the engine to one model provider.

> **Implementation status:** The C++ MCP server, cinema toolset, offline stop-motion prompt tools, and a first native SVG authoring toolset are present. SVG documents can be created from source, retrieved, validated, edited by element ID or tag, replaced transactionally, and versioned with undo/redo. SVG rasterization and preview are not yet implemented.

## Contents

- [What it does](#what-it-does)
- [Texture workflows](#texture-workflows)
- [Stop-motion texture workflow](#stop-motion-texture-workflow)
- [SVG texture option](#svg-texture-option)
- [MCP server](#mcp-server)
- [Safety and operational boundaries](#safety-and-operational-boundaries)
- [Repository layout](#repository-layout)
- [Build and integration status](#build-and-integration-status)
- [Roadmap](#roadmap)
- [License](#license)

## What it does

MCP-native connects an MCP-compatible client to native C++ engine capabilities:

- Inspect and tune a Modern Cinema scene.
- Create and update procedural scene layers and lights.
- Adjust camera, resolution, and validated cinema parameters.
- Save and load scene documents when a scene directory is configured.
- Render a scene stage and return image feedback to a vision-capable MCP client.
- Generate a keyless external image-texture URL from a text prompt.
- Search a deterministic stop-motion prompt space and produce frame-by-frame plans.

The server is model-agnostic. A compatible client may be driven by a hosted model or a local model; the MCP server itself does not require a particular model provider.

## Texture workflows

MCP-native treats textures as assets that contribute to a larger cinematic composition. The current implementation provides two distinct routes.

### 1. Procedural scene plates

The cinema tools can create or update procedural plates as part of a scene layer. Layers are ordered back-to-front and can use parallax settings such as scroll factor and depth. Lighting, camera, and cinema parameters are controlled separately.

This is the native, engine-side route: the scene remains a structured document that can be inspected, edited, saved, and rendered.

### 2. Prompt-derived image texture URLs

The current `cinema_generate_texture` tool constructs a URL for a keyless Pollinations image endpoint from a text prompt, dimensions, and optional seed.

Example tool arguments:

```json
{
  "prompt": "weathered copper surface, fine oxidation, subtle scratches, neutral studio lighting",
  "width": 512,
  "height": 512,
  "seed": 42
}
```

The tool returns an `asset_url`. It constructs the URL; it does **not** fetch the image or download it into the project. The current cinema layer schema does not yet expose a complete external-artwork import pipeline, so this URL can be used by an external compositor or image-capable client until that integration exists.

A seed should be supplied when repeatability matters. A seed can make a provider request reproducible where the provider honors it; it does not guarantee identical output across provider model or service changes.

## Native SVG authoring

The `svg` toolset keeps SVG markup as the editable source document. The sample server currently provides:

| Tool | Access | Purpose |
|---|---|---|
| `cinema_create_svg` | Write | Create a validated SVG document under a caller-supplied ID |
| `cinema_get_svg_source` | Read | Retrieve the complete editable markup |
| `cinema_set_svg_source` | Write | Replace source transactionally after validation |
| `cinema_validate_svg` | Read | Validate source against the conservative static-SVG allowlist |
| `cinema_edit_svg` | Write | Change an allowed attribute on an element selected by ID or tag |
| `cinema_svg_undo` / `cinema_svg_redo` | Write | Restore retained in-memory revisions |

A developer can author markup directly in an MCP request, or retrieve and revise the SVG source manually. Attribute editing includes path data (`d`), coordinates, transforms, fill, stroke, opacity, and selected gradient attributes.

**Current boundaries:** documents and revision history live in server-process memory; they are not persisted to disk or scene files. The first validator accepts a restricted static SVG subset and rejects scripts, event handlers, stylesheets, DTD/entity declarations, comments, processing instructions, and external references. It is not a complete standards-compliant XML/SVG parser. SVG preview and rasterization are not included in this first authoring increment.

## Stop-motion texture workflow

The stop-motion toolset turns a visual idea into a structured sequence of frame prompts. Its purpose is to help an artist or agent keep material, lighting, camera language, tactile character, and motion consistent from frame to frame.

The tools are **offline and deterministic**. They perform local computation only: they do not call an image-generation service, download reference images, or transmit prompts.

### The six prompt dimensions

The prompt space is built from six discrete dimensions (sometimes described as prompt genes):

| Dimension | Controls |
|---|---|
| `material` | The physical look and surface character, such as handmade clay or felt |
| `motion_law` | The way movement behaves between frames |
| `lighting` | The lighting treatment and continuity |
| `camera` | The camera and framing language |
| `tactile_cue` | Visible handmade surface and contact details |
| `frame_rate_feel` | The perceived cadence and stop-motion character |

The default Cartesian product contains 2,560 combinations. The grid can be inspected, constrained, exhaustively enumerated, and ranked.

### Stop-motion MCP tools

| Tool | Access | Purpose |
|---|---|---|
| `stopmotion_space` | Read | Describes the six dimensions, available values, grid size, and a JSON representation of the search space |
| `stopmotion_prompt` | Read | Builds the prompt for one selected combination and frame |
| `stopmotion_search` | Read | Enumerates and ranks combinations using weighted scores |
| `stopmotion_frame_plan` | Read | Produces a frame-by-frame plan with prompts, seeds, and reference-frame indices |

All four tools are read-only computations and remain available when the server runs with `--read-only`.

### Recommended workflow

1. Call `stopmotion_space` to inspect the available materials and visual dimensions.
2. Use `stopmotion_search` to find promising combinations. Pin known requirements with the `fixed` argument to narrow the search.
3. Review the winning combination and call `stopmotion_frame_plan`.
4. Send each planned prompt, seed, and reference frame to the image backend of your choice.
5. Review the resulting frames for character identity, silhouette, lighting, material continuity, and motion.
6. Adjust weights or prompt dimensions and repeat when the sequence needs refinement.

### Ranking is transparent, not an image judge

The search tool uses a weighted sum of per-value scores. Built-in priors are editorial starting points, not measured visual quality. The tool does not inspect rendered images and cannot determine whether a frame is aesthetically successful.

For a meaningful evaluation loop, render candidate frames, score them with a real visual evaluator or human review, and pass those scores back as weights.

Example weight override:

```json
{
  "top_k": 10,
  "weights": {
    "material": {
      "handmade clay": 4.2,
      "felt": 1.1
    }
  }
}
```

Unlisted values use built-in priors unless `use_default_priors` is set to `false`. Ties retain grid order, so identical inputs produce identical ranking order.

### Frame continuity, seeds, and references

`stopmotion_frame_plan` produces a structured entry for each frame, including:

- `index`: the frame's sequence index.
- `seed`: the base seed plus the frame index (default base seed: `839120`).
- `prompt`: the frame-specific prompt.
- `references`: reference indices for visual continuity. Index `0` is the identity anchor; later frames can refer to the previous frame.

The planner supports up to 240 frames. An optional `beats` array supplies per-frame actions; entries are cycled across the requested sequence.

When `include_texture_urls: true` is requested, the plan also includes an `asset_url` for each frame, built using the same URL-construction approach as `cinema_generate_texture`. Optional texture dimensions are supported from 256 to 1024 pixels. As with the texture tool, URLs are constructed, not fetched.

**Important:** The frame planner prepares instructions and references. It does not generate, capture, interpolate, or assemble the actual image sequence. Image rendering and final video/GIF assembly belong to the selected external image or media backend.

## SVG texture option

SVG is the proposed vector-art path for scenes that benefit from crisp edges, small editable assets, and resolution-independent rendering.

Unlike a raster texture, an SVG can preserve individual shapes, paths, gradients, and text as editable elements. A validated SVG source could be rasterized at the resolution required by a scene, or retained as vector data and rendered at final output size.

### Intended capabilities

The design in [docs/SVG_INTEGRATION_PLAN.md](docs/SVG_INTEGRATION_PLAN.md) describes four proposed tools:

| Proposed tool | Intended purpose |
|---|---|
| `cinema_generate_svg` | Generate SVG markup from a text prompt using an optional external LLM provider |
| `cinema_validate_svg` | Parse, validate, sanitize, and report SVG properties |
| `cinema_edit_svg` | Make bounded selector-based edits to SVG elements and attributes |
| `cinema_rasterize_svg` | Rasterize validated SVG markup to PNG at a requested size |

The intended editing model is deliberately small: select an element by tag, ID, or class and change approved attributes. This makes common revisions—such as changing a path fill, adjusting a stroke, or tuning opacity—possible without regenerating the whole illustration.

### Two possible ways to use SVG

**Raster texture route**

1. Create or provide SVG markup.
2. Validate and sanitize it.
3. Rasterize it to PNG at the desired dimensions.
4. Pass the resulting raster asset into a future or external texture-import path.

This is the simpler integration route because the existing scene renderer already works with raster-oriented output.

**Native vector-layer route**

1. Store sanitized SVG source and its dimensions in the scene layer.
2. Parse the SVG into a renderable vector tree.
3. Rasterize it at the scene's target resolution during rendering.
4. Composite the result as part of the scene.

This route preserves vector source in the scene and can produce sharper results when rendering the same asset at different output sizes. It requires a scene-schema and renderer extension.

### SVG security requirements

SVG is XML-based and can contain active or externally linked content. Any future SVG implementation must fail closed and sanitize before storage, editing, or rasterization.

The planned security boundary includes:

- An explicit allow-list of permitted SVG elements and attributes.
- Rejection of scripts, foreign content, embedded frames, and event-handler attributes such as `onload`.
- Rejection of external resource references and external `href` values.
- Restriction of fragment references to local IDs.
- Limits on input size and output dimensions.
- XML parsing and a second renderability check before rasterization.
- Re-validation of the complete document after edits.

Do not treat model-generated SVG as trusted markup. Do not widen the allow-list without security review and negative tests.

### Current SVG status

**SVG generation, editing, validation, and rasterization are not registered in the current C++ MCP server.** The integration plan is a design document, not evidence that these tools or their dependencies are built. The plan contains Rust-oriented implementation sketches; a native C++ implementation must be designed, integrated, and tested in this repository before the capabilities can be advertised as available.

## MCP server

The server implementation is in `engine-mcp/`. It uses stdio transport: one JSON-RPC message per input line and one response per output line. Protocol output goes to stdout; diagnostics go to stderr.

The server core is transport-agnostic, but the current sample executable uses stdio. HTTP/SSE transport is not implemented.

### Runtime options

The sample server accepts:

| Option | Behavior |
|---|---|
| `--out DIR` | Enables stage PPM output in the specified directory |
| `--scenes DIR` | Enables scene JSON persistence in the specified directory |
| `--read-only` | Denies Write and Execute tools |
| `--no-execute` | Denies Execute tools |
| `--tool-search` | Exposes three meta-tools through `tools/list` for smaller-context clients |

Example invocation after building the sample executable:

```sh
engine_mcp_server --out ./renders --scenes ./scenes
```

Read-only inspection:

```sh
engine_mcp_server --read-only
```

Disable rendering:

```sh
engine_mcp_server --no-execute
```

A typical MCP client configuration has this general shape (the exact configuration location varies by client):

```json
{
  "mcpServers": {
    "engine": {
      "command": "/absolute/path/to/engine_mcp_server",
      "args": ["--out", "renders", "--scenes", "scenes"]
    }
  }
}
```

### Protocol support

The current server supports:

- `initialize` (MCP protocol versions 2025-06-18, 2025-03-26, and 2024-11-05; unknown versions fall back to 2025-06-18).
- `ping`, `tools/list`, and `tools/call`.
- Notifications such as `notifications/initialized` (accepted without a response).

Resources, prompts, sampling, progress, cancellation, and JSON-RPC batches are not implemented. Messages larger than 4 MiB and JSON nesting deeper than 32 levels are refused.

## Safety and operational boundaries

The current MCP server includes several controls:

- Each tool declares Read, Write, or Execute access.
- The server enforces `--read-only` and `--no-execute`; these restrictions also apply through the tool-search `call_tool` path.
- Tool arguments are checked against their JSON schemas before handlers run.
- Scene edits are transactional: failed edits do not change the active scene.
- Successful edits support up to 64 undo steps, with undo, redo, and reset operations.
- Scene dimensions, layer counts, light counts, and render dimensions are bounded.
- Scene names are restricted to safe characters and length limits.
- Output filenames are fixed by the server; scene files are constrained to the configured scenes directory.

**Trust boundary:** The current stdio server has no authentication. Its intended boundary is the local process that launches it. Do not expose it through a network socket or proxy without adding and reviewing an authentication and authorization layer.

The stop-motion tools are offline, but the optional texture URL points to an external image service. The proposed SVG generation tool would also require an external provider and a provider API key. Those are separate network and credential boundaries, not offline MCP operations.

## Repository layout

```text
MCP-native/
├── docs/
│   ├── MCP.md
│   └── SVG_INTEGRATION_PLAN.md
├── engine-mcp/
│   ├── CMakeLists.txt
│   ├── include/engine/mcp/
│   │   ├── cinema_tools.hpp
│   │   ├── encode.hpp
│   │   ├── json.hpp
│   │   ├── server.hpp
│   │   └── stopmotion_tools.hpp
│   └── src/
│       ├── cinema_tools.cpp
│       ├── encode.cpp
│       ├── json.cpp
│       ├── server.cpp
│       └── stopmotion_tools.cpp
├── samples/
│   └── mcp_server.cpp
├── tests/
│   ├── test_mcp.cpp
│   └── test_stopmotion.cpp
└── LICENSE
```

## Build and integration status

The `engine-mcp/CMakeLists.txt` defines the `engine-mcp` library and the `Engine::Mcp` alias. It links against parent-project targets `engine-core`, `engine-sprites`, `engine-cinema`, and `engine_options`.

This repository snapshot does not contain a top-level `CMakeLists.txt` or the definitions for those parent targets. Therefore, the MCP module should currently be treated as an engine subdirectory intended for integration into its parent CMake project, not as a verified standalone build.

The repository includes MCP and stop-motion test source files. Their presence is not a claim that the tests have been built or run. Build and test results should be recorded from the parent project and actual execution environment.

## Roadmap

The next sensible milestones are:

1. **Integration baseline:** document and verify the parent-engine build, executable target, and test commands.
2. **Stop-motion validation:** exercise the complete search-to-frame-plan workflow, including fixed genes, custom weights, deterministic seeds, reference indices, and texture URL options.
3. **Texture asset bridge:** define a bounded, explicit import path from generated or local raster assets into cinema layers.
4. **SVG safety core:** implement the C++ SVG parser and strict sanitizer before adding generation or editing.
5. **SVG raster route:** implement and test validated SVG-to-PNG output.
6. **Native vector layers:** only after the raster route is reliable, decide whether sanitized SVG source should be retained in the scene schema and rendered at target resolution.

## License

This project is licensed under the MIT License. See [LICENSE](LICENSE).

---

Copyright 2026 Lewis James Seals Jr.
