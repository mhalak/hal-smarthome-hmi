# Climate Lab visual editor: geometry contract (proposal for #121/#122)

Status: pure helpers merged first (`ha/src/climate-geometry.js`, tests in `ha/tests/climate_geometry.test.cjs`). Nothing is wired
into the card yet; `smarthome-climate.template.js` and `tools/build_ha.py` are untouched (owned by the runtime track).

## Stored shape (`geometry_version: 1`)

```yaml
geometry_version: 1
surfaces:
  overview:            # or a registry floor key such as ha:<floor_id>
    image: {ref: /local/smarthome/<file>.jpg, width: 1600, height: 900}
    markers: {<area_id>: [x, y]}                  # normalized 0..1, 0 and 1 are valid
    masks: {<area_id>: [{outer: [[x, y], ...], holes: [[[x, y], ...]]}]}
```

- Surface keys match the runtime registry (`overview`, `ha:<floor_id>`); zone ids are HA area ids. `normalizeLayout(layout,
  {surfaceKey: [zoneIds]})` returns `{layout, errors, unknown}`. Surfaces or zones the registry no longer knows are reported in
  `unknown`/`errors` and left out of the normalized result; the persistence layer decides whether to keep the stored data so a
  removed floor can come back.
- Limits: 64 vertices per polygon, 8 holes and 8 masks per zone, image up to 16384 px. Polygons must be simple (no
  self-intersection, no repeated vertex, non-zero area); holes lie strictly inside the outline and do not touch each other.
- Images are referenced, never embedded: only `/local/...` and `/api/image/serve/...` paths are accepted. Inline `data:` URIs,
  markup, other hosts and `..` are rejected, so no external SVG content can enter the layout.
- Editing helpers (`movePoint`, `insertPoint`, `removePoint`) are immutable and return `null` when the result would be invalid.
  `pointerToNormalized` maps a touch/mouse position to the image and clamps it.

## Persistence and upload: what still has to be verified on a real Home Assistant

Not verified here (no HA instance in this environment); these are the intended mechanisms to check first:

1. Layout: the card editor emits `config-changed` with the new card config, which HA stores in the dashboard. Open question:
   size limits and whether images can stay out of the dashboard config (they do, by reference).
2. Image upload: HA's own authenticated upload for the `image` integration (admin-only) with files served from
   `/api/image/serve/<id>/<size>`; alternative is a user-placed file under `/config/www` served as `/local/`. The editor must
   work with either, which is why `ref` is an opaque path.
3. Private data: nothing in this module or its tests contains site data; `tools/export_public.py` scans it like any other file.

Proposal to the runtime track: connect the editor only through `normalizeLayout` and the registry's `{surface: [area ids]}` map.

## Editor state (`ha/src/climate-editor.js`)

A pure reducer, not bundled into the card yet (the DOM editor and persistence come next). `create(stored, zonesBySurface)`,
`reduce(state, action)`, `toGeometry(state)` (normalized view for rendering), `toStored(state)` (what to persist: it also
keeps data of floors or areas the registry no longer knows, reported in `state.retained`), `isDirty(state)`.

Actions: `set_image`, `clear_image`, `place_marker`, `remove_marker`, `begin_mask`, `begin_hole`, `add_vertex`,
`undo_vertex`, `finish_draft`, `cancel_draft`, `move_vertex`, `delete_mask`, `undo`, `redo`, `saved`, `registry`.
A rejected action returns the previous state with `error` set (`invalid_image`, `unknown_zone`, `invalid_polygon`,
`invalid_mask`, ...); nothing half-valid is ever stored. Undo and redo cover committed edits only (100 steps) and close an
open draft. Mask indexes refer to the normalized mask list of the zone.

## SVG region import (`ha/src/climate-svg-import.js`, #131)

`parse(text)` turns an SVG text into bounded numeric geometry: `{svg_import_version: 1, view: {width, height}, regions:
{<path id>: {fill_rule: 'evenodd', rings: [[[x, y], ...], ...]}}, errors}` with x, y normalized to the viewBox. The text is
never handed to a DOM parser, never injected as markup and never executed. Only `svg`, `g`, `path`, `title` and `desc` are
accepted; scripts, styles, images, `use`, foreign content, DOCTYPE/ENTITY, comments, CDATA, `href`, `style`, `on*`
attributes and any `transform` are rejected with a specific error code, and any error rejects the whole file (the caller keeps
its existing configuration). Paths use absolute `M L H V Z` only; lower-case and curve/arc commands are rejected. Every
subpath is one ring, kept in order and never simplified, merged or re-wound, so holes and disconnected parts survive for
even-odd rendering. Rings may touch or cross themselves (this bounded compound representation is separate from the polygon
editor's simple-polygon validator, which is unchanged). Limits: 1 MiB, 256 regions, 64 rings per region, 2048 vertices per
ring, 20000 in total. `aspectMatches(result, image)` checks the viewBox against the surface image within 1%.

The stored shape (`regions` and `bindings` per surface) is the one in [imported-mask-contract.md](imported-mask-contract.md).

### Editor actions for imported regions

`import_regions {surface, svg}` parses the text, rejects the whole import on any parser error (`import_<code>`, for example
`import_unsupported_command`), on an aspect-ratio mismatch with the surface image (`aspect_mismatch`) or when the runtime
normalizer refuses the result, and otherwise replaces the surface's regions in one undoable step. Existing bindings are kept,
including those of regions that are gone; they re-attach when a region with the same id is imported again. `bind_region`
(`unknown_region`, `unknown_zone`), `unbind_region` (`not_bound`; the region stays) and `remove_region` (drops the binding
too) complete the set. `listRegions(state, surface)` returns `{id, rings, vertices, target}` for the editor list. Several
regions may share one target. Polygon masks and markers are unaffected. Nothing here uploads files or touches HA: the SVG text
is supplied by the caller.
