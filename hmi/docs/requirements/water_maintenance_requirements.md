# Screen 02 — Water & Maintenance

Status: Initial user-story requirements baseline. Optional features and proposed architecture are explicitly labeled. No implementation or integration is claimed.

## User story

As a house resident standing at the electrical cabinet, I want to see the current water flow, meter reading, leak sensors, main valve and treatment equipment status. When I replace a filter or refill softener salt, I want to record the service directly on the touchscreen and see a compact maintenance history, so I can estimate salt usage and know when to replace filters. I want adjustable service limits and clear warnings, and I want maintenance records to survive development mistakes or device replacement.

## Requirements

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-WAT-001 | The HMI shall provide a Water & Maintenance view following the common GUI/navigation requirements. | Demonstrate the view in AUTO and MANUAL modes. |
| HMI-WAT-002 | The view shall show current water flow and the cumulative water meter reading with explicit units (e.g. L/min and m³). | Inject known flow and total values, including zero flow. |
| HMI-WAT-003 | The view shall show current-month water consumption when a valid accumulated/monthly value is available (previous project goal). | Verify a month boundary and missing historical baseline. |
| HMI-WAT-004 | The view shall show the state of leak sensors, including active leak and unavailable/unknown status; an unavailable sensor shall not be represented as safe. | Exercise normal, leak, missing and stale values. |
| HMI-WAT-005 | The view shall show the main water valve state. Commanded relay state shall not be represented as verified physical valve position unless feedback is available. Valve control is not part of this requirement. | Test open, closed, unknown and commanded-only states. |
| HMI-WAT-006 | The view shall show available water softener and filter status; measured device states and maintenance estimates shall be distinguishable. | Test available and unavailable equipment data. |
| HMI-WAT-007 | The HMI shall provide a touchscreen action to record filter replacement and reset that filter's service tracking counter/baseline without resetting the cumulative water meter or modifying other filters. | Record replacement; verify only the selected filter's service baseline changes. |
| HMI-WAT-008 | Filter service limits shall be configurable by elapsed time and/or water volume since replacement (e.g. 6 months, 5,000 L). Exact configuration UI/API is TBD. | Vary each limit independently and test enabled criteria. |
| HMI-WAT-009 | The view shall show yellow maintenance warning when filter life consumption reaches 80% and red warning when it reaches 95%, with red taking precedence; exact-boundary values are included. | Verify at 79.9%, 80%, 94.9%, 95%, 100% and above. |
| HMI-WAT-010 | The view shall provide a compact maintenance log with dated service records, including filter replacement events. | Record multiple service events and verify visible log. |
| HMI-WAT-011 | Candidate feature: the user should be able to record how much softener salt was added and the date of addition, and see dated refill entries in the maintenance log. Quantity units, entry UI and correction policy remain to be finalized. | If approved, enter quantity and date, validate inputs and inspect log after restart. |
| HMI-WAT-012 | Confirmed service records and filter baselines shall survive normal power cycles and firmware restarts; maintenance records shall not depend solely on volatile HMI memory. Exact storage ownership and recovery design are TBD. | Record service, restart device/backend and verify data remains available. |
| HMI-WAT-013 | Missing or stale water meter, time or equipment measurements shall be identified as unavailable/unknown; they shall not silently reset a filter baseline or display a false normal condition. | Simulate missing measurements, time and invalid meter transitions. |
| HMI-WAT-014 | Integration candidate: replicate maintenance events to Home Assistant (or its persistent event/database infrastructure) so records can be recovered if HMI/development data are lost. Exact HA integration, storage and recovery procedure require agreement. | If approved, verify successful replication, failure reporting and recovery after losing the HMI-side data. |
| HMI-WAT-015 | The view shall graphically represent the reference water installation in the documented order: main valve, water meter, Filter 1, Filter 2, Filter 3, softener and house. The diagram shall show relevant status values and indicate water flow only from valid measurements. | Verify node order, normal flow, zero flow and unavailable measurements. |
| HMI-WAT-016 | Each pipeline node shall be touch-operable to open context-specific details. Merely selecting a node shall not trigger equipment actuation or a service counter reset. | Open every node's details; verify no control or reset is issued without explicit service action. |

| HMI-WAT-017 | The filter inventory shall support a configurable human-readable replacement cartridge model/part designation for each independently tracked filter, distinct from its stable ID and physical position. The full designation shall be visible in the filter detail view; a concise identification shall be accessible on the overview. Exact model-label placement and whether it replaces the generic Filter 1/2/3 display name remain open. | Configure three different cartridge designations; verify the corresponding filter detail and service action identify the correct asset. |
| HMI-WAT-018 | The Water overview shall expose individual current states of all configured leak sensors, using identifiable location/name and explicit DRY, WET, or UNKNOWN/UNAVAILABLE status. Valid dry state shall not be inferred from missing or stale data. The collection shall support adding/removing sensors without changing GUI code. | Inject mixed dry, wet, unavailable and stale states; add a sensor and verify individual accessibility. |
| HMI-WAT-019 | A WET indication shall be prominent on the Water overview even if the affected sensor is outside the currently visible portion of the list. A summary shall not claim all sensors are dry when any is wet, unknown or unavailable. The GUI shall retain access to every configured sensor when viewport space is insufficient. | Test overflow with an off-screen wet sensor, multiple alarms, all-dry and partial availability. |

## Proposed data model and filter evaluation (pending approval)

Support a configurable collection of independently tracked filters, each with a stable filter ID, physical position, name, replacement cartridge model/part designation, enabled time and/or volume limits, the applicable meter/source ID, last replacement timestamp, replacement meter reading, and current service state.

- Proposed combination rule: if both criteria are enabled, consumed life = max(elapsed-time ratio, volume-since-replacement ratio) × 100. The first limit reached governs the service warning; a disabled criterion is excluded.
- Proposed states: normal below 80%; yellow from 80% to below 95%; red from 95%; additionally show overdue at or above 100%. Use text/status icons as well as color. This is maintenance-life consumption, not a measurement of actual filter blockage or water quality.
- Show date of individual replacement, volume consumed vs limit, elapsed time vs limit when known, and the calculated percentage.
- The main meter remains cumulative. Volume since service = current valid relevant cumulative meter reading minus the recorded baseline, accounting for any meter rollover/replacement/reset via an explicit validated policy. Default to unknown if the difference is not trustworthy. A filter on a branch may require a different measurement source.
- Time units (calendar months vs fixed duration), handling missing criteria, counter discontinuities, and no-flow installations must be specified before implementation. An unknown enabled criterion must not imply that the service state is normal.
- A refill entry is an amount of salt added (proposed kg) and the date, not a measurement of salt remaining or exact consumption. Sum refills per period or compare intervals for an estimate; do not claim precise consumption without stock measurements.
- Proposed interactions: select a filter, press REPLACE FILTER, confirm the selected filter and date, then record the baseline; ADD SALT opens a quantity/date form, with a default current date only when trusted time is available. Do not silently accept invalid quantity or missing time.

## Proposed persistence and Home Assistant event architecture (decision pending)

A normal service event should be durable without the display becoming the sole source of truth. Suggested architecture: HMI provides the service-entry UI; m2m gateway transports it; SmartHome/HA or a designated persistent backend owns the canonical maintenance records and baseline projection. Optionally retain an HMI-side durable snapshot/queue as a second copy. Choose the authoritative source and backup/rebuild path before implementation. Merely sending a transient HA event does not establish durable storage: explicitly verify recorder/database retention, export and restore behavior.

Proposed event envelope (not a finalized wire contract): unique stable event ID, schema version, type (FILTER_REPLACED or SALT_ADDED), asset/filter ID, service occurrence timestamp, recorded timestamp; include meter source and baseline for replacement, positive quantity and unit for salt refill. Distinguish time of work from time of entry. Use the same event identity on retry. Corrections should be traceable rather than silently deleting records.

The HMI is a Modbus RTU slave on the existing meter bus. It must not originate unsolicited RTU frames or become a second master. For touchscreen writes, propose a small HMI event mailbox: gateway polls it through the existing serialized transaction queue, stores/forwards service events, and writes an acknowledgment back to the HMI. Define request/acknowledgment sequence, event payload encoding, idempotent duplicate handling, bounded retry/backoff, queue capacity and bus priority before implementing. Ensure the HMI shows a pending or failure state until a durable save is acknowledged; offline-entry behavior (durable queue vs explicit disabled action) is TBD. Do not report a successful replacement/reset if recording failed. Retries must not produce duplicate service entries or advance a filter baseline again. Avoid excessive flash writes.

No HMI action in this scope opens/closes the water valve, clears leak protection, or changes softener operating state. Existing SmartHome leak protection retains responsibility independently of HMI availability.

## Acceptance scenarios

1. Display known flow, total and monthly consumption; distinguish zero from unavailable.
2. Display normal/active/unavailable leak and valve statuses without implying physical feedback if unavailable.
3. Configure a 5,000 L and six-month filter; evaluate threshold boundaries. With proposed OR/max policy, 4,000 L reaches yellow even if the age is below 80%; 4,750 L reaches red. Test time-first condition separately.
4. Replace one of two independently tracked filters; verify the other filter and lifetime water meter remain unchanged. Confirm new baseline and dated event, only after successful save.
5. Restart HMI/gateway/backend and recover the last confirmed baseline and history, without duplicating an event.
6. If salt logging is approved, add a valid quantity/date, reject invalid quantity and verify chronological log.
7. If HA replication is approved, test HA unavailable, retry/duplicate delivery, durable storage confirmation, and recovery of maintenance history after loss of local data.
8. Simulate meter reset, missing baseline or stale source; never show a false healthy filter or manufacture a service event.
9. Interact with maintenance controls while MANUAL navigation is active and verify inactivity behavior per common GUI requirements; modal editing and AUTO interaction rules need design approval.

## Accepted design direction

See [Water & Maintenance V3 design proposal](../design/water_maintenance_v3.md) for the approved pipeline, individual leak sensor panel and filter detail interaction. The detailed layout remains subject to hardware validation.

## Candidate view layout

- Header with common navigation arrows and contextual settings gear.
- Upper horizontal pipeline diagram in the configured installation order, with touch-accessible details.
- Three primary readings: flow, meter total, current-month water consumption.
- Lower area includes individual leak sensor names/locations and explicit DRY/WET/UNKNOWN status, not only an aggregate indication; valve and softener status in the diagram and node details.
- Filter service list with per-filter progress and service state. Selecting a filter node or service row opens its detail view, including independent time/volume progress, last replacement, full cartridge designation and an explicit replacement confirmation action. Changing configuration alone does not reset counters.
- Compact dated maintenance log with candidate ADD SALT action.
- Adaptive overflow behavior and detailed service dialog TBD; keep reference 800 × 480 legible.

## Open decisions

- Leak sensor inventory, source mapping, panel layout, overflow behavior, and individual sensor details; do not assume that a composite hardware signal supplies per-sensor states.
- Initial filter count is three; exact names/types, overview model-label placement (above node vs replacing generic label), future expansion, whether every filter sees the same metered volume, and status readings exposed by the softener/filter devices remain open.
- Approve first-limit/max rule, calendar-month semantics, configurable thresholds vs fixed defaults, filter baseline source and reset/counter discontinuity handling.
- Salt refill feature and exact entry units, date/time, editing/correction and log size/ordering.
- Canonical storage, HMI durable backup, HA event/recorder integration and tested restore/retention policy; whether events should be mirrored automatically.
- Modbus event mailbox protocol, acknowledgment, persistence and failure behavior; interaction with gateway and SmartHome without blocking meter polling.
- Confirm replacement dialog/interaction, navigation behavior on touch controls in AUTO (common GUI document currently specifies arrows), and final layout.
