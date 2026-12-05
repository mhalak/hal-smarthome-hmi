# Climate Lab: registry-driven layout (first increment, #121)

A newly added card (including the card picker stub) starts in registry mode:

```yaml
type: custom:smarthome-climate-card
layout_version: 2
zones: {}
```

The first tab is always Overview, even before Home Assistant sends its registries.
The other tabs are derived from `hass.floors` and `hass.areas`, with stable floor
IDs (internally namespaced as `ha:<floor_id>`) and area IDs. Floors use registry
order when available, otherwise level and a stable ID tie-breaker. Unassigned
areas are not guessed into a floor. Changes to the registries update the tabs;
removing a selected floor returns to Overview. A removed area's explicit
binding is retained in the card configuration, not silently deleted.

This increment uses list mode when a floor has no plan. Areas are suggestions:
no sensor is automatically selected. Explicit bindings may be supplied in YAML
until the visual editor (#122) is integrated:

```yaml
type: custom:smarthome-climate-card
layout_version: 2
zones:
  example_area_id:
    source: live
    entity: sensor.example_temperature
humidity_entities:
  example_area_id: sensor.example_humidity
```

The existing read-only statistics, histories, details and deduplication use the
explicit bindings. No demo readings are generated in this mode; an unbound
area is shown as pending. A valid zero remains a real value. The
existing v1 compiled-profile configurations and demo preview are unchanged.

## Editor handoff

- Runtime layout is in `this.floors` (keyed by internal floor key); each entry
  has `label`, `zones` and `svg: null` for registry mode. Zone IDs are HA area IDs
  and temperature bindings are `zones[area_id]`.
- The next increments need a versioned image/marker/mask configuration contract
  and a durable HA storage mechanism, not a second building registry.
- The public product's currently bundled synthetic legacy profile is still
  used by explicitly legacy configurations; a later migration removes the
  need for site-specific bundles. No upload, positioned markers, masks, or
  live HA deployment are claimed by this increment.
