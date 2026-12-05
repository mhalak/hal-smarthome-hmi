# Screen 05 — Electrical Cabinet / Manual Control

Status: Initial requirements baseline from the user story. Source of electrical topology, transport, command contract, authorization and final GUI layout are open. No wiring assignments, live device capabilities or implementation are asserted by this document.

## User story

As a resident or authorized service user standing at the electrical cabinet, I want to search for an outlet/load, relay or other electrical designation and inspect its complete documented electrical connection path and physical location in the house. I also want to issue an intentional manual relay command from the HMI and observe its result, so I can diagnose and verify wiring and functionality on site without using a phone. I also want to see the measured internal cabinet temperature to understand its current thermal condition.

## Requirements

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-CAB-001 | The HMI shall provide an Electrical Cabinet / Manual Control view following common GUI navigation and adaptive layout requirements. | Demonstrate the view at 800 × 480 and another supported viewport. |
| HMI-CAB-002 | The view shall use a structured inventory of the house's documented electrical topology, including outlet/load designations and locations, relay identifiers, circuit-breaker identifiers, RCD/FID identifiers and supply phases as applicable. | Load a representative topology containing all component types. |
| HMI-CAB-003 | The topology shall be updateable independently of recompiling individual GUI views; the inventory shall not hard-code the number of relays, breakers or loads. The authoritative source and synchronization mechanism remain TBD. | Add or correct an inventory record and verify it is reflected after a supported update. |
| HMI-CAB-004 | The HMI shall support touchscreen search by electrical designation, including outlet/load identifiers and relay identifiers (e.g. R150). | Search a known outlet and known relay; verify correct matches. |
| HMI-CAB-005 | Selecting an outlet or load search result shall show its documented physical location, controlling relay if present, circuit breaker, upstream RCD/FID and supply phase(s), as applicable. | Verify against a fixture with and without a controlling relay. |
| HMI-CAB-006 | Selecting a relay search result shall show its documented electrical relationships, upstream protection and phase(s), and associated outlet(s)/load(s) and physical location(s), when known. | Verify a relay connected to one or multiple loads. |
| HMI-CAB-007 | The view shall distinguish absent components, unknown/unverified assignments, multiple associations and unavailable topology from confirmed wiring information. It shall not fabricate a connection path. | Exercise incomplete, ambiguous and unverified mapping records. |
| HMI-CAB-008 | The view shall display the available current relay state separately from static topology. Stale/unavailable feedback shall not be shown as a confirmed ON or OFF state. | Test ON, OFF, unknown, offline and stale feedback. |
| HMI-CAB-009 | The view shall provide a manual activation control for a selected, eligible relay and issue a manual command through the approved system command path on an intentional user action. | Select an eligible test relay, activate it, and verify the expected command and result. |
| HMI-CAB-010 | The command target shall be explicitly associated with the selected relay's stable identity and validated against current configuration; a search, page transition, data refresh or selection alone shall never actuate a relay. | Search and navigate without emitting commands; exercise changed/invalid mappings. |
| HMI-CAB-011 | Manual relay commands shall respect existing authorization, equipment interlocks, protection logic and any applicable manual-control restrictions. The HMI shall not bypass these by issuing raw unrestricted relay writes. | Exercise allowed, blocked, protected and interlocked commands; verify rejected operations do not actuate outputs. |
| HMI-CAB-012 | The HMI shall distinguish command pending, accepted/rejected, failed/timeout and observed relay state, to the extent supported by the approved command path. A successful transport acknowledgment alone shall not be presented as verified physical actuation. | Simulate delayed acknowledgment, rejection, timeout and unchanged feedback. |
| HMI-CAB-013 | Loss of communication or an outdated/invalid relay mapping shall prevent unsafe or ambiguous actuation; read-only topology may remain available with its freshness/verification status when supported. | Disconnect the gateway and invalidate mapping; verify no unintended command. |
| HMI-CAB-014 | Relay operations shall be traceable to the HMI manual-control origin; correlation of request, target, time and outcome shall be supported. Exact logging destination/retention remains TBD. | Trace a command and its outcome through the approved system path. |
| HMI-CAB-015 | The view shall preserve the distinction between documented electrical connectivity, reported relay state, and independently verified physical energization. It shall not represent the topology or a relay OFF indication as proof that a circuit is electrically safe. | Review UI labels and demonstrate a case where relay feedback is unavailable or does not prove outlet voltage. |
| HMI-CAB-016 | The cabinet service overview shall display the current measured internal electrical-cabinet temperature in degrees Celsius, with a clear measurement-location label and explicit unavailable/stale status when necessary. The measurement source and sensor placement shall be confirmed before integration. | Inject representative current, stale and missing temperature values; verify units, location and availability indication. |
| HMI-CAB-017 | The electrical inventory and connection-path diagram shall include individual branch energy meters where installed and mapped, positioned according to the documented measurement boundary and actual electrical topology. The view shall distinguish branches without a meter from unknown meter assignments; CT-based measurement shall not be represented as a fictitious series-connected device. | Test a directly metered branch, a CT-metered branch, an unmetered branch and an unknown mapping; verify diagram and associated loads. |
| HMI-CAB-018 | When a selected electrical component is associated with a mapped branch energy meter, the service view shall display its available current measurements with explicit units, meter identity, measurement scope and data freshness. Selecting the meter shall expose available detailed readings through a reusable detail view. Shared branch readings shall not be presented as individual downstream load consumption. | Inject readings for several meters and shared downstream loads; verify correct association, stale/unknown states and meter-detail navigation. |

## Electrical inventory and search — proposed data model

A verified electrical-cabinet mapping is the authoritative source or input to a generated inventory. Do not establish another independently edited source until ownership and synchronization are agreed.

Represent topology as linked records rather than a fixed tree of labels. Example record types:

- Cabinet/panel, RCD/FID, breaker (including pole/phase information), relay/channel, branch energy meter and its measurement boundary (direct or CT-based as applicable), outlet/load, physical room/location.
- Stable IDs, display labels, aliases/searchable designations, asset type, upstream/downstream relationships, and optional notes.
- Mapping verification state (e.g. confirmed, unverified, unknown, known not connected), source revision and update timestamp.
- Relay-to-control-address binding (stable logical relay ID and validated device/channel mapping) separate from its human-readable label.
- Multiple loads per relay/breaker, directly connected loads with no relay, multiple upstream protection stages where applicable, single-phase and three-phase circuits; link each meter to its measured circuit/conductors, downstream scope and validated telemetry source. Meter identities and topology are independent of individual Modbus register addresses.

Illustrative connection path only (not an actual mapping): supply phase(s) -> RCD/FID -> circuit breaker -> optional relay -> outlet/load(s) -> documented room/location. The software must display the actual recorded topology, not assume every installation follows this exact ordering or has exactly one protection device of each type.

Candidate search: case-insensitive exact and partial identifier matching; recognize R150-style relay labels and room/load names or aliases. Consider breaker/RCD identifiers and reverse navigation through linked records. Prioritize exact designation matches. Display a clear result list before opening an ambiguous match. An on-screen keyboard and a numeric quick-entry mode are candidate controls.

Candidate synchronization: generate a compact versioned JSON or equivalent snapshot on the server from the maintained inventory, validate and cache it on the HMI, refresh on demand/periodically as appropriate. Network transport (e.g. Wi-Fi/HTTP) versus delivery via the m2m gateway/RS485 remains open. Keep large inventory transfers out of normal time-critical Modbus polling. Validate schema, revision and record integrity; apply a complete valid revision atomically, preserving last-known-good read-only data on update failure. If control mapping cannot be validated against the current authoritative revision, disable actuation. Do not store infrastructure credentials inside published inventory assets.

## Branch measurement display

Include a compact meter node only when the documented branch is measured. For a direct-connected meter, place it in its recorded electrical order. For a CT meter, associate the meter graphically with the monitored conductors/measurement point instead of implying that load current flows through the meter electronics. Display all relevant mapped meters if more than one measurement boundary applies; provide explicit selection/overflow rather than silently choosing an unrelated meter.

Candidate overview readings: active power (W/kW), current (A), voltage (V), cumulative active energy (kWh). Detailed view may additionally show per-phase voltage/current/power, power factor, frequency, import/export energy and historical power/energy if supported by the actual meter/register mapping and backend history. Keep cumulative energy distinct from period consumption; distinguish measured aggregate totals from inferred device consumption. Show data freshness and unknown/unsupported states, never substitute zero for missing telemetry. Reuse the energy-screen telemetry/history components where feasible; meter detail is not a new AUTO-rotation screen. Meter node selection is read-only; meter configuration or counter reset is not requested.

## Manual command architecture — proposal, not a finalized interface

The HMI remains a Modbus RTU slave if the existing bus architecture is used. It must not spontaneously transmit RTU requests or function as another bus master. Candidate path:

1. User explicitly requests an operation on the selected eligible relay.
2. HMI exposes a request in a gateway-polled command/event mailbox (candidate extension of the shared mailbox proposed for Water & Maintenance).
3. m2m gateway consumes the request through its existing serialized transaction mechanism, then submits a manual-control command to the designated command authority via the approved SmartHome/gateway path.
4. Command authority validates the current target mapping, manual-control eligibility, authorization and interlocks, then allows or rejects the operation.
5. Result and observed state are returned to the HMI. Transport acknowledgment, command execution and state feedback are separate concepts.

Use a distinct typed relay-control request, not a maintenance event. Proposed fields: unique request ID, origin HMI identity, stable relay ID, explicit desired state/action, creation time and expiration, and topology/configuration revision as appropriate. Final MQTT topic, payload, Modbus registers, acknowledgment semantics and state ownership must be agreed with m2m gateway and SmartHome.

Prefer explicit ON/OFF intent over ambiguous toggle for safe retry semantics. Manual deactivation is a natural candidate for debugging but exact permitted operations (ON, OFF, momentary/pulse, etc.) are not yet approved. Do not automatically retry an expired or ambiguous actuation, persist old control requests for replay after reboot, or assume a protected relay is safe to toggle. Distinguish idempotent request deduplication from confirmation of an actual physical output state.

Consider relay categories and restrictions for safety-critical or interlocked functions (e.g. water-valve/leak protection, motor direction pairs, essential equipment, and existing always-on policies). Existing protection and automation behavior remain authoritative; no unrestricted maintenance override or implied permission to bypass protection is introduced. Determine whether relay commands are one-shot requests or require an explicitly managed maintenance override, how normal automation may affect them, and what happens when a service session ends. Do not assume entering GUI MANUAL mode authorizes relay actuation.

## Accepted design direction

See [Electrical Cabinet / Service V2](../design/electrical_cabinet_v2.md) for the approved visual direction and static examples of metered/unmetered connections and meter details. Actual topology, telemetry, authorization and hardware validation remain open.

## Candidate GUI layout

- Shared header, ordered screen icons and navigation arrows.
- Prominent current cabinet internal temperature, independent of the selected electrical asset. Candidate additional diagnostics include technical-room temperature, temperature history and configurable warning limits; no alarm threshold or cooling control is approved yet.
- Search field and optional quick-entry keyboard.
- Search results (designations and room/load labels).
- Selected asset details: phase(s), upstream RCD/FID, breaker, optional relay, downstream load(s) and physical location(s), with explicit mapping verification status.
- For a mapped measured branch: show a compact live meter-reading panel plus meter details on selection; reclaim space on branches with no meter. Adapt the connection-path diagram to the extra measurement node without text overlap.
- For a selected eligible relay: current reported state, intentional manual action control(s), pending/result indication, and reason when control is unavailable.
- Proposed service access: explicit confirmation or dedicated unlocked service mode, with protected actions disabled. Exact interaction and access policy TBD. Navigation AUTO/MANUAL is not the service authorization state.
- Consider direct links from a load to its controlling relay and back to the connected loads. No claim of live voltage detection unless separately measured and validated.

## Acceptance scenarios

1. Search a designated outlet with a confirmed relay, breaker, RCD and phase; verify the complete path and room.
2. Search a directly wired outlet without a relay; show the documented components without inventing a relay or presenting a control button.
3. Search R150 in a fixture; show all documented connected loads and upstream components, without asserting a real house assignment for R150.
4. Verify partial/ambiguous search, multiple loads, multi-phase circuit, unknown and unverified assignments.
5. For a permitted test relay, perform an explicit manual command and verify correct target, outcome and reported state; search/navigation alone produces no command.
6. Test unavailable gateway, stale mapping, denied command, interlock, duplicate request, timeout and restart. No stale/expired request may unexpectedly actuate a relay.
7. Update inventory independently of GUI firmware; verify corrected mapping and that invalid updates do not enable incorrect relay control.
8. Demonstrate AUTO scrolling and MANUAL navigation without accidental actuation; define service dialog timeout behavior consistently with shared GUI requirements.
9. Verify state labels cannot be interpreted as proof of electrical isolation; physical testing and safe electrical work procedures remain independent of the HMI.

10. Select a branch with a mapped meter and verify correct live values and measurement scope, including multiple loads sharing a meter, CT topology, three-phase data, and missing/stale telemetry.

## Open decisions

- Confirm branch meter IDs, actual wiring order/CT locations, shared measurement boundaries, register-to-entity mapping, available metrics and historical data sources. Final meter detail layout is open.
- Authoritative inventory format and owner: structured inventory, server-side generated artifact or another canonical model; required fields and verified/unknown statuses.
- Transport/update strategy: network access directly from HMI, transfer through m2m gateway, initial provisioning, caching and revision synchronization.
- Exact search fields and GUI layout, keyboard/quick-entry controls and result navigation.
- Integration contract with existing SmartHome manual-control messages and m2m gateway; inspect existing implementations before defining topics, payloads or registers.
- Eligible relay classes, ON/OFF versus pulse operations, service authorization/PIN/confirmation, behavior with normal automations and protections, command expiry and audit retention.
- Feedback availability (logical output, relay contact, independently measured power); freshness and timeout policy.
- Whether this command view should appear during normal AUTO rotation, and whether maintenance controls require an explicit service session even when displayed automatically.
