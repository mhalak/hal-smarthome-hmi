# VRF and shared indoor-zone bench acceptance

Read-only first increment for an uncommissioned system. All example units, names, measurements and statuses are synthetic. Production has VRF disabled by default; enabling it before verified telemetry shows unknown values, not simulation.

- Bench build: navigate Energy -> Water -> Heating -> VRF -> Diagnostics, verify page count 5 and AUTO rotation. Production default: VRF omitted, page count 4. Verify build-time HMI_ENABLE_VRF override with usable source data later.
- Scenario 1: nine distinct unit tiles in a 3-column grid at 800x480; check heating, idle, off, fan, missing and stale states.
- Scenario 2: 11 units, including a fault on the last unit. Scroll to reach it, confirm prominent fault summary even when it is off-screen. No efficiency for fault mode.
- Scenario 3: cooling mode, cooling EER in W/W instead of heating COP, unsupported unit distinctly labeled.
- Scenario 4: unavailable inventory and system measurements; unknown is not off and not a zero efficiency ratio.
- Open individual units for full name/ID, equipment-local temperature, setpoint and diagnostics. Verify no commands exist. A refresh preserves the detail only if its stable ID is still unique; updates all text, otherwise returns to overview. Scroll position is retained where possible.
- Open Indoor Zones from Heating and VRF. Same shared details screen, same average and coverage, same zone inventory and floor grouping. Back returns to the originating overview. On inactivity timeout it closes and returns to AUTO. Changing the Heating bench scenario changes both summaries; changing VRF data does not alter canonical zones.
- Check explicit simulation indication in overview and detail views; verify production cannot display simulated input.
- Check real touch targets, text clipping, scroll, layout, and memory usage on the board. Record exact candidate SHA and artifact digest.

Pending: commissioned unit models and configured room assignments, source mapping, a transport-independent canonical live zone provider, actual house illustration/floor-plan integration, final design/diagnostics and runtime configuration. Current zone list is one shared interim detail, not a finished floor plan. No equipment control, release or deployment.
