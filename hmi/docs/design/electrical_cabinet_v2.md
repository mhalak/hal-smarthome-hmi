# Electrical Cabinet / Service — design proposal V2

**Status:** User-approved visual direction; static reference for future implementation, not final hardware-validated layout or live controls. Reference viewport 800 × 480. All identifiers, wiring paths, statuses and measurements shown in these snapshots are illustrative, not actual verified house wiring.

![Measured branch](../../assets/design/electrical_cabinet_v2_metered.svg)

![Unmetered branch](../../assets/design/electrical_cabinet_v2_unmetered.svg)

![Meter detail](../../assets/design/electrical_cabinet_meter_details.svg)

![Three-phase detail](../../assets/design/electrical_cabinet_meter_three_phase.svg)

## Shared visual direction

- Screen 05 in the five-screen navigation sequence. Reuse dark industrial theme, ordered screen icons, arrows, settings and MANUAL indicator.
- Top row: measured cabinet internal temperature, gateway connectivity, electrical inventory/last-known revision status. Explicit stale/unknown states; do not label an unverified cached revision current.
- Left column: search by identifiers and names/aliases, type filters (including meters), matching assets, physical location and on-screen keyboard.
- Right: dynamically generated graphical connection path with clickable component nodes, measurement panel where applicable and relay controls only for an eligible selected relay. Keep labels separate from icons and avoid overlapping long asset names.
- Selecting a component can open its details and associated upstream/downstream records. For branches with multiple downstream loads or protection components, provide an expandable relationship view instead of implying a single fixed chain.
- Read-only inventory comes from the designated authoritative mapping or generated versioned snapshot; actual ownership, transport and cache policy remain open.

## Metered and unmetered branches

The sample direct-connected meter path is phase → RCD/FID → breaker → energy meter → relay → load. Render the actual recorded order, including parallel/shared measurement boundaries and multiple phases, rather than imposing this order. Represent CT-based measurement at the monitored conductors, not as fictional series wiring through meter electronics. A branch known to have no meter omits that node and reuses space for connected-component details; distinguish unknown mapping from confirmed absence.

For a mapped meter show identity, scope, freshness and available active power, voltage, current and cumulative energy in the overview. Do not attribute whole-branch readings to a single downstream load when several share the meter. Meter selection opens a reusable read-only detail view. Proposed additional readings: per-phase values, power factor, frequency, apparent/reactive power, import/export counters, daily/period energy, historical power chart, model and Modbus ID. Include units and actual supported data only. The three-phase snapshot illustrates phase breakdown; current bar scale is illustrative, not a safe-current limit. Detail views return to the service overview and do not join AUTO rotation.

## Intentional relay control

Search or node selection shall never issue a command. ON/OFF actions in the artwork are mock controls, enabled only for eligible targets after authorization and validation by the approved SmartHome command path. Show confirmation, pending/accepted/rejected/timeout states and separately observed relay feedback. Disable actuation when communication or the control mapping is invalid. Existing interlocks, protection and always-on policies remain authoritative. Relay state, meter readings and documented connections are not proof of electrical isolation. Exact permitted commands and session authorization remain open.

## Open details

Confirm cabinet sensor location, actual meter IDs/models/registers, measurement boundaries and topology, telemetry/history availability, layout/touch targets on hardware, search filter set, authorization and command acknowledgment semantics. Candidate temperature history, room temperature comparison and temperature thresholds were suggested but not approved. Firmware, data integration and real actuation are outside this design commit.

See [Electrical Cabinet requirements](../requirements/electrical_cabinet_requirements.md), [GUI requirements](../requirements/gui_requirements.md), and [Energy Overview](energy_overview_v3.md).
