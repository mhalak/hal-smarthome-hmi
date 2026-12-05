# Climate Lab registry geometry runtime (#121/#122)

The registry-mode card accepts the optional geometry layout as a **card config**
property. Example (all identifiers and images are synthetic):

```yaml
type: custom:smarthome-climate-card
layout_version: 2
zones:
  example_area:
    source: live
    entity: sensor.example_temperature
geometry:
  geometry_version: 1
  surfaces:
    overview:
      image: {ref: /local/example/house.png, width: 1600, height: 900}
      markers:
        ha:example_floor: [0.5, 0.4]
      masks:
        ha:example_floor:
          - outer: [[0.2, 0.2], [0.8, 0.2], [0.8, 0.7], [0.2, 0.7]]
            holes: []
    ha:example_floor:
      image: {ref: /local/example/plan.png, width: 800, height: 600}
      markers:
        example_area: [0.5, 0.5]
      masks:
        example_area:
          - outer: [[0.1, 0.1], [0.9, 0.1], [0.9, 0.9], [0.1, 0.9]]
            holes: []
```

- Surface keys are `overview` or `ha:<floor_id>`. The overview accepts floor
  keys (mean temperature, click to navigate) **and** area IDs (individual
  readings, click to navigate/select). A floor surface accepts only its own
  area IDs. IDs are HA registry IDs, not display names.
- The stored geometry is never mutated by the renderer. It is re-normalized
  using `SmartHomeClimateGeometry.normalizeLayout` after registry changes.
  Unknown surfaces disappear from rendering and return if the registry ID
  returns. Invalid image references, positions and masks are omitted.
- The image, even-odd SVG masks and HTML markers share the same aspect ratio.
  Coordinates are image-relative; edge anchors keep labels inside the image.
  Masks use the existing temperature palette at 34% opacity, with no fill for
  missing readings, and remain below the labels. A label can exist without a
  mask. Images with different aspect ratio than the stored metadata or failed
  loading fall back to the usable list/overview statistics.
- The legacy compiled-profile path is unchanged. The new geometry renderer
  does not edit or upload files, make HA service calls, or change runtime
  settings. It reads the same explicit live zone bindings and statistics.
- The upcoming visual editor is responsible for durable image upload, privacy,
  permissions, editing and saving the configuration. /local/ is supported as
  a manual reference but can be public on HA installations; do not use it
  for sensitive images without separately verifying access controls.
  Native HA upload/serving and dashboard persistence still need live HA tests.
