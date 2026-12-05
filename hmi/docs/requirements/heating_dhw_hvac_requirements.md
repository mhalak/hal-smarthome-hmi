# Screen 03 — Heating, DHW & Ventilation

Status: Initial requirements baseline from the user story. Equipment integrations, final signal inventory and layout are intentionally deferred until commissioning. No availability of vendor telemetry or implementation is claimed.

## User story

As a resident standing at the electrical cabinet, I want a concise overview of heating and domestic hot water (DHW/PTV) temperatures and, where integrated, the operation of the ventilation system. I want to understand heat-pump modulation and defrost behavior over a configurable historical period, and see the average indoor temperature with a drill-down into individual temperature zones. I also want to record cleaning and replacement of ventilation filters so that I can understand the current operating state and maintain the equipment without having to open Home Assistant.

## Requirements

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-HVAC-001 | The HMI shall provide a Heating, DHW & Ventilation information view using the shared adaptive layout, navigation and AUTO/MANUAL behavior. | Demonstrate the view at reference resolution and in both navigation modes. |
| HMI-HVAC-002 | The view shall display available current heating-system temperature readings with explicit labels and units. | Inject representative readings and verify values, labels and units. |
| HMI-HVAC-003 | The view shall display available domestic hot water (DHW/PTV) temperature readings separately from space-heating temperatures. | Demonstrate different heating and DHW temperatures without conflating the measurement points. |
| HMI-HVAC-004 | The view shall support adding temperature sensors and equipment metrics exposed by the heat pump through SmartHome/gateway integration. The exact signals are TBD after commissioning. | Add a new sensor through the proposed data/configuration interface without redesigning the common layout. |
| HMI-HVAC-005 | Candidate: display available ventilation-system operating status and measurements once its SmartHome integration has been commissioned and capability assessed. | If included, demonstrate the actual supported telemetry and unavailable state. |
| HMI-HVAC-006 | Ventilation filter maintenance records shall distinguish cleaning from replacement and identify the serviced filter or equipment and service date. | Record each action independently and verify correct dated records. |
| HMI-HVAC-007 | Ventilation maintenance records shall remain available after power cycles and firmware restarts. The maintenance model shall be compatible with reuse of the service-event workflow proposed for Water & Maintenance. | Verify confirmed service records survive restart and do not alter water-filter baselines. |
| HMI-HVAC-008 | The VRF/air-conditioning overview shall reside on a separate logical screen (Screen 04), not in the heating, DHW and ventilation overview. See [VRF requirements](vrf_requirements.md). | Verify independent navigation and no VRF panel in Screen 03. |
| HMI-HVAC-009 | Missing, unavailable, stale or unsupported readings shall not be represented as valid zero values, normal operating states or confirmed device states. Available measurements shall remain readable when optional integrations are absent. | Disconnect individual sources; demonstrate partial availability, stale data and unsupported functions. |
| HMI-HVAC-010 | The view shall remain extensible to additional temperature sensors and HVAC equipment without assuming a fixed number of sensors or temperature zones. | Add/remove fixture entries and verify layout and navigation. |
| HMI-HVAC-011 | The initial HVAC scope shall be monitoring and maintenance record entry only; direct equipment control is not requested. | Inspect touch actions and verify they do not issue heating, ventilation or cooling control commands. |
| HMI-HVAC-012 | When supported by confirmed heat-pump telemetry, the view shall show current modulation/load level, preferably as a percentage if that is the native or validated normalized quantity. The displayed label and unit shall distinguish compressor modulation, requested load, electrical power and thermal output; no invented percentage from an unrelated quantity. | Confirm source definition and test live values, idle, unavailable and unsupported signals. |
| HMI-HVAC-013 | The view shall provide a historical heat-pump operation chart over a user-configurable rolling time window, initially proposed as 24 hours with longer periods supported. The chart shall show available representative modulation/load telemetry, and may show complementary temperature or demand signals as configured. Missing data shall appear as gaps rather than zero. | Configure distinct time windows and verify timestamp alignment, units, missing samples, and accurate current/historical values. |
| HMI-HVAC-014 | When actual defrost state or events are available, the chart shall indicate defrost intervals/events on the same time axis, with a count for the selected window and duration information if supported. Do not infer confirmed defrost events from an unexplained power drop alone. | Exercise known defrost events, intervals crossing a window boundary, unavailable history and periods with no events. |
| HMI-HVAC-015 | The view shall support a dynamic collection of named indoor temperature zones and their associated valid sensor readings. The house overview shall show a representative average indoor temperature in degrees Celsius, based on a documented aggregation policy, with coverage/availability information. | Test multiple zones, missing/stale readings, added/removed zones and no valid inputs; verify average and coverage. |
| HMI-HVAC-016 | The overview shall include a recognizable stylized graphical representation of the user's actual house, with an associated average indoor temperature readout. Selecting it shall open a separate zone-temperature detail view containing approximate floor plans grouped by floor, with identifiable zones and their available temperatures. | Use a user-provided house reference and floor-plan/zone mapping; verify overview touch navigation, floor selection, correct zone associations and unknown states. |
| HMI-HVAC-017 | The contextual settings shall expose supported configurable history duration and relevant temperature-zone/measurement display preferences, without requiring GUI code changes. | Change history period and supported zone settings; verify chart refresh and configuration retention. |
| HMI-HVAC-018 | The house overview and floor-plan temperature detail shall be shared reusable GUI components accessible from Screen 03 and Screen 04, using a single common zone inventory, source-selection policy and average/coverage calculation. A detail view shall preserve its originating screen for return navigation. | Open the detail from each overview; compare data at the same snapshot, verify common configuration and correct return navigation. |

| HMI-HVAC-019 | When reliable matched thermal-output and electrical-input data or a validated manufacturer-reported COP are available, the heating overview or its equipment diagnostics shall display the heat pump's heating efficiency (COP), with a clearly identified operating mode and metric scope. Unsupported or invalid COP shall be unavailable rather than zero. | Validate manufacturer metric semantics or backend calculation with known input/output fixtures; test missing data, zero input, defrost and DHW/space-heating mode transitions. |

## Candidate data inventory — not confirmed hardware capabilities

The actual availability, units, update rates, semantics and source mapping must be verified after commissioning and SmartHome integration. Values listed below are suggestions, not mandatory telemetry.

| Subsystem | Candidate measurements / status |
| --- | --- |
| Space heating / Bosch heat pump | Heating supply (flow) temperature, return temperature, requested supply temperature, outdoor temperature, operating mode, compressor running, actual/reported modulation (%, Hz or other verified unit), requested load, heating demand, defrost/fault status, start/stop events or counters if exposed, reported COP or suitable thermal-output and electrical-input measurements. |
| Domestic hot water (PTV / DHW) | Cylinder temperature(s), target temperature, tank heating active, operating mode. Multiple tank sensors must not be conflated if present. |
| Ventilation / heat recovery | Operating level, supply/extract airflow, outdoor/fresh air temperature, supply air temperature, extract air temperature, exhaust air temperature, bypass state, filter warning, fault state, humidity or air-quality measurement if exposed. |
| Indoor temperature zones | Actual sensor-to-zone/floor mapping, measured temperatures, freshness, optionally target temperature and heating-demand state if exposed. |
| Additional context | Technical-room and cabinet temperatures are earlier project goals; exact view placement is open. |

Heating flow/return and ventilation supply/extract measurement labels must identify the actual physical measurement points. Do not infer unsupported temperatures, filter condition, equipment status or efficiencies. Current electrical consumption of HVAC equipment belongs in the Energy Overview unless a later decision adds a cross-reference.

## Candidate layout (not a final GUI design)

- Primary heating zone: large supply and return temperature values, operating state if known.
- Separate DHW zone: prominently displayed cylinder temperature and target if available.
- Ventilation zone: compact operating status and selected measurements, filter last-service information.
- Replace the former air-conditioning panel with a recognizable house illustration, average indoor temperature and access to a floor-plan zone view.
- Include current heat-pump modulation and a compact history chart on the main overview; a larger chart detail is a candidate. Use the available space adaptively; VRF is a separate Screen 04.
- Shared left/right navigation and visual tokens from [GUI requirements](gui_requirements.md).

Avoid filling the screen with fabricated readings or unused placeholders; final handling of not-yet-integrated equipment and adaptive overflow is TBD.

## Heat-pump diagnostics and zone details

The intent is to support diagnosis of modulation, cycling and defrost frequency, not to automatically declare that a heat pump is oversized. A high/low percentage alone is insufficient: consider operating mode (space heating vs DHW vs defrost), outdoor temperature, demand, minimum output, compressor starts and run durations, and measured supply/return temperatures if available. Actual signal names, units and history availability must be confirmed after commissioning. If compressor frequency is the only valid metric, display Hz rather than falsely relabeling it as %. Electrical input kW is not modulation percentage or thermal output. A normalized value requires a documented vendor definition or validated reference and must be labeled accordingly.

Proposed chart: rolling 24h default, selectable longer periods (e.g. 48h, 72h, 7d), common timestamp axis, modulation line with separately marked defrost intervals, and optional start/stop/operating-mode summary. Use appropriate aggregation from server-side history; preserve short defrost events when downsampling, distinguish unavailable event telemetry from zero events, prioritize bus bandwidth. Define count conventions (e.g. starts in window), event grouping and timestamp semantics before implementation. A chart can support manual assessment, not independently establish equipment sizing or faults.

Proposed zone average: one representative valid temperature per configured indoor zone, initially equally weighted; multiple sensors in one zone must not inadvertently overweight it. Decide weighting, excluded spaces and freshness rules with the user. Show valid/total zone coverage and label partial average; no valid zones means unavailable. Do not blend outdoor, cabinet or technical equipment temperatures into the indoor average unless explicitly configured for an indoor zone.

The house graphic should be a simplified custom technical silhouette based on a real photograph/elevation supplied or confirmed by the user; do not invent the actual facade or floor plan. Floor plans are approximate and can use user-provided drawings or verified zone boundaries; show each configured zone with name and temperature and an unavailable state as appropriate. Ground floor and upper floor are candidate tabs; exact floor plan and layout are TBD. A zone list may support accessibility/overflow. Floor-plan view is a drill-down, not an additional AUTO rotation screen unless separately approved. No thermostat control is implied. Screen 04 reuses this same overview and detail component, independent of VRF availability; see [VRF requirements](vrf_requirements.md). Device-local HVAC temperature readings may be shown separately, but common zone source selection must be explicit and consistent across both screens.

## Heat-pump efficiency (COP)

COP is useful thermal heating output divided by electrical input, using consistent measurement boundaries and time intervals. Display current valid COP where supported and consider a rolling-period efficiency based on total useful thermal energy divided by corresponding total electrical energy, rather than an arithmetic mean of instantaneous COP samples. A hydronic thermal-power estimate may be possible if actual heating-water flow, supply/return temperatures and fluid properties are known and compatible; temperature difference or electrical power alone cannot establish COP. Separate space-heating and DHW statistics where trustworthy mode-specific measurements exist. Account for defrost, standby and auxiliary/heater energy according to explicitly documented metric scope; do not conflate a compressor-only metric with whole-system efficiency. Underfloor heating is the heat distribution circuit, not a separate heat pump with its own COP; label circuit-specific efficiency only if the relevant energy boundary is actually measured. Proposed main-overview COP metric plus historical detail/period metrics remain subject to telemetry availability and layout validation.

## Ventilation maintenance

Reuse the generic maintenance process and durable-event architecture proposed in [Water & Maintenance](water_maintenance_requirements.md), subject to architectural approval. Candidate touchscreen actions: FILTER CLEANED and FILTER REPLACED, with asset/filter selection and date confirmation. These are distinct maintenance events; cleaning must not silently reset a replacement baseline unless a subsequently approved service policy explicitly defines that behavior.

Candidate service data: component/filter ID, last cleaning date, last replacement date, recent maintenance events, and configurable time-based service reminders if approved. Potential warning thresholds can reuse the shared water-filter UI pattern, but applicability, intervals, warning rules and counter-reset semantics must be defined for ventilation specifically. Water volume is not a meaningful ventilation filter metric. Operating hours or device-reported filter status may be considered only if appropriate telemetry is available.

If the shared Modbus event mailbox and HA replication design is adopted, ventilation service events should use the same durable acknowledgment, unique event identity, retry/deduplication and recovery approach. Do not claim successful service recording until confirmed by the approved storage policy. Source of truth and backup policy remain open.

## Commissioning follow-up / open decisions

- Connect and commission the heat pump and ventilation; inspect actual SmartHome entities and telemetry. VRF commissioning tracked on Screen 04.
- Inventory supported signals, units, measurement locations, freshness and quality indicators; decide which are meaningful on the HMI.
- Finalize layout of heating, DHW, ventilation, house node and modulation/defrost chart within 800 × 480; decide chart expansion and optional series.
- Define filter cleaning and replacement service intervals, component identifiers, editable dates, service warnings and history limits.
- Confirm zone inventory, sensor mapping, average weighting, house shape and approximate floor plans; decide placement of technical-room/cabinet temperatures separately.
- Agree shared service-event persistence and HA synchronization; this document does not finalize those architecture decisions.
- Finalize any vendor-specific mappings only after measured integration capabilities are confirmed.

## Acceptance scenarios

1. Show independent heating and DHW temperatures with correct labels and units.
2. Add an available heat-pump sensor and verify the adaptive view remains usable.
3. With ventilation not integrated, verify meaningful available information remains visible and no fictitious normal status is shown.
4. Record one ventilation filter cleaning and one replacement, confirm distinct dated records, and verify persistence on restart. Do not modify water-filter records.
5. After commissioning, simulate supported, offline, unknown and fault states for each included subsystem.
6. Verify shared navigation and timeout behavior, including maintenance form interaction once the common interaction rules are finalized.
7. Verify no equipment-control command can be issued through this view in the initial scope.
8. Verify modulation/actual unit and selectable chart range, including missing samples and recorded defrost intervals; verify no unsupported percentage or false zero event count.
9. Show partial and complete zone coverage, navigate to each floor, and verify temperatures and labels remain associated with the correct zone.
10. Verify VRF is a separate logical screen and not shown as an HVAC panel on Screen 03.
