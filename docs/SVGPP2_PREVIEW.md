# svgpp2 raster preview integration

## Scope

MCP-native vendors the `svgpp2` v1.2 single-header distribution from
[`ljrseals-dev/svgpp2`](https://github.com/ljrseals-dev/svgpp2) under
`third_party/svgpp2/`. The vendored header is the upstream file
`dist/svgpp2.h` (blob SHA
`edf7d309346d0efce118ca2abc1e3bfb99b30221`); its Boost Software License 1.0
text is preserved at `third_party/svgpp2/LICENSE`.

Vendoring keeps builds offline and deterministic: the build does not fetch a
remote dependency or resolve a moving branch/tag.

## MCP tool

`cinema_rasterize_svg` accepts SVG source and explicit output dimensions, runs
the existing MCP-native SVG validator first, parses with svgpp2, rasterizes
through svgpp2's software backend, and returns a PNG image content block.

## Defensive limits

- SVG source must pass the existing MCP-native allowlist validator.
- Width and height are each limited to 2048 pixels.
- Total output is limited to 1,048,576 pixels (4 MiB RGBA working buffer).
- External references and active content remain rejected by the existing validator.
- Transform attributes are rejected by the preview gate; geometry numeric values must be finite and no greater than 1,000,000 in magnitude.
- No file writes, network access, dynamic library loading, or scene serialization changes.

## Coverage caveat

This is a preview path for the SVG subset implemented by svgpp2 v1.2, not a
claim of complete SVG 1.1/2.0 conformance. svgpp2's renderer currently supports
a restricted set of shapes and path operations; features such as complete CSS
cascade, text/font rendering, filters, masks, and full transform/viewBox
semantics must not be assumed. The tool returns an explicit coverage note with
the image metadata.

## Verification

The integration is committed on a feature branch for CI review. Local configure,
build, unit tests, sanitizer runs, and image golden tests are **NOT RUN** in this
execution environment. CI results must be checked on the pull request before merge.
