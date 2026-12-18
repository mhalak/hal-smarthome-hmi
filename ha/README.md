# Climate Lab for Home Assistant

[Product guides](../docs/README.md) · [Compare floors](../docs/features/climate.md) · [Test installation](docs/deployment.md)

Climate Lab is the experimental Home Assistant frontend. A site profile supplies floor plans, zones, demo data, overview artwork and entity bindings. The build reads theme tokens from `shared/`.

The [Climate Lab plan](../docs/features/climate.md#three-dashboards-two-ways-to-open-each-one) pairs Heating, Cooling and Ventilation on the HMI with dedicated Home Assistant dashboards. The current build previews the room and floor comparisons shown in the [gallery](../docs/screenshots.md).

From the repository root

    python tools/build_ha.py
    node --check dist/ha/www/smarthome-climate.js
    python -m unittest discover -s ha/tests -v
    node --test ha/tests/*.test.cjs

For a [local preview](../docs/getting-started.md#try-climate-lab), build the synthetic example and serve only `dist` on the loopback interface.

Build output is `dist/ha-frontend.zip` (HA-only runtime files, manifest and demo dashboard). See [test deployment runbook](docs/deployment.md). No HACS dependency. No real device commands or auto-deployment. For incremental live telemetry, bind zones one at a time in the site profile's dashboard YAML. V0.6 renders read-only in-card details; no HA control dialog or service calls. The packaged dashboard binds the rooms listed in the site profile's dashboard YAML in live mode. Unmapped rooms retain neutral geometry without numbers and are excluded from the measurement list. The local preview uses simulated readings for every zone of the profile. Sensor freshness must be verified on each installation.

Zone selection opens a read-only history panel: 24h default, 1/3/6/12/24/48h or 7d time windows, compact range dropdown, refresh and interactive cursor. Uses authenticated HA Recorder history with all attributes; see [test installation](docs/deployment.md).

V0.6: tap the selected zone again or use the close button; list mode shows only measured rooms above details, with map/legend hidden. Measured zones render an outline thermometer icon and humidity when verified data exists. Explicit installation valve mappings are packaged in dashboard YAML. Existing HA dashboard migration must add only approved missing valve/humidity mappings; preserve zones and owner customizations.

V0.6.1 restores room names at narrow viewports above temperature and humidity, with larger measured-room labels and compact neutral labels. Humidity mappings are supplied by the selected site profile.

V0.7 replaces the min/max header with two compact, responsive distribution cards for temperature and relative humidity. Each shows the mean, population standard deviation (±, two decimals), actual measured dots and always-visible short room labels, a dashed mean line and shaded μ±σ interval. Temperature and humidity sources are independently deduplicated; live and demo are separate. No new entity mapping or live configuration change. See docs/distribution.md.

V0.7.1 normalizes distribution axes to ±2σ for nonzero spread, zooming into closely clustered readings without changing population statistics. Outliers extend the domain and zero dispersion uses a small fallback; humidity remains within 0–100%.

V0.7.2 supersedes ±2σ scaling with symmetric ±1.1 × maximum absolute deviation, while preserving actual σ and physical humidity bounds. Companion entity IDs are defined in the site profile.

V0.8 aligns schematic floorplans in a common SVG viewport and coordinate system while preserving configured bindings and overlays. See [site profiles](../examples/site/README.md).

## House Overview

A custom illustration and masks are stored in the site profile as `overview/house.json`. Build inserts them into the generated dashboard YAML, never the served module. Preserve existing zone, valve and humidity bindings during deployment and add only the generated `overview` property. Overview opens by default if configured unless `default_floor` selects ground or first. Masks reuse the palette at 34% opacity; tap a mask to open its floor. LIVE means deduplicate sources, never mix demo and live, and exclude missing measurements. Delta requires comparable sources. The 24-hour trend reuses Recorder history processing, averages unique live entities at recorded changes, leaves unavailable data blank, refreshes at most every five minutes during HA updates and never fabricates demo history. No new sensors, service calls or HMI firmware changes. Verify private YAML save/load, mask navigation and history in authorized HA deployment.

### Thermal palette and house labels

Shared bands: below 8 °C blue; 8–15 light blue; 15–20 teal; 20–22 cool green; 22–24 preferred bright green; 24–28 orange; 28–32 red; 32+ burgundy; no data neutral. Lower limits inclusive, upper limits exclusive. Floor room fills, overview masks and temperature text consume the same canonical bands with separate contrast-aware colors. The legend uses the mask swatches; the 24-hour chart retains fixed floor-identity colors. House labels retain their anchor positions with larger 56-unit type and 94-unit panels for mobile readability.

### Custom house artwork

For a version 2 card, open the visual editor and choose a floor or Overview.
Import a mask SVG with named absolute M/L/H/V/Z paths. Select a region and
bind it to an area or floor. To draw manually, select an area, place a marker
or tap around a polygon and finish it. You can also add holes and undo edits.

**Allow image upload** sends a background to Home Assistant when you choose a
file. Anyone with the resulting URL can view it, even after you cancel. Use
a non-sensitive image. A simple SVG background becomes a neutral PNG drawing.
Use the zoom and pan controls to align an image to the imported mask layer.
Check the preview, press Save in the editor, then save the dashboard in HA.
See the [geometry contract](docs/editor-geometry-contract.md) for limits.

## Site profiles
Everything specific to one building (floor plans, zone ids and names, overview artwork, simulated temperatures, entity bindings) lives in a site profile directory, not in the product. `python tools/build_ha.py` resolves it as `--site DIR`, then `$SMARTHOME_SITE_DIR`, then `site/`, then the synthetic `examples/site/`. See [examples/site/README.md](../examples/site/README.md) for the layout and how to add your own, and `tools/site_profile.py` for the validation rules. The generic tests in `ha/tests` run against whichever profile is resolved, and public CI runs them only against the synthetic example.

For a private migration, copy the example to a directory outside the checkout.
Set `private` to `true` in its `profile.json` before replacing artwork, geometry,
demo values and dashboard bindings. Run `python tools/build_ha.py --site /private/profile`
and check `dist/ha/manifest.json` for the expected name and
`contains_private_floorplan: true`. Keep the entire output directory private,
including the preview and ZIP. See [legacy migration](docs/legacy-migration.md)
for mapping existing zones to Home Assistant registry IDs.

Public HA and coverage jobs reject a checkout containing `site/`, symbolic links
in the example profile or a missing/invalid public flag. Review example content
before committing. The flag alone cannot identify real building data.
