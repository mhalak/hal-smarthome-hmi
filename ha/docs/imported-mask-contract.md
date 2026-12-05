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
