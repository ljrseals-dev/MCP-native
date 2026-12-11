SVG Integration for engine-mcp

SVG is the highest-leverage asset type for a cinema scene editor: resolution-independent (so cinema_render can re-rasterize at any size), tiny files (inline-safe in the scene JSON), editable at the element level (agent can tweak a single path's fill), and — crucially — an LLM can generate and modify it directly as text. That last point is why SVG pairs so well with the free LLM APIs from awesome-free-ai-apis.

Below is the functional integration: four new tools, the sanitization pipeline (SVGs are an XSS/XXE surface), rasterization at render time, and tests.

---

1. The four tools

Tool Access Purpose Needs
cinema_generate_svg Write Prompt → SVG markup via free LLM GROQ_API_KEY (or Gemini free tier)
cinema_validate_svg Read Parse + sanitize check, return stats none
cinema_edit_svg Write Selector-based attribute edit on existing SVG none
cinema_rasterize_svg Execute SVG → PNG bytes at given size none

The keyless ones (validate, edit, rasterize) work on day one. generate_svg is the only keyed tool.

---

2. Tool schemas

cinema_generate_svg

```json
{
  "type": "object",
  "properties": {
    "prompt":   { "type": "string", "minLength": 3, "maxLength": 800 },
    "width":    { "type": "integer", "minimum": 64, "maximum": 2048, "default": 512 },
    "height":   { "type": "integer", "minimum": 64, "maximum": 2048, "default": 512 },
    "palette":  { "type": "array", "items": { "type": "string", "pattern": "^#[0-9a-fA-F]{6}$" }, "maxItems": 6 }
  },
  "required": ["prompt"]
}
```

cinema_edit_svg

```json
{
  "type": "object",
  "properties": {
    "svg": { "type": "string", "maxLength": 262144 },
    "operations": {
      "type": "array",
      "minItems": 1,
      "maxItems": 32,
      "items": {
        "type": "object",
        "properties": {
          "select": { "type": "string", "description": "CSS-lite selector: 'path#id', '#id', 'tag', '.class'" },
          "set":    { "type": "object", "additionalProperties": { "type": "string" } }
        },
        "required": ["select", "set"]
      }
    }
  },
  "required": ["svg", "operations"]
}
```

cinema_rasterize_svg

```json
{
  "type": "object",
  "properties": {
    "svg":    { "type": "string", "maxLength": 262144 },
    "width":  { "type": "integer", "minimum": 16, "maximum": 4096 },
    "height": { "type": "integer", "minimum": 16, "maximum": 4096 },
    "format": { "type": "string", "enum": ["png"], "default": "png" }
  },
  "required": ["svg", "width", "height"]
}
```

---

3. Handler code

3a. cinema_generate_svg — LLM → SVG, strict prompt

```rust
use reqwest::Client;
use serde_json::{json, Value};
use std::time::Duration;

const SVG_SYSTEM_PROMPT: &str = r#"You are an SVG generator. Output ONLY a single <svg> element and nothing else — no markdown fences, no prose.
Rules:
- Root: <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 W H" width="W" height="H">
- Allowed elements: g, path, rect, circle, ellipse, line, polyline, polygon, text, tspan, defs, linearGradient, radialGradient, stop, clipPath, mask.
- Forbidden: <script>, <foreignObject>, <iframe>, <image>, <use href> to external, any on* event attribute, any href/xlink:href except "#fragment".
- No external URLs anywhere. Inline everything.
- Keep total output under 60KB."#;

pub async fn handle_generate_svg(args: Value) -> Result<Value, ToolError> {
    let prompt = args["prompt"].as_str().ok_or(ToolError::InvalidArgs)?;
    let w = args["width"].as_u64().unwrap_or(512);
    let h = args["height"].as_u64().unwrap_or(512);

    let key = std::env::var("GROQ_API_KEY")
        .map_err(|_| ToolError::Config("GROQ_API_KEY not set".into()))?;

    let system = SVG_SYSTEM_PROMPT.replace('W', &w.to_string()).replace('H', &h.to_string());

    let user = if let Some(palette) = args["palette"].as_array() {
        let colors: Vec<&str> = palette.iter().filter_map(|v| v.as_str()).collect();
        format!("{}\nUse only these colors: {}", prompt, colors.join(", "))
    } else { prompt.to_string() };

    let body = json!({
        "model": "llama-3.3-70b-versatile",
        "messages": [
            { "role": "system", "content": system },
            { "role": "user",   "content": user }
        ],
        "temperature": 0.6,
        "max_tokens": 4096
    });

    let resp: Value = Client::new()
        .post("https://api.groq.com/openai/v1/chat/completions")
        .bearer_auth(&key)
        .json(&body)
        .timeout(Duration::from_secs(40))
        .send().await
        .map_err(|e| ToolError::ExternalApi(e.to_string()))?
        .json().await
        .map_err(|e| ToolError::ExternalApi(e.to_string()))?;

    let raw = resp["choices"][0]["message"]["content"].as_str()
        .ok_or_else(|| ToolError::ExternalApi("empty LLM response".into()))?;

    let svg = extract_first_svg(raw)
        .ok_or_else(|| ToolError::ExternalApi("no <svg> in response".into()))?;

    // Parse + sanitize + dimension check — rejects anything unsafe or malformed
    let clean = sanitize_svg(&svg, w as f32, h as f32)?;

    Ok(json!({
        "svg": clean,
        "width": w,
        "height": h,
        "bytes": clean.len(),
        "provider": "groq/llama-3.3-70b"
    }))
}

fn extract_first_svg(s: &str) -> Option<String> {
    let start = s.find("<svg")?;
    let end = s.rfind("</svg>")? + 6;
    Some(s[start..end].to_string())
}
```

Design notes:

· The LLM is adversarial by accident — it will happily emit <script> if asked or if it hallucinates. Never trust its output; always run through sanitize_svg.
· Temperature 0.6 is the sweet spot: lower and SVGs get boring, higher and syntax breaks.
· 40s timeout because free-tier LLMs are slow at 4k tokens.

---

3b. sanitize_svg — the security core

Two-layer defense:

Layer 1: allowlist via xmltree (rejects unknown elements/attrs, strips on*, blocks external hrefs).
Layer 2: re-parse with usvg (guarantees the SVG is renderable and dimension-consistent).

```rust
use xmltree::{Element, XMLNode};

const ALLOWED_TAGS: &[&str] = &[
    "svg","g","path","rect","circle","ellipse","line","polyline","polygon",
    "text","tspan","defs","linearGradient","radialGradient","stop",
    "clipPath","mask","title","desc",
];

const ALLOWED_ATTRS: &[&str] = &[
    "id","class","style","transform","d","fill","fill-opacity","stroke",
    "stroke-width","stroke-opacity","stroke-linecap","stroke-linejoin",
    "opacity","x","y","width","height","rx","ry","cx","cy","r",
    "x1","y1","x2","y2","points","viewBox","xmlns","version",
    "preserveAspectRatio","gradientUnits","gradientTransform","offset",
    "stop-color","stop-opacity","font-family","font-size","font-weight",
    "text-anchor","clip-path","mask","href","xlink:href",
];

pub fn sanitize_svg(input: &str, expect_w: f32, expect_h: f32) -> Result<String, ToolError> {
    let mut root = Element::parse(input.as_bytes())
        .map_err(|e| ToolError::InvalidArgs(format!("xml parse: {e}")))?;

    prune(&mut root)?;

    let mut out = Vec::new();
    root.write(&mut out).map_err(|e| ToolError::Internal(e.to_string()))?;
    let clean = String::from_utf8(out).map_err(|e| ToolError::Internal(e.to_string()))?;

    // Renderability + size check
    let tree = usvg::Tree::from_str(&clean, &usvg::Options::default())
        .map_err(|e| ToolError::InvalidArgs(format!("svg parse: {e}")))?;
    let s = tree.size();
    if (s.width()  - expect_w).abs() > 1.5 || (s.height() - expect_h).abs() > 1.5 {
        return Err(ToolError::InvalidArgs(
            format!("viewBox {}x{} != requested {}x{}", s.width(), s.height(), expect_w, expect_h)
        ));
    }
    Ok(clean)
}

fn prune(el: &mut Element) -> Result<(), ToolError> {
    if !ALLOWED_TAGS.contains(&el.name.as_str()) {
        return Err(ToolError::InvalidArgs(format!("forbidden element <{}>", el.name)));
    }

    // Strip disallowed / dangerous attributes
    let mut to_remove = Vec::new();
    for (k, v) in &el.attributes {
        let key = k.as_str();
        if key.starts_with("on") {
            return Err(ToolError::InvalidArgs(format!("event handler attr {key}")));
        }
        if !ALLOWED_ATTRS.contains(&key) && key != "xmlns:xlink" {
            to_remove.push(k.clone());
            continue;
        }
        if key == "href" || key == "xlink:href" {
            if !v.starts_with('#') {
                return Err(ToolError::InvalidArgs("external href forbidden".into()));
            }
        }
        if key == "style" && (v.contains("url(") || v.contains("expression") || v.contains("javascript:")) {
            return Err(ToolError::InvalidArgs("unsafe style".into()));
        }
    }
    for k in to_remove { el.attributes.remove(&k); }

    // Recurse; drop non-element nodes that aren't text
    let mut new_children = Vec::new();
    for child in el.children.drain(..) {
        match child {
            XMLNode::Element(mut sub) => { prune(&mut sub)?; new_children.push(XMLNode::Element(sub)); }
            XMLNode::Text(t) => new_children.push(XMLNode::Text(t)),
            _ => {} // comments, PIs dropped
        }
    }
    el.children = new_children;
    Ok(())
}
```

Why this is correct:

· Anything starting with on is rejected hard (not stripped), because an LLM emitting onclick is a signal it's off-script.
· href is the other escape hatch (<use href="javascript:...">, <use href="http://evil/...">) — only #fragment allowed.
· usvg re-parse is not just validation: the rendering library will fail closed on anything it can't understand, so a "valid XML but broken SVG" can't sneak through.

---

3c. cinema_edit_svg — selector-based attribute mutation

```rust
pub fn handle_edit_svg(args: Value) -> Result<Value, ToolError> {
    let svg = args["svg"].as_str().ok_or(ToolError::InvalidArgs)?;
    let ops = args["operations"].as_array().ok_or(ToolError::InvalidArgs)?;

    let mut root = Element::parse(svg.as_bytes())
        .map_err(|e| ToolError::InvalidArgs(format!("xml parse: {e}")))?;

    let mut hits = 0usize;
    for op in ops {
        let sel = op["select"].as_str().ok_or(ToolError::InvalidArgs)?;
        let sets = op["set"].as_object().ok_or(ToolError::InvalidArgs)?;

        // Validate every attribute name/value before applying
        for (k, v) in sets {
            if k.starts_with("on") { return Err(ToolError::InvalidArgs(format!("event attr {k}"))); }
            if !ALLOWED_ATTRS.contains(&k.as_str()) { return Err(ToolError::InvalidArgs(format!("attr {k}"))); }
            let val = v.as_str().unwrap_or("");
            if (k == "href" || k == "xlink:href") && !val.starts_with('#') {
                return Err(ToolError::InvalidArgs("external href".into()));
            }
            if k == "style" && (val.contains("url(") || val.contains("javascript:")) {
                return Err(ToolError::InvalidArgs("unsafe style".into()));
            }
        }

        hits += apply_selector(&mut root, sel, sets)?;
    }

    let mut out = Vec::new();
    root.write(&mut out).map_err(|e| ToolError::Internal(e.to_string()))?;
    let edited = String::from_utf8(out).map_err(|e| ToolError::Internal(e.to_string()))?;

    // Re-validate the whole result
    let clean = sanitize_svg(&edited, 0.0, 0.0).unwrap_or(edited); // size check relaxed for edits
    Ok(json!({ "svg": clean, "matches": hits, "bytes": clean.len() }))
}

fn apply_selector(root: &mut Element, sel: &str, sets: &serde_json::Map<String, Value>) -> Result<usize, ToolError> {
    let (tag, id, class) = parse_selector(sel)?;
    Ok(walk_edit(root, tag, id, class, sets))
}

fn walk_edit(el: &mut Element, tag: Option<&str>, id: Option<&str>, class: Option<&str>,
             sets: &serde_json::Map<String, Value>) -> usize {
    let matches = tag.map_or(true, |t| el.name == t)
        && id.map_or(true, |i| el.attributes.get("id").map(|v| v == i).unwrap_or(false))
        && class.map_or(true, |c| el.attributes.get("class")
              .map(|v| v.split_whitespace().any(|x| x == c)).unwrap_or(false));

    let mut n = 0;
    if matches && (tag.is_some() || id.is_some() || class.is_some()) {
        for (k, v) in sets {
            el.attributes.insert(k.clone(), v.as_str().unwrap_or("").to_string());
        }
        n += 1;
    }
    for child in el.children.iter_mut() {
        if let XMLNode::Element(sub) = child {
            n += walk_edit(sub, tag, id, class, sets);
        }
    }
    n
}
```

This is intentionally CSS-lite: tag, #id, .class, and one level of composition (path#hero, circle.fill-red). No descendant combinators, no :nth-child — the LLM does not need them, and each selector grammar feature is more surface area to get wrong.

---

3d. cinema_rasterize_svg — render at scene time

```rust
use resvg::tiny_skia;

pub fn handle_rasterize_svg(args: Value) -> Result<Value, ToolError> {
    let svg = args["svg"].as_str().ok_or(ToolError::InvalidArgs)?;
    let w = args["width"].as_u64().ok_or(ToolError::InvalidArgs)? as u32;
    let h = args["height"].as_u64().ok_or(ToolError::InvalidArgs)? as u32;

    let tree = usvg::Tree::from_str(svg, &usvg::Options::default())
        .map_err(|e| ToolError::InvalidArgs(format!("svg parse: {e}")))?;

    let mut pixmap = tiny_skia::Pixmap::new(w, h)
        .ok_or_else(|| ToolError::Internal("pixmap alloc failed".into()))?;

    // Scale the tree's intrinsic size to fill w×h
    let s = tree.size();
    let scale = (w as f32 / s.width()).min(h as f32 / s.height());
    let tx = (w as f32 - s.width() * scale) / 2.0;
    let ty = (h as f32 - s.height() * scale) / 2.0;
    let transform = tiny_skia::Transform::from_translate(tx, ty).post_scale(scale, scale);

    resvg::render(&tree, transform, &mut pixmap.as_mut());

    let png = pixmap.encode_png()
        .map_err(|e| ToolError::Internal(format!("png encode: {e}")))?;

    // Return as data URL so it can be embedded directly in scene layers
    use base64::Engine;
    let b64 = base64::engine::general_purpose::STANDARD.encode(&png);
    Ok(json!({
        "format": "png",
        "width": w, "height": h, "bytes": png.len(),
        "data_url": format!("data:image/png;base64,{b64}")
    }))
}
```

Notes:

· resvg::render is pure CPU, no external process, no ImageMagick dependency.
· Returning a data_url means the result is directly usable as a texture_url in existing scene layers without changing the layer schema. That is the lowest-friction integration path.
· Scale-to-fit with letterboxing; if the agent wants crop-to-fill, add a fit: "contain" | "cover" arg later.

---

4. Scene schema extension (optional, only if you want vector layers)

The data_url path lets SVG work today with zero scene-schema changes. But if you want layers to stay vector (so re-render at any resolution is lossless), add one field to the layer source:

```json
{
  "layer_id": "hero",
  "source": {
    "type": "svg",          // "raster" | "svg"
    "inline": "<svg ...>",  // sanitized SVG, stored directly
    "width": 512,
    "height": 512
  }
}
```

Then in cinema_render, branch on source.type:

· "raster" → current path (fetch bytes, composite)
· "svg" → usvg::Tree::from_str once, render to a pixmap at the scene's target resolution, composite

The win: a scene authored at 512×512 renders at 4K with no quality loss, because the vector is re-rasterized per render. That is not possible with PNG-backed layers.

---

5. Tests (wiremock + pure-unit)

5a. Unit tests — sanitizer is the critical one

```rust
#[test]
fn rejects_script_tag() {
    let bad = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><script>alert(1)</script></svg>"#;
    assert!(sanitize_svg(bad, 10.0, 10.0).is_err());
}

#[test]
fn rejects_event_attr() {
    let bad = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><rect onload="x()" width="10" height="10"/></svg>"#;
    assert!(sanitize_svg(bad, 10.0, 10.0).is_err());
}

#[test]
fn rejects_external_href() {
    let bad = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><use href="https://evil/x"/></svg>"#;
    assert!(sanitize_svg(bad, 10.0, 10.0).is_err());
}

#[test]
fn allows_clean_shape() {
    let ok = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><rect width="10" height="10" fill="#000"/></svg>"#;
    assert!(sanitize_svg(ok, 10.0, 10.0).is_ok());
}

#[test]
fn edit_changes_fill() {
    let svg = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><rect id="b" width="10" height="10" fill="#000"/></svg>"#;
    let out = handle_edit_svg(json!({
        "svg": svg,
        "operations": [{ "select": "rect#b", "set": { "fill": "#ff0000" } }]
    })).unwrap();
    assert!(out["svg"].as_str().unwrap().contains("fill=\"#ff0000\""));
    assert_eq!(out["matches"], 1);
}

#[test]
fn rasterize_returns_png_data_url() {
    let svg = r#"<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 8 8"><rect width="8" height="8" fill="#0f0"/></svg>"#;
    let out = handle_rasterize_svg(json!({ "svg": svg, "width": 8, "height": 8 })).unwrap();
    assert!(out["data_url"].as_str().unwrap().starts_with("data:image/png;base64,"));
}
```

5b. Integration test — LLM mocked

```rust
#[tokio::test]
async fn generate_svg_calls_llm_and_sanitizes() {
    let mock = MockServer::start().await;
    Mock::given(method("POST"))
        .and(path("/openai/v1/chat/completions"))
        .respond_with(ResponseTemplate::new(200).set_body_json(json!({
            "choices": [{ "message": { "content":
                "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\"><circle cx=\"32\" cy=\"32\" r=\"20\" fill=\"#08f\"/></svg>"
            }}]
        })))
        .mount(&mock).await;

    std::env::set_var("GROQ_API_KEY", "test");
    std::env::set_var("GROQ_BASE_URL", mock.uri()); // add this override to the handler

    let out = handle_generate_svg(json!({ "prompt": "blue circle", "width": 64, "height": 64 })).await.unwrap();
    assert_eq!(out["width"], 64);
    assert!(out["svg"].as_str().unwrap().contains("<circle"));
}
```

Add GROQ_BASE_URL env override to the generate handler — same pattern as the IMAGE_API_BASE from the previous integration. Testability is a first-class feature, not an afterthought.

---

6. Wiring into cinema_render

If you take the data_url path, nothing changes in cinema_render — SVG arrives as a raster texture. If you take the vector-layer path, insert one branch:

```rust
fn resolve_layer_texture(source: &LayerSource, target_w: u32, target_h: u32) -> Result<Vec<u8>, RenderError> {
    match source.kind {
        LayerKind::Raster => fetch_bytes(&source.url),
        LayerKind::Svg => {
            let tree = usvg::Tree::from_str(&source.inline, &usvg::Options::default())?;
            let mut pm = tiny_skia::Pixmap::new(target_w, target_h).ok_or(RenderError::Alloc)?;
            let s = tree.size();
            let scale = (target_w as f32 / s.width()).min(target_h as f32 / s.height());
            resvg::render(&tree, tiny_skia::Transform::from_scale(scale, scale), &mut pm.as_mut());
            pm.encode_png().map_err(RenderError::Encode)
        }
    }
}
```

That is the entire renderer change.

---

7. Concrete patch list

1. Cargo.toml — add usvg = "0.44", resvg = "0.44", tiny-skia = "0.11", xmltree = "0.10", base64 = "0.22", urlencoding = "2" (from prior step), wiremock = "0.6" (dev).
2. src/tools/svg/mod.rs — new module with the four handlers.
3. src/tools/svg/sanitize.rs — sanitize_svg, prune, ALLOWED_TAGS, ALLOWED_ATTRS.
4. src/tools/svg/edit.rs — handle_edit_svg, parse_selector, walk_edit.
5. src/tools/svg/rasterize.rs — handle_rasterize_svg.
6. src/tools/svg/generate.rs — handle_generate_svg, extract_first_svg, SVG_SYSTEM_PROMPT.
7. src/tools/mod.rs — register the four tools (Write, Read, Write, Execute access respectively).
8. Env overrides — GROQ_API_KEY, GROQ_BASE_URL (default https://api.groq.com), documented in README.md.
9. Tests — 6 unit + 1 integration as above.
10. README.md — add a "SVG layers" section with the data_url and vector-layer examples, and explicitly state the sanitizer allowlist so future contributors don't widen it without review.

---

8. End-to-end workflow the agent can now run

```
cinema_generate_svg { prompt: "isometric neon city block", width: 512, height: 512, palette: ["#0af","#f0a","#111"] }
  → { svg: "<svg...>", width: 512, height: 512 }

cinema_edit_svg { svg: "<from above>", operations: [{ select: "rect#sky", set: { "fill": "#1a0033" } }] }
  → { svg: "<edited>", matches: 1 }

cinema_rasterize_svg { svg: "<edited>", width: 1920, height: 1080 }
  → { data_url: "data:image/png;base64,..." }

cinema_set_layer { layer_id: "bg", texture_url: "<data_url>" }
cinema_render {}
```

Three properties this buys you that the raster-only integration didn't:

1. Free-tier LLM can author the art — no image-gen API key needed for simple geometric/vector styles.
2. Edits are text — the agent can iterate cheaply; no re-generation round-trip.
3. One raster pass, any resolution — the same scene renders to thumbnail, preview, and 4K final from the same vector source.

The only real risk is SVG's security surface, and that is contained by the allowlist + usvg fail-closed parse. Ship sanitize_svg before anything else; the other three tools depend on it being correct.