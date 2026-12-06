# Imported SVG mask runtime (#131)

The imported region contract agreed with the editor extends geometry version 1
without changing existing polygon masks, markers or images. Source geometry
and binding are separate: the same target may be used for several masks, and
unbinding does not delete a region.

```yaml
geometry:
  geometry_version: 1
  surfaces:
    overview:
      image: {ref: /api/image/serve/example, width: 1600, height: 900}
      regions:
        lower_facade:
          fill_rule: evenodd
          rings:
            - [[0.1, 0.1], [0.9, 0.1], [0.9, 0.9], [0.1, 0.9]]
            - [[0.3, 0.3], [0.5, 0.3], [0.5, 0.5], [0.3, 0.5]]
        extension:
          fill_rule: evenodd
          rings:
            - [[0.1, 0.1], [0.2, 0.1], [0.2, 0.2]]
      bindings:
        lower_facade: ha:lower
```

- A region ID must be unique within a surface and match
  `[A-Za-z][A-Za-z0-9_.:-]{0,63}` (reserved object keys are rejected).
- Every binding maps a valid region ID to a known floor/area ID for the
  current surface. A region without a binding is unbound. Unknown bindings
  are omitted from the normalized view with a diagnostic; raw config
  remains unchanged, including orphaned bindings.
- `rings` contains 1–64 closed subpaths made of normalized finite [x,y] pairs
  in [0,1]. Closure is implicit. Retain vertex order; each ring must contain
  at least three non-collinear points. The parity fill retains holes, islands
  and self-intersections. No topology classification, simplification or
  polygon-editor vertex limit is applied.
- Limits match the SVG parser: 256 regions per surface, 2048 vertices per
  ring, 20000 vertices total. Exceeding the surface limits rejects the
  entire collection. Invalid individual entries are diagnosed and omitted;
  the editor must reject an import transaction on invalid input.
- Runtime builds only its own SVG paths using validated numbers, with
  even-odd fill, ordinary palette, navigation, no-data and 34% opacity.
  Unbound paths are not rendered; the editor can preview them.

## Editor handoff

The existing standalone parser in `climate-svg-import.js` extracts numeric
regions from an explicitly even-odd SVG mask layer. Use its `parse` and
`aspectMatches` helpers, then validate `regions` and `bindings` through
`SmartHomeClimateGeometry.normalizeSurface`; the geometry module also exports
`validRegionId`, `validRegion` and the limits for editor code. Any invalid
import must keep existing configuration intact. Never inject uploaded SVG
markup. See [editor geometry contract](editor-geometry-contract.md).

Tests exercise parser-to-runtime compatibility, compound paths, bounds,
binding/orphan behavior, and rendering/navigation. This increment does not
wire the upload/editor UI, persist through HA or deploy the card.

## Optional image alignment (crop, #33)

A surface may include `alignment: {aspect_ratio: 1, zoom: 1, pan_x: 0.5, pan_y: 0.5}`.
The aspect ratio is the fixed reference canvas (SVG viewBox width / height), not
the source image ratio. It must be finite in [1/16384, 16384]. Source image
dimensions remain in `image`, unchanged. Zoom is in [1, 8] relative to uniform
cover scaling; pan fractions in [0, 1] select the position within the excess
image width/height (0 = left/top, 0.5 = center, 1 = right/bottom).

`SmartHomeClimateGeometry.imagePlacement(image, alignment)` returns the
background rectangle as fractions of the reference canvas: width, height,
left, top. Both dimensions cover the full canvas; the background is clipped
by the stage, not resampled or stretched. The overlay and markers remain in
reference coordinates. The editor must use this same helper for preview,
offer alignment confirmation, and persist the alignment through its reducer.
An absent alignment keeps the legacy stage ratio and rendering. Invalid
alignment disables the image with a diagnostic; the raw config stays intact.
The runtime verifies the actual source aspect ratio for aligned images.
The reference may be retained even when an image is removed.

This runtime increment does not change SVG import/replacement policy or
implement editor actions; those are the follow-up editor increment after
PR #46. No deployment is performed.
