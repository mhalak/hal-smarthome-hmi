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

### Image alignment (crop, #33; runtime in `imported-mask-contract.md`)

The SVG viewBox is the fixed reference canvas; the surface image may have any ratio and is cropped to cover it
(`alignment {aspect_ratio, zoom, pan_x, pan_y}`, rendered with `imagePlacement`). No image is needed to import.

- `import_regions` stores the regions and the alignment (`aspect_ratio` = viewBox width/height, zoom 1, pan 0.5/0.5). A surface
  that already has an alignment keeps its reference: a file whose ratio differs by more than 1% is `aspect_mismatch`. Without an
  alignment (legacy data), existing markers or masks were placed in image-ratio coordinates, so they must still fit the image
  (`aspect_mismatch` otherwise); with none, the new alignment is created.
- `set_alignment {surface, zoom, pan_x, pan_y}` changes only zoom (1..8) and pan (0..1). The ratio cannot be changed here;
  `invalid_alignment` for bad values, `no_reference` when the surface has no alignment yet (import a mask file first).
- With an alignment `set_image` accepts any valid image and `clear_image` is allowed; the reference canvas is retained.
- Legacy surfaces with regions but no alignment keep the old protection: `set_image` must match the current image ratio
  (`aspect_mismatch`) and `clear_image` is `image_in_use`. Image-less legacy regions have no known reference: `set_image` is `reference_required` (nothing changes) until the mask file is
  imported again, which establishes the alignment; an image never invents the reference.
- All edits are single undoable steps and nothing changes on a rejection.

## Editor panel model (`ha/src/climate-editor-panel.js`, #32/#33)

The DOM-free layer between the reducer and a future DOM editor; not bundled into the card. A host keeps one
`model = {state, ui: {surface, selected, hover}, status}` from `create(stored, zonesBySurface)` and calls
`dispatch(model, intent)` for every user action. A rejected intent returns the same `state` with `status = {ok: false, code,
text, details}`; nothing half-valid is ever applied and the input model is never mutated.

Intents: `select_surface {surface}`, `select_region {region}`, `hover_region {region|null}`, `clear_selection`,
`import_svg {svg}`, `set_image {image}`, `set_alignment {zoom, pan_x, pan_y}`, `assign {target}`, `unassign`, `remove_region`, `undo`, `redo`, `mark_saved`,
`registry {zonesBySurface}`. Selection is dropped whenever its region or surface no longer exists (undo, a replaced import,
a registry change).

`view(model)` is everything a panel shows, as plain data: `alignment` (or null), `background` (`{ref, left, top, width, height}` as
fractions of the reference canvas from `imagePlacement`, or null), `can.align`, `surfaces` (with region counts), `rows` (id, rings, vertices,
bound, target, selected, highlighted, a text label), `targets` (the surface's zones with how many regions use each and which
one the selected region has), `orphans` (bindings whose region is not imported right now; they are retained and re-attach on
re-import), `retained` (stored data of surfaces or zones the registry no longer knows), `dirty`, and `can` (which buttons are
enabled). `previewPaths(model)` returns render-ready regions in the unit square (`VIEWBOX` `0 0 1 1`): path data built only
from validated numbers and the letters `M`, `L`, `Z` (lossless numbers: shortest round-trip form, exponent notation for very small values), `fillRule: 'evenodd'`, the 34%
default opacity, and `state` = selected | highlighted | bound | unbound. A failed import lists every parser problem found
(at most five in `status.details`, each plain text such as `Unsupported path command "C"`); messages never echo file content
beyond a sanitized command or element name. `describeError(code, detail)` maps every reducer and import code to an English
sentence and never repeats arbitrary text.

Not covered here, and verified separately on a real Home Assistant: rendering these paths in the DOM, the file picker and
drag and drop, image upload and its authorization, and persisting `toStored(model)` through the card editor's config-changed
event.


## Editor DOM layer (`ha/src/climate-editor-dom.js`, #32/#33)

Draws the panel model and turns user actions into panel intents; not bundled into the card yet. `create({document, root,
stored, zonesBySurface, readText, uploadImage, save})` renders into `root` and returns `{render, dispatch, model, view, stored}`.
Everything environment-specific is injected: `readText(file)` (default `file.text()`), `uploadImage(file) -> {ref, width,
height}` (the one place that talks to a Home Assistant upload endpoint; omitted = the image control is disabled) and
`save(storedGeometry)` (the host writes the card configuration; `configChanged(config, stored)` builds the `config-changed`
detail `{config: {...config, geometry}}`). Only `textContent`, `setAttribute` and generated numeric SVG paths are used, never
`innerHTML`.

Behavior: files are gated before they are read (SVG 1 MiB; PNG/JPEG/WebP up to 10 MiB), the reducer validates the result again; a
failed read, upload or save changes nothing and never echoes the error; controls are disabled while an operation runs and an
answer that arrives after the user switched surface is dropped; zoom/pan sliders preview live (same `imagePlacement` and paths as
the runtime) and commit one undoable `set_alignment` on `change`; region rows and preview paths select, and hovering a row
highlights its path. The save button marks the state saved only after `save` resolves.
