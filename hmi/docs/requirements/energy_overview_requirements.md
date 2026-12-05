# Screen 01 — Energy Overview

Status: Initial requirements baseline from the user story. Optional content and unresolved decisions are explicitly identified below. No software implementation is implied.

## User story

As a user standing at the electrical cabinet, I want to see the current power flow between the photovoltaic system, house and grid (and battery storage when installed/enabled), and the consumption of individual monitored loads, so that I can quickly understand where power comes from and where it goes without opening Home Assistant.

## Requirements

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-ENG-001 | The HMI shall provide an Energy Overview view showing the current power flow between the PV system, house and electricity grid. | Demonstrate PV, house and grid nodes with representative data. |
| HMI-ENG-002 | The view shall display current PV production power, total house consumption power and grid exchange power with explicit units. | Inject known values and verify displayed readings and units. |
| HMI-ENG-003 | The view shall distinguish grid import, export and zero exchange; the sign convention shall be consistent across all representations. | Test importing, exporting and zero power. |
| HMI-ENG-004 | The graphical overview shall use the three main entities (PV, house and grid), with an optional fourth battery storage node as specified below; final visual encoding of connections and directions remains a design decision. | Inspect layout and verify flow direction changes with data. |
| HMI-ENG-005 | The view shall accept a dynamic collection of monitored consumers without hard-coding their number or device types into the GUI. | Add and remove consumer entries without changing view code; verify adaptive layout. |
| HMI-ENG-006 | Consumer data shall be able to originate from dedicated meters or integrated devices/subsystems exposing power measurements through SmartHome or the gateway. | Demonstrate both source categories using fixtures. |
| HMI-ENG-007 | The view shall distinguish missing, unavailable or stale data from valid zero consumption. Missing consumers shall not break the layout. | Disconnect/age sources and verify explicit unavailable state. |
| HMI-ENG-008 | The data model shall be extensible to support additional electrical readings from the TAC4300CT or other meters; which readings are shown is TBD. | Inspect source-independent data model; demonstrate addition of a measurement. |
| HMI-ENG-009 | The HMI shall remain a concise operational overview, not a replacement for detailed Home Assistant historical logging and analytics. | Review view scope. |
| HMI-ENG-010 | The Energy Overview shall include a compact rolling 24-hour chart on the same information view as the live energy flow, showing PV production, house consumption and signed grid exchange power (three series). | Verify simultaneous visibility with the flow diagram and all three series over the last 24 hours using timestamped samples. |
| HMI-ENG-011 | The 24-hour chart shall support positive and negative grid values with a visible zero reference and distinguish missing samples from zero. | Demonstrate import/export crossing zero and gaps. |
| HMI-ENG-012 | The view shall prioritize immediate readability of current energy state and follow the shared adaptive GUI and navigation requirements. | Review reference 800 × 480 layout and a larger viewport. |
| HMI-ENG-013 | The Energy Overview shall support an optional stationary battery storage node, disabled by default. Battery-node visibility shall be configurable through the contextual Energy settings, without requiring a GUI code change. When disabled, the layout shall reclaim the space and remain a complete three-node energy overview. | Enable and disable the node at runtime or via the supported configuration mechanism; verify both adaptive layouts and configuration retention. |
| HMI-ENG-014 | When battery storage is enabled, the view shall show available battery state of charge (SoC, %) and instantaneous charge/discharge power (W/kW), distinguishing charging, discharging and idle. The flow diagram shall indicate the direction of energy transfer. | Test charging, discharging and idle, with representative SoC values including 0% and 100%. |
| HMI-ENG-015 | The battery node shall distinguish missing/stale/unsupported telemetry from valid zero power/SoC and shall not imply a known battery state if the enabled source is unavailable. Disabled storage and enabled-but-unavailable storage are distinct states. | Test disabled storage, unavailable storage, zero power, zero SoC and partial telemetry. |
| HMI-ENG-016 | The power-balance calculation, if used, shall account for battery charge and discharge whenever applicable and supported by compatible measurement boundaries. It shall not treat unknown battery power as zero or include storage charging as household load unless the measurement definition explicitly requires that. | Verify no-storage, charging, discharging, idle and unavailable-battery scenarios with known inputs. |

| HMI-ENG-017 | All energy-flow nodes (PV, house, grid and optional battery) shall use circular node geometry and consistent visual styling. The battery shall not use a rectangular node or card. | Inspect both battery-enabled and battery-disabled layouts at the reference resolution. |

## Data and integration

Examples of monitored consumers: dishwasher, washing machine, refrigerators, heat pumps, air conditioning and EV chargers. Availability of data from each integrated device is not assumed. More consumers may be added later.

Power is an instantaneous or interval-average quantity in W/kW; energy counters are in Wh/kWh. Do not mix these dimensions. Common sign convention (decided 2026-12-04 for energy contract v1): grid import positive, export negative. In the simple three-node topology without battery storage or another energy path, house load can be calculated as PV production + signed grid exchange, provided values have compatible measurement boundaries, units and timestamps. Do not silently clamp or use inconsistent data; explicit measured house load may be preferable. Proposed battery convention: positive battery power = discharge into the house/system bus, negative = charging from the bus. With battery enabled and all signals expressed on the same AC-side measurement boundary, house load excluding battery charging = PV production + signed grid exchange + signed battery power. Example: PV 5.0 kW, grid export −1.0 kW, battery charging −1.5 kW gives house load 2.5 kW. When storage is confirmed absent/disabled for an installation without storage, omit the battery term; if storage exists but its telemetry is unknown, do not assume zero. For DC-coupled/hybrid inverters, verify measurement boundaries and conversion losses; prefer a directly measured or authoritative house load when the simplified balance is invalid. Submeter readings are a breakdown of the house load, not additional power to add to a measured house total. Avoid double-counting overlapping loads.

Earlier project goal: VT/NT energy counters. Their exact placement (this view or a separate tariff/details view) is still open. Additional candidate TAC4300CT readings include per-phase voltage/current, frequency and power factor; confirm meter availability and semantics before specifying them.

## Candidate layout

- Main area: adaptive three-node energy flow diagram (PV, house, grid), expanding to a four-node layout with optional battery storage. Candidate battery icon includes SoC and signed power, plus explicit charging/discharging/idle label; directional flow follows actual measured direction. No empty battery placeholder when disabled.
- Supporting area: dynamic consumer table (name and current power; source/quality as needed). EnerLens-inspired segmented consumer ring around the house node, matching consumer list colors, remains a proposed visual design, not a finalized layout.
- A compact rolling 24-hour three-line chart on the same screen as the live energy flow; proposed placement along the bottom. Use the same series colors as the corresponding nodes, a clear zero baseline, a kW axis and time-relative or timestamp labels. A separate detail view does not replace this chart.
- Common navigation from [GUI requirements](gui_requirements.md).

Detailed analytics belong in HA/DB logger. For the required trend, decide where samples come from, aggregation interval, transport budget over RS485, time alignment, gap semantics and retention outside the HMI.

## Open decisions

- Battery charge/discharge sign convention (recommended above, not yet approved). Grid import/export sign is decided: import +, export − (energy contract v1, 2026-12-04).
- Actual battery/inverter type, telemetry source, optional remaining energy/capacity (kWh), daily charge/discharge energy and any optional history series. The required 24-hour chart remains the three existing series; battery history is not required at this stage.
- Exact positioning of the fourth node, directional animation and visual styling. Battery monitoring only; no charge/discharge control is requested.
- Exact arrangement and sizing of diagram, consumer list and required trend within the 800 × 480 reference viewport.
- Consumer ordering, overflow (scroll/page), units, and optional daily energy counters.
- How to retrieve history without overloading the existing bus; sample interval, aggregation and transport remain open.
- Additional TAC4300CT metrics and tariff view placement; hardware/source integration capabilities.
