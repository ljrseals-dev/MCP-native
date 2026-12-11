# MCP server (`engine-mcp`)

Lets an AI agent edit and render a Modern Cinema scene through the Model Context
Protocol. The server is model-agnostic: it speaks MCP, so any MCP client works, whether
the model behind it is a cloud service or runs offline on your machine.

Implemented transport: **stdio** (one JSON-RPC message per line on stdin, one response
per line on stdout, diagnostics on stderr). The server core (`engine::mcp::Server`) is
transport-agnostic; there is no HTTP transport yet.

## Run

```sh
engine_mcp_server --out ./renders --scenes ./scenes   # PPMs + persistent scenes
engine_mcp_server --read-only                         # inspect only: write tools are denied
engine_mcp_server --no-execute                        # no renders
engine_mcp_server --tool-search                       # tools/list returns 3 meta-tools (small-context models)
```

Typical client configuration (shape varies by client; check your client's docs):

```json
{
  "mcpServers": {
    "engine": {
      "command": "/path/to/engine_mcp_server",
      "args": ["--out", "renders", "--scenes", "scenes"]
    }
  }
}
```

## Protocol support

| Method | Support |
|---|---|
| `initialize` | Yes. Negotiates 2025-06-18, 2025-03-26 or 2024-11-05; unknown versions get 2025-06-18 |
| `ping`, `tools/list`, `tools/call` | Yes |
| notifications (e.g. `notifications/initialized`) | Accepted, no response |
| Resources, prompts, sampling, progress, cancellation | Not implemented |
| JSON-RPC batches | Rejected (invalid request) |

Limits: messages over 4 MiB are refused; JSON nesting over 32 levels is refused.

## Safety model

- Every tool declares **Read**, **Write**, or **Execute**. `readOnlyHint` is sent to
  clients, and the server itself refuses Write/Execute tools when started with
  `--read-only` / `--no-execute`. The policy also applies to calls made through the
  tool-search `call_tool`.
- Arguments are validated against each tool's JSON schema before any handler runs
  (type, required, enum, minimum, maximum, array length, string length, unknown
  fields). Weak models get a precise error message instead of corrupting state.
- Scene edits are transactional: an edit is applied to a copy and committed only if it
  succeeds, with up to 64 undo steps (`cinema_undo`, `cinema_redo`, `cinema_reset`).
  Loads go through the same path, so a bad file never corrupts the in-memory scene.
- Bounded work: at most 16 layers, 8 lights, plates up to 2048x2048, render up to
  1280x720.
- File writes:
  - Stage PPMs only when `--out DIR` is given, and only to fixed names
    (`cinema_NN_<stage>.ppm`); a client cannot choose a path.
  - Scene JSON only when `--scenes DIR` is given, and only under that directory as
    `<safe-name>.json`. Names are restricted to `[A-Za-z0-9_.-]{1,48}`; path
    components and leading dots are rejected.
- There is **no authentication**. stdio means only the process that launched the
  server can talk to it. Do not put this behind a network socket without adding it.

## Tools (toolset `cinema`)

| Tool | Access | Purpose |
|---|---|---|
| `cinema_get_scene` | Read | Resolution, layers, lights, camera, undo depth |
| `cinema_list_params` | Read | Every tunable parameter with value and range |
| `cinema_list_scenes` | Read | Names of saved scenes in the scenes directory |
| `cinema_set_layer` | Write | Create/update a parallax layer and its procedural plate |
| `cinema_remove_layer` | Write | Remove a layer |
| `cinema_set_light` | Write | Create/update a point light |
| `cinema_remove_light` | Write | Remove a light |
| `cinema_set_camera` | Write | Pan, zoom, height, lens |
| `cinema_set_resolution` | Write | Output size |
| `cinema_set_param` | Write | Set one pipeline parameter (range-checked) |
| `cinema_save_scene` | Write | Write the current scene as JSON (`--scenes` required) |
| `cinema_load_scene` | Write | Replace the in-memory scene from JSON (validated, undoable) |
| `cinema_undo` / `cinema_redo` / `cinema_reset` | Write | History |
| `cinema_render` | Execute | Returns a PNG of a chosen stage plus per-stage hashes and work counters |
| `cinema_generate_texture` | Write | Build a keyless Pollinations.ai image URL from a text prompt |

`cinema_render` returns an MCP `image` block, so a vision-capable model can look at its
own result and iterate. The PNG is uncompressed (no zlib dependency); the default width
is 256 px to keep responses small, up to 640.

### Free image textures (`cinema_generate_texture`)

Constructs a URL of the form:

```
https://image.pollinations.ai/prompt/{urlencoded-prompt}?width=W&height=H&nologo=true[&seed=S]
```

No API key and no network call are required inside the tool; the agent receives the
ready-to-use `asset_url`. Once the cinema engine gains support for external texture
layers, this URL (or a downloaded local copy) can be attached via `cinema_set_layer`.
Until then the URL is still useful for external compositing or for vision models that
can fetch it.

Example arguments:

```json
{
  "prompt": "brushed steel plate, subtle scratches, neutral lighting",
  "width": 512,
  "height": 512,
  "seed": 42
}
```

### Planned SVG vector layers (not yet implemented)

SVG is the highest-leverage asset type for a cinema scene editor: resolution-independent,
tiny, element-editable, and generatable by free LLMs. A future integration would add:

- `cinema_generate_svg` – prompt → SVG via Groq/Gemini free tier (requires `GROQ_API_KEY`)
- `cinema_validate_svg` / `cinema_edit_svg` – sanitize + selector-based attribute edits
- `cinema_rasterize_svg` – SVG → PNG data-URL at any size (via usvg/resvg or equivalent)

Security note: any SVG path must run through a strict allow-list sanitizer before it is
stored or rasterized (reject `<script>`, `on*` handlers, external `href`s, etc.). See the
design notes in the accompanying SVG integration document for the exact allow-list and
handler sketches (originally written for a Rust port; the same logic ports cleanly to C++
with a lightweight XML walker or nanosvg).

### Scene file format

Scenes are small JSON documents (not tile maps or gameplay levels). Layout:

```json
{
  "format": "engine-cinema-scene",
  "version": 1,
  "width": 640,
  "height": 360,
  "layers": [ { "name": "...", "scroll_factor": 1.0, "depth01": 1.0, "backplate": false, "plate": { ... } } ],
  "lights": [ { "name": "...", "x": 0, "y": 0, "z_m": 3, "color": [1,1,1], "intensity": 1, "radius": 1 } ],
  "camera": { "x": 0, "y": 0, "zoom": 1, "height_m": ..., "focal_length_mm": ..., "sensor_height_mm": ... },
  "params": { "fog.anisotropy": 0.55, "enable_grain": true, ... }
}
```

Load validates format, version, sizes, counts, and every parameter range. Unknown
parameter keys are ignored so older clients can still load newer files that add fields.


## Stop-motion prompt search (toolset `stopmotion`)

Offline, deterministic helpers for building stop-motion frame prompts as a searchable grid.
All four tools are `Read` (pure computation, nothing is fetched or sent), so they also work
with `--read-only`.

| Tool | Purpose |
|---|---|
| `stopmotion_space` | The grid: six genes (`material`, `motion_law`, `lighting`, `camera`, `tactile_cue`, `frame_rate_feel`), the Cartesian-product size (2,560 by default), and the same grid as a plain JSON object for an external search tool |
| `stopmotion_prompt` | One frame prompt from a gene selection; `frame_index` 0 gives the opening-frame wording |
| `stopmotion_search` | Enumerates **every** combination (no sampling, capped at 200,000), ranks by a weighted sum, returns `top_k` (max 50). `fixed` pins genes to shrink the grid |
| `stopmotion_frame_plan` | Per frame: `index`, `seed` (`base_seed + index`, default 839120), `prompt`, `references` (`0` = identity anchor, `i-1` = previous frame); up to 240 frames; optional `beats` array of per-frame actions, cycled |

**What the ranking is, and is not.** `stopmotion_search` scores each combination as the sum
of per-value weights. The built-in priors are editorial starting guesses, not measurements.
It is not a visual judge. For meaningful rankings, render frames, score them with a real
evaluator (an image-judging model, or an external exhaustive-search run), and pass the
results back as `weights`:

```json
{ "top_k": 10, "weights": { "material": { "handmade clay": 4.2, "felt": 1.1 } } }
```

Unlisted values fall back to the priors (set `use_default_priors` to `false` for zero).
Ties keep grid order, so identical inputs always give identical output.

Typical flow: `stopmotion_space` → `stopmotion_search` (pin a couple of genes first) →
`stopmotion_frame_plan` with the winning selection → feed each frame's `prompt`, `seed` and
reference frames to your image backend.

With `"include_texture_urls": true` (and optional `texture_width` / `texture_height`,
256 to 1024), each planned frame also carries an `asset_url` built the same way as
`cinema_generate_texture`, using that frame's prompt and seed. As there, the URL is
constructed, not fetched.

## Using offline / local models

The server does not care which model drives it. Two ways to connect one:

1. **An MCP-capable local client or agent shell** that can run a local model and launch
   stdio servers: configure `engine_mcp_server` as above.
2. **Your own thin loop**: send the output of `tools/list` to a local model server that
   supports tool calling, execute each requested call with `tools/call`, and feed the
   result back.

Practical notes, none of which have been tested against specific models here:

- Small local models are less reliable at tool calling than large hosted ones. Use
  `--tool-search` to shrink the tool list, keep the system prompt short, and rely on the
  server's schema errors: they name the failing field, which is usually enough for a
  model to retry correctly.
- Image results are only useful if the model is vision-capable. Text-only models can use
  `stage_hashes`, `telemetry`, and parameter reads, but cannot judge how a frame looks.
- Parameters are range-checked, so a confused model cannot push the pipeline into
  invalid states, but it can still produce an ugly scene. Undo is cheap.

## Limits and what is not built

- Only the Modern Cinema scene is exposed. There are no tools for the ECS, physics,
  assets, or gameplay logic, so this edits a look, not a game.
- No HTTP/SSE transport, no authentication, no resources or prompts.
- Layers are procedural plates; importing artwork is not exposed yet.
- Verified with a scripted JSON-RPC client and unit tests only; not with a production MCP
  client or any language model.
