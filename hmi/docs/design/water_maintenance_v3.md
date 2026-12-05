# Water & Maintenance — design proposal V3

**Status:** accepted visual direction and filter-detail interaction, not a final hardware-validated GUI. Supersedes [V2](water_maintenance_v2.md) as the current visual reference. All values, cartridge labels and sensor locations in the SVG are illustrative.

![Water overview V3](../../assets/design/water_maintenance_v3.svg)

![Filter detail](../../assets/design/water_filter_details.svg)

## Changes from V2

- Retain the seven-node pipeline, dark shared theme and stylized technical icons. Show compact model identification for the physical replacement cartridge; exact label position (above the node or replacing generic filter name) remains open. Preserve stable filter identity and position.
- Move meter reading, monthly consumption and optional daily consumption into a compact strip under the pipeline.
- Lower area: individual leak sensors with named location and explicit DRY / WET / UNKNOWN, three independent filter-life bars and maintenance history. Show a persistent prominent alarm summary for wet/unknown sources; preserve access to every configured sensor with overflow. Sample locations are not verified installation mappings.
- Filter nodes and filter service rows open the detail view. Do not reset counters on selection. A detail view shows full cartridge designation, position, life estimate, separate volume and time usage/limits, last replacement and service action. Filter settings allow editing applicable model identification and service limits. Changing metadata alone does not reset service tracking.
- RECORD FILTER REPLACEMENT opens a confirmation showing filter identity and replacement date. Only after confirmed durable recording update the selected filter's baseline and log, preserving other filters and the cumulative meter. For backdated replacement, require a trustworthy meter baseline at the service time or explicitly handle missing history; do not silently substitute today's reading. Actual baseline and storage semantics remain open.
- Candidate event enhancement: preserve the cartridge model at the time of replacement in the historical record, rather than relabel old events after configuration changes.
- Labels and graphical objects must have separate reserved layout space; do not let dynamic model strings, status labels or values overlap icons, connectors, bars or neighboring labels. Intentional text within graphical containers is allowed with adequate contrast and padding. Long names should wrap or truncate predictably with full detail accessible. Validate layout and touch targets at 800 × 480 and other supported viewports, with long labels and changed text scale.
- Automatic switching to the Water view on a critical leak alarm was suggested, not approved. Keep independent SmartHome protection authoritative.

See [Water requirements](../requirements/water_maintenance_requirements.md) and [shared GUI requirements](../requirements/gui_requirements.md). Static snapshots reconstruct the accepted design, not executable UI or exact final typography.
