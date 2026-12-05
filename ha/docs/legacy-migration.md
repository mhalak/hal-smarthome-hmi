# Prepare a legacy Climate Lab migration

The legacy site profile stays private. The preparation command is offline; it
does not upload images, fetch registry IDs, change HA configuration, or copy
site files into the product repository. It needs Python 3 and Node.js (the
same geometry validator as the HA card).

Create a private JSON mapping. Use actual floor and area **registry IDs**, not
display names. Every legacy zone and both legacy floors must be mapped uniquely.
For example, using the synthetic profile:

```json
{
  "floors": {"ground": "lower", "first": "upper"},
  "areas": {
    "ground.living": "living_room",
    "ground.kitchen": "kitchen",
    "ground.hall": "hall",
    "first.bedroom_1": "bedroom_one",
    "first.bedroom_2": "bedroom_two",
    "first.bathroom": "bathroom"
  },
  "overview_markers": {"ground": [0.3, 0.6], "first": [0.7, 0.2]}
}
```

Run from the repository root (select a new output directory outside the checkout):

```sh
python ha/tools/migrate_legacy.py --site examples/site \
  --mapping /private/mapping.json --output /private/migration
```

The output directory is private (0700 on POSIX). It contains:

- `house.jpg`: existing overview illustration.
- `ground.svg`, `first.svg`: neutral artwork with dynamic room labels and
  readings removed, same viewBox and aspect ratio as the legacy maps. Rasterize
  these to PNG retaining the exact aspect ratio if the HA uploader requires it.
- `geometry.json`: registry geometry, with normalized room anchors and validated
  simple room masks and bound imported overview regions. Overview floor anchors
  are optional explicit normalized inputs.
- `overview-masks.svg`: private SVG mask layer containing the original paths and
  stable IDs (`mask_1`, `mask_2`) for editor re-import; the geometry file already
  supplies their floor bindings.
- `mask-source.json`: original paths, viewBoxes and normalized rings, including
  compound paths and any masks outside the runtime validator's bounds.
- `report.json`: unresolved masks, missing image references and overview anchors.

Do not commit these files. Review the artwork, and upload it only to the intended
HA instance after verifying access controls. Once actual image references are
known, provide an optional `image_refs` mapping with keys `overview`, `ground`,
and `first` and rerun into a new directory. Use the generated SVG viewport
dimensions for the rasterized floor plans. Review the output and set the card's
`geometry` property to the contents of geometry.json.

Compound overview paths are retained as imported even-odd regions, with all
rings and the original topology. No automatic simplification is performed.
Masks exceeding runtime resource limits, and compound room paths whose fill
semantics are not established, are retained in the source report for review.
The legacy card and source files are unchanged. Zone entity bindings must be
migrated separately using the existing registry binding contract; this command
only prepares artwork and geometry. Test the result on HA before replacing
the old card.
